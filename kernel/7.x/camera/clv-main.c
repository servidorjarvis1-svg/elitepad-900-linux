// SPDX-License-Identifier: GPL-2.0-only
/*
 * Camera driver for Intel Clover Trail (Atom Z2760): ISP2300 with CSS 1.5
 *
 * The CSS code of the vendor (css/) runs the ISP. This file does the rest: power,
 * the V4L2 devices, one per camera, and automatic exposure and white balance.
 * There is only one pipe: one camera at a time.
 *
 * The events of the firmware are polled from a thread while streaming.
 */
#include <linux/delay.h>
#include <linux/firmware.h>
#include <linux/io.h>
#include <linux/kthread.h>
#include <linux/module.h>
#include <linux/pci.h>
#include <linux/slab.h>
#include <linux/vmalloc.h>
#include <media/v4l2-ctrls.h>
#include <media/v4l2-device.h>
#include <media/v4l2-event.h>
#include <media/v4l2-ioctl.h>
#include <media/videobuf2-v4l2.h>
#include <media/videobuf2-vmalloc.h>

#include "sh_css.h"
#include "sh_css_debug.h"
#include "sh_css_hrt.h"
#include "sh_css_rx.h"
#include "input_formatter.h"
#include "device_access.h"
#include "memory_access.h"
#include "clv-mem.h"
#include "clv-sensor.h"

#define FW_NAME			"intel/shisp_css15.bin"
#define PCI_I_CONTROL		0xfc
#define PCI_CG_DIS		0xd8

/* message bus */
#define PORT_PUNIT		0x04
#define PUNIT_APMBA		0x7a
#define PUNIT_OR1		0x72
#define OR1_CAMERA_BUSY		BIT(8)
#define APM_CMD			0x00
#define APM_STS			0x04
#define APM_ISP_MASK		(3u << 8 | 3u << 10)
#define PORT_IUNITPHY		0x09
#define CSI_CONTROL		0x03
#define CSI_CONTROL_DIS		(BIT(8) | BIT(9))
/*
 * All lanes, settle times 0x0f as the Windows driver. With the 0x1c that the
 * firmware leaves, the receiver of the front camera only reports errors.
 */
#define CSI_CONTROL_ON		0x0f0f7c03

/* offsets in BAR 0 */
#define ISP_SC			0x020000
#define SP_SC			0x104000
#define DMA_RST			0x24f000
#define RX_PORT(n)		(0x260100 + 0x100 * (n))
#define RX_IRQ_STATUS		0x04
#define RX_IRQ_ENABLE		0x08

#define NBUF			4
#define STALL_MS		3000

static int trace;
module_param(trace, int, 0644);
MODULE_PARM_DESC(trace, "Print the messages of the CSS code");
static int show3a;
module_param(show3a, int, 0644);
MODULE_PARM_DESC(show3a, "Print the state of automatic exposure and white balance");

void __iomem *atomisp_io_base;

struct clv_size {
	u32 width, height;
	u8 mode;		/* of the sensor */
	u16 crop_w, crop_h;	/* centre of the sensor image that is used */
};

struct clv_cam {
	struct clv_isp *isp;
	struct clv_sensor *sensor;
	struct video_device vdev;
	struct vb2_queue queue;
	struct v4l2_ctrl_handler ctrls;
	struct v4l2_ctrl *exp_auto, *exp_abs, *gain, *awb;
	struct list_head bufs;
	spinlock_t buf_lock;
	const struct clv_size *sizes;
	unsigned int nsizes;
	const struct clv_size *size;
	struct v4l2_pix_format fmt;
	unsigned int sequence;
};

struct clv_isp {
	struct pci_dev *pdev;
	struct pci_dev *root;
	const struct firmware *fw;
	struct v4l2_device v4l2;
	struct mutex lock;		/* ioctls of both cameras */
	struct clv_cam cam[2];
	struct clv_cam *active;
	struct task_struct *thread;
	bool powered, css, started;
	u32 i_control, cg_dis;

	struct sh_css_frame_info info;
	struct sh_css_grid_info grid;
	struct sh_css_frame *frame[NBUF];
	union sh_css_s3a_data s3a[NBUF];
	struct sh_css_dis_data dis[NBUF];
	bool stats_ok[NBUF];
	struct sh_css_3a_output *stats;

	/* automatic exposure and white balance */
	unsigned int lines, sgain, settle;
	unsigned int wb_r, wb_b;	/* 1.0 = 4096 */
};

struct clv_buffer {
	struct vb2_v4l2_buffer vb;
	struct list_head node;
};

/* Message bus of the north complex, through the host bridge. */
static u32 clv_msg_read(struct clv_isp *isp, u8 port, u8 reg)
{
	u32 v;

	pci_write_config_dword(isp->root, 0xd0, 0x10u << 24 | port << 16 | reg << 8 | 0xf0);
	pci_read_config_dword(isp->root, 0xd4, &v);
	return v;
}

static void clv_msg_write(struct clv_isp *isp, u8 port, u8 reg, u32 v)
{
	pci_write_config_dword(isp->root, 0xd4, v);
	pci_write_config_dword(isp->root, 0xd0, 0x11u << 24 | port << 16 | reg << 8 | 0xf0);
}

static void *clv_alloc(size_t size, bool zero)
{
	return zero ? kvzalloc(size, GFP_KERNEL) : kvmalloc(size, GFP_KERNEL);
}

static void clv_free(void *p)
{
	kvfree(p);
}

