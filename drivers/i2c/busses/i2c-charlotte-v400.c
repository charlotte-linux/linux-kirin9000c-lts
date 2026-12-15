// SPDX-License-Identifier: GPL-2.0
/*
 * HiSilicon I2C v400 master controller driver for Kirin 9000C ("charlotte").
 *
 * FIFO + IRQ master implementation based on the Kirin 9000C I2C v400
 * register interface (i2c2/3/4/6/7).  Supports standard/fast/fast-plus
 * timing calculation, CRG peripheral reset, and optional board pinmux setup
 * via hisilicon,pinmux tuples.
 */

#include <linux/clk.h>
#include <linux/completion.h>
#include <linux/delay.h>
#include <linux/device.h>
#include <linux/err.h>
#include <linux/errno.h>
#include <linux/i2c.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/module.h>
#include <linux/mutex.h>
#include <linux/of.h>
#include <linux/platform_device.h>
#include <linux/slab.h>
#include <linux/spinlock.h>

/* Register offsets */
#define I2C_FRAME_CTRL		0x00
#define I2C_SLV_ADDR		0x04
#define I2C_CMD_TXDATA		0x08
#define I2C_RXDATA		0x0c
#define I2C_SS_SCL_HCNT		0x10
#define I2C_SS_SCL_LCNT		0x14
#define I2C_FS_SCL_HCNT		0x18
#define I2C_FS_SCL_LCNT		0x1c
#define I2C_HS_SCL_HCNT		0x20
#define I2C_HS_SCL_LCNT		0x24
#define I2C_FIFO_CTRL		0x28
#define I2C_FIFO_STATE		0x2c
#define I2C_SDA_HOLD		0x30
#define I2C_INT_MSTAT		0x44
#define I2C_INT_CLR		0x48
#define I2C_INT_MASK		0x4c
#define I2C_TRANS_STATE		0x50
#define I2C_TRANS_ERR		0x54

/* FRAME_CTRL bits */
#define I2C_SPEED_STD		0x0
#define I2C_SPEED_FAST		0x1
#define I2C_SPEED_HIGH		0x2
#define I2C_CON_10BITADDR	BIT(2)
#define I2C_RESTART_EN		BIT(3)

/* CMD_TXDATA bits */
#define I2C_CMD_READ		BIT(8)
#define I2C_CMD_STOP		BIT(9)
#define I2C_CMD_RESTART		BIT(10)

/* FIFO_CTRL / FIFO_STATE bits */
#define I2C_FIFO_CLEAR		0x3U
#define I2C_FIFO_TX_THD		0xf00U
#define I2C_FIFO_RX_THD		0x3cU
#define I2C_FIFO_RX_EMPTY	BIT(3)
#define I2C_FIFO_RX_FULL	BIT(5)
#define I2C_FIFO_TX_EMPTY	BIT(9)
#define I2C_FIFO_TX_FULL	BIT(11)
#define I2C_FIFO_DEPTH		64

/* INT bits */
#define I2C_INT_TRCMP		BIT(0)
#define I2C_INT_TRERR		BIT(1)
#define I2C_INT_FIFOERR		BIT(2)
#define I2C_INT_RX_AFULL	BIT(3)
#define I2C_INT_TX_AEMPTY	BIT(4)
#define I2C_INT_ALL_CLR		0xffffU
#define I2C_INTR_DEFAULT_MASK	(I2C_INT_RX_AFULL | I2C_INT_TRERR | I2C_INT_TRCMP)
#define I2C_INTR_MASTER_MASK	(I2C_INTR_DEFAULT_MASK | I2C_INT_TX_AEMPTY)

/* TRANS_STATE / TRANS_ERR bits */
#define I2C_TRANS_BUSY_MASK	0x1fU
#define I2C_PIN_STATE_MASK	0x60U
#define I2C_PIN_STATE_IDLE	0x60U
#define I2C_ERR_TXDATA_NOACK	BIT(0)
#define I2C_ERR_10ADDR2_NOACK	BIT(2)
#define I2C_ERR_10ADDR1_NOACK	BIT(3)
#define I2C_ERR_7B_ADDR_NOACK	BIT(4)
#define I2C_ERR_GCALL_READ	BIT(9)
#define I2C_ERR_GCALL_NOACK	BIT(10)
#define I2C_ERR_NOACK_MASK	(I2C_ERR_7B_ADDR_NOACK | I2C_ERR_10ADDR1_NOACK | \
				 I2C_ERR_10ADDR2_NOACK | I2C_ERR_TXDATA_NOACK | \
				 I2C_ERR_GCALL_NOACK)

