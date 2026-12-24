// WEB_PRE.JS: runs first on the page and in each of the game's threads
// (tools/web_build.py --pre-js). An error on one of the threads reaches the
// page with its stack (the functions' names: --profiling-funcs), for the log.
if (typeof WorkerGlobalScope != 'undefined' && self instanceof WorkerGlobalScope) {
  self.addEventListener('error', (event) => {
    var error = event.error;
    var text = (error && error.stack) ? String(error.stack) : String(event.message);
    console.error('halo worker: ' + text);
  });
  self.addEventListener('unhandledrejection', (event) => {
    var reason = event.reason;
    console.error('halo worker: ' + ((reason && reason.stack) ? reason.stack : String(reason)));
  });
  // the browser's time of the frame being drawn, and when its callback began
  // (web_library.js's web_js_frame_time and web_js_frame_work)
  var browserFrame = self.requestAnimationFrame;
  if (browserFrame) self.requestAnimationFrame = (callback) => browserFrame.call(self, (time) => {
    self.haloFrameTime = time;
    self.haloFrameBegan = performance.now();
    callback(time);
  });
  // a laptop with two GPUs draws the game with the faster one
  if (self.OffscreenCanvas) {
    var getContext = OffscreenCanvas.prototype.getContext;
    OffscreenCanvas.prototype.getContext = function (type, attributes) {
      if (type == 'webgl2') attributes = Object.assign({}, attributes, { powerPreference: 'high-performance' });
      return getContext.call(this, type, attributes);
    };
  }
}
