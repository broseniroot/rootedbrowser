// Only for local pages fulfilled by the test router. Mirror CEF's document-start
// order: publish the synthetic callback, evaluate the IIFE exactly once, then
// discard the temporary property. No browser profile or provider is involved.
export function registrationScript(source, events, dispatch) {
  return {content: `
    window.${events} = [];
    window.__rnmNativeSave = (...args) => { window.${events}.push(args); return true; };
    try { window.${dispatch} = (${source}); }
    finally { delete window.__rnmNativeSave; }
  `};
}
