// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon Kirin 9000C ("charlotte") DPU v700 Atomic DRM/KMS driver.
 *
 * Exposes DRM driver name "hisi-dpu" with DRIVER_MODESET | DRIVER_GEM |
 * DRIVER_ATOMIC | DRIVER_RENDER and the vendor-compatible
 * DRM_IOCTL_HISI_GEM_CREATE (0xc0106440) ioctl backed by CMA DMA GEM objects,
 * enabling zero-copy PRIME dma-buf sharing with Maleoon 910 (hvgr) and
 * full compatibility with libGFX_hisi.so / maleoon910-wayland-compat.
 *
 * Stage 2A seamlessly hands over from UEFI's live 1080p60 MIPI-DSI ->
 * LT9611UX HDMI 2.0 scanout without tearing down the link:
 *  - Inspects live DPU v700 DSI/DACC/DM hardware state at probe
 *  - Uses direct DM hardware pageflips when UEFI's active layer matches
 *    DM_SCENE0 direct mode, or automatically shadows into UEFI's live GOP
 *    framebuffer while exposing full DPU hardware state in sysfs (hw_state)
 *  - Drives real hardware VSYNC interrupts via dsiirq (GIC SPI 0x1e0)
 */

#include <linux/aperture.h>
#include <linux/atomic.h>
#include <linux/delay.h>
#include <linux/dma-mapping.h>
#include <linux/errno.h>
#include <linux/firmware/charlotte-ffa.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/ktime.h>
#include <linux/module.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/regulator/consumer.h>
#include <linux/screen_info.h>
#include <linux/spinlock.h>
#include <linux/sysfs.h>
#include <linux/wait.h>

#include <drm/clients/drm_client_setup.h>
#include <drm/drm_atomic.h>
#include <drm/drm_atomic_helper.h>
#include <drm/drm_connector.h>
#include <drm/drm_crtc.h>
#include <drm/drm_crtc_helper.h>
#include <drm/drm_damage_helper.h>
#include <drm/drm_drv.h>
#include <drm/drm_encoder.h>
#include <drm/drm_fb_dma_helper.h>
#include <drm/drm_fbdev_dma.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_framebuffer.h>
#include <drm/drm_gem_atomic_helper.h>
#include <drm/drm_gem_dma_helper.h>
#include <drm/drm_gem_framebuffer_helper.h>
#include <drm/drm_ioctl.h>
#include <drm/drm_managed.h>
#include <drm/drm_modeset_helper_vtables.h>
#include <drm/drm_plane.h>
#include <drm/drm_probe_helper.h>
#include <drm/drm_vblank.h>

#define DRIVER_NAME		"hisi-dpu"
#define DRIVER_DESC		"HiSilicon Kirin 9000C DPU v700 DRM/KMS"
#define DRIVER_MAJOR		1
#define DRIVER_MINOR		0

/* Custom GEM creation ioctl matching libGFX_hisi.so (0xc0106440) */
struct drm_hisi_gem_create {
	__u64 size;
	__u32 flags;
	__u32 handle;
};

#define DRM_HISI_GEM_CREATE	0x00
#define DRM_IOCTL_HISI_GEM_CREATE \
	DRM_IOWR(DRM_COMMAND_BASE + DRM_HISI_GEM_CREATE, struct drm_hisi_gem_create)

/* DPU v700 register offsets (relative to 0xe8800000) */
#define DPU_DSI0_LDI_CTRL		0x0001b8
#define DPU_DSI0_LDI_FRM_MSK		0x0001d4
#define DPU_DSI0_VSTATE			0x0001fc
#define DPU_DSI0_LDI_FRM_MSK_UP		0x000238
#define DPU_DSI0_CPU_ITF_INTS		0x000248
#define DPU_DSI0_CPU_ITF_INT_MSK	0x00024c

#define DSI_INT_FRM_END			BIT(1)
#define DSI_INT_VSYNC			BIT(4)
#define DSI_INT_VACT0_START		BIT(7)

/* DACC & DM SRAM offsets (from vendor soc_dpu_define.h / soc_dpu_interface.h) */
#define DPU_GLB0_OFF			0x013000
#define DPU_DM_SCENE0_OFF		0x035400
#define DPU_DM_SCENE1_OFF		0x034400
#define DPU_DM_SCENE2_OFF		0x033a00
#define DPU_DACC_DMC_OFF		0x040000

#define DPU_DMC_CLK_SEL(s)		(DPU_DACC_DMC_OFF + 0x0400 + (s) * 0x400)
#define DPU_DMC_CLK_EN(s)		(DPU_DACC_DMC_OFF + 0x0404 + (s) * 0x400)
#define DPU_DMC_CTL_SW_START(s)		(DPU_DACC_DMC_OFF + 0x0410 + (s) * 0x400)
#define DPU_DMC_CTL_ST_FRM_SEL0(s)	(DPU_DACC_DMC_OFF + 0x041c + (s) * 0x400)
#define DPU_DMC_CTL_CFG_MODE0(s)	(DPU_DACC_DMC_OFF + 0x0424 + (s) * 0x400)

/* Offsets inside struct dpu_dm_param */
#define DM_CMDLIST_NEXT_ADDR_OFF	0x0004
#define DM_SCENE_LAYER_NUM_OFF		0x0058
#define DM_OV_IMG_WIDTH_OFF		0x0060
#define DM_LAYER_BASE(ln)		(0x01a0 + 0x80 * (ln))
#define DM_LAYER_HEIGHT_OFF(ln)		(DM_LAYER_BASE(ln) + 0x00)
#define DM_LAYER_DMA_SEL_OFF(ln)	(DM_LAYER_BASE(ln) + 0x0c)
#define DM_LAYER_START_ADDR3_H_OFF(ln)	(DM_LAYER_BASE(ln) + 0x3c)
#define DM_LAYER_START_ADDR0_L_OFF(ln)	(DM_LAYER_BASE(ln) + 0x40)
#define DM_LAYER_STRIDE0_OFF(ln)	(DM_LAYER_BASE(ln) + 0x50)

