# Module API v2 specification history

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/app-docs/TZ-MODULE-API-V2.md) for the exact revision, evidence and earlier instructions.

The proposal aimed to give native dispatch, module scripts, automation and AI one discoverable description of browser capabilities. The [generated reference](../../../app/docs/MODULE-API.md) supersedes this specification for method availability and parameter validation.

| Surface | Proposed responsibility |
| --- | --- |
| UI | Register, update and remove owned mounts in named internal page slots. |
| System | Read permitted variables and observe changes with a deny policy for private values. |
| AI | Separate panel state, preferences, provider requests and task controls. |
| Browser | Expose window state, titles, layout and reversible overrides. |
| Media | List, inspect and control reported page media. |
| Hooks | Declare request rules and distinguish observation from modification. |
| Design | Limit a temporary override to the granted scope. |
| Events | Deliver named changes for tabs, navigation, AI, media and widgets. |

Verify each grant, subscription, error and cleanup path independently. A registered name can represent a partial, experimental or unavailable operation. Never infer live implementation from this historical requirements list.
