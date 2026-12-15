// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon Kirin 9000C ("charlotte") direct FF-A transport for the
 * "platdrv" secure partition (SP 0x8004).
 *
 * Mainline drivers/firmware/arm_ffa/ requires SMCCC >= 1.2, whereas the
 * W515x / Kirin 9000C BL31 advertises SMCCC 1.0 via PSCI while hosting an
 * FF-A 1.1 SPMC with platdrv at fixed endpoint ID 0x8004.  Direct requests
 * require no RX/TX shared buffer handshake and serve PCIe, IP regulators,
 * clocks, on-die thermal sensors, DPU display security, and Maleoon 910 GPU.
 */

#define pr_fmt(fmt) "charlotte-ffa: " fmt

#include <linux/arm-smccc.h>
#include <linux/errno.h>
#include <linux/export.h>
#include <linux/firmware/charlotte-ffa.h>
#include <linux/module.h>
#include <linux/printk.h>
#include <linux/spinlock.h>
#include <linux/string.h>

#define FFA_FID_ERROR			0x84000060U
#define FFA_FID_SUCCESS			0x84000061U
#define FFA_FID_INTERRUPT		0x84000062U
#define FFA_FID_VERSION			0x84000063U
#define FFA_FID_YIELD			0x8400006cU
#define FFA_FID_RUN			0x8400006dU
#define FFA_FID_ID_GET			0x84000069U
#define FFA_FID_MSG_SEND_DIRECT_REQ	0x8400006fU
#define FFA_FID_MSG_SEND_DIRECT_RESP	0x84000070U

#define CHARLOTTE_FFA_VERSION_1_1	0x00010001U
#define CHARLOTTE_PLATDRV_SP_ID		0x8004U
#define CHARLOTTE_FFA_MAX_RETRIES	100

static DEFINE_RAW_SPINLOCK(charlotte_ffa_lock);
static int charlotte_ffa_state; /* 0 = uninit, 1 = ready, <0 = error */
static u16 charlotte_ffa_src_id;

static inline void charlotte_ffa_smc(struct arm_smccc_1_2_regs *a,
				     struct arm_smccc_1_2_regs *r)
{
	memset(r, 0, sizeof(*r));
	arm_smccc_1_2_smc(a, r);
}

static int charlotte_ffa_init_locked(void)
{
	struct arm_smccc_1_2_regs a = { }, r;
	u32 ffa_ver;

	if (charlotte_ffa_state != 0)
		return charlotte_ffa_state > 0 ? 0 : charlotte_ffa_state;

	a.a0 = FFA_FID_VERSION;
	a.a1 = CHARLOTTE_FFA_VERSION_1_1;
	charlotte_ffa_smc(&a, &r);
	if ((s32)r.a0 < 0) {
		pr_warn("FF-A version handshake failed: %#lx\n", r.a0);
		charlotte_ffa_state = -EOPNOTSUPP;
		return charlotte_ffa_state;
	}
	ffa_ver = (u32)r.a0;

	memset(&a, 0, sizeof(a));
	a.a0 = FFA_FID_ID_GET;
	charlotte_ffa_smc(&a, &r);
	if (r.a0 != FFA_FID_SUCCESS) {
		pr_warn("FF-A ID_GET failed: %#lx\n", r.a0);
		charlotte_ffa_state = -EIO;
		return charlotte_ffa_state;
	}

	charlotte_ffa_src_id = r.a2 & 0xffff;
	charlotte_ffa_state = 1;
	pr_info("initialized FF-A v%u.%u (src=%#x dst=%#x)\n",
		(ffa_ver >> 16) & 0x7fff, ffa_ver & 0xffff,
		charlotte_ffa_src_id, CHARLOTTE_PLATDRV_SP_ID);
	return 0;
}

int charlotte_ffa_send_direct(struct charlotte_ffa_data *msg)
{
	struct arm_smccc_1_2_regs a = { }, r;
	unsigned long flags;
	unsigned int i;
	int ret;

	if (!msg)
		return -EINVAL;

	raw_spin_lock_irqsave(&charlotte_ffa_lock, flags);

	ret = charlotte_ffa_init_locked();
	if (ret)
		goto out_unlock;

	a.a0 = FFA_FID_MSG_SEND_DIRECT_REQ;
	a.a1 = ((u32)charlotte_ffa_src_id << 16) | CHARLOTTE_PLATDRV_SP_ID;
	a.a2 = 0;
	a.a3 = msg->data0;
	a.a4 = msg->data1;
	a.a5 = msg->data2;
	a.a6 = msg->data3;
	a.a7 = msg->data4;

	charlotte_ffa_smc(&a, &r);
	for (i = 0; i < CHARLOTTE_FFA_MAX_RETRIES; i++) {
		if (r.a0 != FFA_FID_INTERRUPT && r.a0 != FFA_FID_YIELD)
			break;
		memset(&a, 0, sizeof(a));
		a.a0 = FFA_FID_RUN;
		a.a1 = r.a1;
		charlotte_ffa_smc(&a, &r);
	}

	if (r.a0 == FFA_FID_ERROR) {
		pr_err("FID %#lx failed with FFA error %ld\n",
		       msg->data0, (long)r.a2);
		ret = -EIO;
		goto out_unlock;
	}
	if (r.a0 != FFA_FID_MSG_SEND_DIRECT_RESP) {
		pr_warn("FID %#lx unexpected response %#lx\n",
			msg->data0, r.a0);
		ret = -EINVAL;
		goto out_unlock;
	}

	msg->data0 = r.a3;
	msg->data1 = r.a4;
	msg->data2 = r.a5;
	msg->data3 = r.a6;
	msg->data4 = r.a7;
	ret = 0;

out_unlock:
	raw_spin_unlock_irqrestore(&charlotte_ffa_lock, flags);
	return ret;
}
EXPORT_SYMBOL_GPL(charlotte_ffa_send_direct);

int charlotte_ffa_call(u32 fid, u64 a1, u64 a2, u64 a3, u64 a4,
		       struct charlotte_ffa_data *resp)
{
	struct charlotte_ffa_data msg = {
		.data0 = fid,
		.data1 = a1,
		.data2 = a2,
		.data3 = a3,
		.data4 = a4,
	};
	int ret;

	ret = charlotte_ffa_send_direct(&msg);
	if (ret)
		return ret;

	if (resp)
		*resp = msg;
	return 0;
}
EXPORT_SYMBOL_GPL(charlotte_ffa_call);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C direct FF-A transport (SP 0x8004)");