static int clv_print(const char *fmt, ...)
{
	va_list args;

	if (!trace)
		return 0;
	va_start(args, fmt);
	vprintk(fmt, args);
	va_end(args);
	return 0;
}

/*
 * Power islands of the ISP and of its PHY, two bits each, through the P-Unit.
 * To know when they are ready ask the device itself: without power its
 * configuration space reads as ones.
 */
static int clv_island(struct clv_isp *isp, bool on)
{
	u16 apm = clv_msg_read(isp, PORT_PUNIT, PUNIT_APMBA) & 0xffff;
	u32 cmd, id = 0;
	int i;

	if (!apm)
		return -ENODEV;
	cmd = inl(apm + APM_CMD);
	outl(on ? cmd & ~APM_ISP_MASK : cmd | APM_ISP_MASK, apm + APM_CMD);
	for (i = 0; i < 200; i++) {
		usleep_range(100, 200);
		pci_bus_read_config_dword(isp->pdev->bus, isp->pdev->devfn, PCI_VENDOR_ID, &id);
		if ((id == 0x08d08086) == on)
			break;
	}
	dev_dbg(&isp->pdev->dev, "island %s: %08x -> %08x, sts %08x, id %08x, %d polls\n",
		 on ? "on" : "off", cmd, inl(apm + APM_CMD), inl(apm + APM_STS), id, i);
	return i < 200 ? 0 : -ETIMEDOUT;
}

static void clv_phy(struct clv_isp *isp, bool on)
{
	u32 v = clv_msg_read(isp, PORT_IUNITPHY, CSI_CONTROL);

	v = on ? CSI_CONTROL_ON : v | CSI_CONTROL_DIS;
	clv_msg_write(isp, PORT_IUNITPHY, CSI_CONTROL, v);
	dev_dbg(&isp->pdev->dev, "phy %s: control %08x\n", on ? "on" : "off",
		 clv_msg_read(isp, PORT_IUNITPHY, CSI_CONTROL));
}

/*
 * Leave every block idle without cutting the power. The vendor driver never
 * does this because it power cycles the ISP between uses.
 */
static void clv_soft_reset(struct clv_isp *isp, const char *when)
{
	u32 rx[2], isp0 = readl(atomisp_io_base + ISP_SC), sp0 = readl(atomisp_io_base + SP_SC);
	int i;

	sh_css_rx_disable();
	for (i = 0; i < 2; i++) {
		rx[i] = readl(atomisp_io_base + RX_PORT(i) + RX_IRQ_STATUS);
		writel(0, atomisp_io_base + RX_PORT(i) + RX_IRQ_ENABLE);
		writel(rx[i], atomisp_io_base + RX_PORT(i) + RX_IRQ_STATUS);
	}
	writel(BIT(0), atomisp_io_base + SP_SC);
	writel(BIT(0), atomisp_io_base + ISP_SC);
	usleep_range(100, 200);
	writel(0xdeadcafe, atomisp_io_base + DMA_RST);
	input_formatter_rst(INPUT_FORMATTER0_ID);
	input_formatter_rst(INPUT_FORMATTER1_ID);
	usleep_range(1000, 2000);
	dev_dbg(&isp->pdev->dev, "%s: isp %08x -> %08x, sp %08x -> %08x, rx %08x %08x, idle %d\n",
		 when, isp0, readl(atomisp_io_base + ISP_SC), sp0, readl(atomisp_io_base + SP_SC),
		 rx[0], rx[1], sh_css_hrt_system_is_idle());
}

/* On and off, always in this order. Off with a busy ISP hangs the P-Unit. */
static void clv_power_off(struct clv_isp *isp)
{
	u32 v;

	if (!isp->powered)
		return;
	clv_soft_reset(isp, "off");
	pci_save_state(isp->pdev);
	pci_clear_master(isp->pdev);
	clv_phy(isp, false);
	usleep_range(5000, 6000);
	clv_island(isp, false);
	v = clv_msg_read(isp, PORT_PUNIT, PUNIT_OR1);
	clv_msg_write(isp, PORT_PUNIT, PUNIT_OR1, v & ~OR1_CAMERA_BUSY);
	isp->powered = false;
}

static int clv_power_on(struct clv_isp *isp)
{
	struct pci_dev *pdev = isp->pdev;
	u32 v;
	int err;

	if (isp->powered)
		return 0;
	/* holds the frequency of the graphics back, against peaks of current */
	v = clv_msg_read(isp, PORT_PUNIT, PUNIT_OR1);
	clv_msg_write(isp, PORT_PUNIT, PUNIT_OR1, v | OR1_CAMERA_BUSY);
	err = clv_island(isp, true);
	if (err)
		return err;
	usleep_range(5000, 6000);
	pci_restore_state(pdev);
	clv_phy(isp, true);
	pci_write_config_dword(pdev, PCI_CG_DIS, isp->cg_dis & ~(BIT(0) | BIT(2) | BIT(3)));
	pci_write_config_dword(pdev, PCI_I_CONTROL, isp->i_control | BIT(16) | BIT(17));
	pci_set_master(pdev);
	isp->powered = true;
	clv_soft_reset(isp, "on");
	return 0;
}

#define TRY(x) do {							\
		int e_ = (x);						\
		if (e_) {						\
			dev_err(&isp->pdev->dev, "%s: error %d\n", #x, e_);	\
			return -EIO;					\
		}							\
	} while (0)

