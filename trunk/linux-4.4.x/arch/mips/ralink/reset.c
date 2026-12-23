/*
 * This program is free software; you can redistribute it and/or modify it
 * under the terms of the GNU General Public License version 2 as published
 * by the Free Software Foundation.
 *
 * Copyright (C) 2008-2009 Gabor Juhos <juhosg@openwrt.org>
 * Copyright (C) 2008 Imre Kaloz <kaloz@openwrt.org>
 * Copyright (C) 2013 John Crispin <blogic@openwrt.org>
 */

#include <linux/pm.h>
#include <linux/io.h>
#include <linux/of.h>
#include <linux/delay.h>
#include <linux/reset-controller.h>

#include <asm/reboot.h>

#include <linux/smp.h>
#include <linux/preempt.h>
#include <asm/addrspace.h>
#include <asm/processor.h>
#include <asm/mach-ralink/ralink_regs.h>

/* Reset Control */
#define SYSC_REG_RESET_CTRL	0x034

#define RSTCTL_RESET_PCI	BIT(26)
#define RSTCTL_RESET_SYSTEM	BIT(0)
#define RSTCTL_RESET_FE		BIT(6)
#define RSTCTL_RESET_ETH	BIT(23)
#define RSTCTL_RESET_PCIE_ALL	(BIT(24) | BIT(25) | BIT(26))
#define SYSC_REG_CHIP_REV_ID	0x00c
#define MT7621_CHIP_REV_E2	0x00030101
#define MT7621_MEMC_CPU_PLL	0x648
#define MT7621_WDT_BASE		0x1e000100
#define MT7621_WDT_TMRSTAT	0x00
#define MT7621_WDT_TMR1CTL	0x20
#define MT7621_WDT_TMR1LOAD	0x24
#define MT7621_WDT_EN		BIT(7)
#define MT7621_WDT_RESTART	BIT(9)

#ifdef CONFIG_SOC_MT7621
extern u32 mt7621_boot_cpu_pll;
#endif

static int ralink_assert_device(struct reset_controller_dev *rcdev,
				unsigned long id)
{
	u32 val;

	if (id < 8)
		return -1;

	val = rt_sysc_r32(SYSC_REG_RESET_CTRL);
	val |= BIT(id);
	rt_sysc_w32(val, SYSC_REG_RESET_CTRL);

	return 0;
}

static int ralink_deassert_device(struct reset_controller_dev *rcdev,
				  unsigned long id)
{
	u32 val;

	if (id < 8)
		return -1;

	val = rt_sysc_r32(SYSC_REG_RESET_CTRL);
	val &= ~BIT(id);
	rt_sysc_w32(val, SYSC_REG_RESET_CTRL);

	return 0;
}

static int ralink_reset_device(struct reset_controller_dev *rcdev,
			       unsigned long id)
{
	ralink_assert_device(rcdev, id);
	return ralink_deassert_device(rcdev, id);
}

static struct reset_control_ops reset_ops = {
	.reset = ralink_reset_device,
	.assert = ralink_assert_device,
	.deassert = ralink_deassert_device,
};

static struct reset_controller_dev reset_dev = {
	.ops			= &reset_ops,
	.owner			= THIS_MODULE,
	.nr_resets		= 32,
	.of_reset_n_cells	= 1,
};

void ralink_rst_init(void)
{
	reset_dev.of_node = of_find_compatible_node(NULL, NULL,
						"ralink,rt2880-reset");
	if (!reset_dev.of_node)
		pr_err("Failed to find reset controller node");
	else
		reset_controller_register(&reset_dev);
}

static void ralink_restart(char *command)
{
#ifdef CONFIG_SMP
	preempt_disable();
	smp_send_stop();
#endif
	if (IS_ENABLED(CONFIG_PCI)) {
#ifdef CONFIG_SOC_MT7621
		/* MT7621 E2 (0x00030101): active-HIGH; E3+: active-LOW */
		if (rt_sysc_r32(SYSC_REG_CHIP_REV_ID) == MT7621_CHIP_REV_E2)
			rt_sysc_m32(0, RSTCTL_RESET_PCIE_ALL, SYSC_REG_RESET_CTRL);
		else
			rt_sysc_m32(RSTCTL_RESET_PCIE_ALL, 0, SYSC_REG_RESET_CTRL);
#else
		rt_sysc_m32(0, RSTCTL_RESET_PCI, SYSC_REG_RESET_CTRL);
#endif
		mdelay(50);
	}

#ifdef CONFIG_SOC_MT7621
	/* Halt Frame Engine / Ethernet DMA before full SoC reset */
	rt_sysc_m32(0, RSTCTL_RESET_FE | RSTCTL_RESET_ETH, SYSC_REG_RESET_CTRL);
	mdelay(10);

	/* Restore bootloader stock CPU PLL if overclocked */
	if (mt7621_boot_cpu_pll && rt_memc_membase) {
		rt_memc_w32(mt7621_boot_cpu_pll, MT7621_MEMC_CPU_PLL);
		wmb();
		udelay(100);
	}
#endif

	local_irq_disable();

#ifdef CONFIG_SOC_MT7621
	/* Arm MT7621 hardware WDT (10ms) as guaranteed full-SoC reset fail-safe */
	{
		void __iomem *wdt = (void __iomem *)KSEG1ADDR(MT7621_WDT_BASE);
		__raw_writel(1000 << 16, wdt + MT7621_WDT_TMR1CTL);
		__raw_writel(10, wdt + MT7621_WDT_TMR1LOAD);
		__raw_writel(MT7621_WDT_RESTART, wdt + MT7621_WDT_TMRSTAT);
		__raw_writel((1000 << 16) | MT7621_WDT_EN, wdt + MT7621_WDT_TMR1CTL);
		wmb();
	}
#endif

	/* Trigger SYSC full system reset and clear latch */
	rt_sysc_w32(RSTCTL_RESET_SYSTEM, SYSC_REG_RESET_CTRL);
	wmb();
	mdelay(1);
	rt_sysc_w32(0, SYSC_REG_RESET_CTRL);
	wmb();

	while (1)
		cpu_relax();
}

static int __init mips_reboot_setup(void)
{
	_machine_restart = ralink_restart;

	return 0;
}

arch_initcall(mips_reboot_setup);
