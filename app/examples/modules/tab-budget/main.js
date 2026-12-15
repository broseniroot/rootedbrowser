"use strict";
// Use only the size of the tabs array; do not inspect or log tab details.
var lastBadge = null;

function updateBadge(snapshot) {
  if (!snapshot || Object.prototype.toString.call(snapshot.tabs) !== "[object Array]") return;
  var values = rooted.settings.get({}).values || {};
  var budget = values.budget;
  if (typeof budget !== "number" || !isFinite(budget)) budget = 6;
  budget = Math.max(1, Math.min(99, Math.floor(budget)));

  var count = snapshot.tabs.length;
  var badge = count + " / " + budget + (count > budget ? " (over)" : "");
  if (badge !== lastBadge) {
    rooted.ui.badge({ text: badge });
    lastBadge = badge;
  }
}

rooted.events.on("tabs.changed", updateBadge);
updateBadge(rooted.tabs.list({}));
