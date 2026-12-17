# Maleoon 910 Userspace ↔ Kernel ABI Contract

Verified directly against `/usr/lib64/maleoon910/{libhvgr.so,libGFX_hisi.so.0.8.0}`, live `/dev/hvgr0`, live `/dev/dri/card0`, and `charlotte-linux/maleoon910-wayland-compat`.

## 1. GPU Device Node: `/dev/hvgr0`
- Driver: `drivers/gpu/hisi/kmd/` (`hvgr_v200` + `platform/p0000301` + `hvgr_ffa`).
- Ioctl magic families (`hvgr_ioctl.h`):
  - `0x50` (`HVGR_IOCTL_MODULE_DATAN`)
  - `0x51` (`HVGR_IOCTL_MODULE_DEV`)
  - `0x52` (`HVGR_IOCTL_MODULE_PM`)
  - `0x53` (`HVGR_IOCTL_MODULE_MEM`)
  - `0x54` (`HVGR_IOCTL_MODULE_SCH`)
- Live ABI verification on `5.10.97-33-9000c` succeeded identically with Hepburn/Allen `hvgr_ioctl_dev.h`:
  - `HVGR_IOCTL_VERSION = _IOWR(0x51, 0, hvgr_ioctl_para_version) = 0xc0285100` (40 bytes).
- Note: Keep `hvgr_ioctl*.h` struct layouts byte-identical when porting `hvgr` KMD to Linux 7.3.

## 2. DRM / KMS Device Nodes: `/dev/dri/card0` & `/dev/dri/renderD128`
- **DRM Driver Identity** (`DRM_IOCTL_VERSION`):
  - `name = "hisi-dpu"` (required so Mesa `libgbm.so.1` auto-loads `hisi-dpu_gbm.so` and `maleoon_is_hisi_drm_fd()` matches).
  - `driver_features = DRIVER_GEM | DRIVER_MODESET | DRIVER_ATOMIC | DRIVER_RENDER`.
  - Platform device node name: `dpu_drm` (matches `wl_bridge_dmabuf.c` `alloc_device("dpu_drm")`).
- **Complete Set of DRM Ioctls Called by `libGFX_hisi.so.0.8.0`** (disassembled exhaustively):
  1. `DRM_IOCTL_GET_CAP` (`0xc010640c`) — standard (`DRM_CAP_PRIME` check)
  2. `DRM_IOCTL_PRIME_HANDLE_TO_FD` (`0xc00c642d`) — standard
  3. `DRM_IOCTL_PRIME_FD_TO_HANDLE` (`0xc00c642e`) — standard
  4. `DRM_IOCTL_GEM_CLOSE` (`0x40086409`) — standard
  5. **`DRM_IOCTL_HISI_GEM_CREATE` (`0xc0106440` = `_IOWR('d', DRM_COMMAND_BASE + 0x00, struct drm_hisi_gem_create)`)**:
     ```c
     struct drm_hisi_gem_create {
         __u64 size;    /* IN: allocation size in bytes */
         __u32 flags;   /* IN: allocation flags (observed: 0x5) */
         __u32 handle;  /* OUT: DRM GEM handle */
     };
     ```
     Immediately followed in `libGFX_hisi.so` by `PRIME_HANDLE_TO_FD` (`DRM_CLOEXEC | DRM_RDWR`) and `GEM_CLOSE`, passing the resulting standard `dma-buf` FD to `hvgr` and Wayland.

## 3. Buffer Formats & Modifiers
- Mainline `hisi-dpu` planes MUST expose valid `IN_FORMATS` blobs (fixing the stock 5.10 `count_modifiers=0` bug that necessitated `maleoon_kwin_drm_shim.c`):
  - Initial milestone: `DRM_FORMAT_MOD_LINEAR` (`0x0`) on scanout planes → KWin 6 allocates linear scanout buffers that DPU v700 scans directly; client windows can still use HEBC (`0x0900000000000002ULL`) or linear `dma-buf` composited zero-copy by Maleoon 910 in KWin.
  - Later optimization: Enable DPU v700 hardware HEBC direct scanout and advertise `0x0900000000000002ULL` on primary/overlay planes.
