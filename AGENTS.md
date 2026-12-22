# Working on Couch

Couch (repo `couch-for-omarchy`, command `couch`, installed per user by `bin/install` into `~/.local/bin`) is a big-screen home for Omarchy, in C++17 and Qt 6 Quick, built with CMake. Users get releases only (tag `vX.Y.Z` plus a GitHub release whose notes Couch shows), never main; see "Building and tests" in the README.

## Keep the README current

The README is part of every change. Any change a user can see or configure (a feature, a control, a setting, a dependency, a command, a network connection) updates README.md in the same change: the highlights, the features, the network connections, and the requirements as needed. Keep it short: how to use Couch is in the app's own help (Start or ?), so the README does not repeat controls or settings. When a change alters what a GIF or the screenshot in docs/ shows, update the scene in `tools/record-demos` too and say which scenes need recording again (`tools/record-demos <scene>`), since recording needs the real desktop.

## Conventions

- Couch runs only on Omarchy and uses Omarchy's own commands wherever one exists.
- Its look follows Omarchy's shell (/usr/share/omarchy/shell): corner radius is exactly Hyprland's rounding (`theme.radius`), colors and font come from the current theme, live.
- Comments explain why, in plain English.
- Every user-visible string goes through qsTr()/tr(), and `tools/i18n-sync` lists it in src/i18n/en.json; it gets an Italian entry in src/i18n/it.json, and the other languages a translation (`tools/i18n-sync` names what is missing). The test catalogsMatchTheSources fails until they agree.
- Long-running commands run asynchronously; the UI thread never waits on a process.
- Pure logic lives in static functions with tests in tests/couch_tests.cpp.
- `bin/build` and `bin/test` must pass with no new warnings.
- Never run `couch` against the live desktop from an automated session: it takes over the screen. Offscreen check:
  `env -u HYPRLAND_INSTANCE_SIGNATURE XDG_RUNTIME_DIR=$(mktemp -d) QT_QPA_PLATFORM=offscreen timeout 5 ./build/couch`