#define SDMA_FMT_XRGB_8888		0x5
#define SDMA_FMT_ARGB_8888		0x6
#define SDMA_FMT_XBGR_8888		0xc
#define SDMA_FMT_ABGR_8888		0xd

static bool direct_scanout = true;
module_param(direct_scanout, bool, 0644);
MODULE_PARM_DESC(direct_scanout, "Attempt direct DPU DM hardware pageflip when live UEFI layer is matched");

struct charlotte_dpu {
	struct drm_device drm;
	struct device *dev;
	void __iomem *dpu_base;
	int dsi_irq;

	struct regulator *reg_media1;
	struct regulator *reg_vivobus;
	struct regulator *reg_dss;

	/* Live UEFI GOP handover parameters */
	phys_addr_t gop_base;
	u32 gop_width;
	u32 gop_height;
	u32 gop_stride;
	size_t gop_size;
	void *gop_vaddr;
	bool gop_is_iomem;

	/* Detected live DPU DM scene/layer (if matched) */
	bool hw_direct;
	u32 active_dm_off;
	u32 active_scene;
	u32 active_layer;

	/* Hardware snapshot captured via staged sysfs probe */
	u32 probed_mask;
	u32 snap_ldi_ctrl;
	u32 snap_ldi_frm_msk;
	u32 snap_vstate;
	u32 snap_itf_ints;
	u32 snap_itf_msk;
	u32 snap_glb0_0;
	u32 snap_glb0_4;
	u32 snap_dmc_clksel0;
	u32 snap_dmc_clken0;
	u32 snap_dmc_cfg0;
	u32 snap_dm0_cmdnext;
	u32 snap_dm0_layernum;
	u32 snap_dm0_ovsize;
	u32 snap_dm0_l0_size;
	u32 snap_dm0_l0_dmasel;
	u32 snap_dm0_l0_addrh;
	u32 snap_dm0_l0_addrl;
	u32 snap_dm0_l0_stride;
	bool irq_requested;

	spinlock_t irq_lock;
	wait_queue_head_t vsync_wq;
	atomic64_t vsync_count;
	atomic64_t flip_count;
	u32 last_sync_us;
	u32 last_blit_us;
	u32 max_blit_us;
	bool vblank_enabled;
	bool blitted_on_vsync;

	struct drm_plane primary;
	struct drm_crtc crtc;
	struct drm_encoder encoder;
	struct drm_connector connector;
};

static inline struct charlotte_dpu *to_charlotte_dpu(struct drm_device *drm)
{
	return container_of(drm, struct charlotte_dpu, drm);
}

static inline u32 dpu_readl(struct charlotte_dpu *dpu, u32 off)
{
	return readl(dpu->dpu_base + off);
}

static inline void dpu_writel(struct charlotte_dpu *dpu, u32 off, u32 val)
{
	writel(val, dpu->dpu_base + off);
}

static const u32 charlotte_dpu_formats[] = {
	DRM_FORMAT_XRGB8888,
	DRM_FORMAT_ARGB8888,
	DRM_FORMAT_XBGR8888,
	DRM_FORMAT_ABGR8888,
};

static const u64 charlotte_dpu_modifiers[] = {
	DRM_FORMAT_MOD_LINEAR,
	DRM_FORMAT_MOD_INVALID,
};

/* Custom ioctl: DRM_IOCTL_HISI_GEM_CREATE (0xc0106440) */
static int charlotte_dpu_gem_create_ioctl(struct drm_device *drm, void *data,
					  struct drm_file *file_priv)
{
	struct drm_hisi_gem_create *args = data;
	struct drm_gem_dma_object *dma_obj;
	size_t size;
	int ret;

	if (args->size == 0 || args->size > SZ_256M)
		return -EINVAL;

	size = PAGE_ALIGN((size_t)args->size);
	dma_obj = drm_gem_dma_create(drm, size);
	if (IS_ERR(dma_obj))
		return PTR_ERR(dma_obj);

	ret = drm_gem_handle_create(file_priv, &dma_obj->base, &args->handle);
	drm_gem_object_put(&dma_obj->base);
	return ret;
}

static const struct drm_ioctl_desc charlotte_dpu_ioctls[] = {
	DRM_IOCTL_DEF_DRV(HISI_GEM_CREATE, charlotte_dpu_gem_create_ioctl,
			  DRM_RENDER_ALLOW),
};

/* Plane operations */
static bool charlotte_dpu_format_mod_supported(struct drm_plane *plane,
					       u32 format, u64 modifier)
{
	return modifier == DRM_FORMAT_MOD_LINEAR;
}

static int charlotte_dpu_plane_atomic_check(struct drm_plane *plane,
					    struct drm_atomic_state *state)
{
	struct drm_plane_state *new_state = drm_atomic_get_new_plane_state(state, plane);
	struct drm_crtc_state *crtc_state;

	if (!new_state->crtc)
		return 0;

	crtc_state = drm_atomic_get_crtc_state(state, new_state->crtc);
	if (IS_ERR(crtc_state))
		return PTR_ERR(crtc_state);

	return drm_atomic_helper_check_plane_state(new_state, crtc_state,
						   DRM_PLANE_NO_SCALING,
						   DRM_PLANE_NO_SCALING,
						   false, true);
}

static u32 drm_fmt_to_sdma(u32 fourcc)
{
	switch (fourcc) {
	case DRM_FORMAT_ARGB8888:
		return SDMA_FMT_ARGB_8888;
	case DRM_FORMAT_XBGR8888:
		return SDMA_FMT_XBGR_8888;
	case DRM_FORMAT_ABGR8888:
		return SDMA_FMT_ABGR_8888;
	case DRM_FORMAT_XRGB8888:
	default:
		return SDMA_FMT_XRGB_8888;
	}
}

