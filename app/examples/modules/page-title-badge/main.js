// Event payload is untrusted page data. textContent-style badge output is bounded by native code.
rooted.events.on("tabs.changed", function (payload) {
  var active = null;
  for (var i = 0; payload && payload.tabs && i < payload.tabs.length; i++)
    if (payload.tabs[i].id === payload.active) active = payload.tabs[i];
  var settings = rooted.settings.get().values || {};
  var maximum = Math.max(1, Math.min(999, Number(settings.max) || 99));
  var length = active && active.title ? active.title.length : 0;
  rooted.ui.badge({ text: String(Math.min(maximum, length)) });
  rooted.storage.set({ key: "last", value: { length: length, at: Date.now() } });
});
module.exports = { name: "page-title-badge" };
