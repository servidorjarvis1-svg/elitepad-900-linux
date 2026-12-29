#!/bin/sh
# youtube [url]: YouTube in Chromium with the hardware video decoder of the tablet.
# DIR holds extension/ and nv12.so; VA is a folder with the patched pvr_drv_video.so, empty for the installed one.
DIR=${DIR:-/usr/local/lib/youtube-sgx}
VA=${VA-/usr/local/lib/youtube-sgx/va}
url=${1:-"https://m.youtube.com/?app=m&persist_app=1"}

export LIBVA_DRIVER_NAME=pvr LD_PRELOAD="$DIR/nv12.so"
[ -n "$VA" ] && export LIBVA_DRIVERS_PATH="$VA"
exec chromium \
	--enable-features=AcceleratedVideoDecodeLinuxGL,AcceleratedVideoDecodeLinuxZeroCopyGL,VaapiIgnoreDriverChecks \
	--ignore-gpu-blocklist --use-gl=angle --use-angle=gles-egl \
	--disable-features=DisableLoadExtensionCommandLineSwitch \
	--load-extension="$DIR/extension" "$url"