static inline void charlotte_dpu_blit_line_rb_swap(u8 *dst, const u8 *src,
						   u32 bytes)
{
	u32 n64 = bytes >> 3;
	const u64 *s64 = (const u64 *)src;
	u64 *d64 = (u64 *)dst;
	u32 i = 0;

	/* 4x unrolled 64-bit R<->B swap (8 pixels / 32 bytes per iteration) */
	for (; i + 4 <= n64; i += 4) {
		u64 v0 = s64[i + 0];
		u64 v1 = s64[i + 1];
		u64 v2 = s64[i + 2];
		u64 v3 = s64[i + 3];

		d64[i + 0] = (v0 & 0xff00ff00ff00ff00ULL) |
			     ((v0 & 0x00ff000000ff0000ULL) >> 16) |
			     ((v0 & 0x000000ff000000ffULL) << 16);
		d64[i + 1] = (v1 & 0xff00ff00ff00ff00ULL) |
			     ((v1 & 0x00ff000000ff0000ULL) >> 16) |
			     ((v1 & 0x000000ff000000ffULL) << 16);
		d64[i + 2] = (v2 & 0xff00ff00ff00ff00ULL) |
			     ((v2 & 0x00ff000000ff0000ULL) >> 16) |
			     ((v2 & 0x000000ff000000ffULL) << 16);
		d64[i + 3] = (v3 & 0xff00ff00ff00ff00ULL) |
			     ((v3 & 0x00ff000000ff0000ULL) >> 16) |
			     ((v3 & 0x000000ff000000ffULL) << 16);
	}
	for (; i < n64; i++) {
		u64 v = s64[i];

		d64[i] = (v & 0xff00ff00ff00ff00ULL) |
			 ((v & 0x00ff000000ff0000ULL) >> 16) |
			 ((v & 0x000000ff000000ffULL) << 16);
	}
}

static void charlotte_dpu_shadow_blit(struct charlotte_dpu *dpu,
				      struct drm_framebuffer *fb,
				      struct drm_gem_dma_object *dma_obj,
				      bool wait_vsync)
{
	u32 copy_h, copy_bytes, y;
	phys_addr_t paddr;
	size_t src_span;
	bool use_cached = false;
	bool swap_rb = false;
	const u8 *src;
	u8 *dst;
	u64 t0, t1;

	if (!dpu->gop_vaddr)
		return;

	/*
	 * UEFI GOP framebuffer is XRGB8888 (memory order [B, G, R, X]).
	 * KWin/Maleoon 910 renders ABGR8888/XBGR8888 ([R, G, B, A]), so swap
	 * R and B on the fly to preserve accurate colors.
	 */
	if (fb->format &&
	    (fb->format->format == DRM_FORMAT_XBGR8888 ||
	     fb->format->format == DRM_FORMAT_ABGR8888))
		swap_rb = true;

	copy_h = min(fb->height, dpu->gop_height);
	copy_bytes = min(fb->pitches[0], dpu->gop_stride);
	paddr = dma_obj->dma_addr + fb->offsets[0];
	src_span = (size_t)copy_h * fb->pitches[0];

	/*
	 * Invalidate CPU cache BEFORE waiting for VSYNC so 100% of the
	 * vertical blanking window is spent on the <1 ms top-to-bottom copy.
	 */
	if (paddr && pfn_valid(PFN_DOWN(paddr)) &&
	    pfn_valid(PFN_DOWN(paddr + src_span - 1))) {
		t0 = ktime_get_ns();
		dma_sync_single_for_cpu(dpu->dev, paddr, src_span, DMA_FROM_DEVICE);
		dpu->last_sync_us = (u32)((ktime_get_ns() - t0) >> 10);
		src = (const u8 *)phys_to_virt(paddr);
		use_cached = true;
	} else {
		if (!dma_obj->vaddr)
			return;
		src = (const u8 *)dma_obj->vaddr + fb->offsets[0];
	}
	dst = (u8 *)dpu->gop_vaddr;

	if (wait_vsync && dpu->dsi_irq > 0 && dpu->irq_requested &&
	    drm_crtc_vblank_get(&dpu->crtc) == 0) {
		s64 cur = atomic64_read(&dpu->vsync_count);

		if (wait_event_timeout(dpu->vsync_wq,
				       atomic64_read(&dpu->vsync_count) != cur,
				       msecs_to_jiffies(25)) > 0)
			dpu->blitted_on_vsync = true;
		drm_crtc_vblank_put(&dpu->crtc);
	}

	t0 = ktime_get_ns();
	if (swap_rb && !dpu->gop_is_iomem) {
		if (fb->pitches[0] == dpu->gop_stride) {
			charlotte_dpu_blit_line_rb_swap(dst, src, copy_h * copy_bytes);
		} else {
			for (y = 0; y < copy_h; y++)
				charlotte_dpu_blit_line_rb_swap(
					dst + (size_t)y * dpu->gop_stride,
					src + (size_t)y * fb->pitches[0],
					copy_bytes);
		}
	} else if (fb->pitches[0] == dpu->gop_stride) {
		if (dpu->gop_is_iomem)
			memcpy_toio((void __iomem *)dst, src,
				    (size_t)copy_h * copy_bytes);
		else
			memcpy(dst, src, (size_t)copy_h * copy_bytes);
	} else {
		for (y = 0; y < copy_h; y++) {
			if (dpu->gop_is_iomem)
				memcpy_toio((void __iomem *)(dst + (size_t)y * dpu->gop_stride),
					    src + (size_t)y * fb->pitches[0],
					    copy_bytes);
			else
				memcpy(dst + (size_t)y * dpu->gop_stride,
				       src + (size_t)y * fb->pitches[0],
				       copy_bytes);
		}
	}

	t1 = (ktime_get_ns() - t0) >> 10;
	dpu->last_blit_us = (u32)t1;
	if ((u32)t1 > dpu->max_blit_us)
		dpu->max_blit_us = (u32)t1;

	if (use_cached)
		dma_sync_single_for_device(dpu->dev, paddr, src_span, DMA_FROM_DEVICE);
}