static void clv_wb(struct clv_isp *isp)
{
	/* 2.14 */
	struct sh_css_wb_config wb = {
		.integer_bits = 2,
		.gr = 16384, .gb = 16384,
		.r = min(isp->wb_r * 4, 65535u),
		.b = min(isp->wb_b * 4, 65535u),
	};

	sh_css_set_wb_config(&wb);
}

static int clv_css_up(struct clv_isp *isp)
{
	/* both sensors put black at 16 of 1023; more than that and all is black */
	static const struct sh_css_ob_config ob = {
		.mode = sh_css_ob_mode_fixed,
		.level_gr = 1024, .level_r = 1024, .level_b = 1024, .level_gb = 1024,
	};
	struct sh_css_env env = sh_css_default_env();

	env.sh_env.alloc = clv_alloc;
	env.sh_env.free = clv_free;
	env.print_env.debug_print = clv_print;
	env.print_env.error_print = clv_print;
	if (clv_mem_init())
		return -ENOMEM;
	isp->css = true;
	device_set_base_address(0);
	sh_css_mmu_set_page_table_base_index(clv_mem_pd());
	mmgr_set_base_address(clv_mem_pd());
	TRY(sh_css_init(&env, isp->fw->data, isp->fw->size));
	if (!trace)
		sh_css_set_dtrace_level(SH_DBG_ERROR);
	sh_css_set_stop_timeout(300000);
	sh_css_set_zoom_factor(64, 64);
	sh_css_set_ob_config(&ob);
	clv_wb(isp);
	return 0;
}

static void clv_css_down(struct clv_isp *isp)
{
	int i;

	if (!isp->css)
		return;
	for (i = 0; i < NBUF; i++) {
		if (isp->frame[i])
			sh_css_frame_free(isp->frame[i]);
		isp->frame[i] = NULL;
		if (isp->stats_ok[i])
			sh_css_free_stat_buffers(&isp->s3a[i], &isp->dis[i]);
		isp->stats_ok[i] = false;
	}
	kvfree(isp->stats);
	isp->stats = NULL;
	sh_css_uninit();
	sh_css_mmu_set_page_table_base_index(0);
	clv_mem_exit();
	isp->css = false;
}

static const struct {
	u32 fourcc;
	enum sh_css_frame_format css;
	u8 bpp;			/* bits per pixel */
	u8 line;		/* bytes per pixel in the first plane */
} clv_formats[] = {
	{ V4L2_PIX_FMT_YUYV, SH_CSS_FRAME_FORMAT_YUYV, 16, 2 },
	{ V4L2_PIX_FMT_NV12, SH_CSS_FRAME_FORMAT_NV12, 12, 1 },
	{ V4L2_PIX_FMT_YUV420, SH_CSS_FRAME_FORMAT_YUV420, 12, 1 },
};

static int clv_format(u32 fourcc)
{
	int i;

	for (i = 0; i < ARRAY_SIZE(clv_formats); i++)
		if (clv_formats[i].fourcc == fourcc)
			return i;
	return 0;
}

static int clv_pipe_up(struct clv_isp *isp, struct clv_cam *cam)
{
	struct clv_sensor *s = cam->sensor;
	const struct clv_size *z = cam->size;
	const struct clv_mode *m = &s->modes[z->mode];
	int i;

	sh_css_input_set_mode(SH_CSS_INPUT_MODE_SENSOR);
	sh_css_input_set_bayer_order(s->bayer);
	TRY(sh_css_input_configure_port(s->port, s->lanes, 0xffff4));
	TRY(sh_css_input_set_resolution(m->width, m->height));
	sh_css_input_set_two_pixels_per_clock(false);
	sh_css_input_set_format(SH_CSS_INPUT_FORMAT_RAW_10);
	sh_css_input_set_binning_factor(1);
	TRY(sh_css_input_set_effective_resolution(z->crop_w, z->crop_h));
	TRY(sh_css_preview_configure_output(z->width, z->height, 0,
					    clv_formats[clv_format(cam->fmt.pixelformat)].css));
	TRY(sh_css_preview_get_output_frame_info(&isp->info));
	TRY(sh_css_preview_get_grid_info(&isp->grid));
	if (isp->info.width != z->width || isp->info.height != z->height) {
		dev_err(&isp->pdev->dev, "the ISP gives %ux%u\n", isp->info.width, isp->info.height);
		return -EIO;
	}
	isp->stats = kvcalloc(isp->grid.s3a_grid.aligned_width * isp->grid.s3a_grid.aligned_height,
			      sizeof(*isp->stats), GFP_KERNEL);
	if (!isp->stats)
		return -ENOMEM;
	for (i = 0; i < NBUF; i++) {
		TRY(sh_css_frame_allocate_from_info(&isp->frame[i], &isp->info));
		TRY(sh_css_allocate_stat_buffers_from_info(&isp->s3a[i], &isp->dis[i], &isp->grid));
		isp->stats_ok[i] = true;
	}
	isp->started = true;
	TRY(sh_css_start(SH_CSS_PREVIEW_PIPELINE));
	for (i = 0; i < NBUF; i++) {
		TRY(sh_css_queue_buffer(SH_CSS_PREVIEW_PIPELINE, SH_CSS_BUFFER_TYPE_OUTPUT_FRAME,
					isp->frame[i]));
		if (isp->grid.s3a_grid.enable)
			TRY(sh_css_queue_buffer(SH_CSS_PREVIEW_PIPELINE,
						SH_CSS_BUFFER_TYPE_3A_STATISTICS, &isp->s3a[i]));
	}
	sh_css_update_isp_params();
	TRY(clv_sensor_stream(s, true));
	return 0;
}

