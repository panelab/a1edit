#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QObject>
#include <QPointer>
#include <QSet>
#include <QStringList>
#include <QVariantList>

#include <QNetworkAccessManager>
#include <QQmlNetworkAccessManagerFactory>

class QNetworkReply;

// The QML engine's network access, saying who it is: Openverse refuses
// thumbnails to clients with a generic user agent (403).
class AppNetworkFactory : public QQmlNetworkAccessManagerFactory {
public:
    QNetworkAccessManager *create(QObject *parent) override;
};

// Openverse (api.openverse.org): openly licensed audio and images from
// Freesound, Wikimedia Commons, Flickr, Jamendo and more, for the Stock
// Audio and Stock Images panels. No key: anonymous use allows 100 requests
// a minute and 1,000 a day. Each item carries its license and the credit
// line it asks for; importing one that needs credit adds that line to
// CREDITS.txt beside the downloaded files.
class Openverse : public QObject {
    Q_OBJECT
    Q_PROPERTY(bool audioBusy READ audioBusy NOTIFY busyChanged)
    Q_PROPERTY(bool imagesBusy READ imagesBusy NOTIFY busyChanged)

public:
    explicit Openverse(QObject *parent = nullptr);

    bool audioBusy() const { return m_search.value("audio") != nullptr; }
    bool imagesBusy() const { return m_search.value("images") != nullptr; }

    // kind "audio" or "images". licenseMode "commercial" (may be used in
    // commercial work), "cc0" (no credit needed) or "any"; category "" for
    // all, else Openverse's ("sound_effect", "music"; "photograph",
    // "illustration"). The newest search of a kind cancels its older one.
    Q_INVOKABLE void search(const QString &kind, const QString &query, int page, const QString &licenseMode,
                            const QString &category);
    // An audio item's waveform peaks (0..1), from Openverse.
    Q_INVOKABLE void waveform(const QString &id);
    // Downloads `url` once into `folder` as <title>-<id>.<ext>; fetched()
    // gives the path. `attribution` (when the license asks for credit) goes
    // into the folder's CREDITS.txt.
    Q_INVOKABLE void fetch(const QString &id, const QString &url, const QString &folder, const QString &name,
                           const QString &ext, const QString &attribution);
    Q_INVOKABLE QString fetchedPath(const QString &id, const QString &folder, const QString &name, const QString &ext) const;

    static QVariantList itemsFrom(const QString &kind, const QByteArray &json, bool *hasNext, QString *error);
    // "CC BY 4.0", "CC0", "Public Domain Mark"; whether it asks for credit.
    static QString licenseName(const QString &code, const QString &version);
    static bool needsCredit(const QString &code) { return code != QLatin1String("cc0") && code != QLatin1String("pdm"); }
    static bool addCredit(const QString &folder, const QString &line);

    static constexpr int kMaxSearchCache = 32;
    static constexpr qint64 kDefaultSearchCacheTtlMs = 5 * 60 * 1000;
    static constexpr int kMaxWaveforms = 256;

    void setApiBase(const QString &base) { m_apiBase = base; }
    void setSearchCacheTtlMs(qint64 ms) { m_searchCacheTtlMs = ms; }
    int searchCacheSize() const { return m_searchCache.size(); }
    int waveformCacheSize() const { return m_waveforms.size(); }
    qint64 lastFetchStreamedBytes() const { return m_lastFetchStreamedBytes; }
    qint64 lastFetchPeakChunkBytes() const { return m_lastFetchPeakChunkBytes; }

signals:
    void busyChanged();
    void results(const QString &kind, const QString &query, int page, const QVariantList &items, bool hasNext);
    void failed(const QString &kind, const QString &message);
    void waveformReady(const QString &id, const QVariantList &points);
    void fetched(const QString &id, const QString &path);
    void fetchFailed(const QString &id, const QString &message);

private:
    struct SearchCacheEntry {
        QVariantList items;
        bool hasNext = false;
        qint64 storedMs = 0;
    };

    QNetworkAccessManager *network();
    QNetworkReply *get(const QUrl &url, int timeoutMs);
    void storeSearchCache(const QString &key, const QVariantList &items, bool hasNext);

    QString m_apiBase;
    QElapsedTimer m_clock;
    qint64 m_searchCacheTtlMs = kDefaultSearchCacheTtlMs;
    QNetworkAccessManager *m_network = nullptr;
    QHash<QString, QPointer<QNetworkReply>> m_search;
    QHash<QString, QPointer<QNetworkReply>> m_fetches;
    QHash<QString, SearchCacheEntry> m_searchCache;
    QStringList m_searchCacheOrder;
    QHash<QString, QVariantList> m_waveforms;
    QStringList m_waveformOrder;
    QSet<QString> m_waveformInFlight;
    qint64 m_lastFetchStreamedBytes = 0;
    qint64 m_lastFetchPeakChunkBytes = 0;
};
