# Releasing A1Edit

Versions follow [Semantic Versioning](https://semver.org/): `MAJOR.MINOR.PATCH`,
with a pre-release label while the app is in testing.

| Version        | Means                                              |
| -------------- | -------------------------------------------------- |
| `0.0.1-beta`   | first public beta                                  |
| `0.0.2-beta`   | the next beta: fixes and features                  |
| `0.1.0-beta.1` | a beta of a bigger step                            |
| `0.1.0-rc.1`   | release candidate: no new features, only fixes     |
| `0.1.0`        | release                                            |
| `0.1.1`        | fixes only                                         |

Before 1.0.0, a MINOR step may change project files or settings in ways
older versions can't read; say so under **Breaking** in the changelog.

## Where the version lives

`VERSION` at the repository root, one line, no `v`. CMake, qmake, the app
(`A1Edit --version`, About, logs), and every package read it:

- macOS: `A1Edit-<version>-<arch>.dmg`
- Windows: `A1Edit-<version>-windows-x64-setup.exe` and `.zip`
- Linux: `A1Edit-<version>-<arch>.AppImage` and `a1edit_<version>_<arch>.deb`
  (the package itself is `0.0.1~beta`, which Debian orders before `0.0.1`)

`pkgbuild/PKGBUILD` drops the hyphen (`0.0.1beta`); change it by hand.

## Making a release

1. Move the entries under `## [Unreleased]` in `CHANGELOG.md` to a new
   `## [<version>] - <date>` section, and update the links at the bottom.
   Add a `<release>` for it to `flatpak/io.github.panelab.a1edit.metainfo.xml`.
2. Set `VERSION` (and `pkgbuild/PKGBUILD`'s `pkgver`).
3. Merge to `master`, then tag that commit and push the tag:

   ```sh
   git tag -a v0.0.2-beta -m "A1Edit v0.0.2-beta"
   git push origin v0.0.2-beta
   ```

The `build` workflow builds and tests every platform, checks that the tag
matches `VERSION`, and publishes a GitHub release titled `A1Edit v<version>`
with every package, `SHA256SUMS.txt`, and notes taken from the changelog
section followed by the merged pull requests, grouped by their labels
(`.github/release.yml`: breaking changes, features, fixes, performance and
so on; `skip-changelog` leaves one out). Betas, release candidates and
releases become the latest release (the website and README download links
follow it); `-alpha`, `-nightly` and `-dev` versions are marked pre-releases.

If a platform's job fails or never gets a runner (GitHub's Apple Silicon
Macs are often short), the release is still published with the other
platforms, but it doesn't become the latest release: the previous one stays,
so update checks and download links keep working everywhere. Re-run the
failed jobs from the workflow run's page (or `gh run rerun <run-id>
--failed`): the missing packages are added to the same release,
`SHA256SUMS.txt` is refreshed, and with all six platforms in it becomes the
latest. To go ahead without a platform: `gh release edit v<version> --latest`. Files already in the release
are never deleted or replaced, even when a re-run rebuilt them, because
winget, Homebrew, Scoop and the AUR have pinned their checksums. A broken
package is fixed with a new version, not by swapping the file: winget keeps
the checksum it accepted, so a swapped installer would fail to install.

## Updates

The release job also writes one update feed per package,
`appcast-<platform>.xml` (`bin/make-appcast`), which installed copies read
from the latest release (`src/updater.h`). Each package in a feed is signed
with the EdDSA key in the `SPARKLE_ED_PRIVATE_KEY` repository secret;
the public half is `assets/sparkle-public-key.txt` and `kPublicKey` in
`src/updater.cpp`. Without the secret no feed is written and nobody is
offered the release. Keep a copy of the private key somewhere safe: a
release signed with a new key is refused by every installed copy, so a lost
key means everyone downloads the next version by hand.

The packages bundle ONNX Runtime 1.22.0 (`bin/fetch-onnxruntime`, and the
Windows script), checked against the same SHA-256 sums as the app's own
download in `src/aimodels.cpp`; change both together.

## Package managers

`bin/package-manifests` writes the Homebrew cask, the Scoop manifest, the
AUR `PKGBUILD` and `.SRCINFO`, and the winget manifests for a version from
the release's `SHA256SUMS.txt`:

- **Homebrew** ([panelab/homebrew-tap](https://github.com/panelab/homebrew-tap))
  and **Scoop** ([panelab/scoop-bucket](https://github.com/panelab/scoop-bucket))
  each have an hourly `Update` workflow that runs the script for the latest
  release and commits any change, so they follow a release within the hour.
  Run it at once with `gh workflow run update.yml --repo panelab/homebrew-tap`
  (or `panelab/scoop-bucket`).
- **AUR** (`a1edit-bin`): the release job pushes the new `PKGBUILD` with the
  `AUR_SSH_PRIVATE_KEY` secret, an SSH key added to the maintainer's AUR
  account. Without the secret, push it by hand:

  ```sh
  bin/package-manifests --version <version> --sums SHA256SUMS.txt --out m
  git clone ssh://aur@aur.archlinux.org/a1edit-bin.git
  cp m/aur/PKGBUILD m/aur/.SRCINFO a1edit-bin/
  git -C a1edit-bin commit -am "a1edit-bin <version>" && git -C a1edit-bin push
  ```

- **winget** (`PaneLabs.A1Edit` in
  [microsoft/winget-pkgs](https://github.com/microsoft/winget-pkgs)): the
  release job runs `bin/winget-submit`, which opens a pull request there
  from the fork of the account whose token is in the `WINGET_TOKEN` secret
  (a classic token with the `public_repo` scope). Microsoft's bot installs
  it in a VM, and a moderator merges it within a few days. The first pull
  request asks that account to sign Microsoft's CLA once. Without the
  secret, submit by hand:

  ```sh
  bin/package-manifests --version <version> --sums SHA256SUMS.txt --out m
  bin/winget-submit m/winget/manifests/p/PaneLabs/A1Edit/<version> <version>
  ```

- **Flathub** (`io.github.panelab.a1edit`): Flathub builds from source, from
  its own `flathub/io.github.panelab.a1edit` repository, and its bot opens a
  pull request there for every new tag. Merge it to publish. Setting it up
  the first time is in [flatpak/README.md](flatpak/README.md). Add a
  `<release>` entry to `flatpak/io.github.panelab.a1edit.metainfo.xml` with
  each version.

Pre-releases (`-alpha`, `-nightly`, `-dev`) aren't the latest release, so none
of them reach a package manager. `install.sh` and `install.ps1` always fetch
the latest release.

Scoop and the AUR put a `no-update-check` file beside the program, which
turns off A1Edit's own updates (`src/updater.h`): those package managers
update A1Edit themselves.

## Licensing review before tagging

Tagging publishes automatically. Before creating a tag, inspect the candidate
packages for every platform and architecture.

1. Inventory the actual libraries, Qt modules and plugins, codecs, updater,
   runtime, fonts, icons and any bundled weights. Record versions, upstream
   revisions, licenses, changes and checksums. Check redistribution rights.
2. Match each external FFmpeg archive to its upstream build commit, patches
   and all codec sources. The moving BtbN latest URL and the binary digest
   alone do not supply source. Retain the exact inputs, including Qt sources,
   configuration, build scripts and any required installation information.
3. Rebuild from the collected sources. Provide equivalent download access
   alongside binaries, with clear versioned links in the release notes.
   CI generates repository source, license files, FFmpeg records and macOS
   codec inputs only. Supply the remaining corresponding source separately
   before publishing. Check prior releases for missing materials too.
4. Inspect installed packages for license texts and copyright notices.
   Verify Qt library replacement where applicable. Review codec patents
   for the intended markets separately from software copyright.
