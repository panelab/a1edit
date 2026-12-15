#pragma once
#include "commandregistry.h"
#include <QObject>
#include <QTemporaryDir>
#include <memory>
class MediaPool;
class Timeline;
class Project;
class Transcriber;
class TranscriptTools;
class PresetLibrary;
class Settings;
class AgentSession : public QObject {
    Q_OBJECT
public:
    explicit AgentSession(const QString &prefsFile = {}, QObject *parent = nullptr); ~AgentSession() override;
    bool open(const QString &path, QString *error);
    bool saveIfChanged(QString *error = nullptr);
    agent::Context &context() { return m_context; }
    Timeline *timeline() const { return m_timeline.get(); }
    Project *project() const { return m_project.get(); }
private:
    QTemporaryDir m_state;
    std::unique_ptr<Settings> m_prefs;
    std::unique_ptr<MediaPool> m_pool;
    std::unique_ptr<Timeline> m_timeline;
    std::unique_ptr<Project> m_project;
    std::unique_ptr<Transcriber> m_transcriber;
    std::unique_ptr<TranscriptTools> m_tools;
    std::unique_ptr<PresetLibrary> m_presets;
    agent::Context m_context;
};