static void charlotte_dpu_hw_flip(struct charlotte_dpu *dpu,
				  struct drm_framebuffer *fb,
				  dma_addr_t paddr)
{
	u32 dm = dpu->active_dm_off;
	u32 ln = dpu->active_layer;
	u32 dma_sel, addrh;

	dma_sel = dpu_readl(dpu, dm + DM_LAYER_DMA_SEL_OFF(ln));
	dma_sel = (dma_sel & ~0x0000ff00U) | (drm_fmt_to_sdma(fb->format->format) << 8);
	dpu_writel(dpu, dm + DM_LAYER_DMA_SEL_OFF(ln), dma_sel);

	addrh = dpu_readl(dpu, dm + DM_LAYER_START_ADDR3_H_OFF(ln));
	addrh = (addrh & ~0xffU) | ((u32)(upper_32_bits(paddr)) & 0xffU);
	dpu_writel(dpu, dm + DM_LAYER_START_ADDR3_H_OFF(ln), addrh);
	dpu_writel(dpu, dm + DM_LAYER_START_ADDR0_L_OFF(ln), lower_32_bits(paddr));
	dpu_writel(dpu, dm + DM_LAYER_STRIDE0_OFF(ln), fb->pitches[0]);

	/* Trigger frame shadow register latch on DSI0 LDI */
	dpu_writel(dpu, DPU_DSI0_LDI_FRM_MSK_UP, 0x1);
	dpu_writel(dpu, DPU_DSI0_LDI_CTRL, dpu_readl(dpu, DPU_DSI0_LDI_CTRL) | 0x1);
}

static void charlotte_dpu_plane_atomic_update(struct drm_plane *plane,
					      struct drm_atomic_state *state)
{
	struct drm_plane_state *new_state = drm_atomic_get_new_plane_state(state, plane);
	struct charlotte_dpu *dpu = to_charlotte_dpu(plane->dev);
	struct drm_framebuffer *fb = new_state->fb;
	struct drm_gem_dma_object *dma_obj;
	dma_addr_t paddr;

	if (!fb || !new_state->crtc)
		return;

	dma_obj = drm_fb_dma_get_gem_obj(fb, 0);
	if (!dma_obj)
		return;

	paddr = drm_fb_dma_get_gem_addr(fb, new_state, 0);

	dpu->blitted_on_vsync = false;
	if (dpu->hw_direct)
		charlotte_dpu_hw_flip(dpu, fb, paddr);
	else
		charlotte_dpu_shadow_blit(dpu, fb, dma_obj, true);

	atomic64_inc(&dpu->flip_count);
}

static const struct drm_plane_helper_funcs charlotte_dpu_plane_helper_funcs = {
	.prepare_fb = drm_gem_plane_helper_prepare_fb,
	.atomic_check = charlotte_dpu_plane_atomic_check,
	.atomic_update = charlotte_dpu_plane_atomic_update,
};

static const struct drm_plane_funcs charlotte_dpu_plane_funcs = {
	.update_plane = drm_atomic_helper_update_plane,
	.disable_plane = drm_atomic_helper_disable_plane,
	.destroy = drm_plane_cleanup,
	.reset = drm_atomic_helper_plane_reset,
	.atomic_duplicate_state = drm_atomic_helper_plane_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_plane_destroy_state,
	.format_mod_supported = charlotte_dpu_format_mod_supported,
};

/* CRTC operations */
static int charlotte_dpu_enable_vblank(struct drm_crtc *crtc)
{
	struct charlotte_dpu *dpu = to_charlotte_dpu(crtc->dev);
	unsigned long flags;
	u32 msk;

	if (dpu->dsi_irq <= 0 || !dpu->irq_requested)
		return -EOPNOTSUPP;

	spin_lock_irqsave(&dpu->irq_lock, flags);
	dpu_writel(dpu, DPU_DSI0_CPU_ITF_INTS, DSI_INT_VSYNC);
	msk = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INT_MSK);
	msk &= ~DSI_INT_VSYNC;
	dpu_writel(dpu, DPU_DSI0_CPU_ITF_INT_MSK, msk);
	dpu->vblank_enabled = true;
	spin_unlock_irqrestore(&dpu->irq_lock, flags);
	return 0;
}

static void charlotte_dpu_disable_vblank(struct drm_crtc *crtc)
{
	struct charlotte_dpu *dpu = to_charlotte_dpu(crtc->dev);
	unsigned long flags;
	u32 msk;

	if (dpu->dsi_irq <= 0 || !dpu->irq_requested)
		return;

	spin_lock_irqsave(&dpu->irq_lock, flags);
	msk = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INT_MSK);
	msk |= DSI_INT_VSYNC;
	dpu_writel(dpu, DPU_DSI0_CPU_ITF_INT_MSK, msk);
	dpu->vblank_enabled = false;
	spin_unlock_irqrestore(&dpu->irq_lock, flags);
}

static void charlotte_dpu_crtc_atomic_flush(struct drm_crtc *crtc,
					    struct drm_atomic_state *state)
{
	struct charlotte_dpu *dpu = to_charlotte_dpu(crtc->dev);
	struct drm_pending_vblank_event *event = crtc->state->event;
	unsigned long flags;

	if (!event)
		return;

	crtc->state->event = NULL;
	spin_lock_irqsave(&crtc->dev->event_lock, flags);
	if (!dpu->blitted_on_vsync &&
	    dpu->dsi_irq > 0 && dpu->irq_requested &&
	    atomic64_read(&dpu->vsync_count) > 0 &&
	    drm_crtc_vblank_get(crtc) == 0)
		drm_crtc_arm_vblank_event(crtc, event);
	else
		drm_crtc_send_vblank_event(crtc, event);
	dpu->blitted_on_vsync = false;
	spin_unlock_irqrestore(&crtc->dev->event_lock, flags);
}

