#pragma once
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
int compareVersions(const QString &a, const QString &b);
struct Item {
    QString version;
    QString shortVersion;
    QUrl url;
    qint64 length = 0;
    QString sha256;
    QString notes;
    QUrl page;
};
Item parseAppcast(const QByteArray &xml);
QString platformId();
}

class Updater : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool available READ available CONSTANT)
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString latestVersion READ latestVersion NOTIFY changed)
    Q_PROPERTY(QString notes READ notes NOTIFY changed)
    Q_PROPERTY(QString error READ error NOTIFY changed)
    Q_PROPERTY(double progress READ progress NOTIFY progressChanged)
    Q_PROPERTY(bool canInstall READ canInstall CONSTANT)
public:
    explicit Updater(Settings *prefs, QObject *parent = nullptr); ~Updater() override;
    bool available() const { return m_available; }
    QString state() const { return m_state; }
    QString latestVersion() const { return m_item.shortVersion.isEmpty() ? m_item.version : m_item.shortVersion; }
    QString notes() const { return m_item.notes; }
    QString error() const { return m_error; }
    double progress() const { return m_progress; }
    bool canInstall() const;
    void start();
    Q_INVOKABLE void checkNow();
    Q_INVOKABLE void setAutomatic(bool on);
    Q_INVOKABLE void install();
    Q_INVOKABLE void restart();
    Q_INVOKABLE void skipVersion();
    Q_INVOKABLE void openReleasePage();
    Q_INVOKABLE void cancel();
    QUrl feedUrl() const;
signals:
    void changed(); void progressChanged(); void updateFound(bool userAsked); void quitRequested();
private:
    void setState(const QString &state); void fetch(bool userAsked); void fail(const QString &message); void startPlatform();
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
    QString m_installed;
    bool m_restartArmed = false;
#ifdef Q_OS_MACOS
    void *m_sparkle = nullptr;
#endif
};
