# ROOTED developer guide

Start with the [build instructions](README.md#building-from-source) and the [test matrix](README.md#development-and-testing). Windows x64 is the primary desktop target. The [Linux pilot](docs/linux-pilot.md) has a separate build and a smaller feature set. Check [version.h](app/src/version.h) for the version of your checkout.

## Working on a change

Follow the [contribution guide](CONTRIBUTING.md) and [branch policy](docs/BRANCHES.md). Reproduce problems with a clean test profile. Record the commit, platform, display scale and steps. Keep fixtures synthetic. For changes spanning the native shell and internal pages, check the command on both sides of the bridge.

## Native components

Paths below are relative to [app/src](app/src/).

| Area | Entry points | What to check |
| --- | --- | --- |
| Startup | `rooted_main.cc`, `rooted_app.cc`, `process_lifecycle.*` | Single-instance forwarding, CEF startup and child process shutdown |
| Window and tabs | `shell.cc`, `panels.cc`, `tab_drag.*`, `context_menu.cc` | Command origin checks in `UiCommandHandler::OnQuery`, layout, focus, popup geometry and drag behavior |
| Address bar | `omnibox.*`, `omnibox_policy.h` | URL handling, suggestions, keyboard selection and dismissal |
| Internal pages | `scheme.cc`, `appearance.cc` | Resource allowlist, canonical URLs and theme injection before first paint |
| Storage | `storage.cc`, `private_store.h`, `chat_store.cc`, `memory_store.*` | Profile boundaries, migration, encryption and deletion |
| AI | `ai.cc`, `ai_usage.cc`, `ai_panel_geometry.h`, `devtools.*` | Provider bridge, tool calls, usage accounting and panel sizing |
| Extensions | `automation.*`, `modules.*`, `module_api_v2.*`, `module_ext.*`, `module_host_main.cc`, `mcp.cc` | Permissions, native dispatch, external processes and shutdown |
| Appearance | `design.*`, `design_catalog.inc` | Theme validation, profiles, previews and saved settings |
| Windows integration | `jumplist.cc`, `external_protocol.cc`, `hotkeys.cc`, `installer_integration.cc` | Shortcuts, protocol registration, default browser and uninstall behavior |

## Interface and API generation

Edit [UI sources](app/ui-source/) and run the generator from the repository root.

```sh
python app/ui-source/build.py app
git status --short
```

Review changes in the generated UI and native headers. The standalone preview is useful for layout checks. Exercise native permissions, storage and window behavior in an installed build as well.

For API changes, update [the source contract](app/api/rooted-api.source.json), dispatcher and [help topics](app/docs/browser-help.source.json) together. Run `python app/ui-source/build.py app --update-api` and review the catalog and generation lock. Test with the [example modules](app/examples/modules/) and [design examples](app/docs/examples/).

## Local Windows profile

The default profile is under `%LOCALAPPDATA%\Rooted`. Never attach a real profile to an issue or commit it as a fixture.

| Data | Files and directories |
| --- | --- |
| Browsing | `history.json`, `bookmarks.json`, `settings.json`, `downloads.json`, `session.json` |
| Appearance | `design.json`, `design-profiles.json`, `boot-surface.txt` |
| AI | `ai-config.dpapi`, `ai-usage.dpapi`, `AIChats/`, `AIMemory/` |
| Credentials and integrations | `passwords.dpapi`, `notifications.dpapi`, `mcp.dat`, `mcp/` |
| Modules | `modules/`, `modules-state.json`, `module-host-launch.dpapi`, `automation.json` |
| Filtering | `filters/` |

## Installer and release checks

Review the [installer workflow](.github/workflows/installer.yml) and the staged file list when adding runtime dependencies. Test installation, upgrade and uninstall in a disposable Windows environment. Verify the package hash and check profile retention separately. Keep signing keys and local credentials outside the checkout. See [project status](docs/PROJECT-STATUS.md) for release context.