static void clv_down(struct clv_isp *isp, struct clv_cam *cam)
{
	int err = 0;

	if (isp->started)
		err = sh_css_preview_stop();
	if (err)
		dev_dbg(&isp->pdev->dev, "stop %d\n", err);
	if (cam->sensor->powered)
		clv_sensor_stream(cam->sensor, false);
	clv_sensor_power(cam->sensor, false);
	isp->started = false;
	if (isp->powered)
		clv_soft_reset(isp, "stop");
	clv_css_down(isp);
	clv_power_off(isp);
}

static int clv_up(struct clv_isp *isp, struct clv_cam *cam)
{
	struct clv_sensor *s = cam->sensor;
	int err;

	err = clv_power_on(isp);
	err = err ?: clv_css_up(isp);
	err = err ?: clv_sensor_power(s, true);
	err = err ?: clv_sensor_setup(s, &s->modes[cam->size->mode]);
	err = err ?: s->exposure(s, isp->lines, isp->sgain);
	err = err ?: clv_pipe_up(isp, cam);
	isp->settle = 4;
	if (err)
		clv_down(isp, cam);
	return err;
}

/* ---- automatic exposure and white balance ---- */

/*
 * The statistics are sums of 256 pixels of 13 bits, without the black level:
 * white is 2097152. Mean wanted: 15 %.
 */
#define AE_TARGET	315000

static void clv_3a(struct clv_isp *isp, struct clv_cam *cam)
{
	const struct sh_css_3a_grid_info *g = &isp->grid.s3a_grid;
	struct clv_sensor *s = cam->sensor;
	unsigned int vts = s->mode->vts, n = g->width * g->height, x, y;
	u64 luma = 0, r = 0, b = 0, gg = 0, cnt = 0, ev, want;
	unsigned int lines, gain, mean, maxl = vts * 3;
	bool ae = cam->exp_auto->cur.val == V4L2_EXPOSURE_AUTO;

	for (y = 0; y < g->height; y++) {
		const struct sh_css_3a_output *o = isp->stats + y * g->aligned_width;

		for (x = 0; x < g->width; x++, o++) {
			luma += o->ae_y;
			cnt += o->awb_cnt;
			r += o->awb_r;
			b += o->awb_b;
			gg += (o->awb_gr + o->awb_gb) / 2;
		}
	}
	mean = div_u64(luma, n);
	if (show3a)
		dev_info(&isp->pdev->dev, "3a: luma %u lines %u gain %u, r %llu g %llu b %llu cnt %llu, wb %u %u\n",
			 mean, isp->lines, isp->sgain, div_u64(r, n), div_u64(gg, n),
			 div_u64(b, n), div_u64(cnt, n), isp->wb_r, isp->wb_b);
	if (isp->settle) {
		isp->settle--;
		return;
	}

	if (ae) {
		ev = (u64)isp->lines * isp->sgain;
		want = div_u64(ev * AE_TARGET, max(mean, 1u));
		want = clamp(want, ev / 4, ev * 4);
		/* leave a dead band, and go only part of the way */
		if (abs_diff(want, ev) * 10 < ev)
			goto wb;
		want = div_u64(ev + want * 3, 4);
	} else {
		want = 0;
	}
	if (ae) {
		/* first time up to a whole frame, then gain, then longer frames */
		lines = clamp_t(u64, div_u64(want, 16), 4, vts - 20);
		gain = clamp_t(u64, div_u64(want, lines), 16, s->max_gain);
		if (gain == s->max_gain)
			lines = clamp_t(u64, div_u64(want, gain), 4, maxl);
	} else {
		lines = clamp_t(u64, div_u64((u64)cam->exp_abs->cur.val * vts * s->mode->fps, 10000),
				4, maxl);
		gain = clamp_t(unsigned int, cam->gain->cur.val, 16, s->max_gain);
	}
	if (lines != isp->lines || gain != isp->sgain) {
		isp->lines = lines;
		isp->sgain = gain;
		s->exposure(s, lines, gain);
		isp->settle = 3;
	}
wb:
	/* grey world, slowly; nothing useful comes out of the dark */
	if (cam->awb->cur.val && r && b && gg && mean > AE_TARGET / 8) {
		unsigned int wr = clamp_t(u64, div64_u64(gg * 4096, r), 2048, 14000);
		unsigned int wb = clamp_t(u64, div64_u64(gg * 4096, b), 2048, 14000);

		wr = (isp->wb_r * 7 + wr) / 8;
		wb = (isp->wb_b * 7 + wb) / 8;
		if (abs_diff(wr, isp->wb_r) > 16 || abs_diff(wb, isp->wb_b) > 16) {
			isp->wb_r = wr;
			isp->wb_b = wb;
			clv_wb(isp);
			sh_css_update_isp_params();
		}
	}
}

/* ---- frames ---- */

static void clv_copy_plane(u8 *dst, unsigned int dst_line, const u8 *src, unsigned int src_line,
			   unsigned int bytes, unsigned int rows)
{
	if (dst_line == src_line && bytes == src_line) {
		memcpy(dst, src, bytes * rows);
		return;
	}
	for (; rows; rows--, dst += dst_line, src += src_line)
		memcpy(dst, src, bytes);
}

