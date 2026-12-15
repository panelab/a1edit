#pragma once
#include "commandregistry.h"
#include <QJsonArray>
#include <QJsonObject>
#include <atomic>
#include <functional>
#include <memory>
namespace jobs {
struct Job {
    int id = 0;
    QString kind;
    QString state = "running";
    QString message;
    QJsonValue result;
    QString error;
    std::shared_ptr<std::atomic<double>> progress = std::make_shared<std::atomic<double>>(0.0);
    std::shared_ptr<std::atomic<bool>> cancelled = std::make_shared<std::atomic<bool>>(false);
    std::function<void(Job &)> poll;
    std::function<void()> onCancel;
    bool cancellable = true;
};
using Starter = std::function<bool(agent::Context &, const QJsonObject &args, Job &job, QString *error)>;
void addKind(const QString &kind, const Starter &starter);
QStringList kinds();
void runThreaded(Job &job, const std::function<QJsonValue(std::atomic<double> &progress, std::atomic<bool> &cancel, QString *error)> &work);
int start(agent::Context &context, const QString &kind, const QJsonObject &args, QString *error);
QJsonObject status(int id);
QJsonArray all();
bool cancel(int id);
QJsonObject wait(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress);
void waitAsync(int id, double timeoutSeconds, const std::function<bool(double, const QString &)> &progress, const std::function<void(const QJsonObject &)> &done);
}
