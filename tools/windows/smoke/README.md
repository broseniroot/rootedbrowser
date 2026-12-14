# Windows build and first-run smoke test

These scripts **prepare** a test. They do not install ROOTED, enable Windows features,
launch a Sandbox on the host or infer success from a screenshot. The browser is
started only inside a fresh Windows Sandbox after you open a generated file.
Never run Guest.ps1 on a normal desktop. Changing LOCALAPPDATA alone would
not isolate ROOTED: it uses Windows known folders and HKCU.

## Dry plan

From the repository root, in PowerShell 7:

    pwsh -NoProfile -File tools/windows/smoke/Test-SmokePlan.ps1
    pwsh -NoProfile -File tools/windows/smoke/NativeSmoke.ps1

This checks syntax, scenario coverage, the XML plans and read-only mappings, **not**
a Windows compile or launch. On non-Windows platforms the test also checks refusal
to build or launch the guest. Dry-run paths are examples, not runnable files.

## Build on Windows x64

Use a trusted, committed checkout, PowerShell 7, Git, Windows tar, Python 3,
CMake 3.21+, Visual Studio 2022 with Desktop development with C++ and the Windows
SDK. Prepare the same Windows x64 minimal CEF distribution pinned in app/CMakeLists.txt.
Use a Windows edition with [Windows Sandbox](https://learn.microsoft.com/windows/security/application-security/application-isolation/windows-sandbox/windows-sandbox-configure-using-wsb-file)
already available and allow several GB of temporary space.

    pwsh -NoProfile -File tools/windows/smoke/NativeSmoke.ps1 -Build

Pass -CefRoot followed by the unpacked SDK directory if it is not in the default
cef_engine location. The script exports **HEAD**, not uncommitted changes,
to a new temporary directory. It checks the API contract, generates resources,
builds the Release rooted target and compares staged UI bytes. Optional speech
recognition is off to avoid fetching whisper.cpp; this is not a release package
or a test of optional media dependencies. No SDK, installer or feature is installed.
Keep the printed revision and directory for the record.

## Run each case manually

1. Inspect the generated .wsb files and their payload. Only the fresh Release
   directory and guest script are mapped, read-only. Networking, clipboard,
   microphone, camera and printer redirection are disabled.
2. Open **one** .wsb file. Follow the guest console instructions and type
   PASS only after verifying the displayed state. Keep the browser open until
   prompted, then close all its windows normally. Never start an import, sign in,
   enable services, browse externally or map another folder.
3. Record the case, revision, Windows build, display scale, visible result and
   final guest console result. A script policy block, missing dependency, unexpected
   account/path or unavailable Sandbox means **not verified**, not a pass. Do not
   relax the policy, change account checks or substitute the host desktop.
4. Close the Sandbox to discard all test state before opening the next file.
   When finished, remove only the temporary host directory printed for this run.
   The host receives no guest profile, logs or registry export.

| Case | Expected manual result and checks |
| --- | --- |
| English | New setup defaults to English; Light, Skip, restart; no second setup. |
| Russian | Synthetic installer hint, Russian, Dark; open import selection only. The hint is consumed; restart without importing. |
| Legacy | Only a synthetic legacy marker; Russian, no setup, select English in Settings and restart. |
| Restore | Synthetic local Settings tab and pending setup; restore prompt takes priority. |
| Explicit | A local Settings URL takes priority over setup. |
| Private | Private New Tab without setup. |
| Interrupted | Exit after choosing Russian; pending setup resumes in Russian; choose System and Skip. |

For each launch the guest checks for a window, normal process exit and the
exact locale/pending file, plus the saved theme where chosen. Screen contents
remain an operator check. This protocol does not exercise an installer,
a real legacy profile, data migration, or an online site.