static void clv_frame_done(struct clv_isp *isp, struct clv_cam *cam, struct sh_css_frame *f)
{
	unsigned int w = cam->fmt.width, h = cam->fmt.height, line = cam->fmt.bytesperline;
	struct clv_buffer *buf;
	const u8 *src;
	u8 *dst;

	spin_lock(&cam->buf_lock);
	buf = list_first_entry_or_null(&cam->bufs, struct clv_buffer, node);
	if (buf)
		list_del(&buf->node);
	spin_unlock(&cam->buf_lock);
	cam->sequence++;
	if (!buf)
		return;

	dst = vb2_plane_vaddr(&buf->vb.vb2_buf, 0);
	clv_mem_sync(f->data, f->data_bytes);
	src = clv_mem_kaddr(f->data, NULL);
	if (!src || !dst) {
		vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_ERROR);
		return;
	}
	switch (f->info.format) {
	case SH_CSS_FRAME_FORMAT_YUYV:
		clv_copy_plane(dst, line, src + f->planes.yuyv.offset, f->planes.yuyv.stride, w * 2, h);
		break;
	case SH_CSS_FRAME_FORMAT_NV12:
		clv_copy_plane(dst, line, src + f->planes.nv.y.offset, f->planes.nv.y.stride, w, h);
		clv_copy_plane(dst + line * h, line, src + f->planes.nv.uv.offset,
			       f->planes.nv.uv.stride, w, h / 2);
		break;
	default:
		clv_copy_plane(dst, line, src + f->planes.yuv.y.offset, f->planes.yuv.y.stride, w, h);
		dst += line * h;
		clv_copy_plane(dst, line / 2, src + f->planes.yuv.u.offset, f->planes.yuv.u.stride,
			       w / 2, h / 2);
		dst += line * h / 4;
		clv_copy_plane(dst, line / 2, src + f->planes.yuv.v.offset, f->planes.yuv.v.stride,
			       w / 2, h / 2);
	}
	vb2_set_plane_payload(&buf->vb.vb2_buf, 0, cam->fmt.sizeimage);
	buf->vb.vb2_buf.timestamp = ktime_get_ns();
	buf->vb.sequence = cam->sequence - 1;
	buf->vb.field = V4L2_FIELD_NONE;
	vb2_buffer_done(&buf->vb.vb2_buf, VB2_BUF_STATE_DONE);
}

static int clv_thread(void *data)
{
	struct clv_isp *isp = data;
	struct clv_cam *cam = isp->active;
	unsigned long last = jiffies;
	enum sh_css_pipe_id pipe;
	enum sh_css_event_type ev;
	int tries = 0;
	void *p;

	while (!kthread_should_stop()) {
		if (!isp->started) {
			msleep(20);
			continue;
		}
		if (sh_css_dequeue_event(&pipe, &ev) != sh_css_success) {
			if (time_after(jiffies, last + msecs_to_jiffies(STALL_MS))) {
				dev_warn(&isp->pdev->dev, "no frames (receiver %08x), restart %d\n",
					 readl(atomisp_io_base + RX_PORT(cam->sensor->port) +
					       RX_IRQ_STATUS), ++tries);
				clv_down(isp, cam);
				if (tries > 3 || clv_up(isp, cam)) {
					dev_err(&isp->pdev->dev, "giving up\n");
					vb2_queue_error(&cam->queue);
				}
				last = jiffies;
			}
			usleep_range(1500, 2500);
			continue;
		}
		if (ev == SH_CSS_EVENT_3A_STATISTICS_DONE) {
			if (sh_css_dequeue_buffer(pipe, SH_CSS_BUFFER_TYPE_3A_STATISTICS, &p))
				continue;
			sh_css_get_3a_statistics(isp->stats, isp->grid.s3a_grid.use_dmem, p);
			sh_css_queue_buffer(pipe, SH_CSS_BUFFER_TYPE_3A_STATISTICS, p);
			clv_3a(isp, cam);
		} else if (ev == SH_CSS_EVENT_OUTPUT_FRAME_DONE) {
			if (sh_css_dequeue_buffer(pipe, SH_CSS_BUFFER_TYPE_OUTPUT_FRAME, &p))
				continue;
			clv_frame_done(isp, cam, p);
			sh_css_queue_buffer(pipe, SH_CSS_BUFFER_TYPE_OUTPUT_FRAME, p);
			last = jiffies;
			tries = 0;
		}
	}
	return 0;
}

/* ---- queue ---- */

static int clv_queue_setup(struct vb2_queue *q, unsigned int *nbufs, unsigned int *nplanes,
			   unsigned int sizes[], struct device *alloc_devs[])
{
	struct clv_cam *cam = vb2_get_drv_priv(q);

	if (*nplanes)
		return sizes[0] < cam->fmt.sizeimage ? -EINVAL : 0;
	*nplanes = 1;
	sizes[0] = cam->fmt.sizeimage;
	return 0;
}

static int clv_buf_prepare(struct vb2_buffer *vb)
{
	struct clv_cam *cam = vb2_get_drv_priv(vb->vb2_queue);

	return vb2_plane_size(vb, 0) < cam->fmt.sizeimage ? -EINVAL : 0;
}

static void clv_buf_queue(struct vb2_buffer *vb)
{
	struct clv_cam *cam = vb2_get_drv_priv(vb->vb2_queue);
	struct clv_buffer *buf = container_of(to_vb2_v4l2_buffer(vb), struct clv_buffer, vb);

	spin_lock(&cam->buf_lock);
	list_add_tail(&buf->node, &cam->bufs);
	spin_unlock(&cam->buf_lock);
}

