// macOS open and save panels without Qt's per-file filter (see the header).

#include "macfilepicker.h"

#include <QPointer>
#include <QSet>
#include <QUrl>

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

namespace {
// The extensions in patterns like "*.mov" (lower case, once each); empty
// when they allow everything ("*" or none).
QStringList extensionsOf(const QStringList &patterns, bool *anything)
{
    QStringList out;
    QSet<QString> seen;
    *anything = patterns.isEmpty();
    for (const QString &pattern : patterns) {
        if (pattern == "*" || pattern == "*.*") {
            *anything = true;
            continue;
        }
        if (!pattern.startsWith("*."))
            continue;
        const QString ext = pattern.mid(2).toLower();
        if (!ext.isEmpty() && !seen.contains(ext)) {
            seen.insert(ext);
            out.append(ext);
        }
    }
    return out;
}

// Content types for the extensions, plus the broad movie/audio/image types
// when they ask for media: what the panel matches against itself.
// Cached per filter set so repeated File > Import opens don't repeat 40+
// LaunchServices UTType lookups on the main thread.
NSArray<UTType *> *typesFor(const QStringList &extensions, bool media) API_AVAILABLE(macos(11.0))
{
    static NSMutableDictionary<NSString *, NSArray<UTType *> *> *cache = [NSMutableDictionary dictionary];
    const QString keyStr = (media ? QStringLiteral("M|") : QStringLiteral("F|")) + extensions.join(QLatin1Char(','));
    NSString *key = keyStr.toNSString();
    if (NSArray<UTType *> *hit = cache[key])
        return hit;
    NSMutableArray<UTType *> *types = [NSMutableArray array];
    if (media) {
        [types addObject:UTTypeMovie];
        [types addObject:UTTypeAudio];
        [types addObject:UTTypeImage];
    }
    for (const QString &ext : extensions) {
        // Raw and camera formats the system doesn't know get a dynamic type
        // for their extension, which the panel matches the same way.
        if (UTType *type = [UTType typeWithFilenameExtension:ext.toNSString()])
            [types addObject:type];
    }
    NSArray<UTType *> *result = [types copy];
    cache[key] = result;
    return result;
}

NSWindow *hostWindow()
{
    NSWindow *window = [NSApp keyWindow];
    if (!window || [window isKindOfClass:[NSPanel class]])
        window = [NSApp mainWindow];
    return window;
}

void present(NSSavePanel *panel, void (^done)(NSModalResponse))
{
    if (NSWindow *window = hostWindow(); window && ![window attachedSheet])
        [panel beginSheetModalForWindow:window completionHandler:done];
    else
        [panel beginWithCompletionHandler:done];
}
}

void MacFilePicker::openFiles(const QString &purpose, const QString &title, bool multiple, const QString &,
                              const QStringList &patterns)
{
    NSOpenPanel *panel = [NSOpenPanel openPanel];
    panel.message = title.toNSString();
    panel.title = title.toNSString();
    panel.canChooseFiles = YES;
    panel.allowsMultipleSelection = multiple;
    panel.canChooseDirectories = m_directories;
    panel.resolvesAliases = YES;
    bool anything = false;
    const QStringList extensions = extensionsOf(patterns, &anything);
    if (!anything && !extensions.isEmpty()) {
        // Media when the list has movie or picture extensions in it.
        const bool media = extensions.contains("mov") || extensions.contains("mp4") || extensions.contains("png");
        if (@available(macOS 11.0, *)) {
            panel.allowedContentTypes = typesFor(extensions, media);
        } else {
            NSMutableArray<NSString *> *types = [NSMutableArray array];
            for (const QString &ext : extensions)
                [types addObject:ext.toNSString()];
            panel.allowedFileTypes = types;
        }
    }
    if (!m_directory.isEmpty())
        panel.directoryURL = [NSURL fileURLWithPath:m_directory.toNSString() isDirectory:YES];
    m_directories = false; // per open
    // A block captures a C++ reference as a reference, and `purpose` would
    // dangle by the time the panel ends: capture a copy.
    const QString purposeCopy = purpose;
    QPointer<MacFilePicker> self(this);
    present(panel, ^(NSModalResponse response) {
        const QString &purpose = purposeCopy;
        if (!self)
            return;
        if (response != NSModalResponseOK) {
            emit self->canceled(purpose);
            return;
        }
        QStringList paths;
        for (NSURL *url in panel.URLs)
            paths.append(QString::fromNSString(url.path));
        if (!paths.isEmpty())
            self->m_directory = QUrl::fromLocalFile(paths.first()).adjusted(QUrl::RemoveFilename).toLocalFile();
        emit self->picked(purpose, paths);
    });
}

void MacFilePicker::saveFile(const QString &purpose, const QString &title, const QString &suggestedName, const QString &,
                             const QStringList &patterns)
{
    NSSavePanel *panel = [NSSavePanel savePanel];
    panel.title = title.toNSString();
    panel.message = title.toNSString();
    panel.nameFieldStringValue = suggestedName.toNSString();
    panel.canCreateDirectories = YES;
    bool anything = false;
    const QStringList extensions = extensionsOf(patterns, &anything);
    if (!anything && !extensions.isEmpty()) {
        if (@available(macOS 11.0, *))
            panel.allowedContentTypes = typesFor(extensions, false);
        panel.allowsOtherFileTypes = YES;
    }
    const QString purposeCopy = purpose; // see openFiles
    QPointer<MacFilePicker> self(this);
    present(panel, ^(NSModalResponse response) {
        const QString &purpose = purposeCopy;
        if (!self)
            return;
        if (response != NSModalResponseOK || !panel.URL) {
            emit self->canceled(purpose);
            return;
        }
        emit self->picked(purpose, {QString::fromNSString(panel.URL.path)});
    });
}

namespace macpanels {
bool panelVisible()
{
    for (NSWindow *window in [NSApp windows])
        if ([window isKindOfClass:[NSSavePanel class]] && window.isVisible)
            return true;
    return false;
}

void cancelPanels()
{
    for (NSWindow *window in [NSApp windows])
        if ([window isKindOfClass:[NSSavePanel class]] && window.isVisible)
            [(NSSavePanel *)window cancel:nil];
}
}
