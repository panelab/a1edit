#pragma once
#include <QStringList>
namespace agentcli {
int mcp(QStringList args);
int run(QStringList args, bool json);
}
