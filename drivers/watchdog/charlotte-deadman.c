// SPDX-License-Identifier: GPL-2.0-only
/*
 * HiSilicon Kirin 9000C ("charlotte") WDT V500 deadman watchdog driver.
 *
 * Provides a headless-safe hardware reset fallback during early bring-up when
 * no USB-TTL serial console is attached:
 *   - Kernel parameter: charlotte_deadman=<seconds> (0 = disabled by default)
 *   - Sysfs control:    /sys/kernel/charlotte_deadman/timeout
 *       read  -> remaining seconds (0 if disabled)
 *       write -> 0 to disarm, or N (10..3600) to arm/refresh for N seconds
 *
 * Register layout matches vendor soc_hi_watchdog_v500_interface.h & wdt_v500.c:
 *   WDT0 base: 0xff4e1000 (32.768 kHz refclk, CRG PEREN2 bit 16 at 0xffb85020)
 */

#define pr_fmt(fmt) "charlotte-deadman: " fmt

#include <linux/init.h>
#include <linux/io.h>
#include <linux/jiffies.h>
#include <linux/kernel.h>
#include <linux/kobject.h>
#include <linux/module.h>
#include <linux/moduleparam.h>
#include <linux/panic.h>
#include <linux/reboot.h>
#include <linux/sched/debug.h>
#include <linux/spinlock.h>
#include <linux/sysfs.h>
#include <linux/workqueue.h>

#define CHARLOTTE_CRG_BASE	0xffb85000UL
#define CRG_PEREN2		0x020
#define CRG_PERCLKEN2		0x028
#define BIT_PCLK_WD0_HIGH	BIT(16)

#define CHARLOTTE_WDT0_BASE	0xff4e1000UL
#define WDT_RATE_HZ		32768ULL

/* HiSilicon WatchDog V500 register offsets */
#define WDT_LOCKEN		0x000	/* write 0x1AAEE533 to UNLOCK */
#define WDT_LOCKDIS		0x004	/* write 0x1 to LOCK */
#define WDT_LOCK_STAT		0x008
#define WDT_CNT_INTR_TIME	0x00c
#define WDT_CNT_RST_TIME	0x010
#define WDT_WD_EN		0x014
#define WDT_WD_KICK		0x018
#define WDT_INTR_CLR		0x01c
#define WDT_INTR_MASK		0x020	/* 0=enable, 1=mask */
#define WDT_RST_MASK		0x024	/* 0=enable, 1=mask */
#define WDT_INTR_RAW		0x028
#define WDT_INTR_STAT		0x02c
#define WDT_WD_CNT		0x030
#define WDT_WD_ID		0xffc

#define WDT_UNLOCK_KEY		0x1aaee533U
#define WDT_LOCK_KEY		0x00000001U

static unsigned int deadman_sec;
module_param_named(timeout, deadman_sec, uint, 0444);

static unsigned int soft_reboot_sec;
module_param_named(soft_reboot, soft_reboot_sec, uint, 0444);

static int __init charlotte_deadman_param(char *str)
{
	unsigned int val;

	if (kstrtouint(str, 0, &val) == 0)
		deadman_sec = val;
	return 1;
}
__setup("charlotte_deadman=", charlotte_deadman_param);

static int __init charlotte_soft_reboot_param(char *str)
{
	unsigned int val;

	if (kstrtouint(str, 0, &val) == 0)
		soft_reboot_sec = val;
	return 1;
}
__setup("charlotte_soft_reboot=", charlotte_soft_reboot_param);

static void soft_reboot_work_fn(struct work_struct *work)
{
	pr_emerg("soft_reboot timer expired -> dumping D-state tasks & panic warm restart\n");
	show_state_filter(TASK_UNINTERRUPTIBLE);
	if (panic_timeout == 0)
		panic_timeout = 2;
	panic("charlotte-deadman: soft_reboot timer expired");
}
static DECLARE_DELAYED_WORK(soft_reboot_work, soft_reboot_work_fn);
static bool soft_reboot_armed;
static unsigned long soft_reboot_deadline;

