# YouTube with the hardware video decoder

Chromium 150 on X11 can use the MSVDX decoder of the tablet, but only when all of this is true. If one is missing it goes
back to decoding on the CPU without saying so. Results: [`results/youtube-2026-12-29.txt`](../../results/youtube-2026-12-29.txt).

| Needed | Why | Here |
|---|---|---|
| `LIBVA_DRIVER_NAME=pvr` | libva doesn't find the driver by itself | `youtube.sh` |
| A VA driver that reports its largest surface | Chromium drops one that doesn't: "Empty codec maximum resolution" | `0001-va-report-surface-size.patch`, for `video/clovertrail` of [powervr_sgx](https://github.com/The1TrueJoe/powervr_sgx) |
| `AcceleratedVideoDecodeLinuxGL` and `AcceleratedVideoDecodeLinuxZeroCopyGL` | Without the second one Chromium wants the decoder to convert to RGB, and this one can't | `youtube.sh` |
| `--use-angle=gles-egl` | Over GLX the frames can't be imported | `youtube.sh` |
| GBM saying yes to NV12 | Mesa's GBM has no NV12 in its table, and Chromium asks. Importing it does work | `nv12.c` |
| H.264 | YouTube sends AV1 or VP9, which this decoder doesn't do | `extension/solo.js` |

`extension/ligero.css` also takes away the rounded corners of the player. They cost an extra pass on every frame: 18
instead of 24 pictures a second on the screen in the local test.

The mobile site loads in much less time and is made for touch, so that is the one the script opens.

```sh
gcc -O2 -shared -fPIC nv12.c -o nv12.so -ldl
```

To check that the decoder is used, look for `VaapiVideoDecoder` in the Media tab of the developer tools. `chrome://gpu`
says "Hardware accelerated" even when it isn't.

Don't turn vsync off to go faster (`--disable-gpu-vsync --disable-frame-rate-limit`): Chromium then counts 30 FPS and only 4
reach the screen.

Turn the camera off while you watch. With it on the GPU runs at 200 MHz instead of up to 533, and the same video goes from
24 to 19 FPS at 360p: [`results/gpu-clock-2026-12-29.txt`](../../results/gpu-clock-2026-12-29.txt).

The window manager must not be compositing (`xfwm4 --compositor=off`). With it on, Chromium finds no EGL config here ("No
suitable EGL configs found") and draws and decodes on the CPU.
