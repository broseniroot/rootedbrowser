/* Test helper: makes Playwright's Chromium (which has H.264/AAC) answer like
 * official CEF 144 (no H.264/AAC) on the main thread AND inside dedicated
 * workers. Evaluated before codec-shim.js, so the shim wraps these answers
 * the way it wraps the real CEF ones. Used by codec_shim_browser.mjs and
 * codec_twitch_live.mjs. */
(function () {
  function deny() {
    var re = /avc1|avc3|mp4a|hvc1|hev1/i;
    var MS = self.MediaSource;
    [MS, self.ManagedMediaSource].forEach(function (C) {
      if (typeof C !== 'function') return;
      var real = C.isTypeSupported;
      C.isTypeSupported = function isTypeSupported(t) { return re.test(String(t)) ? false : real.call(this, t); };
    });
    var MC = self.MediaCapabilities;
    if (MC && MC.prototype && MC.prototype.decodingInfo) {
      var info = MC.prototype.decodingInfo;
      MC.prototype.decodingInfo = function decodingInfo(c) {
        var types = [c && c.video && c.video.contentType, c && c.audio && c.audio.contentType].filter(Boolean);
        if (types.some(function (t) { return re.test(t); })) return Promise.resolve({supported: false, smooth: false, powerEfficient: false, keySystemAccess: null, configuration: c});
        return info.apply(this, arguments);
      };
    }
  }
  deny();
  var W = self.Worker;
  if (typeof W !== 'function') return;
  var source = '(' + deny.toString() + ')();\n';
  self.Worker = function Worker(url, options) {
    var abs = new URL(String(url), location.href).href;
    var module = options && options.type === 'module';
    var body = source + (module ? 'await import(' + JSON.stringify(abs) + ');' : 'importScripts(' + JSON.stringify(abs) + ');');
    return new W(URL.createObjectURL(new Blob([body], {type: 'text/javascript'})), options);
  };
  self.Worker.prototype = W.prototype;
})();