/* Timing calculation constants matching vendor i2c_v400_master.h */
#define I2C_SS_DIV_H		((40 * 1000) / (40 + 47))
#define I2C_FS_DIV_H		((6 * 1000) / (6 + 13))
#define I2C_FSP_DIV_H		((26 * 1000) / (26 + 50))
#define I2C_MIN_HCNT		8	/* spk(1) + reserved(7) */

#define STATUS_IDLE		0x0
#define STATUS_WRITE_IN_PROG	0x1
#define STATUS_READ_IN_PROG	0x2

struct charlotte_i2c {
	struct device *dev;
	void __iomem *base;
	void __iomem *reset_base;
	u32 rst_en_off;
	u32 rst_dis_off;
	u32 rst_stat_off;
	u32 rst_bit;
	bool has_reset;

	struct clk *clk;
	unsigned long clk_khz;
	u32 master_cfg;
	u32 hold_time;
	int irq;

	struct mutex lock;
	spinlock_t isr_lock;
	struct completion cmd_complete;
	struct i2c_adapter adapter;

	struct i2c_msg *msgs;
	int msgs_num;
	int msg_write_idx;
	int msg_read_idx;
	u8 *tx_buf;
	u32 tx_buf_len;
	u8 *rx_buf;
	u32 rx_buf_len;
	u32 status;
	u32 cmd_err;
	u32 err_src;
	int msg_err;
	int rx_outstanding;
};

static inline u32 clt_i2c_readl(struct charlotte_i2c *d, u32 off)
{
	return readl_relaxed(d->base + off);
}

static inline void clt_i2c_writel(struct charlotte_i2c *d, u32 off, u32 val)
{
	writel_relaxed(val, d->base + off);
}

static void clt_i2c_fifo_clear(struct charlotte_i2c *d)
{
	u32 val = clt_i2c_readl(d, I2C_FIFO_CTRL);

	clt_i2c_writel(d, I2C_FIFO_CTRL, val | I2C_FIFO_CLEAR);
	clt_i2c_writel(d, I2C_FIFO_CTRL, val & ~I2C_FIFO_CLEAR);
}

static int clt_i2c_reset_hw(struct charlotte_i2c *d)
{
	int tries = 20;
	u32 bit;

	if (!d->has_reset)
		return 0;

	bit = BIT(d->rst_bit);
	writel(bit, d->reset_base + d->rst_en_off);
	while (!(readl(d->reset_base + d->rst_stat_off) & bit) && tries--)
		udelay(1);

	tries = 20;
	writel(bit, d->reset_base + d->rst_dis_off);
	while ((readl(d->reset_base + d->rst_stat_off) & bit) && tries--)
		udelay(1);

	if (tries <= 0) {
		dev_warn(d->dev, "controller reset deassert timeout\n");
		return -ETIMEDOUT;
	}
	return 0;
}

static void clt_i2c_init_hw(struct charlotte_i2c *d)
{
	u32 khz = d->clk_khz ? d->clk_khz : 112000;
	u32 hcnt, lcnt;

	/* Standard 100 kHz */
	hcnt = ((khz / 100) * I2C_SS_DIV_H) / 1000;
	lcnt = (khz / 100) - hcnt;
	hcnt = (hcnt > I2C_MIN_HCNT) ? (hcnt - I2C_MIN_HCNT) : 1;
	clt_i2c_writel(d, I2C_SS_SCL_HCNT, hcnt);
	clt_i2c_writel(d, I2C_SS_SCL_LCNT, lcnt);

	/* Fast 400 kHz */
	hcnt = ((khz / 400) * I2C_FS_DIV_H) / 1000;
	lcnt = (khz / 400) - hcnt;
	hcnt = (hcnt > I2C_MIN_HCNT) ? (hcnt - I2C_MIN_HCNT) : 1;
	clt_i2c_writel(d, I2C_FS_SCL_HCNT, hcnt);
	clt_i2c_writel(d, I2C_FS_SCL_LCNT, lcnt);

	/* Fast-Plus 1000 kHz */
	hcnt = ((khz / 1000) * I2C_FSP_DIV_H) / 1000;
	lcnt = (khz / 1000) - hcnt;
	hcnt = (hcnt > I2C_MIN_HCNT) ? (hcnt - I2C_MIN_HCNT) : 1;
	clt_i2c_writel(d, I2C_HS_SCL_HCNT, hcnt);
	clt_i2c_writel(d, I2C_HS_SCL_LCNT, lcnt);

	clt_i2c_writel(d, I2C_SDA_HOLD, d->hold_time ? d->hold_time : 1);
	clt_i2c_writel(d, I2C_FRAME_CTRL, d->master_cfg);
	clt_i2c_fifo_clear(d);
	clt_i2c_writel(d, I2C_FIFO_CTRL, I2C_FIFO_TX_THD | I2C_FIFO_RX_THD);
	clt_i2c_writel(d, I2C_INT_MASK, 0);
	clt_i2c_writel(d, I2C_INT_CLR, I2C_INT_ALL_CLR);
}

