# Custom panel effects

Use `scopes.<scope>.panelMotion` in a Design API document. Choose a built-in effect and duration or set `mode: "custom"` with CSS transform and opacity keyframes, easing and an optional RSL distortion. Native keyframe rendering is available from 8.9.10.12. GPU programs and named module effects remain proposals.

## Scope defaults in 8.9.10.16

| Scope | Surface | Duration |
| --- | --- | ---: |
| menu | Toolbar menu | 240 ms |
| downloadsPopup, shieldsPopup | Download and protection popups | 220 ms |
| confirm | Close confirmation | 980 ms |
| session | Restore strip | 360 ms |
| ai | AI panel with automatic motion | 980 ms |
| omnibox | Suggestions | 280 ms |

The omnibox reads panelMotion and recognizes custom and none. Other values use the standard reveal. In Design, open page-specific backgrounds and choose custom keyframes under window animation.

## ROOTED Shader Language

Separate assignments with a semicolon or newline. Both line and block comments are supported. Each point in the output maps to a sample in the input image.

| Input | Meaning |
| --- | --- |
| x, y | Resting window coordinates normalized to 0–1. Overflow may extend beyond this interval. |
| px, py | CSS pixels from the top left |
| w, h | Window dimensions in CSS pixels |
| u, k, e | Opening progress, its complement and eased progress |
| ax, ay | Center of the anchor button in window coordinates |
| dir | Down 0, up 1, right 2, left 3 |
| dur, pi | Duration in milliseconds and the constant π |

Set sx and sy to select a sample. They default to x and y. Alpha and the r, g and b multipliers default to one. The opacity variable is lowercase `alpha`.

Operators include `+ - * / % ^`, unary minus and negation, comparisons, logical AND and OR and the conditional expression `c ? a : b`.

Functions include `sin cos tan asin acos atan atan2 abs sign floor ceil fract round sqrt exp log pow min max clamp mix smoothstep step mod length(dx,dy) hash(x,y) noise(x,y) ease(t,x1,y1,x2,y2)`.

The compiler accepts 16 KiB, 4096 operations, 96 variables and a stack depth of 64. Division by zero and NaN yield zero. Distortion follows keyframes when both are present. The default mesh step is 8 px. A step of zero or one evaluates every pixel. Overflow adds drawing space around the card.

### Examples


```text
// Wave from the anchor with a fade
d = length(x - ax, y - ay)
sx = x + sin(d * 24 - u * 10) * .04 * k
sy = y + k * .15
alpha = e
```

```text
// Noise dissolve
n = noise(x * 18, y * 18)
alpha = smoothstep(n - .2, n + .2, e * 1.4 - .2)
sy = y + (1 - alpha) * .08
```

```text
// Darken edges while closing
v = 1 - k * length(x - .5, y - .5)
r = v; g = v; b = v
```

## Validation and fallback

A non-string shader or one exceeding 16 KiB fails validation. Using a shader outside custom mode, a mesh step at most one or overflow above 600 produces a warning. The native renderer compiles on opening. If compilation fails, inspect osr.log for the scope, reason and position. The panel falls back to keyframes or the default effect, AI to its style effect and omnibox to its standard motion.

## Implementation and tests

The C++17 compiler and RenderShader live in app/src/osr_shader.cc. The motion layer parses custom effects, renders keyframes and computes the required extent. Check shell.cc for PopupEffect, panels.cc for AI and omnibox.cc for OmniboxCustomEffect. Run `python3 app/tests/osr_motion_offline.py` to exercise compilation, errors, function values and mesh and per-pixel rendering.