static void __iomem *wdt_base;
static DEFINE_SPINLOCK(wdt_lock);
static u32 armed_rst_ticks;
static bool wdt_armed;

static void wdt_enable_pclk(void)
{
	void __iomem *crg = ioremap(CHARLOTTE_CRG_BASE, 0x1000);

	if (!crg)
		return;
	if (!(readl(crg + CRG_PERCLKEN2) & BIT_PCLK_WD0_HIGH))
		writel(BIT_PCLK_WD0_HIGH, crg + CRG_PEREN2);
	iounmap(crg);
}

static void wdt_program_locked(unsigned int seconds)
{
	u64 ticks;

	writel_relaxed(WDT_UNLOCK_KEY, wdt_base + WDT_LOCKEN);

	if (seconds == 0) {
		writel_relaxed(1, wdt_base + WDT_INTR_MASK);
		writel_relaxed(1, wdt_base + WDT_RST_MASK);
		writel_relaxed(0, wdt_base + WDT_WD_EN);
		writel_relaxed(1, wdt_base + WDT_INTR_CLR);
		wdt_armed = false;
		armed_rst_ticks = 0;
	} else {
		/*
		 * WDT_V500 counts from 0 up to CNT_INTR_TIME, then triggers
		 * reset after CNT_RST_TIME additional ticks. Split 50/50 like
		 * vendor wdt_v500.c, masking the interrupt so reset fires cleanly
		 * without an unhandled FIQ/IRQ.
		 */
		ticks = (WDT_RATE_HZ * (u64)seconds) / 2ULL;
		if (ticks < 1)
			ticks = 1;
		if (ticks > 0xffffffffULL)
			ticks = 0xffffffffULL;

		writel_relaxed(0, wdt_base + WDT_WD_EN);
		writel_relaxed(1, wdt_base + WDT_INTR_CLR);
		writel_relaxed((u32)(ticks - 1), wdt_base + WDT_CNT_INTR_TIME);
		writel_relaxed((u32)(ticks - 1), wdt_base + WDT_CNT_RST_TIME);
		writel_relaxed(1, wdt_base + WDT_WD_KICK);
		writel_relaxed(1, wdt_base + WDT_INTR_MASK);
		writel_relaxed(0, wdt_base + WDT_RST_MASK);
		writel_relaxed(1, wdt_base + WDT_WD_EN);
		wdt_armed = true;
		armed_rst_ticks = (u32)ticks;
	}

	writel_relaxed(WDT_LOCK_KEY, wdt_base + WDT_LOCKDIS);
	(void)readl_relaxed(wdt_base + WDT_LOCK_STAT);
}

static ssize_t timeout_show(struct kobject *kobj, struct kobj_attribute *attr,
			    char *buf)
{
	unsigned long flags;
	u32 cnt, ris, rem_sec = 0;

	if (!wdt_base)
		return sysfs_emit(buf, "0\n");

	spin_lock_irqsave(&wdt_lock, flags);
	if (wdt_armed) {
		cnt = readl_relaxed(wdt_base + WDT_WD_CNT);
		ris = readl_relaxed(wdt_base + WDT_INTR_STAT);
		u64 rem = (armed_rst_ticks > cnt) ? (armed_rst_ticks - cnt) : 0;

		if (ris == 0)
			rem += armed_rst_ticks;
		rem_sec = (u32)(rem / WDT_RATE_HZ);
	}
	spin_unlock_irqrestore(&wdt_lock, flags);

	return sysfs_emit(buf, "%u\n", rem_sec);
}

static ssize_t timeout_store(struct kobject *kobj, struct kobj_attribute *attr,
			     const char *buf, size_t count)
{
	unsigned long flags;
	unsigned int val;

	if (kstrtouint(buf, 0, &val))
		return -EINVAL;
	if (val != 0 && (val < 10 || val > 3600))
		return -EINVAL;
	if (!wdt_base)
		return -ENODEV;

	spin_lock_irqsave(&wdt_lock, flags);
	wdt_program_locked(val);
	spin_unlock_irqrestore(&wdt_lock, flags);

	if (val == 0)
		pr_info("disarmed via sysfs\n");
	else
		pr_info("armed for %u seconds via sysfs\n", val);

	return count;
}

