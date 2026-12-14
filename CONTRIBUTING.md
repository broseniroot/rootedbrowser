# Contributing to ROOTED

Use a fresh checkout of [broseniroot/rootedbrowser](https://github.com/broseniroot/rootedbrowser). The [project guide](PROJECT-GUIDE.md) maps native services, internal pages and the build system.

## Start a change

```bash
git fetch origin --tags
git switch -c fix/short-description origin/main
```

Use `feature/`, `fix/`, `docs/` or `refactor/` for focused work. Keep existing commits and other contributors’ changes intact. The [branch guide](docs/BRANCHES.md) covers archive tags and recovery.

- Edit UI files in `app/ui-source/`. Run `python app/ui-source/build.py app` and include tracked outputs with their inputs.
- For API changes, review `app/api/rooted-api.source.json`, the native dispatcher and help topics together. Run `python app/ui-source/build.py app --update-api` and review the new contract and generation lock.
- Keep the product version in [version.h](app/src/version.h). Reserve version changes for a planned build.
- Include third-party notices for new dependencies. Check that required files reach the installer manifest.

## Verify and review

Follow [Development and testing](README.md#development-and-testing). Run the relevant suites, repeat generation from a clean commit and check `git status --short`. Keep regression assertions meaningful. When a check fails, distinguish a changed contract from a product regression before updating a fixture.

Open a pull request against `main`. State the user-visible change, affected platforms, test results and any manual steps still needed. For native or installer work, review the [Windows workflow](.github/workflows/installer.yml) on the same revision. Compare the installer hash with its sidecar before testing. Merge with history intact and remove the finished branch after verifying the result.

## Report a problem

Include the version, Windows build, display scale, tab position, reproduction steps, expected behavior and observed result. Use a clean profile and sample data. Remove account names, private URLs, local paths, messages and credentials from screenshots and logs. Keep real profiles, provider keys and automation tokens out of commits, issue reports and CI output.
