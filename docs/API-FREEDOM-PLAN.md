# Browser API expansion

This roadmap describes proposed integration points. For a supported call, inspect the [current source contract](../app/api/rooted-api.source.json), its availability status and the schema returned by app.apiSchema or system.list.

## Command registry

The design goal is to describe each browser operation once with a stable name, parameter schema, result, required permission and implementation status. Reuse that description across native dispatch, module SDKs, external clients, AI tools and MCP adapters where their access models permit it. A shared descriptor does not imply identical grants.

| Area | Intended behavior | Review question |
| --- | --- | --- |
| Window and chrome | Inspect state and apply reversible layout changes. | Does closing the module restore the user's settings? |
| Sites and tabs | Operate on stable tab IDs and explicitly selected origins. | What happens when navigation retires the target? |
| Hooks | Observe or modify a supported action within a bounded callback. | Does an exception leave the original action usable? |
| AI | Discover available tools and expose status separately from task content. | Is a stored preference being mistaken for live runtime state? |
| MCP | Adapt supported commands for external tools. | Are the caller's grants and errors preserved? |
| Settings | Describe defaults, validation and change notifications. | Does a write update the intended scope only? |

The module loader remains outside the proposed interception surface. Keep Chromium process isolation intact. Native engine internals and arbitrary DLL loading are outside this plan. A page must not acquire internal browser privileges through an extension.

## Acceptance scenarios

Prototype a reversible menu replacement, a pinned-tab close confirmation and a command discoverable by an authorized client. Check missing permissions, invalid settings, cancellation, timeout, exceptions, unload and restart. Compare generated documentation to native dispatch and flag an undocumented handler.

Use the [Automation guide](../app/docs/AUTOMATION-API.md) for client authentication and the [Module guide](../app/docs/MODULE-API.md) for the actual permission list. Proposed hooks and tools must not appear as available until the native path and tests agree.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/API-FREEDOM-PLAN.md) includes the earlier proposals, implementation details and revision history.
