"""Compile explicit first-party text/attribute slots. Never process script text or values."""
import json
import re
from html.parser import HTMLParser

LANGS = ("en-US", "ru-RU")
PLURALS = {"en-US": {"one", "other"}, "ru-RU": {"one", "few", "many", "other"}}
PARAM = re.compile(r"\{([A-Za-z]\w*)\}")
KEY = re.compile(r"[A-Za-z][A-Za-z0-9_.-]*\Z")
ATTRS = {"title", "aria-label", "aria-description", "placeholder", "alt", "data-tooltip", "data-title", "data-description", "data-label"}
VOID = set("area base br col embed hr img input link meta param source track wbr".split())
SKIP = set("script style svg textarea noscript template code".split())


def unique(pairs):
    result = {}
    for key, value in pairs:
        if key in result:
            raise ValueError(f"Duplicate translation: {key}")
        result[key] = value
    return result


def validate(messages):
    en, ru = (messages[lang] for lang in LANGS)
    if en.keys() != ru.keys():
        raise ValueError(f"Unpaired translation keys: {sorted(en.keys() ^ ru.keys())}")
    for key, value in en.items():
        if not KEY.fullmatch(key) or type(value) is not type(ru[key]):
            raise ValueError(f"Invalid translation key or type: {key}")
        params = []
        for lang in LANGS:
            item = messages[lang][key]
            if isinstance(item, dict) and set(item) != PLURALS[lang]:
                raise ValueError(f"Invalid plural categories: {lang} {key}")
            for text in item.values() if isinstance(item, dict) else [item]:
                if not isinstance(text, str) or not text.strip():
                    raise ValueError(f"Missing translation: {lang} {key}")
                params.append(sorted(PARAM.findall(text)))
        if any(group != params[0] for group in params) or (isinstance(value, dict) and "count" not in params[0]):
            raise ValueError(f"Placeholder mismatch: {key}")


def catalogs(root):
    result = {lang: {} for lang in LANGS}
    for folder in [root, *sorted(p for p in root.iterdir() if p.is_dir())]:
        for lang in LANGS:
            data = json.loads((folder / (lang + ".json")).read_text(encoding="utf-8"), object_pairs_hook=unique)
            overlap = data.keys() & result[lang].keys()
            if overlap:
                raise ValueError(f"Duplicate keys in {folder.name}: {sorted(overlap)}")
            result[lang].update(data)
    validate(result)
    return result


class Slots(HTMLParser):
    """Address only direct text nodes and explicitly allowed attributes of build-time HTML."""
    def __init__(self, source, labels):
        super().__init__(convert_charrefs=True)
        self.labels = labels
        self.slots = {}
        self.stack = []
        self.offsets = [0] + [m.end() for m in re.finditer("\n", source)]
        self.body_scripts = []
        self.head = self.end = 0
        self.feed(source)
        self.close()

    def position(self):
        line, col = self.getpos()
        return self.offsets[line - 1] + col

    def mark(self, offset, part, text):
        key = self.labels.get((text or "").strip())
        if key:
            self.slots.setdefault(offset, []).append((part, key))

    def handle_starttag(self, tag, attrs):
        start = self.position()
        if tag == "head":
            self.head = start + len(self.get_starttag_text())
        if tag == "meta" and dict(attrs).get("charset"):
            self.head = start + len(self.get_starttag_text())
        if tag == "script" and any(x[0] == "body" for x in self.stack):
            self.body_scripts.append(start)
        if self.stack:
            self.stack[-1][2] += 1
        offset = start + 1 + len(tag)
        if tag not in {"script", "style"} and dict(attrs).get("translate") != "no" and not any(x[0] in SKIP or x[3] for x in self.stack):
            for name, value in attrs:
                if name in ATTRS:
                    self.mark(offset, "@" + name, value)
        if tag not in VOID:
            self.stack.append([tag, offset, 0, dict(attrs).get("translate") == "no"])

    def handle_endtag(self, tag):
        if tag == "body":
            self.end = self.position()
        for i in range(len(self.stack) - 1, -1, -1):
            if self.stack[i][0] == tag:
                del self.stack[i:]
                break

    def handle_comment(self, text):
        if self.stack:
            self.stack[-1][2] += 1

    def handle_data(self, text):
        if self.stack:
            tag, offset, index, _ = self.stack[-1]
            if not any(x[0] in SKIP or x[3] for x in self.stack):
                self.mark(offset, str(index), text)
            self.stack[-1][2] += 1


def compile_page(name, source, messages, runtime):
    labels = {}
    for key, value in messages["ru-RU"].items():
        if key.startswith("labels."):
            source_value = messages["en-US"][key] if key.startswith("labels.english.") else value
            labels[source_value] = key
    parser = Slots(source, labels)
    if not parser.head or not parser.end:
        raise ValueError(f"Missing head/body in {name}")
    scope = {name, name.removesuffix("-popup"), "common"}
    if name in {"settings", "menu"}:
        scope.add("data")
    if name == "settings":
        scope.add("welcome")
    if name in {"index", "omnibox-popup"}:
        scope.add("omnibox")
    if "ROOTED_PALETTE" in source:
        scope.add("palette")
    keys = {key for key in messages[LANGS[0]] if key.split(".")[0] in scope}
    parts = []
    for pos, entries in parser.slots.items():
        keys.update(key for _, key in entries)
        parts.append((pos, ' data-rl="' + " ".join(p + ":" + key for p, key in entries) + '"'))
    data = {lang: {k: messages[lang][k] for k in sorted(keys)} for lang in LANGS}
    payload = json.dumps(data, ensure_ascii=False, separators=(",", ":")).replace("<", "\\u003c")
    boot = runtime.replace("/*ROOTED_MESSAGES*/{}", payload)
    parts.append((parser.head, '<link rel="expect" href="#rooted-translated" blocking="render"><script>' + boot + '</script>'))
    at = next((n for n in parser.body_scripts if n > max(parser.slots, default=0)), parser.end)
    parts.append((at, '<script>RootedI18n.mount()</script><i id="rooted-translated" hidden></i>'))
    out, cursor = [], 0
    for pos, text in sorted(parts):
        out.extend([source[cursor:pos], text])
        cursor = pos
    out.append(source[cursor:])
    return "".join(out)