static void charlotte_dpu_crtc_atomic_enable(struct drm_crtc *crtc,
					     struct drm_atomic_state *state)
{
	drm_crtc_vblank_on(crtc);
}

static void charlotte_dpu_crtc_atomic_disable(struct drm_crtc *crtc,
					      struct drm_atomic_state *state)
{
	drm_crtc_vblank_off(crtc);
}

static const struct drm_crtc_helper_funcs charlotte_dpu_crtc_helper_funcs = {
	.atomic_flush = charlotte_dpu_crtc_atomic_flush,
	.atomic_enable = charlotte_dpu_crtc_atomic_enable,
	.atomic_disable = charlotte_dpu_crtc_atomic_disable,
};

static const struct drm_crtc_funcs charlotte_dpu_crtc_funcs = {
	.set_config = drm_atomic_helper_set_config,
	.page_flip = drm_atomic_helper_page_flip,
	.destroy = drm_crtc_cleanup,
	.reset = drm_atomic_helper_crtc_reset,
	.atomic_duplicate_state = drm_atomic_helper_crtc_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_crtc_destroy_state,
	.enable_vblank = charlotte_dpu_enable_vblank,
	.disable_vblank = charlotte_dpu_disable_vblank,
};

/* Encoder & Connector */
static const struct drm_encoder_funcs charlotte_dpu_encoder_funcs = {
	.destroy = drm_encoder_cleanup,
};

static int charlotte_dpu_connector_get_modes(struct drm_connector *connector)
{
	struct charlotte_dpu *dpu = to_charlotte_dpu(connector->dev);
	struct drm_display_mode *mode;
	int count = 0;

	mode = drm_cvt_mode(connector->dev, dpu->gop_width, dpu->gop_height,
			    60, false, false, false);
	if (mode) {
		mode->type |= DRM_MODE_TYPE_DRIVER | DRM_MODE_TYPE_PREFERRED;
		drm_mode_probed_add(connector, mode);
		count++;
	}

	return count;
}

static const struct drm_connector_helper_funcs charlotte_dpu_connector_helper_funcs = {
	.get_modes = charlotte_dpu_connector_get_modes,
};

static enum drm_connector_status
charlotte_dpu_connector_detect(struct drm_connector *connector, bool force)
{
	return connector_status_connected;
}

static const struct drm_connector_funcs charlotte_dpu_connector_funcs = {
	.detect = charlotte_dpu_connector_detect,
	.reset = drm_atomic_helper_connector_reset,
	.fill_modes = drm_helper_probe_single_connector_modes,
	.destroy = drm_connector_cleanup,
	.atomic_duplicate_state = drm_atomic_helper_connector_duplicate_state,
	.atomic_destroy_state = drm_atomic_helper_connector_destroy_state,
};

static const struct drm_mode_config_funcs charlotte_dpu_mode_config_funcs = {
	.fb_create = drm_gem_fb_create,
	.atomic_check = drm_atomic_helper_check,
	.atomic_commit = drm_atomic_helper_commit,
};

/* DSI0 VSYNC ISR */
static irqreturn_t charlotte_dpu_dsi_isr(int irq, void *dev_id)
{
	struct charlotte_dpu *dpu = dev_id;
	u32 ints;

	ints = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INTS);
	ints &= ~dpu_readl(dpu, DPU_DSI0_CPU_ITF_INT_MSK);
	if (!ints)
		return IRQ_NONE;

	dpu_writel(dpu, DPU_DSI0_CPU_ITF_INTS, ints);

	if (ints & DSI_INT_VSYNC) {
		atomic64_inc(&dpu->vsync_count);
		wake_up_all(&dpu->vsync_wq);
		drm_crtc_handle_vblank(&dpu->crtc);
	}
	return IRQ_HANDLED;
}

