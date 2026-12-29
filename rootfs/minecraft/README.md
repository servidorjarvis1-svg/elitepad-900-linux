# Minecraft Java 1.8.9 on the tablet

It runs, slowly: 4 to 21 FPS in the world depending on the view
([`results/minecraft-2026-12-29.txt`](../../results/minecraft-2026-12-29.txt)). You need your own account with the game.

- A 32-bit Java 8, for example the Zulu JRE for Linux i686.
- [PortableMC](https://github.com/theorzr/portablemc), which has a 32-bit Linux build.
- `cursor.c`: without it the game closes when it opens its window, because this X server says the best cursor size is 0x0.

```sh
gcc -O2 -shared -fPIC cursor.c -o cursor.so -ldl
portablemc auth login
LD_PRELOAD=$PWD/cursor.so portablemc start 1.8.9 -a -u YOUR_NAME --jvm /path/to/java --jvm-arg=-Xmx768M
```

In the video settings: Fast graphics, render distance 4, no smooth lighting and no clouds. A smaller window helps too.
Turn the camera off while you play: with it on the GPU runs at 200 MHz
([`results/gpu-clock-2026-12-29.txt`](../../results/gpu-clock-2026-12-29.txt)).
