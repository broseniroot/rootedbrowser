/* ROOTED Module API v1 — Windows JScript / ES5. */
rootedNative.log("info", "Navigation notifier loaded");
rooted.ui.badge({ text: "ON" });

rooted.events.on("nav.completed", function (event) {
  rootedNative.log("info", "navigation completed: " + String(event.url || ""));
  rooted.ui.notify({
    title: "Страница загружена",
    text: String(event.url || "Страница готова")
  });
});

module.exports = { id: "example.hello", version: "1.0.0" };
