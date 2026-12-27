# Front camera on the network

[go2rtc](https://github.com/AlexxIT/go2rtc) (`go2rtc_linux_i386`, tested with 1.11.0)
serves the front camera as MJPEG, 1280x720 at 10 fps, for Frigate or any other program.

- The camera opens when somebody asks for the picture and loses its power when the last
  one leaves. Checked on the ISP: the power island is off.
- It costs half a core of the Atom. H.264 is not possible here (7 fps).
- This kernel has no firewall, so everything asks for a password and only
  `/api/stream.mjpeg` exists; the rest of the API answers 404.
- While it streams, no other program of the tablet can use that camera.

Install `go2rtc` and `front-camera` in `/usr/local/bin`, `go2rtc.yaml` in
`/etc/camera-stream/`, the unit in `/etc/systemd/system/`, and write
`KEY=<long random text>` to `/etc/camera-stream/key.env` with mode 600.

In the go2rtc section of Frigate:

```yaml
streams:
  tablet:
    - ffmpeg:http://frigate:{FRIGATE_TABLET_KEY}@TABLET:1984/api/stream.mjpeg?src=front#input=tablet#video=h264#raw=-r 10 -g 20 -crf 21 -vf fps=10,atadenoise=0a=0.02:0b=0.04:1a=0.08:1b=0.16:2a=0.08:2b=0.16:s=5,unsharp=5:5:0.3:3:3:0
ffmpeg:
  tablet: -hide_banner -use_wallclock_as_timestamps 1 -fflags nobuffer -flags low_delay -i {input}
```

The stream has no times of its own; without the wall clock ffmpeg takes it for 25 fps,
and without `fps=10` it repeats frames.

## Against a strong light behind

`enhance.py` (Python, OpenCV) runs on the server, not on the tablet, and gives raw I420
to an ffmpeg that makes the H.264: `enhance.py directo URL | ffmpeg -f rawvideo ...`.
Comments inside are in Spanish. In order:

1. Joins frames where nothing moves. Movement is looked for in the brightness only and
   in big blocks: the noise of colour of this sensor looks like movement.
2. Takes away the veil that the lamps leave: the darkest thing around each point.
3. Opens the middle tones by the brightness around, less where it has just moved.
4. Cleans the colour at one quarter of the size and takes away the local tint, but only
   where it is cold, green or cyan: it comes from the screens in front, and wood stays warm.

5. Looks once a second for a face (YuNet, from the OpenCV zoo, with OpenCV 4) and balances
   the colour there so that skin looks like skin: the camera balances for the lamps behind,
   and who sits in front has other light. It only finds where; it does not recognise anyone.

The colour of the JPEG is BT.601. Label the H.264 with it (`setparams=range=tv:colorspace=smpte170m`)
or browsers take 720p for BT.709 and move the colours. Do not convert: Frigate assumes 601.

About 80 ms per frame with three threads of a busy server CPU: 9 of the 10 fps arrive.
