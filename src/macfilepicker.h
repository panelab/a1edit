#pragma once
#if defined(__APPLE__)
#include "filepicker.h"
class MacFilePicker : public FilePicker {
    Q_OBJECT
public:
    using FilePicker::FilePicker;
    void openFiles(const QString &purpose, const QString &title, bool multiple, const QString &filterName, const QStringList &patterns) override;
    void saveFile(const QString &purpose, const QString &title, const QString &suggestedName, const QString &filterName, const QStringList &patterns) override;
    Q_INVOKABLE void setDirectory(const QString &folder) { m_directory = folder; }
    Q_INVOKABLE void setChooseDirectories(bool on) { m_directories = on; }
private:
    QString m_directory;
    bool m_directories = false;
};
namespace macpanels {
bool panelVisible();
void cancelPanels();
}
#endif