static void clt_i2c_apply_pinmux(struct charlotte_i2c *d)
{
	struct device_node *np = d->dev->of_node;
	int count, i;

	/*
	 * Optional board pinmux table: <mux_phys pad_phys func_val ...>
	 * Matches Huawei pinctrl_v500 function mask 0x7 on both IOC blocks.
	 */
	count = of_property_count_u32_elems(np, "hisilicon,pinmux");
	if (count <= 0 || (count % 3) != 0)
		return;

	for (i = 0; i < count; i += 3) {
		u32 mux_phys, pad_phys, func;
		void __iomem *reg;
		u32 v;

		if (of_property_read_u32_index(np, "hisilicon,pinmux", i, &mux_phys) ||
		    of_property_read_u32_index(np, "hisilicon,pinmux", i + 1, &pad_phys) ||
		    of_property_read_u32_index(np, "hisilicon,pinmux", i + 2, &func))
			break;

		if (mux_phys) {
			reg = ioremap(mux_phys, 4);
			if (reg) {
				v = (readl(reg) & ~0x7U) | (func & 0x7U);
				writel(v, reg);
				iounmap(reg);
			}
		}
		if (pad_phys) {
			reg = ioremap(pad_phys, 4);
			if (reg) {
				v = (readl(reg) & ~0x7U) | (func & 0x7U);
				writel(v, reg);
				iounmap(reg);
			}
		}
	}
}

static int clt_i2c_wait_bus_idle(struct charlotte_i2c *d)
{
	int tries = 50;
	u32 stat = 0;

	while (tries--) {
		stat = clt_i2c_readl(d, I2C_TRANS_STATE);
		if (!(stat & I2C_TRANS_BUSY_MASK))
			return 0;
		usleep_range(1000, 1200);
	}

	dev_warn(d->dev, "bus busy timeout (state=%#x), resetting\n", stat);
	disable_irq(d->irq);
	clt_i2c_reset_hw(d);
	clt_i2c_init_hw(d);
	enable_irq(d->irq);
	return -ETIMEDOUT;
}

