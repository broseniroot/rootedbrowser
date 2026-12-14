"""AI-CHAT-STYLES-PLAN: static checks for chat views and chat features (no CEF, no network)."""
import json
import re
import subprocess
import unittest
from pathlib import Path
from bs4 import BeautifulSoup

ROOT = Path(__file__).resolve().parents[1]
read = lambda rel: (ROOT / rel).read_text(encoding="utf-8")
STYLES = ["base", "glass", "cosmos", "paper", "graphite", "studio", "neon", "editorial"]


class AiStyles(unittest.TestCase):
    def test_styles_declared_everywhere(self):
        build, storage, common = read("ui-source/build.py"), read("src/storage.h"), read("ui-source/common.js")
        listed = re.findall(r"\('([a-z]+)','[^']+'\)", re.search(r"AI_STYLES=\[(.*?)\]", build).group(1))
        self.assertEqual(listed, STYLES)
        for s in STYLES:
            self.assertIn('"' + s + '"', storage, s)
            self.assertIn('"' + s + '"', common, s)
        settings = read("ui/settings.html")
        # Localization adds per-node attributes; verify the choices on the
        # actual settings control, not literal opening tags anywhere on the page.
        controls = BeautifulSoup(settings, "html.parser").select("select#aiChatStyle")
        self.assertEqual(len(controls), 1)
        self.assertEqual(controls[0].get("data-ui-choice"), "cards")
        self.assertEqual(controls[0].get("data-art-prefix"), "ai-")
        options = controls[0].select("option")
        self.assertEqual([o.get("value") for o in options], STYLES)
        self.assertTrue(all(o.get_text(strip=True) for o in options))

    def test_every_style_has_css_and_preview_art(self):
        ai_css, v2 = read("ui/ai.css"), read("ui-source/ui-v2.css")
        for s in STYLES:
            self.assertIn('[data-art="ai-' + s + '"]', v2, s)
            if s == "base":
                continue
            src = read("ui-source/ai-style-" + s + ".css")
            self.assertIn("html[data-ai-style=" + s + "] .ai-shell{", src)
            self.assertIn(src.strip().splitlines()[1][:60], ai_css, "ai-style-" + s + ".css is built into ai.css")
        self.assertIn(".ai-orb", ai_css)
        self.assertEqual(ai_css.count("/*"), ai_css.count("*/"), "unbalanced CSS comments")

    def test_styles_never_hide_panel_controls(self):
        html = read("ui-source/ai.html")
        ids = set(re.findall(r'id="([A-Za-z][\w-]*)"', html))
        for need in ["aiOrb", "tempBadge", "personalBadge", "tempChatToggle", "personalizeToggle", "quickActions", "voiceRecord",
                     "mentionMenu", "voiceBar", "voiceCancel", "voiceDone", "voiceWave", "dropZone", "studioNav", "studioSide",
                     "prompt", "send", "stop", "model", "historyOpen", "newChat", "chatDataOpen", "agentOptions", "configOpen",
                     "clarification", "taskPlan", "subagentTasks", "recovery", "contextMeter", "attachMenuToggle", "skillsOpen"]:
            self.assertIn(need, ids, need)
        allowed_hidden = {"ai-glyph", "hero-mark", "studio-col", "hero-orb"}
        for s in STYLES[1:]:
            css = read("ui-source/ai-style-" + s + ".css")
            for sel in re.findall(r"([^{}]+)\{[^}]*display:none", css):
                for part in sel.split(","):
                    for i in ids:
                        self.assertNotRegex(part, r"#" + re.escape(i) + r"\b", s + " hides #" + i)
                    self.assertTrue(any(a in part for a in allowed_hidden) or ":before" in part or "audio" in part, s + ": " + part.strip())

    def test_views_layer_and_native_shape(self):
        views, geo = read("ui-source/ai-views.js"), read("src/ai_panel_geometry.h")
        modes = dict(re.findall(r'(\w+): \{ mode: "(\w+)"', views))
        self.assertEqual(sorted(modes), sorted(STYLES[1:]))
        native = {"float": "kAIPanelFloat", "overlay": "kAIPanelOverlay"}
        for s, mode in modes.items():
            m = re.search(r'style == "' + s + r'"[^;]*return \{(\w+)', geo)
            self.assertTrue(m, s)
            self.assertEqual(m.group(1), native[mode], s)
            self.assertIn("BUILD", views)
            self.assertRegex(views, r"\n    " + s + r"\(root\)", s)
        self.assertIn('<script src="ai-views.js"></script>', read("ui-source/ai.html"))
        self.assertIn('"/ai-views.js"', read("src/scheme.cc"))
        build = read("ui-source/build.py")
        self.assertIn("ai-views.css", build)
        self.assertIn("'ai-views.js'", build)
        shell = read("src/shell.cc")
        self.assertIn("AIPanelLayoutFor(RootedStorage::Setting(\"aiChatStyle\"))", shell)
        # 8.9.10.2: own row-by-row region (even stairs), overlays rise as a sheet
        self.assertIn("RootedRoundRegion(ai_w,ai_h,radius,ai_visible_h)", shell)
        # 8.9.10.13: capture the first-open snapshot at rest, then use live motion.
        self.assertIn("ai_geo_progress=ai_priming_&&show_ai?1.0:ai_progress", shell)
        self.assertIn("rooted::AIOverlayRect(content_left,top,content_right,content_bottom,ai_geo_progress)", shell)
        self.assertNotIn("CreateRoundRectRgn(0,0,ai_w+1,ai_h+1", shell)
        # the CSS card radius equals the native region radius
        for s in ["paper", "graphite", "neon", "editorial"]:
            r = re.search(r'style == "' + s + r'"[^;]*return \{kAIPanelFloat, \d+, \d+, (\d+),', geo)
            self.assertTrue(r, s)
            css = read("ui-source/ai-style-" + s + ".css")
            self.assertRegex(css, r"html\[data-ai-style=" + s + r"\] body\.vw-on #vwRoot\{[^}]*border-radius:" + r.group(1) + "px", s)
        # the views move existing controls; they never create a second send/prompt
        for i in ["prompt", "send", "composer", "conversation", "closeAI"]:
            self.assertNotIn('id: "' + i + '"', views)

    def test_view_colors_follow_design_api(self):
        # §10.4: every view colour is a Design API token with the view's own colour as fallback.
        for s in STYLES[1:]:
            css = read("ui-source/ai-style-" + s + ".css")
            root = re.search(r"html\[data-ai-style=" + s + r"\] \.ai-shell\{([^}]*)\}", css).group(1)
            for name in ["bg", "panel", "text", "muted", "line", "accent", "accent-ink", "orb-a"]:
                self.assertRegex(root, r"var\(--rooted-ai-" + s + "-" + name + r",var\(--rooted-ai-view-" + name + r",[^)]+\)\)", s + ": " + name)
            self.assertNotRegex(css, r"#send\{[^}]*color:#fff[;}]", s + ": send ink must be --vw-accent-ink")
        page, html = read("ui-source/design-page.js"), read("ui-source/design.html")
        for key in ["aiViewBg", "aiViewAccent", "aiViewAccent2", "aiViewAccentInk", "aiViewOrbA"]:
            self.assertIn('"' + key + '"', page.replace("aiViewOrbA:", '"aiViewOrbA":'), key)
        self.assertIn('aiViewAccent: "var(--accent)"', page)
        for i in ["aiViewThemeAccent", "aiViewTokenGrid", "aiViewReset"]:
            self.assertIn('id="' + i + '"', html, i)
        api = read("ui-source/design-api.js")
        self.assertIn('`--rooted-${token.replace(/[A-Z]/g, (x) => "-" + x.toLowerCase())}`', api)

    def test_base_controls_follow_the_view(self):
        # 8.9.10.1: base controls inside a view use the view's palette and shape.
        views_css, views_js = read("ui-source/ai-views.css"), read("ui-source/ai-views.js")
        for need in ["--raised:color-mix(in srgb,var(--vw-text) 7%,transparent)", "--accent-soft:", "color-scheme:light", "color-scheme:dark",
                     "body.ai-shell .rooted-select-option{grid-template-columns:minmax(0,1fr) 16px}", "body.ai-shell .picker-temp{",
                     "body.ai-shell .picker-provider>.provider-letter{", "body.vw-on .model-popover", "body.vw-on .tool-row",
                     "body.vw-on .model-thinking>summary", "body.vw-on #contextPopover{left:var(--vw-cp-x", "vw-collapsed"]:
            self.assertIn(need, views_css, need)
        self.assertNotIn('class: "vw-collapse", html: ICON.collapse, "aria-hidden"', views_js)
        self.assertIn('h("button", { type: "button", class: "vw-collapse"', views_js)
        self.assertIn("function placeContext()", views_js)
        self.assertEqual(read("ui/ai-views.js"), views_js)
        # opening a chat paints old replies at once and keeps the list order
        ai, view = read("ui-source/ai.js"), read("ui-source/chat-view.js")
        self.assertIn("settle: restoring", ai)
        self.assertIn("(settle && !m.incomplete)", view)
        self.assertIn("async function studioOpen(id,b)", ai)
        self.assertNotIn('const r=await rpc({cmd:"aiChatsList",q:""});host.replaceChildren();', ai)
        self.assertIn('meter.removeAttribute("title")', ai)
        # every floating card rises from below like «Неон»
        geo = read("src/ai_panel_geometry.h")
        for s in ["paper", "graphite", "neon", "editorial"]:
            self.assertRegex(geo, r'style == "' + s + r'"[^;]*kAIPanelFloat, \d+, \d+, \d+, \d+, true\}', s)
        # the view is chosen in «Дизайн» too (same setting)
        html, page = read("ui-source/design.html"), read("ui-source/design-page.js")
        self.assertIn('id="aiViewStyle" data-ui-choice="cards" data-art-prefix="ai-"', html)
        for s in STYLES:
            self.assertIn('<option value="' + s + '">', html.split('id="aiViewStyle"', 1)[1].split("</select>", 1)[0], s)
        self.assertIn('R.query({ cmd: "setSetting", k: "aiChatStyle", v: pick.value })', page)

    def test_settings_validation(self):
        storage = read("src/storage.cc")
        for key in ["aiChatStyle", "aiSmoothText", "aiFollowups", "aiQuickActions", "aiVoiceReview", "aiVoiceModel", "aiVoiceLang"]:
            self.assertIn('"' + key + '"', storage, key)
        self.assertIn("RootedAiChatStyleId", storage)
        self.assertIn("RootedAiQuickActionsValid", storage)

    def test_voice_native_contract(self):
        scheme, panels, voice, cmake = read("src/scheme.cc"), read("src/panels.cc"), read("src/voice_input.cc"), read("CMakeLists.txt")
        self.assertIn("microphone=(self)", scheme)
        self.assertIn("OnRequestMediaAccessPermission", panels)
        self.assertIn("CEF_MEDIA_PERMISSION_DEVICE_AUDIO_CAPTURE", panels)
        self.assertIn('"rooted://app/settings.html"', panels, "model management from Settings")
        self.assertNotIn('cmd=="aiVoiceTranscribe")&&f->IsMain()', panels)
        for cmd in ["aiVoiceStatus", "aiVoiceDownload", "aiVoiceCancel", "aiVoiceRemove", "aiVoiceTranscribe"]:
            self.assertIn('"' + cmd + '"', voice)
        self.assertIn("huggingface.co", voice)
        self.assertIn("src/voice_input.cc", cmake)
        stt = read("stt/CMakeLists.txt")
        self.assertIn("v1.7.6", stt)
        self.assertIn("rooted_stt.exe", (ROOT.parent / "tools/stage_installer.py").read_text(encoding="utf-8"))
        self.assertIn('"audio/webm": "webm"', read("ui-source/ai.js"))

    def test_temporary_and_personalization(self):
        ai = read("ui-source/ai.js")
        self.assertIn("if (target.temporary) return Promise.resolve();", ai)
        self.assertIn("function memoryOn(target)", ai)
        self.assertNotIn("memory:agentOptions.memory,mode", ai.replace(" ", ""))
        self.assertIn("personalName(target)", ai)
        core = read("ui-source/ai-core.js")
        self.assertIn("```followups", core)
        self.assertIn("```rooted-card", core)

    def test_followups_helper(self):
        src = read("ui-source/chat-view.js")
        body = re.search(r"  function splitFollowups\(text\)\{.*?\n  \}\n", src, re.S).group(0)
        script = body + r"""
const f = splitFollowups("Ответ\n\n```followups\nПервый?\nВторой?\n```");
const j = splitFollowups('X ```followups\n["a","b","c","d"]\n```');
const n = splitFollowups("Без подсказок");
console.log(JSON.stringify({ text: f.text, items: f.items, j: j.items, n: n.items }));
"""
        out = subprocess.run(["node", "-e", script], capture_output=True, text=True, timeout=60)
        self.assertEqual(out.returncode, 0, out.stderr)
        data = json.loads(out.stdout)
        self.assertEqual(data["text"], "Ответ")
        self.assertEqual(data["items"], ["Первый?", "Второй?"])
        self.assertEqual(data["j"], ["a", "b", "c"])
        self.assertEqual(data["n"], [])

    def test_compose_module(self):
        out = subprocess.run(["node", "-e", "const C=require(%s);const q=C.quickList(['summary','skills','nope'],[{id:'x',name:'X'}]);"
                              "const w=C.wavBytes(new Float32Array([0,0.5,-1]),16000);"
                              "console.log(JSON.stringify({ids:q.map(x=>x.id),riff:String.fromCharCode(...w.slice(0,4)),len:w.length}))" % json.dumps(str(ROOT / "ui-source/ai-compose.js"))],
                             capture_output=True, text=True, timeout=60)
        self.assertEqual(out.returncode, 0, out.stderr)
        data = json.loads(out.stdout)
        self.assertEqual(data["ids"], ["summary", "skill:x"])
        self.assertEqual(data["riff"], "RIFF")
        self.assertEqual(data["len"], 44 + 6)

    def test_sanitizer_keeps_only_fence_language(self):
        chat = read("ui-source/chat-view.js")
        self.assertIn('n.tagName === "CODE" && n.parentNode?.tagName === "PRE"', chat)
        self.assertIn('"rich-card rich-card-"', chat)


if __name__ == "__main__":
    unittest.main()