/* Staged hardware probe triggered from sysfs after rootfs & logging are live */
static ssize_t probe_stage_store(struct device *dev,
				 struct device_attribute *attr,
				 const char *buf, size_t count)
{
	struct charlotte_dpu *dpu = dev_get_drvdata(dev);
	int ret;

	if (sysfs_streq(buf, "dsi0")) {
		dpu->snap_ldi_ctrl    = dpu_readl(dpu, DPU_DSI0_LDI_CTRL);
		dpu->snap_ldi_frm_msk = dpu_readl(dpu, DPU_DSI0_LDI_FRM_MSK);
		dpu->snap_vstate      = dpu_readl(dpu, DPU_DSI0_VSTATE);
		dpu->snap_itf_ints    = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INTS);
		dpu->snap_itf_msk     = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INT_MSK);
		dpu->probed_mask |= BIT(0);
		dev_info(dev,
			 "probe dsi0 OK: ldi_ctrl=%#x frm_msk=%#x vstate=%#x ints=%#x msk=%#x\n",
			 dpu->snap_ldi_ctrl, dpu->snap_ldi_frm_msk,
			 dpu->snap_vstate, dpu->snap_itf_ints,
			 dpu->snap_itf_msk);
	} else if (sysfs_streq(buf, "glb0")) {
		dpu->snap_glb0_0 = dpu_readl(dpu, DPU_GLB0_OFF + 0x0);
		dpu->snap_glb0_4 = dpu_readl(dpu, DPU_GLB0_OFF + 0x4);
		dpu->probed_mask |= BIT(1);
		dev_info(dev, "probe glb0 OK: glb0[0]=%#x glb0[4]=%#x\n",
			 dpu->snap_glb0_0, dpu->snap_glb0_4);
	} else if (sysfs_streq(buf, "dmc0")) {
		dpu->snap_dmc_clksel0 = dpu_readl(dpu, DPU_DMC_CLK_SEL(0));
		dpu->snap_dmc_clken0  = dpu_readl(dpu, DPU_DMC_CLK_EN(0));
		dpu->snap_dmc_cfg0    = dpu_readl(dpu, DPU_DMC_CTL_CFG_MODE0(0));
		dpu->probed_mask |= BIT(2);
		dev_info(dev, "probe dmc0 OK: clksel0=%#x clken0=%#x cfg0=%#x\n",
			 dpu->snap_dmc_clksel0, dpu->snap_dmc_clken0,
			 dpu->snap_dmc_cfg0);
	} else if (sysfs_streq(buf, "dm0")) {
		u32 ln;

		dpu->snap_dm0_cmdnext   = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_CMDLIST_NEXT_ADDR_OFF);
		dpu->snap_dm0_layernum  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_SCENE_LAYER_NUM_OFF);
		dpu->snap_dm0_ovsize    = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_OV_IMG_WIDTH_OFF);
		dpu->snap_dm0_l0_size   = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_HEIGHT_OFF(0));
		dpu->snap_dm0_l0_dmasel = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_DMA_SEL_OFF(0));
		dpu->snap_dm0_l0_addrh  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR3_H_OFF(0));
		dpu->snap_dm0_l0_addrl  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR0_L_OFF(0));
		dpu->snap_dm0_l0_stride = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_STRIDE0_OFF(0));
		dpu->probed_mask |= BIT(3);
		dev_info(dev,
			 "probe dm0 OK: cmd=%#x layers=%#x ov=%#x l0(size=%#x fmt=%#x addr=%#x:%#x stride=%#x)\n",
			 dpu->snap_dm0_cmdnext, dpu->snap_dm0_layernum,
			 dpu->snap_dm0_ovsize, dpu->snap_dm0_l0_size,
			 dpu->snap_dm0_l0_dmasel, dpu->snap_dm0_l0_addrh,
			 dpu->snap_dm0_l0_addrl, dpu->snap_dm0_l0_stride);
		for (ln = 0; ln < 4; ln++) {
			u32 al = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR0_L_OFF(ln));
			u32 ah = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR3_H_OFF(ln)) & 0xff;
			u32 st = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_STRIDE0_OFF(ln));
			u64 addr = ((u64)ah << 32) | al;
			if (addr || st)
				dev_info(dev, "  dm0 layer%u: addr=%#llx stride=%#x\n",
					 ln, (unsigned long long)addr, st);
		}
	} else if (sysfs_streq(buf, "irq")) {
		if (dpu->dsi_irq <= 0)
			return -ENODEV;
		if (!dpu->irq_requested) {
			dpu_writel(dpu, DPU_DSI0_CPU_ITF_INT_MSK, ~0U);
			dpu_writel(dpu, DPU_DSI0_CPU_ITF_INTS, ~0U);
			ret = devm_request_irq(dev, dpu->dsi_irq,
					       charlotte_dpu_dsi_isr,
					       IRQF_SHARED, dev_name(dev), dpu);
			if (ret) {
				dev_warn(dev, "probe irq %d failed: %d\n",
					 dpu->dsi_irq, ret);
				return ret;
			}
			dpu->irq_requested = true;
		}
		if (drm_crtc_vblank_get(&dpu->crtc) == 0) {
			msleep(100);
			drm_crtc_vblank_put(&dpu->crtc);
		}
		dpu->probed_mask |= BIT(4);
		dev_info(dev, "probe irq OK: dsi_irq=%d vsync_100ms=%lld\n",
			 dpu->dsi_irq,
			 (long long)atomic64_read(&dpu->vsync_count));
	} else {
		return -EINVAL;
	}

	return count;
}
static DEVICE_ATTR_WO(probe_stage);

static ssize_t hw_state_show(struct device *dev, struct device_attribute *attr,
			     char *buf)
{
	struct charlotte_dpu *dpu = dev_get_drvdata(dev);

	return sysfs_emit(buf,
		"mode=%s probed_mask=%#x gop=%#llx (%ux%u stride=%u iomem=%d mapped=%d)\n"
		"dsi_irq=%d irq_req=%d vsync_count=%lld flip_count=%lld sync_us=%u blit_us=%u max_blit_us=%u\n"
		"dsi0: ldi_ctrl=%#x ldi_frm_msk=%#x vstate=%#x itf_ints=%#x itf_msk=%#x\n"
		"glb0: r0=%#x r4=%#x dmc0: clksel=%#x clken=%#x cfg0=%#x\n"
		"dm0: cmdnext=%#x layernum=%#x ovsize=%#x\n"
		"dm0_l0: size=%#x dmasel=%#x addrh=%#x addrl=%#x stride=%#x\n",
		dpu->hw_direct ? "direct-dm" : "gop-shadow",
		dpu->probed_mask,
		(unsigned long long)dpu->gop_base, dpu->gop_width,
		dpu->gop_height, dpu->gop_stride,
		dpu->gop_is_iomem ? 1 : 0, dpu->gop_vaddr ? 1 : 0,
		dpu->dsi_irq, dpu->irq_requested ? 1 : 0,
		(long long)atomic64_read(&dpu->vsync_count),
		(long long)atomic64_read(&dpu->flip_count),
		dpu->last_sync_us, dpu->last_blit_us, dpu->max_blit_us,
		dpu->snap_ldi_ctrl, dpu->snap_ldi_frm_msk, dpu->snap_vstate,
		dpu->snap_itf_ints, dpu->snap_itf_msk,
		dpu->snap_glb0_0, dpu->snap_glb0_4,
		dpu->snap_dmc_clksel0, dpu->snap_dmc_clken0, dpu->snap_dmc_cfg0,
		dpu->snap_dm0_cmdnext, dpu->snap_dm0_layernum,
		dpu->snap_dm0_ovsize,
		dpu->snap_dm0_l0_size, dpu->snap_dm0_l0_dmasel,
		dpu->snap_dm0_l0_addrh, dpu->snap_dm0_l0_addrl,
		dpu->snap_dm0_l0_stride);
}
static DEVICE_ATTR_RO(hw_state);

