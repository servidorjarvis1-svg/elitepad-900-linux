# Cameras of the ElitePad 900 (ISP2300, CSS 1.5)

`clv-isp` drives the camera ISP of Clover Trail (`8086:08d0`) and both sensors, and
shows them as two normal V4L2 cameras:

| Device | Sensor | Link |
|---|---|---|
| Front Camera | OV2720, 2 MP | CSI-2, 1 lane |
| Rear Camera | OV8830, 8 MP | CSI-2, 4 lanes |

YUYV, NV12 and YUV420, from 320x240 to 1920x1080, and 3264x2448 (15 fps) on the
rear one. Automatic exposure, white balance and, on the rear camera, focus. Works
with ffmpeg and Chromium. Tested on 7.3.4, i386.

## What comes from where

- **CSS code** (`css/`): Intel's own, GPL, published in the kernel of the ASUS
  ZenFone A500CG. It is not copied here: `fetch.sh` brings a fixed commit and applies
  `css.patch`, which only quiets messages and replaces `strncpy()`.
- **OV8830 settings**: from the driver Intel published for Clover Trail+ phones.
- **OV2720 settings**: from the Windows driver of the tablet. They are not included;
  `ov2720-tables.py` writes the header from your own `ov2720.sys`.
- **Image settings** (noise, sharpness, black level, colour): from the `.prm` files
  that HP installs next to its drivers. Not included; `tuning.py` writes the header.
- **Power sequence** of the sensors: worked out from the Windows drivers of HP. The
  phones use other values. **Do not use this on another tablet without checking
  them: a wrong voltage can destroy a sensor.**
- **Firmware** `intel/shisp_css15.bin`: not included. The one tested is from the
  Android image of the same ZenFone (md5 `71717534659da9f08c9c72854a492be7`). The
  file of the Windows driver has another format and does not work here.
- The rest (`clv-*.c`) is new.

## Build

The kernel tree needs `MEDIA_SUPPORT=m`, `MEDIA_CAMERA_SUPPORT=y`,
`MEDIA_USB_SUPPORT=y` and `USB_VIDEO_CLASS=m`; the last one only because it brings
`videobuf2-vmalloc`.

```sh
./fetch.sh
./ov2720-tables.py /path/to/ov2720.sys > clv-ov2720.h
./tuning.py Preview_UserParameter_OV8830_*.prm Preview_UserParameter_OV2720_*.prm > clv-tuning.h
make -C /path/to/linux ARCH=i386 M=$PWD modules
```

## Things that took a while to find

- **CSI PHY** (message bus, port 9, register 3): the firmware leaves settle times of
  `0x1c`, and the front camera only gives receiver errors. Windows writes
  `0x0f0f7c03`.
- **Order to switch off**: stop the pipe while it still has buffers, because the SP
  does not see the stop command without them; reset SP and ISP; PHY off; and only then
  the power island. Cutting the island of a running ISP hangs it until a cold reset.
- **Black level** is 16 of 1023 in the four colours of both sensors, as HP says. An
  earlier version of this file gave the front sensor a different one for each colour:
  that was wrong, see the next point.
- **Statistics of a scaled picture**: the lower rows add 16 pixels per cell and not 256,
  and `awb_cnt` tells. Without looking at it they seem 16 times darker, and exposure,
  white balance and any measurement of the black level go wrong.
- **The CSS code keeps pointers** to the settings it is given. Put them on the stack and
  the picture turns into one flat colour a few frames later.
- **Lens of the front camera**: red falls to 57 % towards the corners. The correction was
  measured from the statistics of the ISP, not taken from HP, on one tablet.
- **Lens motor of the rear camera**: AD5823 at 0x0c. Take it back slowly before
  switching off.
- **Memory**: a 32-bit kernel has 120 MB of vmalloc space. The driver limits the buffers
  of the programs and reads the pictures page by page.
- `ov8830.sys` can also *write* the one-time memory of the sensor (0x3d80). This driver
  never does.

## Not done

- The flash (LM3554).
- Lens correction of the rear camera: it could not be measured without light.
- Interrupts: the events are polled from a thread while streaming.
- One camera at a time.
- Tested only indoors with little light. The focus finds a clear maximum, but nobody has
  looked at a well lit picture of the rear camera yet.
- Suspend while streaming has not been tested.

While the camera is on, the driver sets the "camera busy" bit of the P-Unit, as Intel's does, and the GPU drops to 200 MHz:
[`results/gpu-clock-2026-12-29.txt`](../../../results/gpu-clock-2026-12-29.txt).
