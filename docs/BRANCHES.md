# ROOTED branches and recovery

Use `main` as the integration branch. The [historical branch layout](archive/BRANCHES-2026-10-13.md) describes the earlier staging process.

## One branch per change

Start from the current remote branch. Use a short `feature/`, `fix/`, `docs/` or `refactor/` name.

```bash
git fetch origin --tags
git switch -c fix/short-description origin/main
```

Follow the [contribution guide](../CONTRIBUTING.md). Open a pull request against `main` with verification results and outstanding manual checks. Review [Checks](../.github/workflows/checks.yml) for the latest revision. For packaging changes, inspect the [installer workflow](../.github/workflows/installer.yml) and run it manually if needed. Reserve release tags for approved releases.

Merge with history intact. Before removing a completed branch, fetch again and verify that its latest remote commit is included in `origin/main`. Stop if the branch has advanced.

## Archive and recovery

Keep [archive tags](https://github.com/broseniroot/rootedbrowser/tags) in place. Some retain independent development histories.

| Snapshot | Tag | Commit |
| --- | --- | --- |
| Former main, 8.9.9.6 | `archive/backup/main-8.9.9.6` | `22c0df4d29ae9e18caa0c428544995fb95b8d1e2` |
| 8.9.10.12 baseline | `archive/stage/session-osr-8.9.10.12` and `archive/backup/8.9.10.12-pr31-f169b11` | `f169b11b139e0a7c1c46fe14e95d61694dd34ddf` |
| 8.9.10.19 before integration | `archive/stage/osr-fixes-8.9.10.19` | `46dccf05c6c659ca86574d76ba3b7cdd53016442` |

Inspect 8.9.10.12 in a separate worktree using an unused directory.

```bash
git fetch origin --tags
git worktree add --detach ../rooted-rollback refs/tags/archive/stage/session-osr-8.9.10.12
git -C ../rooted-rollback rev-parse HEAD
```

Bring fixes back through a new pull request from current `main`. Preserve the existing history.

## Before branch cleanup

Check remote branches, archive tags and open pull requests. Compare full commit IDs. If an archived branch has moved, retain the branch while reviewing the additional commits and preserve the new snapshot under a distinct tag. Recheck tags after cleanup.

```bash
git ls-remote --heads origin
git ls-remote --tags origin 'refs/tags/archive/*'
git log -1 --oneline origin/main
```
