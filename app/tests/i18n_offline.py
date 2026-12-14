"""Build-time locale invariants. No user profile, browser, network or native state."""
import json
import re
import sys
import unittest
from pathlib import Path

SOURCE = Path(__file__).resolve().parents[1] / "ui-source"
sys.path.insert(0, str(SOURCE))
from i18n_build import catalogs, compile_page, unique, validate


class TranslationChecks(unittest.TestCase):
    def test_shipped_catalogs(self):
        data = catalogs(SOURCE / "locales")
        self.assertEqual(set(data["en-US"]), set(data["ru-RU"]))
        self.assertIn("omnibox.count", data["en-US"])
        for file in ("app.js", "common.js", "pages.js", "omnibox.js",
                     "omnibox-popup.js", "newtab-base.html", "greeting.js"):
            source = (SOURCE / file).read_text(encoding="utf-8")
            for key in re.findall(r"""RootedI18n\??\.t\(["']([\w.-]+)["']\s*[,)]""", source):
                self.assertIn(key, data["en-US"], file)

    def test_omissions_and_duplicates_are_fatal(self):
        for ru in [{}, {"test.key": ""}, {"test.key": "  "}, {"test.key": "Привет {other}"}]:
            with self.subTest(ru=ru), self.assertRaises(ValueError):
                validate({"en-US": {"test.key": "Hello {name}"}, "ru-RU": ru})
        with self.assertRaises(ValueError):
            json.loads('{"test.key":"x","test.key":"y"}', object_pairs_hook=unique)

    def test_plural_categories_and_arguments(self):
        msg = {"en-US": {"test.n": {"one": "{count} item", "other": "{count} items"}},
               "ru-RU": {"test.n": {"one": "{count} штука", "few": "{count} штуки",
                                    "many": "{count} штук", "other": "{count} штуки"}}}
        validate(msg)
        msg["ru-RU"]["test.n"]["few"] = "{n} штуки"
        with self.assertRaises(ValueError):
            validate(msg)
        del msg["ru-RU"]["test.n"]["few"]
        with self.assertRaises(ValueError):
            validate(msg)

    def test_only_first_party_text_and_accessibility_attributes(self):
        source = """<html><head><meta charset="utf-8"><title>Тест</title></head><body>
        <input value="Тест" title="Тест" aria-label="Тест" placeholder="Тест">
        <a href="https://example.invalid/Тест" data-id="Тест">Тест</a>
        <code>Тест</code><span translate="no" title="Тест">Тест</span>
        <script>const value="Тест"</script></body></html>"""
        data = {"en-US": {"labels.test": "Test", "unrelated.key": "Other"},
                "ru-RU": {"labels.test": "Тест", "unrelated.key": "Иное"}}
        result = compile_page("index", source, data, "let fixture=/*ROOTED_MESSAGES*/{}")
        self.assertEqual(result.count(' data-rl="'), 3)
        for attr in ["title", "aria-label", "placeholder"]:
            self.assertIn("@" + attr + ":labels.test", result)
        for token in ['@value:', '@href:', '@data-id:', 'unrelated.key']:
            self.assertNotIn(token, result)
        self.assertIn('<script>const value="Тест"</script>', result)
        self.assertLess(result.index("let fixture="), result.index("<title"))
        self.assertLess(result.index("RootedI18n.mount()"), result.index("const value="))


if __name__ == "__main__":
    unittest.main(verbosity=2)
