# Building historical source archives

> Historical summary. Consult the [complete original record](https://github.com/broseniroot/rootedbrowser/blob/5c24980b8d886d26a956c30c677966fce5d1cf62/docs/archive/BUILD-MANUAL-worker-archives.md) for the exact revision, evidence and earlier instructions.

This procedure predates the repository-based workflow. Use the [current build instructions](../../README.md#building-from-source) for new development. The command excerpts below refer to the earlier directory layout and may assume machine-specific paths.

## Historical workflow

1. Confirm the Windows toolchain, matching CEF distribution, Python and build utilities. Identify the exact source archive and baseline.
2. Keep the existing source tree recoverable. Use a separate working directory for the incoming snapshot. Compare its directory layout before integrating files.
3. Close the test instance before relinking. A running executable can leave the linker unable to replace its output.
4. Regenerate UI resources from the matching source revision. Verify that native headers, packaged pages and API artifacts belong to that same snapshot.
5. Compile the Release target under MSVC. Separate compiler errors from stale build directories and mismatched dependencies.
6. Run offline tests and verify the resulting executable on Windows with a disposable profile. Check shutdown and remaining child processes.
7. For review, include the source revision, reproduction steps and test results. Exclude local profiles, diagnostics, caches and credentials.

On failure, return to the verified baseline in a separate directory and repeat the failing step. Do not mix generated resources from different snapshots.

## Original examples

```bash
taskkill //F //IM rooted.exe
```

```bash
unzip -o -q newdesign/senoos-r8944-summary.zip -d . && echo INSTALLED
```

```
API contract: api-XXXXXXXXXX… 26 permissions, 104 methods, 21 help topics checked
Built 65 drop-in resources and preview.html; whitelist OK
```

```bash
cmake --build build --config Release
```

```bash
cmake -S app -B build -G "Visual Studio 17 2022" -A x64
cmake --build build --config Release
```

```bash
cd build/Release && (./rooted.exe &)
```
