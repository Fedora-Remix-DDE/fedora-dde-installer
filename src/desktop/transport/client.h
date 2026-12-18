#pragma once

#include "core/controller.h"

#include <QLocalSocket>
#include <QTimer>
#include <functional>
#include <sys/types.h>

// The executable supplies the Live paths, expected owner and process launchers.
// The transport has no dependency on widgets or a privileged process.
struct SessionEndpoint {
    QString directory;
    uid_t owner;
    int retryMs = 500;
    int attempts = 360;
    int replyMs = 600000;
    int cleanupMs = 250;
    int cleanupAttempts = 240;
};

struct DesktopActions {
    std::function<bool()> launch;
    std::function<bool()> restart;
};

class SessionClient final : public QObject
{
    Q_OBJECT

public:
    SessionClient(WizardController &flow, SessionEndpoint endpoint, DesktopActions actions);
    ~SessionClient() override;
    void start();

signals:
    void finished(int code, const QString &warning);

private:
    enum class Stage { Idle, Connecting, Online, Closing, Cleanup, Detached, Finished };
    void tryConnect();
    void connected();
    void read();
    void send(const Request &request);
    void shutdown(ExitRequest request);
    void disconnected();
    void cleanup();
    void fail(const QString &reason = {});
    void finish(int code, const QString &warning = {});
    bool recentStartupFailure() const;
    QString startupFailure(const QString &fallback) const;

    WizardController &flow;
    const SessionEndpoint endpoint;
    const DesktopActions actions;
    QLocalSocket socket;
    QTimer retry, deadline;
    Stage stage = Stage::Idle;
    int attempts = 0, checks = 0;
    ExitRequest exit{};
    qint64 launchedAt = 0;
    bool launched = false, acknowledged = false;
};
