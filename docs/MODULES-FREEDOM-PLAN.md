# Module permissions and site integration

The proposal separates capabilities, the sites where they apply and user approval. The [generated Module API](../app/docs/MODULE-API.md) defines the implemented contract. Check the [manifest schema](../app/docs/rooted-module-manifest.schema.json) before relying on an example from an earlier proposal.

## Consent

A local module follows the same approval path as an imported module. Each sensitive permission requires a separate decision in the proposed model. Avoid a single blanket grant or a developer bypass. Present changed permissions and newly requested sites during an update. A module must not silently expand its access when a manifest changes.

## Reversible changes

Keep module changes separate from persistent preferences. Associate every registration with its owner. On disable, unload or crash, remove the module's observers, hooks and visual overlays. Exercise cleanup on existing pages as well as future navigations. One module must not remove another module's changes.

For present-day internal styling, inspect [New Tab Night](../app/examples/modules/newtab-night/). It uses the scoped design permission. Site injection and general access to the full design document are separate proposals. The design proposal for extending a background onto web pages limits the default selection to search engines rather than every visited origin.

## Verification

- Install a module in a disposable profile. Review its declared rights before activation.
- Try an update with a broader origin list and check the approval boundary.
- Disable the module with several target tabs open. Verify that every owned override disappears.
- Compare the active profile before and after the test. A temporary effect must leave saved theme data intact.
- Check unsupported requests against the live method list. Document unavailable capabilities explicitly.

See the [broader registry proposal](API-FREEDOM-PLAN.md) and [working examples](../app/examples/README.md).

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/MODULES-FREEDOM-PLAN.md) includes the earlier proposals, implementation details and revision history.
