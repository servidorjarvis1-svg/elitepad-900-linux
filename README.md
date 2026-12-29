# Linux on the HP ElitePad 900 G1 (Intel Atom Z2760 "Clover Trail")

Intel never shipped Linux support for Clover Trail (2012). This repository
collects what it took to run a **current** Linux on the HP ElitePad 900 G1 in
2026: kernel patches, kernel configs, the boot chain, a Debian 13 i386 root
filesystem, and the GPU stack for the PowerVR SGX545.

Everything here was tested on real hardware. Lab notes are in Spanish (`docs/`,
`research/`); scripts carry Spanish comments.

## Hardware status

| Part | Status | How |
|---|---|---|
| Boot (32-bit UEFI, no USB boot) | ✅ | Wubi's GRUB on the Windows partition → own kernel + initramfs (`boot/`) |
| Kernel | ✅ Linux 7.3.4 i386 | `kernel/7.x/` (6.12 patches kept in `kernel/6.12/`) |
| Root filesystem | ✅ Debian 13 (trixie) i386 | ext4 image inside `C:\ubuntu\disks\root.disk`, loop-mounted by the initramfs (`rootfs/`) |
| USB on the dock (EHCI, Ethernet, keyboard) | ✅ | patches 0001-0002 (ACPI IDs + `_DSM` post-reset to host mode) |
| GPIO `INT33B2`, I2C `INT33B1` | ✅ | patches 0004-0005 |
| Touchscreen (Atmel `ATML1000`, i2c-hid) | ✅ | |
| WiFi (Atheros AR6004, SDIO) | ✅ | patch 0006 (SDIO 1.8 V) + `firmware-atheros` |
| eMMC 8-bit bus | ✅ 1.4-1.9× faster | patch 0007, `sdhci_acpi.ctv_emmc=1` |
| Reboot | ✅ | patch 0003 (cold reset through the SCU IPC mailbox) |
| GPU PowerVR SGX545 (`8086:08cf`) | ✅ GLES 2.0 and ES 3.0 | Clover Trail is in upstream `dev` since [#17](https://github.com/The1TrueJoe/powervr_sgx/pull/17) (kernel) and [#18](https://github.com/The1TrueJoe/powervr_sgx/pull/18) (Mesa); ES 3.0 has been on by default there since [#64](https://github.com/The1TrueJoe/powervr_sgx/pull/64) (8 December), and our earlier series went in on 9 and 10 December. Our #332, #333, #337 and #341 were merged on 14 December. Upstream `dev` bf2805be alone (13 December) passes 41,913 of 42,864 in dEQP-GLES3 with nothing worse than b2e7c68c ([`results/es3-status-2026-12-14.txt`](results/es3-status-2026-12-14.txt)). The tablet runs upstream `dev` plus #332 and #333 as its system GL: dEQP-GLES3 mustpass **41,866 of 42,864 pass** (upstream `dev` alone: 41,830), dEQP-GLES2 **17,046 of 17,165**, nothing worse case by case (2026-12-12, [`results/es3-status-2026-12-12.txt`](results/es3-status-2026-12-12.txt), which also lists what is left by cause). On 14-15 December the four-change mustpass of tanda 3 measured **60,029 cases per side** with nothing worse: dEQP-GLES3 **42,191 pass** (Fail 449 -> 304, QualityWarning 245 -> 210) and dEQP-GLES2 17,054 pass unchanged ([`results/tanda3-2026-12-15.txt`](results/tanda3-2026-12-15.txt)). Tanda 4 on `dev` 37484283 with the new kernel module (15-16 December): dEQP-GLES3 **42,366 pass** (Fail 325 -> 225, QualityWarning 307 -> 114), GLES2 17,145 pass unchanged; one piece regresses two cases and is held back ([`results/tanda4-2026-12-16.txt`](results/tanda4-2026-12-16.txt)). **Current state (26 December):** the tablet runs Mesa from upstream `dev` abb31d2b plus [#827](https://github.com/The1TrueJoe/powervr_sgx/pull/827), which is still open, with the kernel module and microkernel of upstream b52d9449 and the local `highmem` option. dEQP-GLES3 has **no failures** (225 on 16 December), with 42,105 pass, 431 not supported and 324 quality warnings; GLES2 is unchanged at 17,145 pass and no failures ([`results/es3-status-2026-12-26-efo.txt`](results/es3-status-2026-12-26-efo.txt)). The pass count is lower because upstream stopped exposing `EXT_color_buffer_float` and turned two precision paths off by default ([`results/es3-status-2026-12-26.txt`](results/es3-status-2026-12-26.txt)) |
| GPU buffers in HIGHMEM | ✅ 1.4-1.7× faster, and lowmem stays free | patches 0008-0009 (`kernel/7.x/patches/lkml/`) + `powervr_sgx.highmem=1` |
| Desktop | ✅ Xfce on X11, glamor on the SGX545 | `rootfs/desktop/` |
| Accelerated browser | ✅ Chromium 150 on ES 3.0, no override | `chrome://gpu`: ANGLE on `PowerVR SGX545 … OpenGL ES 3.0`, compositing, raster and WebGL/WebGL2 in hardware. CSS 14.1 FPS (software 8.5), WebGL2 13.4 (software: none); the heavy-page scroll test gives 0.9 FPS because of its 3000 simultaneous CSS animations, not the GPU; a plain list of 3000 rows scrolls at 39 FPS with CPU raster and GPU compositing, now the default here (GPU raster 30, software 17; [`results/chromium-scroll-2026-12-26.txt`](results/chromium-scroll-2026-12-26.txt)); canvas 2D faster in software (21.9 vs 12.4). Measured again on 29 December next to Firefox ESR 153, with video: Chromium scrolls a page of cards at 38 FPS and shows 25 FPS of a 720p30 video; Firefox 30 and 8, and it is slower with its GPU compositor forced on ([`results/browsers-video-2026-12-29.txt`](results/browsers-video-2026-12-29.txt)). WebKitGTK (luakit, surf) still works ([`results/browsers-2026-12-13.txt`](results/browsers-2026-12-13.txt), [`docs/chromium-gles3-gap.md`](docs/chromium-gles3-gap.md)) |
| Video decoder (MSVDX) | ✅ H.264 through VA-API | upstream `msvdx.ko` and VA driver, plus our fixes of 29 December, still open: [#853](https://github.com/The1TrueJoe/powervr_sgx/pull/853), [#854](https://github.com/The1TrueJoe/powervr_sgx/pull/854), [#855](https://github.com/The1TrueJoe/powervr_sgx/pull/855), [#856](https://github.com/The1TrueJoe/powervr_sgx/pull/856). 40 of 40 test videos match software decoding ([`results/browsers-video-2026-12-29.txt`](results/browsers-video-2026-12-29.txt)) |
| YouTube | 🟡 360p at 24 of 25 FPS, 720p at 23, with the hardware decoder and the camera off | Chromium with a set of flags, a small shim and a patched VA driver; about 7 FPS at 720p on the CPU. The camera slows the GPU down to 200 MHz: [`results/gpu-clock-2026-12-29.txt`](results/gpu-clock-2026-12-29.txt), [`rootfs/youtube/`](rootfs/youtube/), [`results/youtube-2026-12-29.txt`](results/youtube-2026-12-29.txt) |
| Games | 🟡 Minecraft Java 1.8.9 plays, slowly | 4 to 21 FPS in the world, limited by the GPU; [`rootfs/minecraft/`](rootfs/minecraft/), [`results/minecraft-2026-12-29.txt`](results/minecraft-2026-12-29.txt) |
| Audio (Realtek RT5640 + Intel SST DSP) | ✅ speakers and microphone, 27 December 2026 | patch 0011: ALSA card on the DSP of the SoC, playback and capture at the same time. Desktop, browser and voice recording ([`results/audio-driver-2026-12-27.txt`](results/audio-driver-2026-12-27.txt)); loads at boot. Needs the DSP firmware of the Windows driver of the device, not included. On our unit one of the two microphones only gives noise (`one_mic=2`). Headphones not tried |
| Cameras (OV8830 / OV2720 via ISP2300) | ✅ both, up to 1080p; 8 MP on the rear | Own V4L2 driver on top of the CSS 1.5 code that Intel published: [`kernel/7.x/camera/`](kernel/7.x/camera/), results in [`results/camera-video-2026-12-27.txt`](results/camera-video-2026-12-27.txt). Automatic exposure, white balance and focus; works in Chromium. Only tested with little light. The firmware is not included |
| Sensors (ST hub `SMO91D0`: accelerometer, gyroscope, compass, ambient light) | ✅ they read, 27 December 2026 | mainline `hid-sensor-*`, [`sensors-buttons.config`](kernel/7.x/config/sensors-buttons.config), [`results/sensors-buttons-2026-12-27.txt`](results/sensors-buttons-2026-12-27.txt) |
| Buttons (power, Windows, volume, rotation lock) | 🟡 detected; the volume buttons only answer at power on | mainline `soc_button_array`, `rootfs/buttons/`; [`results/backlight-buttons-2026-12-27.txt`](results/backlight-buttons-2026-12-27.txt) |
| Backlight | ❌ | DSI commands to the panel, found but they do not get through yet; [`results/backlight-buttons-2026-12-27.txt`](results/backlight-buttons-2026-12-27.txt) |
| Bluetooth (AR3002 on the HSU UART) | ✅ scans and pairs with a phone, 27 December 2026 | own UART glue [`kernel/7.x/uart/`](kernel/7.x/uart/) + [`rootfs/bluetooth/`](rootfs/bluetooth/) at 3686400 baud, the rate [found on the Dell Venue 8 Pro](https://github.com/ramonvanraaij/dell-venue-8-pro); [`results/bluetooth-2026-12-27.txt`](results/bluetooth-2026-12-27.txt) |
| NFC (NXP PN544) | ✅ reads cards, 27 December 2026 | mainline `pn544_i2c` + patch 0012, `rootfs/nfc/`; [`results/nfc-2026-12-27.txt`](results/nfc-2026-12-27.txt) |
| 3G modem (HP hs3120, Huawei MU733) | 🟡 answers and hears the network, no SIM tried | mainline `cdc_mbim` + `option`, [`modem.config`](kernel/7.x/config/modem.config), `rootfs/modem/`; [`results/modem-gps-2026-12-27.txt`](results/modem-gps-2026-12-27.txt) |
| GPS (BCM4751) | 🟡 receiver runs, no position yet (only tried indoors) | free receiver from the Galaxy Note 10.1, [`rootfs/gps/`](rootfs/gps/); [`results/gps-bluetooth-2026-12-27.txt`](results/gps-bluetooth-2026-12-27.txt) |
| Camera flash (LM3554) | ❌ | no driver loaded |
| RTC | ❌ | no `/dev/rtc`; time comes from NTP |
| Suspend / lid / deep C-states | ❌ | needs `idle=poll`; s2idle never resumes, with or without the GPU driver (`results/s2idle-*.txt`); lid handling disabled |

### GPU driver upstream

Five of ours are open as of 29 December: [#827](https://github.com/The1TrueJoe/powervr_sgx/pull/827), wrong vertices when a matrix
multiplication starts at some words of the program, and the four video decoder fixes in the table above. By theme:

- Bring-up: kernel module [#17](https://github.com/The1TrueJoe/powervr_sgx/pull/17), Mesa side [#18](https://github.com/The1TrueJoe/powervr_sgx/pull/18).
- ES 3.0 compiler and limits: [#19](https://github.com/The1TrueJoe/powervr_sgx/pull/19) integer offsets for indirect uniform loads, [#20](https://github.com/The1TrueJoe/powervr_sgx/pull/20) `gl_VertexID`, [#160](https://github.com/The1TrueJoe/powervr_sgx/pull/160) the 224 fragment uniform vectors, [#164](https://github.com/The1TrueJoe/powervr_sgx/pull/164) native integers in a 16-bit fragment program, [#217](https://github.com/The1TrueJoe/powervr_sgx/pull/217) `mul_high` in NIR, [#304](https://github.com/The1TrueJoe/powervr_sgx/pull/304) a lowp or mediump integer varying in one exact F32 dword, [#366](https://github.com/The1TrueJoe/powervr_sgx/pull/366) flat highp integer varyings, [#369](https://github.com/The1TrueJoe/powervr_sgx/pull/369) floor/trunc without NaN (both merged by 15 December).
- Vertex texture fetch: [#21](https://github.com/The1TrueJoe/powervr_sgx/pull/21).
- Formats and sRGB: [#23](https://github.com/The1TrueJoe/powervr_sgx/pull/23) LINEAR only for 8-bit RGBA/BGRA, [#30](https://github.com/The1TrueJoe/powervr_sgx/pull/30) imported 8- and 16-bit dma-buf planes, [#31](https://github.com/The1TrueJoe/powervr_sgx/pull/31) sRGB render targets, [#33](https://github.com/The1TrueJoe/powervr_sgx/pull/33) an imported plane's CPU maps start at its offset, [#44](https://github.com/The1TrueJoe/powervr_sgx/pull/44) the formats ES 3.0 asks for, [#239](https://github.com/The1TrueJoe/powervr_sgx/pull/239) 2D array mip levels and the F32 planes of a 2D array and a volume, [#261](https://github.com/The1TrueJoe/powervr_sgx/pull/261) sRGB LINEAR taps in the shader, [#288](https://github.com/The1TrueJoe/powervr_sgx/pull/288) the 16-bit formats EAC decompresses to, [#293](https://github.com/The1TrueJoe/powervr_sgx/pull/293) RGB565 as a PBE 3 render target.
- Texture arrays, cubes and volumes: [#34](https://github.com/The1TrueJoe/powervr_sgx/pull/34) `glGenerateMipmap` on a volume, [#35](https://github.com/The1TrueJoe/powervr_sgx/pull/35) a dependent mipmapped sample's LOD from `fdsx`/`fdsy`, [#45](https://github.com/The1TrueJoe/powervr_sgx/pull/45) mipmapped cube maps, [#59](https://github.com/The1TrueJoe/powervr_sgx/pull/59) `textureProj` and RGTC, [#60](https://github.com/The1TrueJoe/powervr_sgx/pull/60) a 2D sample on a cube's state, [#61](https://github.com/The1TrueJoe/powervr_sgx/pull/61) and [#161](https://github.com/The1TrueJoe/powervr_sgx/pull/161) 2D texture arrays, [#291](https://github.com/The1TrueJoe/powervr_sgx/pull/291) a mipmapped depth texture on a twiddled chain, arrays included, [#367](https://github.com/The1TrueJoe/powervr_sgx/pull/367) POT depth cubes and [#372](https://github.com/The1TrueJoe/powervr_sgx/pull/372) an NPOT cube atlas of word and depth formats (both merged by 15 December).
- Sampling, filtering and multisample: [#215](https://github.com/The1TrueJoe/powervr_sgx/pull/215) a planar texture's LINEAR filter taking the LOD the shader works out, [#204](https://github.com/The1TrueJoe/powervr_sgx/pull/204) sample coverage, [#207](https://github.com/The1TrueJoe/powervr_sgx/pull/207) `GL_EXT_multisampled_render_to_texture`, [#292](https://github.com/The1TrueJoe/powervr_sgx/pull/292) a shadow sample's compare in the sampler, [#295](https://github.com/The1TrueJoe/powervr_sgx/pull/295) texels feeding derivatives on helper instances.
- Transform feedback: [#290](https://github.com/The1TrueJoe/powervr_sgx/pull/290) a separate buffer holding a matrix or 32 components.
- Occlusion queries: [#165](https://github.com/The1TrueJoe/powervr_sgx/pull/165), in the ISP's visibility counters.
- Video decode: [#162](https://github.com/The1TrueJoe/powervr_sgx/pull/162), `msvdx.ko` and the `psb_video` port.
- Fixes and driver hygiene: [#22](https://github.com/The1TrueJoe/powervr_sgx/pull/22), [#24](https://github.com/The1TrueJoe/powervr_sgx/pull/24), [#196](https://github.com/The1TrueJoe/powervr_sgx/pull/196), [#197](https://github.com/The1TrueJoe/powervr_sgx/pull/197), [#198](https://github.com/The1TrueJoe/powervr_sgx/pull/198), [#199](https://github.com/The1TrueJoe/powervr_sgx/pull/199), [#200](https://github.com/The1TrueJoe/powervr_sgx/pull/200) the polygon offset's units, [#201](https://github.com/The1TrueJoe/powervr_sgx/pull/201) a combined depth/stencil renderbuffer, [#202](https://github.com/The1TrueJoe/powervr_sgx/pull/202), [#203](https://github.com/The1TrueJoe/powervr_sgx/pull/203), [#205](https://github.com/The1TrueJoe/powervr_sgx/pull/205), [#206](https://github.com/The1TrueJoe/powervr_sgx/pull/206), [#208](https://github.com/The1TrueJoe/powervr_sgx/pull/208), [#216](https://github.com/The1TrueJoe/powervr_sgx/pull/216), [#274](https://github.com/The1TrueJoe/powervr_sgx/pull/274) the context's scissor restored after a GPU blit, [#370](https://github.com/The1TrueJoe/powervr_sgx/pull/370) depth/stencil pairs in an ES 3.0 context (merged by 15 December).

ES 3.0 on by default came from Joe's [#64](https://github.com/The1TrueJoe/powervr_sgx/pull/64), merged on 8 December; plain `dev` needs no override for it now. [#261](https://github.com/The1TrueJoe/powervr_sgx/pull/261), [#288](https://github.com/The1TrueJoe/powervr_sgx/pull/288), [#290](https://github.com/The1TrueJoe/powervr_sgx/pull/290), [#291](https://github.com/The1TrueJoe/powervr_sgx/pull/291), [#292](https://github.com/The1TrueJoe/powervr_sgx/pull/292), [#293](https://github.com/The1TrueJoe/powervr_sgx/pull/293), [#295](https://github.com/The1TrueJoe/powervr_sgx/pull/295) and [#304](https://github.com/The1TrueJoe/powervr_sgx/pull/304) followed into `dev` on 9 and 10 December, so nothing of ours was waiting there then; #366, #367, #369, #370 and #372 entered it by 15 December. Merged after that: [#384](https://github.com/The1TrueJoe/powervr_sgx/pull/384) F32 depth-cube shadow references, [#385](https://github.com/The1TrueJoe/powervr_sgx/pull/385) a 2D PCF shadow boundary, [#386](https://github.com/The1TrueJoe/powervr_sgx/pull/386) colour render to a 3D texture layer, [#387](https://github.com/The1TrueJoe/powervr_sgx/pull/387) `exp2` near one and [#404](https://github.com/The1TrueJoe/powervr_sgx/pull/404) sRGB R8/RG8 filtering from the decoded copy. [#238](https://github.com/The1TrueJoe/powervr_sgx/pull/238) was closed after Joe took its sRGB R8/RG8 part as [#253](https://github.com/The1TrueJoe/powervr_sgx/pull/253) and covered the other formats himself. The native 2× MSAA path below is the one thing we have measured and not sent: no case gains from it yet.

### Measured

- GPU: `kmscube` OK, `glmark2-es2-drm` score 82 (build 87, texture 112, phong 60),
  Xorg glamor + `glxgears` ~37 FPS, `mpv` YouTube 480p30 over DRM: 1 dropped frame in 45 s, 28 % CPU.
- GPU, upstream `dev` + the Clover Trail PRs + HIGHMEM buffers: `glxgears` 37 → 62 FPS,
  `mpv` 720p30 in X11 52 → 2 dropped frames per 30 s (2 on DRM), `glmark2-es2-drm`
  69 (2 scenes unsupported, was 8), uAPI 50/50, frame 100/100, blit and hang tests
  all right, 0 GPU page faults, 0 kernel oops. `luakit`: CSS 61.8, canvas 13.7,
  WebGL 14.2 FPS (was 8). All runs: `results/bench-2026-11-16.txt`; the scripts are
  in `gpu/bench/` (`sgx-try.sh` loads a driver build without installing it).
- The ES 3.0 work, November (`results/es3-srgb-formats-arrays-2026-11-17.txt`,
  `results/es3-xfb-2026-11-18.txt`): sRGB probes 13/13, `sgx_es3fmt` all pass,
  `sgx_texarray` 23/23, compiler gtest 77/77; test H4 on hardware (a vertex program's
  `st` to memory: 60/60 vertices exact) and transform feedback on top of it, probe
  `sgx_xfb` all pass, dEQP-GLES2 shaders identical. Those branches needed
  `SGX_DEBUG=glsl130,ubo,xfb` for ES 3.0; that is history. #64 merged on
  8 December and plain `dev` now reports ES 3.0 with no override.
- ES 3.0 conformance (2026-12-05, `results/es3-status-2026-12-07.txt`): dEQP-GLES3
  mustpass, 42,584 of the 42,864 cases, **38,414 pass** against 38,028 for `dev` + #64
  alone (fail 2,969 → 2,598, not supported 1,423, quality warnings 145); 397 cases
  move to pass and 11 the other way — six are #208's ES 2.0 rule, fixed after the run,
  one an RGB10_A2 cube that stops being colour-renderable, four flaky.
  dEQP-GLES2 full mustpass: **17,094 of 17,165**, no pass→fail (16,657 before).
- Multisample: `GL_MAX_SAMPLES = 4`; the Windows KMD admits only 1×, 2×1 and 2×2,
  so 8× does not exist on this GPU. A local native 2× path (uAPI, KMD, winsys and
  Mesa) was measured on 2026-12-08 against `dev`: `fbo.msaa` 70 cases unchanged
  (34 pass, 36 not supported), `completeness.samples` one pass becomes a quality
  warning, GLES2 `fbo` 709 unchanged. No case gains from it yet, so it is not
  proposed upstream.
- ES 3.0 conformance, the whole series (2026-12-09): dEQP-GLES3 mustpass, 42,864
  cases, **41,750 pass** against **40,834** on the tree the series sits on (fail
  1,472 → 725, not supported 402 → 137, quality warnings 152 → 248, compatibility
  4 → 4). 1,020 cases change between the two sides: 655 fail→pass (380 of them
  `texture.wrap`, the ASTC/EAC/ETC2/sRGB modes), 265 not-supported→pass (almost
  all transform feedback), 96 fail→quality-warning (the linear shadow compares)
  and four pass→fail: three came from an earlier version of the integer
  varying change and are fixed in what went upstream as #304, and the fourth
  fails on the base too.
  dEQP-GLES2 full mustpass: **17,005 of 17,165**, identical case for case on both
  sides. Totals, groups and the four pass→fail cases:
  [`results/es3-status-2026-12-09.txt`](results/es3-status-2026-12-09.txt); the
  8 December run of the integration as it stood then (40,987) is in
  [`results/es3-status-2026-12-08.txt`](results/es3-status-2026-12-08.txt).
- Upstream `dev` (b2e7c68c) plus the two open PRs #332 and #333, 2026-12-12: dEQP-GLES3
  **41,866 of 42,864** against 41,830 on `dev` alone (24 fail→pass from #332, 12
  not-supported→pass from #333, nothing worse), dEQP-GLES2 17,046 unchanged. The 969
  GLES3 cases still not passing are grouped by cause in
  [`results/es3-status-2026-12-12.txt`](results/es3-status-2026-12-12.txt).
- Chromium 150 on that stack, 2026-12-13, no override: CSS 14.1 FPS, WebGL2 13.4
  ([`results/browsers-2026-12-13.txt`](results/browsers-2026-12-13.txt)).
- NPOT cube filtering, [#337](https://github.com/The1TrueJoe/powervr_sgx/pull/337) (merged 14 December), 2026-12-13: the
  last eight dEQP-GLES2 failures (`texture.filtering.cube.{nearest_linear,linear_nearest}_clamp_*_npot`) go
  Fail → Pass; full mustpass against `dev` b2e7c68c, 60,029 cases, nothing worse. With it dEQP-GLES2 has
  0 Fail (17,054 of 17,165 pass; the rest are unsupported combinations and three quality warnings).
- 3D float textures with a texel offset and a mip chain, [#341](https://github.com/The1TrueJoe/powervr_sgx/pull/341) (merged 14 December),
  2026-12-13: `texture{grad,projgrad}offset.sampler3d_float_{fragment,vertex}` Fail → Pass; full mustpass against
  `dev` b2e7c68c, nothing worse.
- Upstream `dev` bf2805be, 2026-12-14: dEQP-GLES3 **41,913 of 42,864** (83 fail→pass over b2e7c68c from Joe's
  own work, nothing worse on the SGX545), GLES2 unchanged
  ([`results/es3-status-2026-12-14.txt`](results/es3-status-2026-12-14.txt)). #332, #333, #337 and #341 merged the same day.
- Flat highp integer varyings, [#366](https://github.com/The1TrueJoe/powervr_sgx/pull/366) (merged by 15 December), 2026-12-14: full mustpass
  against b2e7c68c 21 gained (17 not-supported→pass, 4 fail→pass), nothing worse; re-measured on `dev` 5e6ae266:
  `transform_feedback` 20 not-supported→pass and 3 fail→pass, nothing worse.
- Four more changes measured together on `dev` bf2805be, 2026-12-14: dEQP-GLES3 **42,038 of 42,864** (Fail 530 → 349),
  dEQP-GLES2 17,137 of 17,165; 121 fail→pass, 62 fail→quality-warning, 91 not-supported→pass, nothing worse
  ([`results/tanda2-2026-12-14.txt`](results/tanda2-2026-12-14.txt)). Depth cubes are
  [#367](https://github.com/The1TrueJoe/powervr_sgx/pull/367), floor/trunc [#369](https://github.com/The1TrueJoe/powervr_sgx/pull/369) and the depth/stencil pair [#370](https://github.com/The1TrueJoe/powervr_sgx/pull/370) and the NPOT cube atlas [#372](https://github.com/The1TrueJoe/powervr_sgx/pull/372) (all merged by 15 December).
- Tanda 3, 2026-12-14/15: full mustpass of the branch carrying #367's depth cubes and the four pieces now in open PRs #384-#387, against `dev` 0122b243, **60,029 cases per side**, nothing worse. dEQP-GLES3 Pass **42,011 -> 42,191** (Fail 449 -> 304, QualityWarning 245 -> 210); dEQP-GLES2 17,054 Pass on both sides. 56 fail->pass, 90 fail->quality-warning, 124 quality-warning->pass; attributed to #367 depth cubes (14 + 62), F32 depth-cube shadow references (84), 2D PCF shadow boundary (40), colour render to a 3D layer (35) and exp2 near one (6 + 28). Two remaining cases were repeated five times per side and are run-to-run variation ([`results/tanda3-2026-12-15.txt`](results/tanda3-2026-12-15.txt)).
- Tanda 4, 2026-12-15/16: base `dev` 37484283 with the kernel module rebuilt from it (includes #376), against the same plus #384-#387 and three new pieces, **60,029 cases per side**. dEQP-GLES3 Pass **42,073 -> 42,366** (Fail 325 -> 225, QualityWarning 307 -> 114); dEQP-GLES2 17,145 Pass on both sides. 2D shadow sampling now passes 288 of 288 with #385 plus a mipmap follow-up that waits for #385. sRGB R8/RG8 filtering went out as #404 (8 fail->pass). The float 3D / 2D-array piece gains 23 but fails two `texture.units.*.only_3d` cases 5/5, so it is held back ([`results/tanda4-2026-12-16.txt`](results/tanda4-2026-12-16.txt)).
- simpledrm vblank (former patch 0010): **withdrawn**. The "~1 FPS with vsync" was a measurement error: Xorg deliberately drops to 1 Hz while the panel is blanked by DPMS. A/B with the display forced on: `glxgears` with vsync ~60 FPS without the patch, 25-29 FPS with it. Kept for reference in `kernel/7.x/withdrawn/`.
- Browser (WebKitGTK, 1280×740): CSS animation 57.7 FPS; canvas and WebGL ~7 FPS (still CPU copies).
- eMMC: 23 MB/s → 32-44 MB/s raw with the 8-bit bus. Boot to desktop ~19 s.

### Why the kernel needs patches 0008-0009

A 32-bit kernel without PAE has no `ZONE_DMA32`, so a 32-bit GPU MMU that can
reach every page below 4 GiB ends up keeping all its buffers in ~830 MB of
lowmem: a browser takes `LowFree` from 483 MB to 7 MB and the kernel starts
killing processes. Moving them to HIGHMEM hits two kernel bugs instead — CPA
oopses on a HIGHMEM page in a page array, and PAT never records its memory
type, so the write-combined user mapping silently becomes write-back and the
GPU reads stale memory (continuous GPU page faults, device resets). Both
patches are in `kernel/7.x/patches/lkml/` ready to send upstream, and the
driver's `highmem` parameter is off by default for kernels without them. The
oops and the fault storm they fix: `results/oops-cpa-highmem.txt`,
`results/gpu-faults-pat-missing.txt`.

## Layout

```
kernel/7.x/       patches against 7.3.4, config script and the full .config used
kernel/6.12/      the original 6.12 patch set
boot/             GRUB entry, initramfs (busybox + dropbear) init/shutdown, test cycle;
                  initramfs-generic/: small one that mounts root= (tested in QEMU only)
rootfs/           mmdebstrap build + customisation, X11/lightdm/Xfce configs
gpu/              loader and uAPI test build for powervr_sgx
tools/sgx-ident/  read-only SGX core identification (freestanding i386)
tools/gpu-clock.py  the graphics clock that the P-Unit reports
research/         audio DSP bring-up and DMA probes, camera sensors, GPIO inventory, GPU and camera plans
results/          benchmark runs and the kernel/GPU logs behind the fixes
docs/             lab notes: ACPI/DSDT, audio, boot, performance, desktop
```

## Building (short version)

1. Kernel: download Linux 7.3.4, apply `kernel/7.x/patches/*`, run
   `kernel/7.x/config-elitepad-7.x.sh <tree>`, `make ARCH=i386 bzImage modules`.
2. GPU: build `drm/powervr_sgx` and Mesa (`mesa/build.sh i386-x11`) from upstream
   `dev` — Clover Trail is in it since #17, ES 3.0 is on by default since #64,
   and our whole series has been in `dev` since 9-10 December, with no
   `SGX_DEBUG` override. Load the module with `highmem=1` on a kernel
   that has patches 0008-0009.
3. initramfs: `boot/initramfs/build-initramfs.sh` (needs i386 busybox-static and
   dropbear unpacked from Debian `.deb`s; set `SSH_PUBKEY`). To boot a normal ext4
   partition instead, `boot/initramfs-generic/build-initramfs.sh` (no Windows, no
   SSH; tested in QEMU, not yet on a tablet).
4. Root fs: `rootfs/build-rootfs.sh` then `rootfs/customize.sh`, then
   `mkfs.ext4 -d rootfs root.disk 8G` and copy it to `C:\ubuntu\disks\`.
5. Boot: add `boot/grub-entry.cfg` to `C:\ubuntu\install\boot\grub\grub.cfg`.
   The initramfs switches to Debian only when `C:\ubuntu\friday-dev\boot-debian`
   exists (one-shot marker), otherwise it stays in the busybox + SSH environment.

Paths in the scripts assume `$HOME/elitepad-dev` and `$HOME/src/powervr_sgx`.

## Not included

Windows drivers, firmware blobs from Windows (`realtek_fw_sst.bin`, ISP firmware)
and ACPI table dumps are not redistributed. Extract them from your own device.

## Credits

- GPU driver, microkernel and Mesa driver: [The1TrueJoe/powervr_sgx](https://github.com/The1TrueJoe/powervr_sgx).
- Clover Trail+ Android kernels (e.g. Lenovo K900 `redhookbay`) as reference for GPIO, I2C, SDIO and SST.

## License

Scripts and docs: MIT (`LICENSE`). Kernel patches: GPL-2.0, like the Linux kernel.