static void clt_i2c_xfer_msg(struct charlotte_i2c *d)
{
	struct i2c_msg *msgs = d->msgs;
	u32 intr_mask = I2C_INTR_MASTER_MASK;
	u32 buf_len = d->tx_buf_len;
	u8 *buf = d->tx_buf;

	if (d->cmd_err & I2C_INT_TRERR)
		return;

	for (; d->msg_write_idx < d->msgs_num; d->msg_write_idx++) {
		struct i2c_msg *m = &msgs[d->msg_write_idx];
		bool need_restart = false;
		unsigned int tx_lim = I2C_FIFO_DEPTH;
		unsigned int rx_lim = I2C_FIFO_DEPTH;

		if (m->len == 0) {
			d->msg_err = -EOPNOTSUPP;
			break;
		}

		if (!(d->status & STATUS_WRITE_IN_PROG)) {
			buf = m->buf;
			buf_len = m->len;
			if ((d->master_cfg & I2C_RESTART_EN) &&
			    d->msg_write_idx > 0)
				need_restart = true;
		}

		while (buf_len > 0 && tx_lim > 0 && rx_lim > 0) {
			u32 stat = clt_i2c_readl(d, I2C_FIFO_STATE);
			u32 cmd = 0;

			if (stat & (I2C_FIFO_TX_FULL | I2C_FIFO_RX_FULL))
				break;

			if (d->msg_write_idx == d->msgs_num - 1 &&
			    buf_len == 1 && !(m->flags & I2C_M_RECV_LEN))
				cmd |= I2C_CMD_STOP;

			if (need_restart) {
				cmd |= I2C_CMD_RESTART;
				need_restart = false;
			}

			if (m->flags & I2C_M_RD) {
				clt_i2c_writel(d, I2C_CMD_TXDATA,
					       cmd | I2C_CMD_READ);
				rx_lim--;
				d->rx_outstanding++;
			} else {
				clt_i2c_writel(d, I2C_CMD_TXDATA, cmd | *buf++);
			}
			buf_len--;
			tx_lim--;
		}

		d->tx_buf = buf;
		d->tx_buf_len = buf_len;

		if (buf_len > 0 || (m->flags & I2C_M_RECV_LEN)) {
			d->status |= STATUS_WRITE_IN_PROG;
			break;
		}
		d->status &= ~STATUS_WRITE_IN_PROG;
	}

	if (d->msg_write_idx == d->msgs_num)
		intr_mask &= ~I2C_INT_TX_AEMPTY;
	if (d->msg_err)
		intr_mask = 0;

	clt_i2c_writel(d, I2C_INT_MASK, intr_mask);
}

static void clt_i2c_read_rx(struct charlotte_i2c *d)
{
	struct i2c_msg *msgs = d->msgs;

	if (d->cmd_err & I2C_INT_TRERR)
		return;

	for (; d->msg_read_idx < d->msgs_num; d->msg_read_idx++) {
		struct i2c_msg *m = &msgs[d->msg_read_idx];
		u32 len;
		u8 *buf;

		if (!(m->flags & I2C_M_RD))
			continue;

		if (!(d->status & STATUS_READ_IN_PROG)) {
			len = m->len;
			buf = m->buf;
		} else {
			len = d->rx_buf_len;
			buf = d->rx_buf;
		}

		for (; len > 0; len--) {
			if (clt_i2c_readl(d, I2C_FIFO_STATE) & I2C_FIFO_RX_EMPTY)
				break;
			*buf = clt_i2c_readl(d, I2C_RXDATA) & 0xff;
			if (m->flags & I2C_M_RECV_LEN) {
				u8 rlen = *buf + ((m->flags & I2C_CLIENT_PEC) ? 2 : 1);

				d->tx_buf_len = rlen - min_t(u8, rlen, d->rx_outstanding);
				m->len = rlen;
				m->flags &= ~I2C_M_RECV_LEN;
				len = rlen;
			}
			buf++;
			d->rx_outstanding--;
		}

		if (len > 0) {
			d->status |= STATUS_READ_IN_PROG;
			d->rx_buf_len = len;
			d->rx_buf = buf;
			return;
		}
		d->status &= ~STATUS_READ_IN_PROG;
	}
}

static irqreturn_t clt_i2c_isr(int irq, void *dev_id)
{
	struct charlotte_i2c *d = dev_id;
	unsigned long flags;
	u32 stat;

	spin_lock_irqsave(&d->isr_lock, flags);
	stat = clt_i2c_readl(d, I2C_INT_MSTAT);
	if (!stat) {
		spin_unlock_irqrestore(&d->isr_lock, flags);
		return IRQ_NONE;
	}

	if (stat & I2C_INT_TRERR) {
		d->err_src = clt_i2c_readl(d, I2C_TRANS_ERR);
		d->cmd_err |= I2C_INT_TRERR;
	}
	clt_i2c_writel(d, I2C_INT_CLR, stat);

	if (stat & I2C_INT_RX_AFULL)
		clt_i2c_read_rx(d);

	if (stat & I2C_INT_TX_AEMPTY)
		clt_i2c_xfer_msg(d);

	if (stat & (I2C_INT_TRCMP | I2C_INT_TRERR)) {
		if (!(d->cmd_err & I2C_INT_TRERR))
			clt_i2c_read_rx(d);
		clt_i2c_writel(d, I2C_INT_MASK, 0);
		complete(&d->cmd_complete);
	}

	spin_unlock_irqrestore(&d->isr_lock, flags);
	return IRQ_HANDLED;
}