static void clv_return_bufs(struct clv_cam *cam, enum vb2_buffer_state state)
{
	struct clv_buffer *buf, *tmp;

	spin_lock(&cam->buf_lock);
	list_for_each_entry_safe(buf, tmp, &cam->bufs, node) {
		list_del(&buf->node);
		vb2_buffer_done(&buf->vb.vb2_buf, state);
	}
	spin_unlock(&cam->buf_lock);
}

static int clv_start_streaming(struct vb2_queue *q, unsigned int count)
{
	struct clv_cam *cam = vb2_get_drv_priv(q);
	struct clv_isp *isp = cam->isp;
	int err;

	if (isp->active) {
		err = -EBUSY;
		goto fail;
	}
	if (!isp->fw) {
		err = request_firmware(&isp->fw, FW_NAME, &isp->pdev->dev);
		if (err)
			goto fail;
	}
	isp->active = cam;
	isp->lines = cam->sensor->modes[cam->size->mode].vts - 20;
	isp->sgain = 32;
	isp->wb_r = 6000;
	isp->wb_b = 6000;
	cam->sequence = 0;
	err = clv_up(isp, cam);
	if (err)
		goto idle;
	isp->thread = kthread_run(clv_thread, isp, "clv-isp");
	if (IS_ERR(isp->thread)) {
		err = PTR_ERR(isp->thread);
		clv_down(isp, cam);
		goto idle;
	}
	return 0;
idle:
	isp->active = NULL;
fail:
	clv_return_bufs(cam, VB2_BUF_STATE_QUEUED);
	return err;
}

static void clv_stop_streaming(struct vb2_queue *q)
{
	struct clv_cam *cam = vb2_get_drv_priv(q);
	struct clv_isp *isp = cam->isp;

	kthread_stop(isp->thread);
	clv_down(isp, cam);
	isp->active = NULL;
	clv_return_bufs(cam, VB2_BUF_STATE_ERROR);
}

static const struct vb2_ops clv_vb2_ops = {
	.queue_setup = clv_queue_setup,
	.buf_prepare = clv_buf_prepare,
	.buf_queue = clv_buf_queue,
	.start_streaming = clv_start_streaming,
	.stop_streaming = clv_stop_streaming,
};

/* ---- ioctls ---- */

static int clv_querycap(struct file *file, void *fh, struct v4l2_capability *cap)
{
	struct clv_cam *cam = video_drvdata(file);

	strscpy(cap->driver, "clv-isp", sizeof(cap->driver));
	strscpy(cap->card, cam->vdev.name, sizeof(cap->card));
	return 0;
}

static int clv_enum_fmt(struct file *file, void *fh, struct v4l2_fmtdesc *f)
{
	if (f->index >= ARRAY_SIZE(clv_formats))
		return -EINVAL;
	f->pixelformat = clv_formats[f->index].fourcc;
	return 0;
}

static const struct clv_size *clv_fill(struct clv_cam *cam, struct v4l2_pix_format *p)
{
	const struct clv_size *best = &cam->sizes[0];
	int f = clv_format(p->pixelformat), i;

	best = v4l2_find_nearest_size(cam->sizes, cam->nsizes, width, height, p->width, p->height);
	i = clv_formats[f].line;
	p->width = best->width;
	p->height = best->height;
	p->pixelformat = clv_formats[f].fourcc;
	p->field = V4L2_FIELD_NONE;
	p->bytesperline = p->width * i;
	p->sizeimage = p->width * p->height * clv_formats[f].bpp / 8;
	p->colorspace = V4L2_COLORSPACE_SRGB;
	p->ycbcr_enc = V4L2_YCBCR_ENC_601;
	p->quantization = V4L2_QUANTIZATION_FULL_RANGE;
	p->xfer_func = V4L2_XFER_FUNC_SRGB;
	return best;
}

static int clv_g_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct clv_cam *cam = video_drvdata(file);

	f->fmt.pix = cam->fmt;
	return 0;
}

static int clv_try_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	clv_fill(video_drvdata(file), &f->fmt.pix);
	return 0;
}

static int clv_s_fmt(struct file *file, void *fh, struct v4l2_format *f)
{
	struct clv_cam *cam = video_drvdata(file);

	if (vb2_is_busy(&cam->queue))
		return -EBUSY;
	cam->size = clv_fill(cam, &f->fmt.pix);
	cam->fmt = f->fmt.pix;
	return 0;
}

static int clv_enum_framesizes(struct file *file, void *fh, struct v4l2_frmsizeenum *f)
{
	struct clv_cam *cam = video_drvdata(file);

	if (f->index >= cam->nsizes ||
	    clv_formats[clv_format(f->pixel_format)].fourcc != f->pixel_format)
		return -EINVAL;
	f->type = V4L2_FRMSIZE_TYPE_DISCRETE;
	f->discrete.width = cam->sizes[f->index].width;
	f->discrete.height = cam->sizes[f->index].height;
	return 0;
}

static int clv_enum_frameintervals(struct file *file, void *fh, struct v4l2_frmivalenum *f)
{
	struct clv_cam *cam = video_drvdata(file);
	int i;

	for (i = 0; i < cam->nsizes; i++)
		if (cam->sizes[i].width == f->width && cam->sizes[i].height == f->height)
			break;
	if (f->index || i == cam->nsizes)
		return -EINVAL;
	f->type = V4L2_FRMIVAL_TYPE_DISCRETE;
	f->discrete.numerator = 1;
	f->discrete.denominator = cam->sensor->modes[cam->sizes[i].mode].fps;
	return 0;
}

