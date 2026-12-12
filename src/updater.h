#pragma once

// Updates: Help > Check for Updates and a daily check in the background.
//
// Every platform reads a Sparkle appcast from the latest GitHub release
// (appcast-<platform>.xml, written by bin/make-appcast when a release is
// published):
//   macOS    Sparkle 2 (Contents/Frameworks/Sparkle.framework), its own
//            windows, EdDSA-signed .dmg
//   Windows  WinSparkle (WinSparkle.dll beside a1edit.exe), its own windows,
//            EdDSA-signed installer run silently
//   Linux    this class: the AppImage downloads its successor, checks its
//            SHA-256 and replaces itself; a .deb or a source build is told
//            where to download it
// Only packaged builds (CMake -DA1EDIT_UPDATES=ON, as bin/package-* pass)
// check; a development build has no menu item and never asks the network.
// A package manager that updates A1Edit itself (the AUR package, Scoop)
// puts a file named no-update-check beside the program to turn this off.

#include <QObject>
#include <QPointer>
#include <QString>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;
class QFile;
class QCryptographicHash;
class Settings;

namespace updates {
// Sparkle's ordering: numbers compare as numbers, and a version that goes
// on with letters where the other ends is older (0.0.3-beta < 0.0.3).
int compareVersions(const QString &a, const QString &b);

struct Item {
    QString version;      // sparkle:version
    QString shortVersion; // sparkle:shortVersionString
    QUrl url;
    qint64 length = 0;
    QString sha256;       // a1edit:sha256 (the Linux appcast)
    QString notes;        // <description>, HTML
    QUrl page;            // <link>: the release page
};
// The newest item of an appcast; version empty when it has none.
Item parseAppcast(const QByteArray &xml);
// appcast-<os>-<arch>.xml: macos-arm64, windows-x64, linux-x86_64 ...
QString platformId();
} // namespace updates

class Updater : public QObject
{
    Q_OBJECT
    // A packaged build with a way to update: shows the menu item and the
    // preference.
    Q_PROPERTY(bool available READ available CONSTANT)
    // Linux only (Sparkle and WinSparkle show their own windows):
    // idle, checking, current, available, downloading, ready, error.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    // The running AppImage can be replaced in place; otherwise "Download"
    // opens the release page.
    Q_PROPERTY(bool canInstall READ canInstall CONSTANT)
public:
    explicit Updater(Settings *prefs, QObject *parent = nullptr);
    ~Updater() override;

    bool available() const { return m_available; }
    QString state() const { return m_state; }
    QString latestVersion() const { return m_item.shortVersion.isEmpty() ? m_item.version : m_item.shortVersion; }
    QString notes() const { return m_item.notes; }
    QString error() const { return m_error; }
    double progress() const { return m_progress; }
    bool canInstall() const;

    // After the window shows: starts the platform updater, and its daily
    // check when the preference allows.
    void start();
    // Help > Check for Updates: says so even when there's nothing new.
    Q_INVOKABLE void checkNow();
    // Preferences > General > Check for updates automatically.
    Q_INVOKABLE void setAutomatic(bool on);
    // Linux: download, check and swap in the new AppImage.
    Q_INVOKABLE void install();
    // Linux: start the new AppImage and quit.
    Q_INVOKABLE void restart();
    Q_INVOKABLE void skipVersion();
    Q_INVOKABLE void openReleasePage();
    Q_INVOKABLE void cancel();

    QUrl feedUrl() const;

signals:
    void changed();
    void progressChanged();
    // A newer version turned up (Linux; a check asked for by hand also
    // reports "current" and errors).
    void updateFound(bool userAsked);
    // WinSparkle wants A1Edit closed to run the installer: the window closes
    // as File > Exit would, asking about unsaved work.
    void quitRequested();

private:
    void setState(const QString &state);
    void fetch(bool userAsked);
    void fail(const QString &message);
    void startPlatform();

    Settings *m_prefs = nullptr;
    bool m_available = false;
    bool m_started = false;
    QString m_state = QStringLiteral("idle");
    QString m_error;
    double m_progress = 0;
    updates::Item m_item;
    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_reply;
    QFile *m_download = nullptr;
    QCryptographicHash *m_hash = nullptr;
    QString m_installed; // the AppImage that was replaced
    bool m_restartArmed = false;
#ifdef Q_OS_MACOS
    void *m_sparkle = nullptr; // SPUStandardUpdaterController, retained
#endif
};