static int clt_i2c_xfer(struct i2c_adapter *adap, struct i2c_msg *msgs, int num)
{
	struct charlotte_i2c *d = i2c_get_adapdata(adap);
	unsigned long time_left;
	u32 ic_con, stat;
	int ret, i;

	for (i = 0; i < num; i++) {
		if (msgs[i].len == 0)
			return -EOPNOTSUPP;
	}

	mutex_lock(&d->lock);

	ret = clt_i2c_wait_bus_idle(d);
	if (ret)
		goto out_unlock;

	stat = clt_i2c_readl(d, I2C_TRANS_STATE);
	if ((stat & I2C_PIN_STATE_MASK) != I2C_PIN_STATE_IDLE) {
		dev_warn_ratelimited(d->dev, "SCL/SDA not idle (state=%#x)\n", stat);
		ret = -EAGAIN;
		goto out_unlock;
	}

	reinit_completion(&d->cmd_complete);
	d->msgs = msgs;
	d->msgs_num = num;
	d->msg_write_idx = 0;
	d->msg_read_idx = 0;
	d->status = STATUS_IDLE;
	d->cmd_err = 0;
	d->err_src = 0;
	d->msg_err = 0;
	d->rx_outstanding = 0;

	clt_i2c_fifo_clear(d);

	ic_con = clt_i2c_readl(d, I2C_FRAME_CTRL);
	if (msgs[0].flags & I2C_M_TEN)
		ic_con |= I2C_CON_10BITADDR;
	else
		ic_con &= ~I2C_CON_10BITADDR;
	clt_i2c_writel(d, I2C_FRAME_CTRL, ic_con);
	clt_i2c_writel(d, I2C_SLV_ADDR, msgs[0].addr);

	clt_i2c_writel(d, I2C_INT_MASK, 0);
	clt_i2c_writel(d, I2C_INT_CLR, I2C_INT_ALL_CLR);
	clt_i2c_writel(d, I2C_INT_MASK, I2C_INTR_DEFAULT_MASK);

	if (clt_i2c_readl(d, I2C_FIFO_STATE) & I2C_FIFO_TX_EMPTY)
		clt_i2c_xfer_msg(d);

	time_left = wait_for_completion_timeout(&d->cmd_complete,
						msecs_to_jiffies(500));
	if (time_left == 0) {
		dev_err(d->dev, "xfer timeout (addr=%#x, state=%#x, mstat=%#x)\n",
			msgs[0].addr,
			clt_i2c_readl(d, I2C_TRANS_STATE),
			clt_i2c_readl(d, I2C_INT_MSTAT));
		clt_i2c_writel(d, I2C_INT_MASK, 0);
		disable_irq(d->irq);
		clt_i2c_reset_hw(d);
		clt_i2c_init_hw(d);
		enable_irq(d->irq);
		ret = -ETIMEDOUT;
		goto out_unlock;
	}

	if (d->msg_err) {
		ret = d->msg_err;
		goto out_unlock;
	}

	if (d->cmd_err & I2C_INT_TRERR) {
		if (d->err_src & I2C_ERR_NOACK_MASK)
			ret = -EREMOTEIO;
		else if (d->err_src & I2C_ERR_GCALL_READ)
			ret = -EINVAL;
		else
			ret = -EIO;
		goto out_unlock;
	}

	if (d->status & (STATUS_READ_IN_PROG | STATUS_WRITE_IN_PROG)) {
		ret = -EAGAIN;
		goto out_unlock;
	}

	ret = num;

out_unlock:
	mutex_unlock(&d->lock);
	return ret;
}

static u32 clt_i2c_func(struct i2c_adapter *adap)
{
	return I2C_FUNC_I2C | I2C_FUNC_10BIT_ADDR |
	       I2C_FUNC_SMBUS_BYTE | I2C_FUNC_SMBUS_BYTE_DATA |
	       I2C_FUNC_SMBUS_WORD_DATA | I2C_FUNC_SMBUS_BLOCK_DATA |
	       I2C_FUNC_SMBUS_I2C_BLOCK;
}

static const struct i2c_algorithm clt_i2c_algo = {
	.xfer = clt_i2c_xfer,
	.functionality = clt_i2c_func,
};

