# Cameras of the ElitePad 900 (ISP2300, CSS 1.5)

`clv-isp` drives the camera ISP of Clover Trail (`8086:08d0`) and both sensors, and
shows them as two normal V4L2 cameras:

| Device | Sensor | Link |
|---|---|---|
| Front Camera | OV2720, 2 MP | CSI-2, 1 lane |
| Rear Camera | OV8830, 8 MP | CSI-2, 4 lanes |

YUYV, NV12 and YUV420, from 320x240 to 1280x720. Tested on 7.3.4, i386.

## What comes from where

- **CSS code** (`css/`): Intel's own, GPL, published in the kernel of the ASUS
  ZenFone A500CG. It is not copied here: `fetch.sh` brings a fixed commit and applies
  `css.patch`, which only quiets messages and replaces `strncpy()`.
- **OV8830 settings**: from the driver Intel published for Clover Trail+ phones.
- **OV2720 settings**: from the Windows driver of the tablet. They are not included;
  `ov2720-tables.py` writes the header from your own `ov2720.sys`.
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
make -C /path/to/linux ARCH=i386 M=$PWD modules
```

## Things that took a while to find

- **CSI PHY** (message bus, port 9, register 3): the firmware leaves settle times of
  `0x1c`, and the front camera only gives receiver errors. Windows writes
  `0x0f0f7c03`.
- **Order to switch off**: stop the pipe while it still has buffers, because the SP
  does not see the stop command without them; reset SP and ISP; PHY off; and only then
  the power island. Cutting the island of a running ISP hangs it until a cold reset.
- **Black level** is 16 of 1023 in both sensors. Subtract more and all is black.

## Not done

- More than 1280x720: the preview pipe does not go further. It needs the video or the
  capture pipe.
- Autofocus of the rear camera, and the flash.
- Interrupts: the events are polled from a thread while streaming.
- One camera at a time.
- Colour and focus have not been judged with good light yet.
- Suspend while streaming has not been tested.
