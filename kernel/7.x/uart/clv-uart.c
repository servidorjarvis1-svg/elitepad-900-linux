// SPDX-License-Identifier: GPL-2.0
/*
 * 8250 glue for the HSU UARTs of Intel Clover Trail (ACPI INT33BC).
 * Same block as Medfield in 8250_mid.c (50 MHz reference, PS/MUL/DIV), enumerated by ACPI. PIO only.
 */
#include <linux/acpi.h>
#include <linux/hrtimer.h>
#include <linux/interrupt.h>
#include <linux/io.h>
#include <linux/module.h>
#include <linux/platform_device.h>
#include <linux/rational.h>
#include <linux/serial_8250.h>
#include <linux/serial_reg.h>
#include <linux/tty.h>

#define CLV_UART_PS	0x30
#define CLV_UART_MUL	0x34
#define CLV_UART_DIV	0x38
#define CLV_UART_FREQ	50000000UL

/*
 * The interrupt of these ports can stop arriving while IIR shows it pending.
 * Look at IIR from a timer as well: slowly while interrupts work, fast once
 * one has been lost.
 */
#define CLV_UART_SLOW_US	20000
#define CLV_UART_FAST_US	500

struct clv_uart {
	int line;
	int irq;
	struct uart_port *port;
	struct hrtimer timer;
	atomic_t irqs;
	int seen;
	bool open;
	unsigned int quiet;
	unsigned long lost;
};

static int clv_uart_handle_irq(struct uart_port *p)
{
	struct clv_uart *clv = p->private_data;

	atomic_inc(&clv->irqs);
	return serial8250_handle_irq(p, serial_port_in(p, UART_IIR));
}

static enum hrtimer_restart clv_uart_timer(struct hrtimer *t)
{
	struct clv_uart *clv = container_of(t, struct clv_uart, timer);
	int irqs = atomic_read(&clv->irqs);
	struct uart_port *p = clv->port;
	bool active = false;

	if (!READ_ONCE(clv->open))
		return HRTIMER_NORESTART;
	if (irqs != clv->seen) {
		clv->seen = irqs;
		clv->quiet = 0;
	} else if (serial8250_handle_irq(p, serial_port_in(p, UART_IIR))) {
		clv->quiet = 1;
		if (!clv->lost++) {
			irq_get_irqchip_state(clv->irq, IRQCHIP_STATE_ACTIVE, &active);
			dev_info(p->dev, "interrupt lost after %d (in service: %d), polling\n", irqs, active);
		}
	}
	hrtimer_forward_now(t, us_to_ktime(clv->quiet ? CLV_UART_FAST_US : CLV_UART_SLOW_US));
	return HRTIMER_RESTART;
}

static int clv_uart_startup(struct uart_port *p)
{
	struct clv_uart *clv = p->private_data;
	int ret = serial8250_do_startup(p);

	if (ret)
		return ret;
	clv->port = p;
	clv->seen = atomic_read(&clv->irqs);
	WRITE_ONCE(clv->open, true);
	hrtimer_start(&clv->timer, us_to_ktime(CLV_UART_SLOW_US), HRTIMER_MODE_REL_SOFT);
	return 0;
}

static void clv_uart_shutdown(struct uart_port *p)
{
	struct clv_uart *clv = p->private_data;

	WRITE_ONCE(clv->open, false);
	hrtimer_cancel(&clv->timer);
	if (clv->lost)
		dev_info(p->dev, "%d interrupts, %lu found by polling\n", atomic_read(&clv->irqs), clv->lost);
	serial8250_do_shutdown(p);
}

static void clv_uart_set_termios(struct uart_port *p, struct ktermios *termios, const struct ktermios *old)
{
	unsigned int baud = tty_termios_baud_rate(termios);
	unsigned long w = BIT(24) - 1, mul, div, fuart;
	unsigned short ps = 16;

	if (!baud)
		baud = 9600;
	fuart = baud * ps;
	if (CLV_UART_FREQ < fuart) {
		ps = CLV_UART_FREQ / baud;
		fuart = baud * ps;
	} else {
		fuart *= rounddown_pow_of_two(CLV_UART_FREQ / fuart);
	}
	rational_best_approximation(fuart, CLV_UART_FREQ, w, w, &mul, &div);
	p->uartclk = fuart * 16 / ps;

	writel(ps, p->membase + CLV_UART_PS);
	writel(mul, p->membase + CLV_UART_MUL);
	writel(div, p->membase + CLV_UART_DIV);

	serial8250_do_set_termios(p, termios, old);
}

static int clv_uart_probe(struct platform_device *pdev)
{
	struct uart_8250_port uart = {};
	struct clv_uart *clv;
	struct resource *res;
	int irq;

	clv = devm_kzalloc(&pdev->dev, sizeof(*clv), GFP_KERNEL);
	if (!clv)
		return -ENOMEM;
	res = platform_get_resource(pdev, IORESOURCE_MEM, 0);
	if (!res)
		return -EINVAL;
	irq = platform_get_irq(pdev, 0);
	if (irq < 0)
		return irq;

	uart.port.dev = &pdev->dev;
	uart.port.irq = irq;
	uart.port.type = PORT_16750;
	uart.port.iotype = UPIO_MEM;
	uart.port.uartclk = 115200 * 16;
	uart.port.flags = UPF_SHARE_IRQ | UPF_FIXED_PORT | UPF_FIXED_TYPE;
	uart.port.set_termios = clv_uart_set_termios;
	uart.port.handle_irq = clv_uart_handle_irq;
	uart.port.startup = clv_uart_startup;
	uart.port.shutdown = clv_uart_shutdown;
	uart.port.private_data = clv;
	clv->irq = irq;
	hrtimer_setup(&clv->timer, clv_uart_timer, CLOCK_MONOTONIC, HRTIMER_MODE_REL_SOFT);
	uart.port.mapbase = res->start;
	uart.port.membase = devm_ioremap(&pdev->dev, res->start, resource_size(res));
	if (!uart.port.membase)
		return -ENOMEM;

	clv->line = serial8250_register_8250_port(&uart);
	if (clv->line < 0)
		return clv->line;
	platform_set_drvdata(pdev, clv);
	dev_info(&pdev->dev, "Clover Trail UART %s: ttyS%d\n", acpi_device_uid(ACPI_COMPANION(&pdev->dev)), clv->line);
	return 0;
}

static void clv_uart_remove(struct platform_device *pdev)
{
	struct clv_uart *clv = platform_get_drvdata(pdev);

	serial8250_unregister_port(clv->line);
}

static const struct acpi_device_id clv_uart_acpi[] = {
	{ "INT33BC" },
	{ }
};
MODULE_DEVICE_TABLE(acpi, clv_uart_acpi);

static struct platform_driver clv_uart_driver = {
	.driver = {
		.name = "clv-uart",
		.acpi_match_table = clv_uart_acpi,
	},
	.probe = clv_uart_probe,
	.remove = clv_uart_remove,
};
module_platform_driver(clv_uart_driver);

MODULE_DESCRIPTION("Intel Clover Trail HSU UART");
MODULE_LICENSE("GPL");