static int clv_g_parm(struct file *file, void *fh, struct v4l2_streamparm *a)
{
	struct clv_cam *cam = video_drvdata(file);

	if (a->type != V4L2_BUF_TYPE_VIDEO_CAPTURE)
		return -EINVAL;
	a->parm.capture.capability = V4L2_CAP_TIMEPERFRAME;
	a->parm.capture.timeperframe.numerator = 1;
	a->parm.capture.timeperframe.denominator = cam->sensor->modes[cam->size->mode].fps;
	a->parm.capture.readbuffers = 2;
	return 0;
}

static int clv_enum_input(struct file *file, void *fh, struct v4l2_input *i)
{
	if (i->index)
		return -EINVAL;
	i->type = V4L2_INPUT_TYPE_CAMERA;
	strscpy(i->name, "Camera", sizeof(i->name));
	return 0;
}

static int clv_g_input(struct file *file, void *fh, unsigned int *i)
{
	*i = 0;
	return 0;
}

static int clv_s_input(struct file *file, void *fh, unsigned int i)
{
	return i ? -EINVAL : 0;
}

static const struct v4l2_ioctl_ops clv_ioctl_ops = {
	.vidioc_querycap = clv_querycap,
	.vidioc_enum_fmt_vid_cap = clv_enum_fmt,
	.vidioc_g_fmt_vid_cap = clv_g_fmt,
	.vidioc_s_fmt_vid_cap = clv_s_fmt,
	.vidioc_try_fmt_vid_cap = clv_try_fmt,
	.vidioc_enum_framesizes = clv_enum_framesizes,
	.vidioc_enum_frameintervals = clv_enum_frameintervals,
	.vidioc_g_parm = clv_g_parm,
	.vidioc_s_parm = clv_g_parm,
	.vidioc_enum_input = clv_enum_input,
	.vidioc_g_input = clv_g_input,
	.vidioc_s_input = clv_s_input,
	.vidioc_reqbufs = vb2_ioctl_reqbufs,
	.vidioc_create_bufs = vb2_ioctl_create_bufs,
	.vidioc_prepare_buf = vb2_ioctl_prepare_buf,
	.vidioc_querybuf = vb2_ioctl_querybuf,
	.vidioc_qbuf = vb2_ioctl_qbuf,
	.vidioc_dqbuf = vb2_ioctl_dqbuf,
	.vidioc_expbuf = vb2_ioctl_expbuf,
	.vidioc_streamon = vb2_ioctl_streamon,
	.vidioc_streamoff = vb2_ioctl_streamoff,
	.vidioc_subscribe_event = v4l2_ctrl_subscribe_event,
	.vidioc_unsubscribe_event = v4l2_event_unsubscribe,
};

static const struct v4l2_file_operations clv_fops = {
	.owner = THIS_MODULE,
	.open = v4l2_fh_open,
	.release = vb2_fop_release,
	.read = vb2_fop_read,
	.poll = vb2_fop_poll,
	.mmap = vb2_fop_mmap,
	.unlocked_ioctl = video_ioctl2,
};

/* the thread looks at the values with every frame */
static int clv_s_ctrl(struct v4l2_ctrl *ctrl)
{
	return 0;
}

static const struct v4l2_ctrl_ops clv_ctrl_ops = {
	.s_ctrl = clv_s_ctrl,
};

/* the preview pipe of the ISP gives up to 1280x720; more needs the video or capture pipes */
static const struct clv_size rear_sizes[] = {
	{ 1280, 720, 0, 1280, 720 },
	{ 640, 480, 1, 1600, 1200 },
	{ 640, 360, 0, 1280, 720 },
	{ 320, 240, 1, 1600, 1200 },
};

static const struct clv_size front_sizes[] = {
	{ 1280, 720, 0, 1280, 720 },
	{ 640, 480, 0, 960, 720 },
	{ 640, 360, 0, 1280, 720 },
	{ 320, 240, 0, 960, 720 },
};

static void clv_cam_release(struct video_device *vdev)
{
}