static ssize_t hw_direct_show(struct device *dev, struct device_attribute *attr,
			      char *buf)
{
	struct charlotte_dpu *dpu = dev_get_drvdata(dev);

	return sysfs_emit(buf, "%d\n", dpu->hw_direct ? 1 : 0);
}

static ssize_t hw_direct_store(struct device *dev, struct device_attribute *attr,
			       const char *buf, size_t count)
{
	struct charlotte_dpu *dpu = dev_get_drvdata(dev);
	bool val;
	int ret;

	ret = kstrtobool(buf, &val);
	if (ret)
		return ret;

	dpu->active_dm_off = DPU_DM_SCENE0_OFF;
	dpu->active_scene = 0;
	dpu->active_layer = 0;
	dpu->hw_direct = val;
	dev_info(dev, "switched scanout mode to %s\n",
		 val ? "direct-dm" : "gop-shadow");
	return count;
}
static DEVICE_ATTR_RW(hw_direct);

static struct attribute *charlotte_dpu_attrs[] = {
	&dev_attr_hw_state.attr,
	&dev_attr_probe_stage.attr,
	&dev_attr_hw_direct.attr,
	NULL,
};
ATTRIBUTE_GROUPS(charlotte_dpu);

DEFINE_DRM_GEM_DMA_FOPS(charlotte_dpu_fops);

static const struct drm_driver charlotte_dpu_drm_driver = {
	.driver_features = DRIVER_MODESET | DRIVER_GEM | DRIVER_ATOMIC | DRIVER_RENDER,
	.name = DRIVER_NAME,
	.desc = DRIVER_DESC,
	.major = DRIVER_MAJOR,
	.minor = DRIVER_MINOR,
	.fops = &charlotte_dpu_fops,
	.ioctls = charlotte_dpu_ioctls,
	.num_ioctls = ARRAY_SIZE(charlotte_dpu_ioctls),
	DRM_GEM_DMA_DRIVER_OPS_VMAP,
	DRM_FBDEV_DMA_DRIVER_OPS,
};