static int clt_i2c_probe(struct platform_device *pdev)
{
	struct device *dev = &pdev->dev;
	struct charlotte_i2c *d;
	u32 rst_base[4], rst_reg[4];
	u32 speed_mode = I2C_SPEED_FAST;
	int ret, bus_id;

	d = devm_kzalloc(dev, sizeof(*d), GFP_KERNEL);
	if (!d)
		return -ENOMEM;

	d->dev = dev;
	mutex_init(&d->lock);
	spin_lock_init(&d->isr_lock);
	init_completion(&d->cmd_complete);

	d->base = devm_platform_ioremap_resource(pdev, 0);
	if (IS_ERR(d->base))
		return PTR_ERR(d->base);

	d->irq = platform_get_irq(pdev, 0);
	if (d->irq < 0)
		return d->irq;

	d->clk = devm_clk_get_enabled(dev, NULL);
	if (IS_ERR(d->clk))
		return dev_err_probe(dev, PTR_ERR(d->clk), "failed to get clock\n");

	d->clk_khz = clk_get_rate(d->clk) / 1000;
	if (!d->clk_khz)
		d->clk_khz = 112000;

	if (!of_property_read_u32_array(dev->of_node, "reset-reg-base", rst_base, 4) &&
	    !of_property_read_u32_array(dev->of_node, "reset-controller-reg", rst_reg, 4)) {
		d->reset_base = devm_ioremap(dev, rst_base[1], rst_base[3]);
		if (d->reset_base) {
			d->rst_en_off = rst_reg[0];
			d->rst_dis_off = rst_reg[1];
			d->rst_stat_off = rst_reg[2];
			d->rst_bit = rst_reg[3];
			d->has_reset = true;
		}
	}

	of_property_read_u32(dev->of_node, "speed-mode", &speed_mode);
	if (speed_mode > I2C_SPEED_HIGH)
		speed_mode = I2C_SPEED_FAST;
	d->master_cfg = I2C_RESTART_EN | speed_mode;
	of_property_read_u32(dev->of_node, "hold-time", &d->hold_time);

	clt_i2c_apply_pinmux(d);
	clt_i2c_reset_hw(d);
	clt_i2c_init_hw(d);

	ret = devm_request_irq(dev, d->irq, clt_i2c_isr, 0, dev_name(dev), d);
	if (ret)
		return dev_err_probe(dev, ret, "failed to request irq %d\n", d->irq);

	i2c_set_adapdata(&d->adapter, d);
	d->adapter.owner = THIS_MODULE;
	d->adapter.class = I2C_CLASS_HWMON;
	strscpy(d->adapter.name, "HiSilicon Charlotte I2C v400",
		sizeof(d->adapter.name));
	d->adapter.algo = &clt_i2c_algo;
	d->adapter.dev.parent = dev;
	d->adapter.dev.of_node = dev->of_node;
	d->adapter.retries = 2;

	bus_id = of_alias_get_id(dev->of_node, "i2c");
	if (bus_id >= 0) {
		d->adapter.nr = bus_id;
		ret = devm_i2c_add_adapter(dev, &d->adapter);
	} else {
		ret = devm_i2c_add_adapter(dev, &d->adapter);
	}
	if (ret)
		return dev_err_probe(dev, ret, "failed to register i2c adapter\n");

	dev_info(dev, "i2c-%d ready (clk=%lu kHz, speed=%u, pin_state=%#x)\n",
		 d->adapter.nr, d->clk_khz, speed_mode,
		 clt_i2c_readl(d, I2C_TRANS_STATE) & I2C_PIN_STATE_MASK);
	return 0;
}

static const struct of_device_id clt_i2c_of_match[] = {
	{ .compatible = "hisilicon,charlotte-i2c-v400" },
	{ }
};
MODULE_DEVICE_TABLE(of, clt_i2c_of_match);

static struct platform_driver clt_i2c_driver = {
	.probe = clt_i2c_probe,
	.driver = {
		.name = "charlotte-i2c-v400",
		.of_match_table = clt_i2c_of_match,
	},
};

static int __init clt_i2c_init(void)
{
	return platform_driver_register(&clt_i2c_driver);
}
subsys_initcall(clt_i2c_init);

MODULE_LICENSE("GPL");
MODULE_DESCRIPTION("HiSilicon Kirin 9000C I2C v400 master driver");
