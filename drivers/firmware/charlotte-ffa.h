/* SPDX-License-Identifier: GPL-2.0 */
/*
 * HiSilicon Kirin 9000C ("charlotte") direct FF-A transport for the
 * "platdrv" secure partition (SP 0x8004).
 */
#ifndef _LINUX_FIRMWARE_CHARLOTTE_FFA_H
#define _LINUX_FIRMWARE_CHARLOTTE_FFA_H

#include <linux/types.h>

/* Well-known platdrv SP 0x8004 function IDs (from vendor ffa_msg_id.h) */
#define CHARLOTTE_FID_IP_REGULATOR		0xc3000700U
#define CHARLOTTE_FID_THERMAL			0xc3000900U
#define CHARLOTTE_FID_SMMUV3_BASE		0xc3001e00U
#define CHARLOTTE_FID_PCIE_SET_TBU_BYPASS	0xc3002700U
#define CHARLOTTE_FID_PCIE_SET_MEM_UNSEC	0xc3002702U
#define CHARLOTTE_FID_PCIE_GET_VREF_SEL		0xc3002703U
#define CHARLOTTE_FID_HVGR_TBU_BYPASS		0xc3003201U
#define CHARLOTTE_FID_HVGR_SEC_CONFIG		0xc3003204U
#define CHARLOTTE_FID_HVGR_CRG_RESET		0xc3003205U
#define CHARLOTTE_FID_HVGR_SMMU_SET_SID		0xc3003207U
#define CHARLOTTE_FID_HVGR_SET_QOS		0xc3003208U
#define CHARLOTTE_FID_DISPLAY_DEFAULT_INIT	0xc3003700U
#define CHARLOTTE_FID_DISPLAY_CH_SEC_CFG	0xc3003705U
#define CHARLOTTE_FID_DISPLAY_SMMU_BYPASS	0xc3003706U
#define CHARLOTTE_FID_DISPLAY_QOS_CFG		0xc3003707U
#define CHARLOTTE_FID_CLK			0xc3003b00U
#define CHARLOTTE_FID_TSENS_READ		0xc5009900U

struct charlotte_ffa_data {
	unsigned long data0;
	unsigned long data1;
	unsigned long data2;
	unsigned long data3;
	unsigned long data4;
};

#if IS_ENABLED(CONFIG_CHARLOTTE_FFA)
int charlotte_ffa_send_direct(struct charlotte_ffa_data *msg);
int charlotte_ffa_call(u32 fid, u64 a1, u64 a2, u64 a3, u64 a4,
		       struct charlotte_ffa_data *resp);
int charlotte_clk_ffa_call(u64 a1, u64 a2, u64 a3, u64 a4);
#else
static inline int charlotte_ffa_send_direct(struct charlotte_ffa_data *msg)
{
	return -EOPNOTSUPP;
}

static inline int charlotte_ffa_call(u32 fid, u64 a1, u64 a2, u64 a3, u64 a4,
				     struct charlotte_ffa_data *resp)
{
	return -EOPNOTSUPP;
}

static inline int charlotte_clk_ffa_call(u64 a1, u64 a2, u64 a3, u64 a4)
{
	return -EOPNOTSUPP;
}
#endif

#endif /* _LINUX_FIRMWARE_CHARLOTTE_FFA_H */
