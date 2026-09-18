(function (root) {
  function greeting(
    date = new Date(),
    name = root.RootedPreferences?.displayName || "",
  ) {
    const h = date.getHours();
    const text =
      h >= 5 && h < 12
        ? "Доброе утро"
        : h >= 12 && h < 18
          ? "Добрый день"
          : h >= 18 && h < 23
            ? "Добрый вечер"
            : "Доброй ночи";
    return text + (name ? ", " + String(name).slice(0, 80) : "");
  }
  root.rootedGreeting = greeting;
  if (typeof module !== "undefined") module.exports = greeting;
})(globalThis);