static struct kobj_attribute timeout_attr = __ATTR_RW(timeout);

static ssize_t soft_reboot_show(struct kobject *kobj,
				struct kobj_attribute *attr, char *buf)
{
	unsigned long now = jiffies;
	unsigned int rem = 0;

	if (soft_reboot_armed && time_before(now, soft_reboot_deadline))
		rem = jiffies_to_msecs(soft_reboot_deadline - now) / 1000U;

	return sysfs_emit(buf, "%u\n", rem);
}

static ssize_t soft_reboot_store(struct kobject *kobj,
				 struct kobj_attribute *attr,
				 const char *buf, size_t count)
{
	unsigned int val;

	if (kstrtouint(buf, 0, &val))
		return -EINVAL;
	if (val != 0 && (val < 10 || val > 3600))
		return -EINVAL;

	if (val == 0) {
		cancel_delayed_work_sync(&soft_reboot_work);
		soft_reboot_armed = false;
		pr_info("soft_reboot beacon disarmed via sysfs\n");
	} else {
		soft_reboot_deadline = jiffies + msecs_to_jiffies(val * 1000U);
		soft_reboot_armed = true;
		mod_delayed_work(system_wq, &soft_reboot_work,
				 msecs_to_jiffies(val * 1000U));
		pr_info("soft_reboot beacon armed for %u s via sysfs\n", val);
	}

	return count;
}

static struct kobj_attribute soft_reboot_attr = __ATTR_RW(soft_reboot);

static int __init charlotte_soft_reboot_init(void)
{
	if (soft_reboot_sec == 0)
		return 0;

	if (soft_reboot_sec < 10)
		soft_reboot_sec = 10;
	if (soft_reboot_sec > 3600)
		soft_reboot_sec = 3600;

	soft_reboot_deadline = jiffies + msecs_to_jiffies(soft_reboot_sec * 1000U);
	soft_reboot_armed = true;
	schedule_delayed_work(&soft_reboot_work,
			      msecs_to_jiffies(soft_reboot_sec * 1000U));
	pr_info("armed PSCI warm soft_reboot beacon for %u s\n",
		soft_reboot_sec);
	return 0;
}
device_initcall(charlotte_soft_reboot_init);

static int __init charlotte_deadman_init(void)
{
	unsigned long flags;
	struct kobject *kobj;
	u32 wd_id, wd_en;

	kobj = kobject_create_and_add("charlotte_deadman", kernel_kobj);
	if (kobj) {
		if (sysfs_create_file(kobj, &timeout_attr.attr))
			pr_warn("failed to create sysfs timeout attribute\n");
		if (sysfs_create_file(kobj, &soft_reboot_attr.attr))
			pr_warn("failed to create sysfs soft_reboot attribute\n");
	}

	if (deadman_sec == 0) {
		pr_info("hardware WDT0 deadman inactive (pass charlotte_deadman=<sec> to arm)\n");
		return 0;
	}

	if (deadman_sec < 10)
		deadman_sec = 10;
	if (deadman_sec > 3600)
		deadman_sec = 3600;

	wdt_enable_pclk();
	wdt_base = ioremap(CHARLOTTE_WDT0_BASE, 0x1000);
	if (!wdt_base) {
		pr_err("failed to map WDT0 at %#lx\n", CHARLOTTE_WDT0_BASE);
		return -ENOMEM;
	}

	wd_id = readl_relaxed(wdt_base + WDT_WD_ID);
	wd_en = readl_relaxed(wdt_base + WDT_WD_EN);
	pr_info("WDT0 id=%#x initial_en=%#x -> arming deadman for %u s\n",
		wd_id, wd_en, deadman_sec);

	spin_lock_irqsave(&wdt_lock, flags);
	wdt_program_locked(deadman_sec);
	spin_unlock_irqrestore(&wdt_lock, flags);

	return 0;
}
late_initcall(charlotte_deadman_init);

MODULE_DESCRIPTION("HiSilicon Kirin 9000C WDT V500 deadman watchdog");
MODULE_LICENSE("GPL");
