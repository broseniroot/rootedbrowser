# r8949 — Design controls, scroll tracking and motion

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/reports/BUGS-r8949-settings-design-2026-09-18.md) for the exact revision, evidence and earlier instructions.

Open the Design page at narrow and wide sizes. Check whether custom selectors overlap their labels or neighboring controls. The trigger must fit its row, and an expanded menu must remain visible without covering another active input.

Scroll Settings manually, then select a category from the secondary sidebar. The highlighted category should follow the visible content in both directions. Test the first and last sections, filtered content and resizing.

Verify short transitions on interactive controls, including keyboard focus and the reduced-motion preference. Check layout and scroll tracking before tuning the animation. Repeat the test at multiple interface scales.

## Original examples

```js
const spy = new IntersectionObserver((entries) => {
  for (const en of entries) if (en.isIntersecting) mark(en.target.id);
}, { rootMargin: "-30% 0px -55% 0px" });
```
