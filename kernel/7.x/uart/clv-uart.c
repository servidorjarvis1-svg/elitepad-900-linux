// SPDX-License-Identifier: GPL-2.0
/*
 * 8250 glue for the HSU UARTs of Intel Clover Trail (ACPI INT33BC).
 * Same block as Medfield in 8250_mid.c (50 MHz reference, PS/MUL/DIV), enumerated by ACPI. PIO only.
 */
#include <linux/acpi.h>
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

struct clv_uart {
	int line;
};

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
