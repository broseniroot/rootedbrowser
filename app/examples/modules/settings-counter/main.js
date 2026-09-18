/* ROOTED Module API v1 — Windows JScript / ES5. */
var registration = rooted.settings.register({});
rootedNative.log("info", "settings registered: " + JSON.stringify(registration.values || {}));

function updateCounter(tabId) {
  var current = rooted.settings.get({}).values || {};
  if (current.enabled === false) {
    rooted.ui.badge({ text: "" });
    return;
  }

  var snapshot;
  try {
    snapshot = rooted.dom.snapshot({ tabId: tabId, limit: 18000, elementsLimit: 1, includeHTML: false });
  } catch (error) {
    rootedNative.log("info", "skipped non-HTTP tab " + tabId);
    rooted.ui.badge({ text: "" });
    return;
  }
  var text = String(snapshot.text || "");
  if (current.mode === "nonspace") text = text.replace(/\s/g, "");
  var count = text.length;
  rooted.storage.set({
    key: "lastCount",
    value: {
      count: count,
      url: String(snapshot.url || ""),
      accent: String(current.accent || "#B6E9C7")
    }
  });
  var minimum = Number(current.minimum || 1);
  var prefix = String(current.prefix || "");
  rooted.ui.badge({ text: count >= minimum ? (prefix + count).slice(0, 24) : "" });
  rootedNative.log("info", "counted " + count + " characters");
}

rooted.events.on("nav.completed", function (event) {
  if (event && event.tabId) updateCounter(event.tabId);
});

var tabs = rooted.tabs.list({});
if (tabs.active) updateCounter(tabs.active);

module.exports = { id: "example.settings-counter", version: "1.0.0" };
