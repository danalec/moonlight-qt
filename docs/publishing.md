# Publishing

This fork lives in two places and contributes back upstream. Each destination
has one job.

| Destination | Holds | Remote |
|---|---|---|
| Forgejo — `danalec/moonlight-qt` | The full history, the working branch, everything in progress. Public. | `forgejo` |
| GitHub — `danalec/moonlight-qt` | The mirror of the fork, plus the branch used for the upstream pull request. | `origin` |
| Upstream — `moonlight-stream/moonlight-qt` | Only what is ready to be reviewed: one focused commit per topic. | — |

## Order of sending

1. **Work in the fork**, on `master`. Commit in small, reviewable steps.
2. **Push to Forgejo first.** The history lives there; the Forgejo push is the
   one that must not be lost.
3. **Push to GitHub**, so the fork and the upstream pull request stay in sync.
4. **Open the pull request from a branch**, never from `master`:
   `feature/<topic>` branched off upstream `master`, one commit, then
   `gh pr create --repo moonlight-stream/moonlight-qt --head danalec:<branch> --base master`.
5. **Keep the branch in sync** with `master` as it moves.

## Rules for the upstream pull request

| Include | Keep out |
|---|---|
| The code and the settings UI. | The `.ts` translation files — Weblate owns them. |
| One commit per topic, imperative subject line. | Documentation added for the fork. |
| The feature, at its upstream-facing default. | Submodule bumps that need an unpublished release. |
| A test plan that states what was verified **and what was not**. | Secrets of any kind: they belong in the host, not in the client. |

Notes:

- The upstream workflow does not run for a first-time contributor until a
  maintainer approves it, so a PR can sit with no checks.
- The upstream README is the upstream's; keep fork-specific notes in `docs/`.
- When the upstream pull request is merged, rebase `master` on upstream
  `master` and drop the now-duplicated commits.

## Checklist before sending

```text
[ ] git status                 -> only intended files
[ ] build succeeds             -> same toolchain as CI (Qt 6 on Linux)
[ ] Forgejo push done first
[ ] GitHub push done
[ ] PR branch rebased on upstream master, single commit
[ ] PR body: what changed, host requirements, what was not tested
```
