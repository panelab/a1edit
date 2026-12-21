# Contributing to A1Edit

Thanks for helping. Bug reports, fixes, features, translations and
testing on real footage all move A1Edit forward.

## Before you start

- **Bugs:** search the [issues](https://github.com/panelab/a1edit/issues)
  first, then open one with the bug template. A short clip or project that
  shows the problem helps most.
- **Features:** open an issue before a large change, so we can agree on the
  behaviour first.
- **Security problems:** don't open a public issue; see [SECURITY.md](SECURITY.md).

## How issues and pull requests move

### Issues

1. **Opened:** use the bug or feature form. A bot labels it `needs-triage`,
   adds a `platform: ...` label from the form, and welcomes first-time
   reporters.
2. **Triaged:** a maintainer adds an `area: ...` label and either
   `confirmed` (reproduced; `needs-triage` comes off), `needs-info` (we need
   something from the reporter), `duplicate` or `wontfix`.
3. **Waiting on the reporter:** when the reporter comments on a `needs-info`
   issue, the label comes off and it goes back to `needs-triage`. With no
   reply for 14 days it gets a reminder, and 7 days later it closes. A
   comment reopens the conversation at any time.
4. **Up for grabs:** `good first issue` marks small, well-described work for
   newcomers; `help wanted` means a pull request is welcome. Say in the issue
   that you're taking it, so two people don't do the same work.

### Pull requests

1. **Branch** from `master` with a prefix that says what it is: `fix/...`,
   `feat/...`, `perf/...`, `docs/...` or `ci/...`. The prefix sets the type
   label, which decides where the change appears in the release notes.
2. **Open** the pull request and fill in the template. Link the issue
   (`Fixes #123`). Draft pull requests are fine for early feedback.
3. **Bots** then:
   - label it by size (`size: XS` to `size: XL`; split anything `XL` if you
     can) and by the areas it touches;
   - welcome you and add `first-time-contributor` on your first one;
   - build and test it on the systems it can affect (`build`): one machine
     each for Linux, Windows and macOS when shared code changes, only macOS
     for `.mm` files, nothing for website or docs changes. `Build result`
     sums that up. master then builds all six machines (with ARM64 and
     Intel Mac), and the Flatpak builds when it or the app's source changes (`flatpak`);
   - run [CodeRabbit](https://coderabbit.ai), an automated reviewer, which
     leaves a summary and comments. Treat them as suggestions: reply
     `@coderabbitai` to discuss one, or resolve it if it doesn't apply.
4. **Review:** a maintainer reviews, usually within a few days. Push fixes to
   the same branch; don't force-push after review starts, so the
   conversation stays readable.
5. **Merge:** a maintainer merges once CI passes and the review is approved.
   The pull request's title becomes its line in the release notes, so make
   the title say what changed for users.
6. **Release:** the change ships in the next tagged release. Its release notes
   group merged pull requests by label (`.github/release.yml`); add
   `skip-changelog` to leave one out, and `breaking` if it changes project
   files or settings.

### Labels

All labels live in `.github/labels.json` and a workflow keeps the repository
in sync with it: change the file, not the labels page.

## Building

You need Qt 6.9 or newer (Qt Quick, Multimedia, Shader Tools), FFmpeg 6 or
newer with its development files, and a C++20 compiler.

On Linux, with qmake:

```sh
bin/build        # build/a1edit
bin/test         # unit tests
bin/uitest-fast  # scripted UI tests under Xvfb
```

On any platform, with CMake:

```sh
cmake -S . -B build-cmake -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build-cmake
ctest --test-dir build-cmake --output-on-failure
```

Packaging scripts: `bin/package-linux.sh` (AppImage and .deb),
`bin/package-macos.sh` (.dmg) and `bin/package-windows.ps1` (installer and .zip).

## Making a change

1. Fork the repo and branch from `master`.
2. Keep the change focused: one feature or fix per pull request.
3. Add a test. Logic goes in `tests/a1edit_tests.cpp`; interface behaviour
   goes in a scripted UI test in `tests/ui/` (see the existing JSON files).
4. Run the unit tests and the UI tests that touch your area.
5. Open a pull request and fill in the template. CI builds and tests on
   the systems your change can affect.

## Code style

- C++20 and Qt 6. Follow the style of the surrounding code: 4-space
  indents, `camelCase` for functions and members, `m_` prefixes on private
  fields in QObject classes.
- Timeline changes go through `edit()` / `editWith()` so they can be
  undone, and multi-step gestures through `beginGesture()` / `endGesture()`.
- User-facing strings are wrapped in `qsTr()` (QML) or `tr()` (C++), so they
  can be translated. After adding strings, run `bin/i18n-extract`.
- Comments explain *why*, in plain sentences.

## Translations

Translations live in `src/i18n/<language>.json`. To add a language, copy an
existing file, translate the values and open a pull request.

## Commit messages

Use a short summary line in the imperative or descriptive form ("Mixer:
Safe During Write"), then a blank line and any detail the diff doesn't
make obvious.

## License

By contributing original code, you agree to license it under both options
in [LICENSE](LICENSE), allowing recipients to choose MIT or GPL-3.0-only.
Only submit code you have the right to license this way.

Identify third-party code,
assets and model weights in your pull request with their origin, version,
license and any changes. Include required notices and build inputs. Check
that redistribution is compatible with the GPLv3 desktop build. Preserve
existing project IDs and import mappings when renaming visible features.
