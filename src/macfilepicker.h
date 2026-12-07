#pragma once

// macOS: open and save panels straight from AppKit (macfilepicker.mm).
// Qt's FileDialog filters the native panel through its own delegate, which
// runs QDir::match against every name pattern for every file the panel
// lists, on the main thread: a folder of thousands of files made Import
// (Ctrl+I) slow to show. Here the panel filters by content type itself
// (UTTypes for movies, audio, images and each extension, raw formats too)
// and nothing of ours runs per file. Opened as a sheet on the window, async.
#if defined(__APPLE__)

#include "filepicker.h"

class MacFilePicker : public FilePicker {
    Q_OBJECT

public:
    using FilePicker::FilePicker;
    void openFiles(const QString &purpose, const QString &title, bool multiple, const QString &filterName,
                   const QStringList &patterns) override;
    void saveFile(const QString &purpose, const QString &title, const QString &suggestedName, const QString &filterName,
                  const QStringList &patterns) override;
    // Where the next panel opens (the last folder imported from).
    Q_INVOKABLE void setDirectory(const QString &folder) { m_directory = folder; }
    // Import also takes folders (each comes in as a bin, as a drop does).
    Q_INVOKABLE void setChooseDirectories(bool on) { m_directories = on; }

private:
    QString m_directory;
    bool m_directories = false;
};

namespace macpanels {
// For the open-time measurement (A1EDIT_BENCH_IMPORT): whether a file panel
// window is on screen, and closes any.
bool panelVisible();
void cancelPanels();
}

#endif
