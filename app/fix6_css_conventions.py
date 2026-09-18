#!/usr/bin/env python3
# r8945 patch 6 (Design API, part 2):
#  - one CSS property convention everywhere: camelCase and kebab-case are both
#    accepted and stored kebab-cased (elements.style, scopedApply.css, vars)
#  - unknown element ids / scope names become errors with a pointer to the
#    catalog instead of silent drops
#  - "Unsafe scoped selector" replaced by the actual reason, and the page now
#    reports selectors that match no elements to the module debug log
P = 'ui-source/design-api.js'
s = open(P, encoding='utf-8').read()

anchor = '  function validate(input) {\n    const errors = [], warnings = [];'
assert s.count(anchor) == 1, 'anchor: design-api validate'
helper = (
'  // One convention for every surface. elements.style, scopedApply.css and the\n'
'  // scopes sections accept camelCase (outlineOffset) or kebab-case\n'
'  // (outline-offset); both are stored kebab-cased so CSS output is valid.\n'
'  function cssPropertyName(input) {\n'
'    const raw = typeof input === "string" ? input.trim() : "";\n'
'    if (!raw) return "";\n'
'    if (raw.startsWith("--")) return /^--[\\w-]{1,64}$/.test(raw) ? raw : "";\n'
'    const name = raw.replace(/([a-z0-9])([A-Z])/g, "$1-$2").toLowerCase();\n'
'    return /^[a-z][\\w-]{0,63}$/.test(name) ? name : "";\n'
'  }\n'
'\n')
s = s.replace(anchor, helper + anchor)

old = ('      for (const [property, cssValue] of Object.entries(ownObject(raw.style)))\n'
       '        if (/^(--[\\w-]+|[a-z][\\w-]{0,63})$/.test(property)) item.style[property] = cleanString(cssValue, 2048);')
assert s.count(old) == 1, 'anchor: normalize element style'
s = s.replace(old, ('      for (const [property, cssValue] of Object.entries(ownObject(raw.style))) {\n'
                    '        const name = cssPropertyName(property);\n'
                    '        if (name) item.style[name] = cleanString(cssValue, 2048);\n'
                    '      }'))

old = '        if (!ELEMENTS[id]) { warnings.push(`Unknown element ID ignored: ${id}`); continue; }'
assert s.count(old) == 1, 'anchor: unknown element warning'
s = s.replace(old, ('        if (!ELEMENTS[id]) {\n'
                    '          errors.push(`Unknown element ID ${id} in ${where}.elements. RootedDesign.elements() and the module API design.elements({}) list every valid id`);\n'
                    '          continue;\n'
                    '        }'))

old = '          if (!/^(--[\\w-]+|[a-z][\\w-]{0,63})$/.test(property)) errors.push(`Invalid CSS property ${property} in ${where}.${id}`);'
assert s.count(old) == 1, 'anchor: validate property name'
s = s.replace(old, '          if (!cssPropertyName(property)) errors.push(`Invalid CSS property ${property} in ${where}.${id}. Use kebab-case (outline-offset), camelCase (outlineOffset) or a custom property (--my-token)`);')

old = '    for (const [scope, value] of Object.entries(ownObject(input.scopes))) scanLayer(value, `scopes.${scope}`);'
assert s.count(old) == 1, 'anchor: validate scopes loop'
s = s.replace(old, ('    for (const [scope, value] of Object.entries(ownObject(input.scopes))) {\n'
                    '      if (!SCOPES.includes(scope)) errors.push(`Unknown scope ${scope}. RootedDesign.scopes() and the module API design.scopes({}) list every valid scope name`);\n'
                    '      scanLayer(value, `scopes.${scope}`);\n'
                    '    }'))
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------ module-design.js
P = 'ui-source/module-design.js'
s = open(P, encoding='utf-8').read()

old = ('    for (const [key, value] of Object.entries(values || {})) {\n'
       '      const name = variables && !key.startsWith("--") ? "--" + key : key;\n'
       '      if (!/^(--)?[A-Za-z_][A-Za-z0-9_-]*$/.test(name) || !safeValue(value)) continue;\n'
       '      result.push(name + ":" + value + " !important");\n'
       '    }')
assert s.count(old) == 1, 'anchor: declarations loop'
new = ('    for (const [key, value] of Object.entries(values || {})) {\n'
       '      // camelCase and kebab-case are both accepted; CSS output is kebab-case.\n'
       '      const raw = typeof key === "string" ? key.trim() : "";\n'
       '      const kebab = raw.startsWith("--") ? raw : raw.replace(/([a-z0-9])([A-Z])/g, "$1-$2").toLowerCase();\n'
       '      const name = variables && !kebab.startsWith("--") ? "--" + kebab : kebab;\n'
       '      if (!/^(--)?[a-z_][a-z0-9_-]*$/.test(name) || !safeValue(value)) continue;\n'
       '      result.push(name + ":" + value + " !important");\n'
       '    }')
s = s.replace(old, new)

old = ('  function render(document, overlays, scope, elements) {\n'
       '    let style = document.getElementById(STYLE_ID);')
assert s.count(old) == 1, 'anchor: render'
reporter = (
'  // A selector that matches nothing is the most common scoped-design mistake.\n'
'  // The page says so in the module debug log instead of failing silently.\n'
'  function reportSelectors(document, overlays, scope, elements) {\n'
'    if (typeof window === "undefined" || typeof window.cefQuery !== "function") return;\n'
'    for (const entry of Array.isArray(overlays) ? overlays : []) {\n'
'      if (!entry || entry.scope !== scope) continue;\n'
'      const target = entry.elementId ? elements[entry.elementId] : (entry.selector || "");\n'
'      if (!target || target === ":root" || target === "html") continue;\n'
'      let matched = -1;\n'
'      try { matched = document.querySelectorAll(target).length; } catch (error) { matched = -1; }\n'
'      if (matched > 0) continue;\n'
'      const text = matched === 0\n'
'        ? "selector matched no elements in scope " + scope + ": " + target\n'
'        : "selector is not valid CSS in scope " + scope + ": " + target;\n'
'      try {\n'
'        window.cefQuery({\n'
'          request: JSON.stringify({ cmd: "debugPush", level: "warn", err: "[rooted-design] " + text }),\n'
'          onSuccess() {}, onFailure() {},\n'
'        });\n'
'      } catch (error) { /* logging must never break a page */ }\n'
'    }\n'
'  }\n'
'\n')
s = s.replace(old, reporter + old)

old = '    style.textContent = css;\n  }'
assert s.count(old) == 1, 'anchor: render tail'
s = s.replace(old, '    style.textContent = css;\n    reportSelectors(document, overlays, scope, elements || {});\n  }')

old = '  const api = Object.freeze({compile, render});'
assert s.count(old) == 1, 'anchor: module-design api'
s = s.replace(old, '  const api = Object.freeze({compile, render, declarations});')
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)

# ------------------------------------------------------ module_api_v2.cc
P = 'src/module_api_v2.cc'
s = open(P, encoding='utf-8').read()
old = '    *error = "Unsafe scoped selector"; return false;'
assert s.count(old) == 1, 'anchor: selector error'
new = ('    *error = selector.size() > 512\n'
       '                 ? "selector is " + std::to_string(selector.size()) +\n'
       '                       " characters long, the limit is 512"\n'
       '                 : "selector may not contain { } < > @ backslash or line breaks; "\n'
       '                   "got \'" + selector.substr(0, 80) + "\'";\n'
       '    return false;')
s = s.replace(old, new)
open(P, 'w', encoding='utf-8').write(s)
print('patched', P)