static int charlotte_dpu_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct charlotte_dpu *dpu;
	struct drm_device *drm;
	int ret;

	dpu = devm_drm_dev_alloc(dev, &charlotte_dpu_drm_driver,
				 struct charlotte_dpu, drm);
	if (IS_ERR(dpu))
		return PTR_ERR(dpu);

	dpu->dev = dev;
	drm = &dpu->drm;
	spin_lock_init(&dpu->irq_lock);
	init_waitqueue_head(&dpu->vsync_wq);
	platform_set_drvdata(pdev, dpu);

	ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(32));
	if (ret) {
		ret = dma_set_mask_and_coherent(dev, DMA_BIT_MASK(36));
		if (ret)
			return dev_err_probe(dev, ret, "failed to set DMA mask\n");
	}

	/* Keep UEFI-enabled display power domains refcounted */
	dpu->reg_media1 = devm_regulator_get_optional(dev, "media1");
	if (!IS_ERR(dpu->reg_media1))
		WARN_ON(regulator_enable(dpu->reg_media1));
	dpu->reg_vivobus = devm_regulator_get_optional(dev, "vivobus");
	if (!IS_ERR(dpu->reg_vivobus))
		WARN_ON(regulator_enable(dpu->reg_vivobus));
	dpu->reg_dss = devm_regulator_get_optional(dev, "dss");
	if (!IS_ERR(dpu->reg_dss))
		WARN_ON(regulator_enable(dpu->reg_dss));

	dpu->dpu_base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(dpu->dpu_base))
		return PTR_ERR(dpu->dpu_base);

	/* Capture live UEFI GOP geometry before kicking out efifb */
	dpu->gop_base = screen_info.lfb_base;
	if (screen_info.capabilities & VIDEO_CAPABILITY_64BIT_BASE)
		dpu->gop_base |= (phys_addr_t)screen_info.ext_lfb_base << 32;
	dpu->gop_width = screen_info.lfb_width ? screen_info.lfb_width : 1920;
	dpu->gop_height = screen_info.lfb_height ? screen_info.lfb_height : 1080;
	dpu->gop_stride = screen_info.lfb_linelength ?
			  screen_info.lfb_linelength : dpu->gop_width * 4;
	dpu->gop_size = (size_t)dpu->gop_stride * dpu->gop_height;

	/*
	 * Snapshot live Scene 0 hardware state ONLY (Scene 1/2 clocks are off
	 * at UEFI handover and must not be read until explicitly enabled).
	 */
	dpu->snap_ldi_ctrl      = dpu_readl(dpu, DPU_DSI0_LDI_CTRL);
	dpu->snap_ldi_frm_msk   = dpu_readl(dpu, DPU_DSI0_LDI_FRM_MSK);
	dpu->snap_vstate        = dpu_readl(dpu, DPU_DSI0_VSTATE);
	dpu->snap_itf_ints      = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INTS);
	dpu->snap_itf_msk       = dpu_readl(dpu, DPU_DSI0_CPU_ITF_INT_MSK);
	dpu->snap_dmc_clksel0   = dpu_readl(dpu, DPU_DMC_CLK_SEL(0));
	dpu->snap_dmc_clken0    = dpu_readl(dpu, DPU_DMC_CLK_EN(0));
	dpu->snap_dmc_cfg0      = dpu_readl(dpu, DPU_DMC_CTL_CFG_MODE0(0));
	dpu->snap_dm0_cmdnext   = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_CMDLIST_NEXT_ADDR_OFF);
	dpu->snap_dm0_layernum  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_SCENE_LAYER_NUM_OFF);
	dpu->snap_dm0_ovsize    = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_OV_IMG_WIDTH_OFF);
	dpu->snap_dm0_l0_size   = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_HEIGHT_OFF(0));
	dpu->snap_dm0_l0_dmasel = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_DMA_SEL_OFF(0));
	dpu->snap_dm0_l0_addrh  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR3_H_OFF(0));
	dpu->snap_dm0_l0_addrl  = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_START_ADDR0_L_OFF(0));
	dpu->snap_dm0_l0_stride = dpu_readl(dpu, DPU_DM_SCENE0_OFF + DM_LAYER_STRIDE0_OFF(0));
	dpu->probed_mask = BIT(0) | BIT(2) | BIT(3);

	if (dpu->gop_base && dpu->gop_size) {
		void *vaddr = devm_memremap(dev, dpu->gop_base, dpu->gop_size,
					    MEMREMAP_WC | MEMREMAP_WT | MEMREMAP_WB);
		if (!IS_ERR(vaddr)) {
			dpu->gop_vaddr = vaddr;
			dpu->gop_is_iomem = false;
		} else {
			void __iomem *io = devm_ioremap_wc(dev, dpu->gop_base,
							   dpu->gop_size);
			if (io) {
				dpu->gop_vaddr = (void __force *)io;
				dpu->gop_is_iomem = true;
			} else {
				dev_warn(dev, "map GOP %#llx (%zu bytes) failed\n",
					 (unsigned long long)dpu->gop_base,
					 dpu->gop_size);
			}
		}
	}

	ret = drmm_mode_config_init(drm);
	if (ret)
		return ret;

	drm->mode_config.min_width = 64;
	drm->mode_config.min_height = 64;
	drm->mode_config.max_width = 4096;
	drm->mode_config.max_height = 4096;
	drm->mode_config.funcs = &charlotte_dpu_mode_config_funcs;
	drm->mode_config.preferred_depth = 24;

	ret = drm_universal_plane_init(drm, &dpu->primary, 0,
				       &charlotte_dpu_plane_funcs,
				       charlotte_dpu_formats,
				       ARRAY_SIZE(charlotte_dpu_formats),
				       charlotte_dpu_modifiers,
				       DRM_PLANE_TYPE_PRIMARY, NULL);
	if (ret)
		return ret;
	drm_plane_helper_add(&dpu->primary, &charlotte_dpu_plane_helper_funcs);

	ret = drm_crtc_init_with_planes(drm, &dpu->crtc, &dpu->primary, NULL,
					&charlotte_dpu_crtc_funcs, NULL);
	if (ret)
		return ret;
	drm_crtc_helper_add(&dpu->crtc, &charlotte_dpu_crtc_helper_funcs);

	dpu->encoder.possible_crtcs = drm_crtc_mask(&dpu->crtc);
	ret = drm_encoder_init(drm, &dpu->encoder, &charlotte_dpu_encoder_funcs,
			       DRM_MODE_ENCODER_TMDS, NULL);
	if (ret)
		return ret;

	ret = drm_connector_init(drm, &dpu->connector,
				 &charlotte_dpu_connector_funcs,
				 DRM_MODE_CONNECTOR_HDMIA);
	if (ret)
		return ret;
	drm_connector_helper_add(&dpu->connector,
				 &charlotte_dpu_connector_helper_funcs);
	drm_connector_attach_encoder(&dpu->connector, &dpu->encoder);

	ret = drm_vblank_init(drm, 1);
	if (ret)
		return ret;

	dpu->dsi_irq = platform_get_irq_optional(pdev, 0);
	if (dpu->dsi_irq > 0) {
		/* Mask & clear all DSI0 CPU interrupts before attaching ISR */
		dpu_writel(dpu, DPU_DSI0_CPU_ITF_INT_MSK, ~0U);
		dpu_writel(dpu, DPU_DSI0_CPU_ITF_INTS, ~0U);
		ret = devm_request_irq(dev, dpu->dsi_irq, charlotte_dpu_dsi_isr,
				       IRQF_SHARED, dev_name(dev), dpu);
		if (ret) {
			dev_warn(dev, "dsi irq %d request failed: %d\n",
				 dpu->dsi_irq, ret);
			dpu->dsi_irq = -1;
		} else {
			dpu->irq_requested = true;
			dpu->probed_mask |= BIT(4);
		}
	}

	drm_mode_config_reset(drm);

	/* Hand over cleanly from efifb to hisi-dpu */
	aperture_remove_all_conflicting_devices(DRIVER_NAME);

	ret = drm_dev_register(drm, 0);
	if (ret)
		return ret;

	drm_client_setup(drm, NULL);

	dev_info(dev, "registered %s DRM/KMS (%ux%u@60, mode=%s, irq=%d)\n",
		 DRIVER_NAME, dpu->gop_width, dpu->gop_height,
		 dpu->hw_direct ? "direct-dm" : "gop-shadow", dpu->dsi_irq);
	return 0;
}

static void charlotte_dpu_remove(struct platform_device *pdev)
{
	struct charlotte_dpu *dpu = platform_get_drvdata(pdev);

	drm_dev_unplug(&dpu->drm);
	drm_atomic_helper_shutdown(&dpu->drm);
}

static const struct of_device_id charlotte_dpu_of_match[] = {
	{ .compatible = "hisilicon,charlotte-dpu" },
	{ }
};
MODULE_DEVICE_TABLE(of, charlotte_dpu_of_match);

static struct platform_driver charlotte_dpu_platform_driver = {
	.probe = charlotte_dpu_probe,
	.remove = charlotte_dpu_remove,
	.driver = {
		.name = "charlotte-dpu",
		.of_match_table = charlotte_dpu_of_match,
		.dev_groups = charlotte_dpu_groups,
	},
};
module_platform_driver(charlotte_dpu_platform_driver);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C DPU v700 Atomic DRM/KMS driver");
