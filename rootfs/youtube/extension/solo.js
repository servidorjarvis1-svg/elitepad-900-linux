// Make the page ask for H.264 at up to 30 fps, the only thing the decoder of this tablet does (no AV1, VP9 or VP8).
(() => {
  const no = t => /av01|vp0?9|vp8|webm.*video|video\/webm/i.test(String(t)) || +((/framerate=(\d+)/.exec(t) || [])[1] || 0) > 30;
  const its = MediaSource.isTypeSupported.bind(MediaSource);
  MediaSource.isTypeSupported = t => !no(t) && its(t);
  const cpt = HTMLMediaElement.prototype.canPlayType;
  HTMLMediaElement.prototype.canPlayType = function (t) { return no(t) ? '' : cpt.call(this, t); };
  const mc = navigator.mediaCapabilities, di = mc && mc.decodingInfo.bind(mc);
  if (di) mc.decodingInfo = c => c.video && no(c.video.contentType)
    ? Promise.resolve({ supported: false, smooth: false, powerEfficient: false }) : di(c);
})();
