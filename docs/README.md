# Moonlight PC (fork) — documentation

| Document | Covers |
|---|---|
| [installing.md](installing.md) | The installer's directives: prerequisites, dependency fetch, build order, and what the Windows installer actually installs. |
| [clipboard-sync.md](clipboard-sync.md) | Clipboard synchronization with the host: triggers, setting, host requirements, troubleshooting. |
| [mouse-scroll.md](mouse-scroll.md) | Mouse wheel scroll scaling: Windows system-line matching, manual multipliers, precision, CLI option. |
| [publishing.md](publishing.md) | The order of sending: which remote receives what, and the rules for the upstream pull request. |

Build artifacts are produced by the scripts in `scripts/`; the Windows installer is
defined in `wix/`; the dependency fetchers are `setup-deps.ps1` (Windows) and
`setup-deps.py` (macOS, Steam Link).
