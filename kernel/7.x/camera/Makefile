# SPDX-License-Identifier: GPL-2.0-only
ccflags-y += -I$(src)/css \
	-I$(src)/css/hrt \
	-I$(src)/css/hive_isp_css_include \
	-I$(src)/css/hive_isp_css_include/stdint \
	-I$(src)/css/hive_isp_css_include/stdbool \
	-I$(src)/css/hive_isp_css_include/host \
	-I$(src)/css/hive_isp_css_include/device_access \
	-I$(src)/css/hive_isp_css_include/memory_access \
	-I$(src)/css/hive_isp_css_system \
	-I$(src)/css/hive_isp_css_system/host \
	-I$(src)/css/hive_isp_css_shared \
	-I$(src)/css/hive_isp_css_shared/host \
	-I$(src)/compat
ccflags-y += -DISP2300 -DCSS15 -DHRT_HW -DHRT_ISP_CSS_CUSTOM_HOST -DHRT_USE_VIR_ADDRS -DHRT_KERNEL \
	-D__HOST__ -DUSE_DYNAMIC_BIN -DISP_POWER_GATING -DUSE_INTERRUPTS -DSYSTEM_hive_isp_css_system
# the CSS code comes from Intel as it is
ccflags-y += -Wno-unused -Wno-missing-prototypes -Wno-missing-declarations -Wno-implicit-fallthrough \
	-Wno-declaration-after-statement -Wno-error

clv-isp-y := clv-main.o clv-sensor.o clv-mem.o clv-access.o \
	css/sh_css.o \
	css/sh_css_binary.o \
	css/sh_css_debug.o \
	css/sh_css_hrt.o \
	css/sh_css_params.o \
	css/sh_css_sp.o \
	css/sh_css_sp_start.o \
	css/sh_css_rx.o \
	css/sh_css_metrics.o \
	css/sh_css_firmware.o \
	css/sh_css_accelerate.o \
	css/sh_css_refcount.o \
	css/sh_css_param_shading.o \
	css/sh_css_pipeline.o \
	css/hive_isp_css_system/host/gdc.o \
	css/hive_isp_css_system/host/irq.o \
	css/hive_isp_css_system/host/mmu.o \
	css/hive_isp_css_system/host/dma.o \
	css/hive_isp_css_system/host/sp.o \
	css/hive_isp_css_system/host/isp.o \
	css/hive_isp_css_system/host/fifo_monitor.o \
	css/hive_isp_css_system/host/gp_device.o \
	css/hive_isp_css_system/host/input_formatter.o \
	css/hive_isp_css_shared/host/queue.o \
	css/hive_isp_css_shared/host/ia_css_i_rmgr_shared.o \
	css/hive_isp_css_shared/host/ia_css_i_rmgr_vbuf_shared.o \
	css/hive_isp_css_shared/host/tag.o \
	css/hive_isp_css_shared/host/sw_event.o
obj-m += clv-isp.o
