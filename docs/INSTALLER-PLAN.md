# Windows installer

ROOTED uses Inno Setup. Start with `installer/rooted.iss` for the package definition and `installer/code/` for the Pascal implementation. The [build guide](../README.md#building-from-source) covers the browser build. Review the [installer workflow](../.github/workflows/installer.yml) for the corresponding packaging steps.

## Package layout

Keep installed binaries, the per-user profile and installation metadata separate. Stage the matching CEF runtime, browser resources, helper programs, icons and required third-party notices together. Check the bundled Node runtime used by MCP independently of any system Node installation. Use the product version from [version.h](../app/src/version.h) throughout the installer and browser.

The staging script writes an ASCII manifest with SHA-256, byte count and relative path separated by tabs. The installer reads `installer/install-manifest.txt`. Verify paths and content before committing files. A checksum can detect a changed artifact but cannot identify its publisher. The unsigned installer can trigger SmartScreen.

## Setup and maintenance

| State | Behavior to verify |
| --- | --- |
| New install | Select installation scope, location, shortcuts, profile and optional import. |
| Upgrade | Retain data and previous tasks. Do not repeat initial import. |
| Same version | Offer repair, modify or uninstall. Repair counts damaged files using SHA-256. |
| Newer version already installed | Warn before downgrading. Silent downgrade requires explicit opt-in. |
| Registration without binaries | Offer repair or cleanup of stale registration and shortcuts. |

The Modify entry uses the installed copy of RootedSetup.exe. Only target processes whose executable path belongs to this installation. Request a normal window close and wait 15 seconds before prompting about remaining processes. Leave unrelated Node processes running.

## Transaction and rollback

Setup extracts into `.rooted-pending`. CommitPendingFiles checks the complete payload, moves old files into `.rooted-backup` and installs replacements. Registry and shortcut operations depend on CommitOk. After success, remove obsolete files and the backup. A blocked replacement must restore the previous version and return exit code 9. On a subsequent launch, clear staging left by an interrupted extraction.

## Profile handling

Look for `.rooted-profile`. Older profiles can be identified by mcp.dat, session.json or Local State. A clean setup renames the existing directory with a timestamped Rooted.backup prefix. Reuse preserves it. Import supports Chrome, Edge, Brave, Opera, Vivaldi and Firefox. Read the default browser choice without changing it.

Uninstallation keeps user data by default in silent mode. Explicit deletion is restricted to the marked profile. Remove a link itself without following it to another directory. Verify retention and removal separately on disposable data.

## Command-line options

| Option | Meaning |
| --- | --- |
| `/CURRENTUSER`, `/ALLUSERS` | Select installation scope. |
| `/DIR=`, `/TASKS=`, `/LOG=` | Set location, selected tasks and setup log. |
| `/VERYSILENT`, `/SUPPRESSMSGBOXES` | Use Inno Setup unattended controls. |
| `/PROFILE=reuse` or `/PROFILE=clean` | Reuse a profile or preserve a backup and start fresh. |
| `/IMPORT=` | Choose a supported browser by lowercase name or none. |
| `/ALLOWDOWNGRADE` | Explicitly allow a downgrade. |
| `/UPDATE` | Update an existing installation and restart ROOTED if it was open. |
| Uninstaller `/DRYRUN` | Log intended actions only. |
| Uninstaller `/DELETEPROFILE` | Explicitly request profile removal during silent uninstall. |

## Validation

Run `python app/tests/installer_stage1_offline.py` and `python app/tests/installer_iss_offline.py`. Use a disposable Windows VM for native integration. Cover per-user and machine installs, paths containing spaces, locked files, interrupted extraction, repair, upgrade, stale registrations, profile backup and uninstallation. Confirm the application starts and that shortcuts, version metadata and the payload manifest agree.

## Historical record

This English edition condenses the engineering notes. The [original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/INSTALLER-PLAN.md) includes the earlier proposals, implementation details and revision history.
