#pragma once
#include <QFutureWatcher>
#include <QImage>
#include <QJsonObject>
#include <QObject>
#include <QPointF>
#include <QQuickImageProvider>
#include <QSize>
#include <QStringList>
#include <QTransform>
#include <QVariantMap>
#include <QVector>
#include <functional>
class MediaPool;
class Player;
namespace imageedit {
QImage render(const QImage &source, const QJsonObject &recipe, const std::function<bool(double)> &progress = {});
QTransform geometry(const QJsonObject &recipe, QSize source, QSize *result = nullptr);
QJsonObject recipe(const QString &path);
void setRecipe(const QString &path, const QJsonObject &recipe);
QJsonObject recipes();
void setRecipes(const QJsonObject &all);
QString renderedFor(const QString &path, QSize *size = nullptr);
bool save(const QImage &image, const QString &path, const QString &format, int quality);
class PreviewProvider : public QQuickImageProvider {
public:
    PreviewProvider() : QQuickImageProvider(QQuickImageProvider::Image) {}
    QImage requestImage(const QString &id, QSize *size, const QSize &requested) override;
};
class Editor : public QObject {
    Q_OBJECT
    Q_PROPERTY(QString path READ path NOTIFY opened)
    Q_PROPERTY(QVariantMap recipe READ recipeMap NOTIFY recipeChanged)
    Q_PROPERTY(bool canUndo READ canUndo NOTIFY recipeChanged)
    Q_PROPERTY(bool canRedo READ canRedo NOTIFY recipeChanged)
    Q_PROPERTY(bool edited READ edited NOTIFY recipeChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    Q_PROPERTY(int revision READ revision NOTIFY previewChanged)
    Q_PROPERTY(QSize sourceSize READ sourceSize NOTIFY opened)
    Q_PROPERTY(QSize resultSize READ resultSize NOTIFY previewChanged)
public:
    Editor(MediaPool *pool, Player *program, QObject *parent = nullptr); ~Editor() override;
    QString path() const { return m_path; }
    QVariantMap recipeMap() const { return m_recipe.toVariantMap(); }
    bool canUndo() const { return m_undo.size() > 0; }
    bool canRedo() const { return m_redo.size() > 0; }
    bool edited() const { return !m_recipe.isEmpty(); }
    bool busy() const { return m_busy; }
    int revision() const { return m_revision; }
    QSize sourceSize() const { return m_source.size(); }
    QSize resultSize() const { return m_resultSize; }
    Q_INVOKABLE QVariantList stills() const;
    Q_INVOKABLE bool open(const QString &path);
    Q_INVOKABLE bool grabProgramFrame(const QString &folder, int bin = 0);
    Q_INVOKABLE void set(const QString &key, const QVariant &value, const QString &undoText = {});
    Q_INVOKABLE void setValues(const QVariantMap &values, const QString &undoText = {});
    Q_INVOKABLE void setAdjust(const QString &key, double value);
    Q_INVOKABLE void rotate(int quarterTurns);
    Q_INVOKABLE void flip(bool horizontal);
    Q_INVOKABLE void cropToAspect(double aspect);
    Q_INVOKABLE void addStroke(const QString &kind, const QVariantList &points, double radius, const QVariantMap &extra = {});
    Q_INVOKABLE void addAnnotation(const QVariantMap &annotation);
    Q_INVOKABLE void removeBackground(bool on);
    Q_INVOKABLE void makeThumbnail(const QString &text);
    Q_INVOKABLE void revert();
    Q_INVOKABLE void undo();
    Q_INVOKABLE void redo();
    Q_INVOKABLE bool exportTo(const QString &path, const QString &format, int quality);
    Q_INVOKABLE bool exportToLater(const QString &path, const QString &format, int quality);
    Q_INVOKABLE void beginGesture();
    Q_INVOKABLE void endGesture();
    Q_INVOKABLE int applyTo(const QStringList &paths);
    Q_INVOKABLE QStringList exportFormats() const;
    Q_INVOKABLE QPointF toSource(double x, double y) const;
    Q_INVOKABLE QString status() const { return m_status; }
    Q_INVOKABLE void finish();
signals:
    void opened(); void recipeChanged(); void previewChanged(); void busyChanged();
    void changed(); void exported(bool ok, const QString &path, const QString &status);
private:
    bool m_gesture = false;
    QJsonObject m_gestureStart;
    void commit(const QJsonObject &next, const QString &undoText); void refresh(); void finishOpening(); MediaPool *m_pool; Player *m_program;
    QString m_path, m_status;
    QImage m_source, m_result;
    QImage m_preview;
    QSize m_resultSize;
    bool m_resultFull = false;
    QFutureWatcher<QPair<QImage, QImage>> *m_loader;
    int m_opening = 0;
    QJsonObject m_recipe;
    QVector<QJsonObject> m_undo, m_redo;
    bool m_busy = false, m_pending = false;
    int m_revision = 0;
    QFutureWatcher<QImage> *m_watcher;
};
}
