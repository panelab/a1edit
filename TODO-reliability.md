# A1Edit reliability checks

Reviewed on 2026-12-21 with the local 0.0.4-beta changes. Mac hardware findings and remaining checks are below.

## P0 · Protect existing work

- [x] **1. Recover unsaved project tabs.** Each dirty tab has its own recovery file, including untitled projects. Switching projects parks the file with its tab. Recovery offers each snapshot in turn. Quitting brings unsaved background projects forward before closing. See [project recovery](src/project.cpp) and the [quit test](tests/ui/project-quit-background.json).
- [x] **2. Preserve previous exports on failure.** Encoding, signing and P2 finalization run in a private directory. [Delivery](src/exportdelivery.h) moves previous output aside while installing the new files and rolls back if a move fails. If restoration is blocked, the error names the backup directory. Tested with a failed second stream rename.
- [x] **3. Limit cleanup to the current export.** Jobs use unique staging directories, serialize replacement of the same basename and reject links or unexpected nested files. Automatic FTP upload uses the job's file list. If an old sequence has extra frames or an existing card has other clips, choose a new destination.

## P1 · Saving and editing

- [x] **4. Preserve Undo and Redo across tab switches.** [History regression test](tests/ui/project-tab-history.json) splits a clip, changes projects, undoes the split and restores it after another switch.
- [x] **5. Warn when crash recovery cannot be written.** Disk write failures leave the last good snapshot intact and retry on the next interval. An unavailable session lock triggers a warning to save manually.
- [x] **6. Separate versions for same-named projects.** Retention includes a digest of the absolute project path. Moving a project starts a new retention group. Earlier backups remain accessible and are excluded from automatic pruning.
- [x] **7. Report caption and XMP failures.** An incomplete export fails before publication. A blocked XMP destination was tested with an existing video. The old video remained intact.
- [x] **8. Preserve the dirty indicator during background saves.** History, media and view revisions distinguish edits even at equal undo depth. The test undoes an edit and makes a different cut before completion.

The [C++ tests](tests/a1edit_tests.cpp) cover recovery from copies of two dirty tabs, a blocked state directory, independent version retention, failed output replacement, sidecars and asynchronous saves. Rollback handles reported file errors. A power failure during a multi-file replacement is outside that guarantee.

## P2 · Timeline and displays

- [x] **9. Reduce thumbnail work during zoom.** Continuous thumbnail sampling updates at most ten times per second during a gesture and catches up at rest. A one-minute synthetic 4K H.264 clip under Xvfb showed 17 ms and 18 ms at the 95th percentile of frame intervals in head-only and continuous modes respectively. All visible tiles loaded after zoom settled. These are single-run software-renderer observations.
- [x] **10. Defer clip cleanup while zooming.** The model reuses slots during zoom and the idle sweep waits for unfinished delegates and loaders. Three concurrent [large timeline runs](tests/ui/timeline-scale.json) completed without the earlier Qt incubation warning.
- [ ] **11. Finish physical input and display checks.** [Mac hardware results](docs/hardware-matrix.md#macbook-pro--2026-12-21) confirm Metal, VideoToolbox, sharp 1× and 2× rendering and injected pinch and wheel handling. Verify a physical trackpad gesture and investigate the normal window snapping back to the external display. Repeat without temporary window flags. Compare the decoded thumbnail image with its expected keyframe.
- [ ] **12. Investigate 4K startup stalls.** On the M3 Pro a single clip produced a 3.41 s initial GUI pause and a two-clip run dropped nine frames early. Measure cold and warm starts separately, trace the first decode and presentation, and check that playback starts without blocking the UI or dropping the initial frames.