static int clv_cam_add(struct clv_isp *isp, int n)
{
	struct clv_cam *cam = &isp->cam[n];
	struct vb2_queue *q = &cam->queue;
	int err;

	cam->sensor = clv_sensor_get(n);
	if (!cam->sensor)
		return 0;
	cam->isp = isp;
	cam->sizes = n ? front_sizes : rear_sizes;
	cam->nsizes = n ? ARRAY_SIZE(front_sizes) : ARRAY_SIZE(rear_sizes);
	INIT_LIST_HEAD(&cam->bufs);
	spin_lock_init(&cam->buf_lock);
	cam->fmt.width = 1280;
	cam->fmt.height = 720;
	cam->fmt.pixelformat = V4L2_PIX_FMT_YUYV;
	cam->size = clv_fill(cam, &cam->fmt);

	v4l2_ctrl_handler_init(&cam->ctrls, 4);
	cam->exp_auto = v4l2_ctrl_new_std_menu(&cam->ctrls, &clv_ctrl_ops, V4L2_CID_EXPOSURE_AUTO,
					       V4L2_EXPOSURE_MANUAL, 0, V4L2_EXPOSURE_AUTO);
	cam->exp_abs = v4l2_ctrl_new_std(&cam->ctrls, &clv_ctrl_ops, V4L2_CID_EXPOSURE_ABSOLUTE,
					 1, 1000, 1, 330);
	cam->gain = v4l2_ctrl_new_std(&cam->ctrls, &clv_ctrl_ops, V4L2_CID_GAIN, 16,
				      cam->sensor->max_gain, 1, 32);
	cam->awb = v4l2_ctrl_new_std(&cam->ctrls, &clv_ctrl_ops, V4L2_CID_AUTO_WHITE_BALANCE,
				     0, 1, 1, 1);
	if (cam->ctrls.error)
		return cam->ctrls.error;

	q->type = V4L2_BUF_TYPE_VIDEO_CAPTURE;
	q->io_modes = VB2_MMAP | VB2_USERPTR | VB2_DMABUF | VB2_READ;
	q->drv_priv = cam;
	q->buf_struct_size = sizeof(struct clv_buffer);
	q->ops = &clv_vb2_ops;
	q->mem_ops = &vb2_vmalloc_memops;
	q->timestamp_flags = V4L2_BUF_FLAG_TIMESTAMP_MONOTONIC;
	q->min_queued_buffers = 1;
	q->lock = &isp->lock;
	q->dev = &isp->pdev->dev;
	err = vb2_queue_init(q);
	if (err)
		return err;

	strscpy(cam->vdev.name, n ? "Front Camera" : "Rear Camera", sizeof(cam->vdev.name));
	cam->vdev.fops = &clv_fops;
	cam->vdev.ioctl_ops = &clv_ioctl_ops;
	cam->vdev.release = clv_cam_release;
	cam->vdev.v4l2_dev = &isp->v4l2;
	cam->vdev.ctrl_handler = &cam->ctrls;
	cam->vdev.queue = q;
	cam->vdev.lock = &isp->lock;
	cam->vdev.device_caps = V4L2_CAP_VIDEO_CAPTURE | V4L2_CAP_STREAMING | V4L2_CAP_READWRITE;
	video_set_drvdata(&cam->vdev, cam);
	return video_register_device(&cam->vdev, VFL_TYPE_VIDEO, -1);
}

static void clv_cams_remove(struct clv_isp *isp)
{
	int i;

	for (i = 0; i < 2; i++) {
		if (!isp->cam[i].sensor)
			continue;
		if (video_is_registered(&isp->cam[i].vdev))
			vb2_video_unregister_device(&isp->cam[i].vdev);
		v4l2_ctrl_handler_free(&isp->cam[i].ctrls);
	}
}

static int clv_probe(struct pci_dev *pdev, const struct pci_device_id *id)
{
	struct device *dev = &pdev->dev;
	struct clv_isp *isp;
	int err;

	isp = devm_kzalloc(dev, sizeof(*isp), GFP_KERNEL);
	if (!isp)
		return -ENOMEM;
	isp->pdev = pdev;
	mutex_init(&isp->lock);
	isp->root = pci_get_domain_bus_and_slot(0, 0, 0);
	if (!isp->root)
		return -ENODEV;
	pci_set_drvdata(pdev, isp);
	err = pcim_enable_device(pdev);
	if (err)
		goto put;
	atomisp_io_base = pcim_iomap_region(pdev, 0, "clv-isp");
	if (IS_ERR(atomisp_io_base)) {
		err = PTR_ERR(atomisp_io_base);
		goto put;
	}
	pci_intx(pdev, 0);
	pci_read_config_dword(pdev, PCI_CG_DIS, &isp->cg_dis);
	pci_read_config_dword(pdev, PCI_I_CONTROL, &isp->i_control);
	err = v4l2_device_register(dev, &isp->v4l2);
	if (err)
		goto put;
	/* the front camera first: programs open the first one */
	err = clv_cam_add(isp, 1);
	err = err ?: clv_cam_add(isp, 0);
	if (err)
		goto cams;
	isp->powered = true;
	clv_power_off(isp);
	return 0;
cams:
	clv_cams_remove(isp);
	v4l2_device_unregister(&isp->v4l2);
put:
	pci_dev_put(isp->root);
	return err;
}

static void clv_remove(struct pci_dev *pdev)
{
	struct clv_isp *isp = pci_get_drvdata(pdev);

	clv_cams_remove(isp);
	v4l2_device_unregister(&isp->v4l2);
	release_firmware(isp->fw);
	/* leave it as the firmware of the tablet does */
	clv_power_on(isp);
	pci_clear_master(pdev);
	pci_dev_put(isp->root);
	atomisp_io_base = NULL;
}

static const struct pci_device_id clv_ids[] = {
	{ PCI_DEVICE(PCI_VENDOR_ID_INTEL, 0x08d0) },
	{ }
};
MODULE_DEVICE_TABLE(pci, clv_ids);

static struct pci_driver clv_driver = {
	.name = "clv-isp",
	.id_table = clv_ids,
	.probe = clv_probe,
	.remove = clv_remove,
};

static int __init clv_init(void)
{
	int err = clv_sensor_register();

	if (err)
		return err;
	err = pci_register_driver(&clv_driver);
	if (err)
		clv_sensor_unregister();
	return err;
}
module_init(clv_init);

static void __exit clv_exit(void)
{
	pci_unregister_driver(&clv_driver);
	clv_sensor_unregister();
}
module_exit(clv_exit);

MODULE_DESCRIPTION("Intel Clover Trail camera");
MODULE_FIRMWARE(FW_NAME);
MODULE_LICENSE("GPL");
