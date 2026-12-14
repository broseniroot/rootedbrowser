#!/usr/bin/env python3
"""Project the shared Windows AI shell without its controller, tools or data."""
import hashlib
import html
import json
import re
import sys
from pathlib import Path

BODY = '<body class="ai-shell" data-rooted-chat-fixture="1">'
# Only the copied controls matter. A change to their markup must be reviewed
# before a new script, attribute or additional affordance can reach the panel.
FRAGMENTS = "c4dbcc4d6f1061d2e6b185e9854780a9d31c620f8c86d915dd378347fbc81dc9"


def only_one(text, marker):
    if text.count(marker) != 1:
        raise ValueError("expected exactly one AI source marker: " + marker)
    return text.index(marker)


def stage(source):
    only_one(source, '<body class="ai-shell">')
    only_one(source, '<link rel="stylesheet" href="ai.css">')
    first = source[:source.index("</script>")]
    start = only_one(first, '})({"en-US":') + 3
    messages = json.loads(first[start:first.rindex(");")])
    if set(messages) != {"en-US", "ru-RU"}:
        raise ValueError("expected shared AI catalog")
    fragments = []

    def copy(start, end=None):
        pos = only_one(source, start)
        piece = source[pos:source.index(end, pos + len(start))] if end else start
        fragments.append(piece)
        return piece

    def specific(tag, ident, end):
        pos = only_one(source, 'id="' + ident + '"')
        begin = source.rindex('<' + tag + ' ', 0, pos)
        return copy(source[begin:pos] + 'id="' + ident + '"', end)

    def labels(piece, key):
        english, russian = (messages[lang]["labels.ai." + key] for lang in ("en-US", "ru-RU"))
        if russian not in piece:
            raise ValueError("AI fallback / translation mismatch")
        for value in [english, russian]:
            if not isinstance(value, str) or not 1 <= len(value) <= 48 or re.search(r'[<>&"\x00-\x1f]', value):
                raise ValueError("invalid AI label")
        replacement = ' data-en="' + html.escape(english) + '" data-ru="' + html.escape(russian) + '"'
        text, count = re.subn(r' data-rl="[^"]*"', replacement, piece, count=1)
        if count != 1:
            raise ValueError("missing translated label")
        return text

    header = copy('<header class="ai-head">', '<span data-rl=')
    actions = copy('<div class="ai-head-actions">')
    close = labels(specific("button", "closeAI", "</button>"), "closePanel")
    conversation = labels(specific("main", "conversation", '<p data-rl='), "aiChat")
    activity = copy('<div id="activity" class="activity" role="status" hidden>', '<span data-rl=')
    stop = labels(specific("button", "stop", "</button>"), "stop")
    form = copy('<form id="composer">')
    label = labels(copy('<label data-rl="0:labels.ai.message"', '</label>'), "message")
    prompt = specific("textarea", "prompt", "</textarea>")
    tools = copy('<div class="composer-tools">')
    send = labels(specific("button", "send", "</button>"), "send")
    if hashlib.sha256("\0".join(fragments).encode()).hexdigest() != FRAGMENTS:
        raise ValueError("shared AI controls changed; review projection")
    # Keep the original glyphs, classes, field size and IDs. No page prompts,
    # active submit button, links, network-capable JS or storage on first paint.
    close = close.replace('type="button"', 'type="button" disabled')
    stop = stop.replace('id="stop"', 'id="stop" type="button" disabled')
    send = send.replace('type="submit"', 'type="submit" disabled')
    prompt = prompt.replace(' data-rl="@placeholder:labels.ai.askAboutThisPage"', '').replace(
        'placeholder="Спросите об этой странице…"',
        'disabled spellcheck="false" autocomplete="off" autocapitalize="off" autocorrect="off"')
    return (
        '<!doctype html><html lang="en"><head><meta charset="utf-8"><title>ROOTED · Demo</title>'
        '<link rel="stylesheet" href="app.css"><link rel="stylesheet" href="ai.css">'
        '<link rel="stylesheet" href="chat_fixture.css"><script src="chat_fixture.js" defer></script>'
        '</head>' + BODY + header + '</div>' + actions +
        '<span id="fixtureLabel">Demo</span>' + close + '</button></div></header>' +
        conversation + '<h1 id="aiGreeting"></h1><p id="fixtureDescription"></p></section>'
        '<div id="messages" role="log" aria-live="polite" aria-relevant="additions"></div></main>' +
        activity + '<span id="activityText"></span>' + stop + '</button></div>'
        '<div id="fixtureStatus" role="status"></div>' + form + label + '</label>' +
        prompt + '</textarea>' + tools + '<span id="fixtureHint"></span>' +
        send + '</button></div></form></body></html>\n')


def test(source):
    result = stage(source)
    required = (BODY, 'id="aiOrb"', 'id="conversation"', 'id="aiGreeting"',
                'id="prompt"', 'id="stop"', 'id="send"', 'id="closeAI"', 'id="activity"',
                'id="composer"', 'id="fixtureHint"', '<script src="chat_fixture.js" defer></script>')
    for marker in required:
        only_one(result, marker)
    banned = ("<a ", "<img", "<iframe", "<video", " srcset=", " style=", " data-rl=", " onclick=",
              "http:", "https:", "rooted:", "common.js", 'id="chatResize"', "ai.js", "agent",
              "attachments", "contextAttachments", "chatHistory", "об этой странице")
    if any(token in result for token in banned) or result.count("<script") != 1:
        raise AssertionError("unexpected active AI surface")
    if result.count("<button") != 3 or result.count(" disabled") != 4:
        raise AssertionError("all AI controls must start disabled")
    wrong = []
    for marker in ('id="aiOrb"', 'id="conversation"', 'id="prompt"', 'id="stop"',
                   'id="send"', 'id="closeAI"', 'id="activity"', 'id="composer"',
                   '<body class="ai-shell">', '<header class="ai-head">'):
        wrong.extend([source.replace(marker, "", 1), source.replace(marker, marker + marker, 1)])
    wrong += [source.replace('id="aiOrb"', 'onload="0" id="aiOrb"'),
              source.replace('class="hero-mark"', 'class="hero-mark" style="display:none"'),
              source.replace('maxlength="16000"', 'maxlength="32000"'),
              source.replace('<strong>ROOTED', '<script>0</script><strong>ROOTED'),
              source.replace('"labels.ai.stop":"Stop"', '"labels.ai.stop":"<b>"'),
              source.replace('type="submit"', 'type="button"')]
    for bad in wrong:
        try:
            stage(bad)
        except (KeyError, ValueError):
            continue
        raise AssertionError("accepted a changed AI control")
    print(f"PASS shared AI projection: {len(wrong)} drift rejections; no product transport or loader")


if __name__ == "__main__":
    if len(sys.argv) != 3:
        sys.exit("stage_ai.py INPUT OUTPUT | --test INPUT")
    if sys.argv[1] == "--test":
        test(Path(sys.argv[2]).read_text(encoding="utf-8"))
    else:
        page = stage(Path(sys.argv[1]).read_text(encoding="utf-8"))
        Path(sys.argv[2]).write_text(page, encoding="utf-8")
