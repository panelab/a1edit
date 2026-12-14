# Flatpak

`io.github.panelab.a1edit.yml` builds A1Edit as a Flatpak on the KDE 6.11
runtime, with FFmpeg 8.1 (x264, x265, and the SDK's AV1, VP9, Opus and other
codecs) built in. `io.github.panelab.a1edit.metainfo.xml` is what Flathub,
GNOME Software and KDE Discover show. `screenshots/` holds its pictures.

## Build and run locally

```sh
flatpak install --user flathub org.kde.Sdk//6.11 org.kde.Platform//6.11
flatpak-builder --user --install --force-clean build-flatpak flatpak/io.github.panelab.a1edit.yml
flatpak run io.github.panelab.a1edit
```

The first build takes a while (FFmpeg and x265); later ones reuse
`.flatpak-builder/`. CI builds the same manifest for x86_64 and aarch64
(`.github/workflows/flatpak.yml`) and keeps the `.flatpak` bundles as
artifacts.

Before submitting, lint the manifest and metadata the way Flathub does:

```sh
flatpak install --user flathub org.flatpak.Builder
flatpak run --command=flatpak-builder-lint org.flatpak.Builder manifest flatpak/io.github.panelab.a1edit.yml
flatpak run --command=flatpak-builder-lint org.flatpak.Builder appstream flatpak/io.github.panelab.a1edit.metainfo.xml
```

## Publishing on Flathub (once)

1. Release a version that has this folder in it (the release tag must
   contain `flatpak/io.github.panelab.a1edit.metainfo.xml`).
2. Write the submission manifest, which builds that tag:

   ```sh
   bin/flathub-manifest v0.0.3-beta > io.github.panelab.a1edit.yml
   ```

3. Fork [flathub/flathub](https://github.com/flathub/flathub), branch from
   its `new-pr` branch, add that file, and open a pull request against
   `new-pr` titled "Add io.github.panelab.a1edit". The
   [submission guide](https://docs.flathub.org/docs/for-app-authors/submission)
   has the checklist. Reviewers check the permissions in `finish-args`:
   `--filesystem=home` and removable drives are there because projects refer
   to media by path.
4. Once it's merged, Flathub creates `flathub/io.github.panelab.a1edit` and
   gives you write access. Verify the app on flathub.org (the `io.github.panelab`
   prefix is checked against the panelab GitHub organization).

## Later releases

Nothing to do. The `x-checker-data` that `bin/flathub-manifest` adds lets
Flathub's update bot open a pull request in `flathub/io.github.panelab.a1edit`
for each new `v*` tag; merging it publishes the update. Add a `<release>`
entry to the metainfo for each version so the store shows what changed.

The bot only moves the source to the new tag. A change to the manifest
itself (permissions in `finish-args`, modules, the runtime version) has to be
made by hand in `flathub/io.github.panelab.a1edit` too.
