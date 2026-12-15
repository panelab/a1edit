#pragma once
#include <QObject>
#include <QVariantList>
class Project;
class Timeline;
struct TimelineState;
class ReviewNotes : public QObject {
    Q_OBJECT
    Q_PROPERTY(QVariantList notes READ notes NOTIFY changed)
    Q_PROPERTY(QVariantList current READ current NOTIFY changed)
    Q_PROPERTY(QString selected READ selected WRITE setSelected NOTIFY selectedChanged)
    Q_PROPERTY(QString author READ author WRITE setAuthor NOTIFY authorChanged)
    Q_PROPERTY(bool showResolved READ showResolved WRITE setShowResolved NOTIFY changed)
public:
    ReviewNotes(Project *project, Timeline *timeline, QObject *parent = nullptr);
    QVariantList notes() const { return m_notes; }
    QVariantList current() const;
    QString selected() const { return m_selected; }
    void setSelected(const QString &id);
    QString author() const;
    void setAuthor(const QString &author);
    bool showResolved() const { return m_showResolved; }
    void setShowResolved(bool on);
    Q_INVOKABLE QString add(const QString &text, qint64 frame, qint64 end = -1);
    Q_INVOKABLE bool setText(const QString &id, const QString &text);
    Q_INVOKABLE bool setResolved(const QString &id, bool resolved);
    Q_INVOKABLE bool setRange(const QString &id, qint64 frame, qint64 end);
    Q_INVOKABLE bool remove(const QString &id);
    Q_INVOKABLE bool reply(const QString &id, const QString &text);
    Q_INVOKABLE QVariantMap note(const QString &id) const;
    Q_INVOKABLE qint64 nextNote(qint64 frame, bool forward) const;
    Q_INVOKABLE QString timecode(qint64 frame) const;
    Q_INVOKABLE bool exportJson(const QString &path) const;
    Q_INVOKABLE bool exportCsv(const QString &path) const;
    Q_INVOKABLE int importFile(const QString &path);
    static QString toCsv(const QVariantList &notes, const TimelineState &state);
    static QVariantList fromCsv(const QString &text, const TimelineState &state);
    static qint64 parseTimecode(const QString &text, const TimelineState &state);
signals:
    void changed(); void selectedChanged(); void authorChanged(); void message(const QString &text);
private:
    int indexOf(const QString &id) const;
    void edited();
    int merge(const QVariantList &incoming);
    Project *m_project; Timeline *m_timeline;
    QVariantList m_notes;
    int m_announcedSequence = -1;
    mutable QVariantList m_current, m_currentFor; mutable int m_currentSequence = -1; mutable bool m_currentResolved = false, m_currentValid = false;
    QString m_selected;
    QString m_author;
    bool m_showResolved = true;
};
