"use strict";
// Only design.scoped is required; the synchronous SDK works in Windows JScript.
// Native cleanup restores the user theme on disable, crash or host unload.
var overlay = rooted.design.scopedApply({
  scope: "newtab",
  selector: "body",
  css: {
    "background-color": "#0b1020",
    "color": "#e5e7eb"
  },
  vars: {
    "bg": "#0b1020",
    "surface": "#111827",
    "text": "#e5e7eb"
  }
});
// Optional manual revert; native cleanup does not rely on this callback.
module.exports.revert = function () {
  rooted.design.scopedRevert({overrideId: overlay.overrideId});
};
