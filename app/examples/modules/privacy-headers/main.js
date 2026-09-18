var values = rooted.settings.get().values || {};
var pattern = String(values.pattern || "https://*");
var headers = values.dnt === false ? {} : { DNT: "1" };
var result = rooted.interceptor.register({
  patterns: [{ pattern: pattern, action: "modify", setHeaders: headers }]
});
rooted.ui.badge({ text: result.registered ? "DNT" : "" });
module.exports = { registered: result.registered || 0 };
