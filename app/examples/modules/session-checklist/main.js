"use strict";
// A New Tab widget with native HTML checkboxes, no page script or storage.
rooted.ui.mount({
  page: "newtab",
  slot: "main",
  html: [
    '<fieldset class="rooted-session-checklist">',
    '<legend>Session checklist</legend>',
    '<p>Three small steps for a focused browsing session.</p>',
    '<label><input type="checkbox" autocomplete="off"><span>Pick one thing to find</span></label>',
    '<label><input type="checkbox" autocomplete="off"><span>Close unrelated tabs</span></label>',
    '<label><input type="checkbox" autocomplete="off"><span>Bookmark what is worth keeping</span></label>',
    '</fieldset>'
  ].join(""),
  css: [
    'main:has(> [data-rooted-slot="main"] .rooted-session-checklist){',
    '  justify-content:center;gap:clamp(22px,4vw,64px)}',
    'main:has(> [data-rooted-slot="main"] .rooted-session-checklist) > .launchpad{margin-inline:0}',
    '[data-rooted-slot="main"]:has(.rooted-session-checklist){flex:0 0 min(32vw,340px);min-width:0}',
    '.rooted-session-checklist{box-sizing:border-box;min-width:0;margin:0;padding:10px 18px 16px;',
    '  border:1px solid var(--line);border-radius:16px;background:var(--surface);color:var(--text)}',
    '.rooted-session-checklist legend{padding:0 8px;color:var(--text);font-size:18px;font-weight:650}',
    '.rooted-session-checklist p{margin:0 0 12px;color:var(--muted);font-size:13px}',
    '.rooted-session-checklist label{display:flex;align-items:center;gap:10px;min-height:38px;',
    '  padding:4px 7px;border-top:1px solid var(--line);cursor:pointer;font-size:14px}',
    '.rooted-session-checklist input{appearance:auto;flex:none;width:17px;height:17px;',
    '  accent-color:var(--accent);margin:0}',
    '.rooted-session-checklist input:focus-visible{outline:2px solid var(--accent);outline-offset:2px}',
    '.rooted-session-checklist input:checked + span{text-decoration:line-through;color:var(--muted)}',
    '@media(max-width:880px){',
    '  main:has(> [data-rooted-slot="main"] .rooted-session-checklist){',
    '    flex-direction:column;justify-content:flex-start;align-items:center}',
    '  [data-rooted-slot="main"]:has(.rooted-session-checklist){flex:0 0 auto;width:min(100%,744px)}',
    '}'
  ].join("\n")
});
