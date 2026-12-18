#include "client.h"
#include "core/protocol.h"

#include <QDateTime>
#include <QFile>
#include <QFileInfo>
#include <sys/socket.h>

namespace {
QString cleanupWarning()
{
    return trDde("Could not verify session cleanup. Check the logs before restarting.",
                 "无法核实安装会话是否已清理，请在重启前检查日志。");
}

bool recentFile(const QString &path, qint64 since)
{
    const QFileInfo info(path);
    return info.exists() && info.lastModified().toMSecsSinceEpoch() + 2000 >= since;
}
}

SessionClient::SessionClient(WizardController &controller, SessionEndpoint config, DesktopActions processes)
    : flow(controller), endpoint(std::move(config)), actions(std::move(processes))
{
    connect(&flow, &WizardController::submit, this, &SessionClient::send);
    connect(&flow, &WizardController::exitRequested, this, &SessionClient::shutdown);
    connect(&retry, &QTimer::timeout, this, &SessionClient::tryConnect);
    deadline.setSingleShot(true);
    connect(&deadline, &QTimer::timeout, this, [this] {
        fail(trDde("Anaconda did not respond in time. Check the session logs.",
                   "等待 Anaconda 回复超时，请检查会话日志。"));
    });
    socket.setReadBufferSize(ProtocolCodec::snapshotLimit + 1);
    connect(&socket, &QLocalSocket::connected, this, &SessionClient::connected);
    connect(&socket, &QLocalSocket::readyRead, this, &SessionClient::read);
    connect(&socket, &QLocalSocket::disconnected, this, &SessionClient::disconnected);
    connect(&socket, &QLocalSocket::errorOccurred, this, [this](QLocalSocket::LocalSocketError error) {
        // PeerClosedError precedes disconnected, possibly with a final buffered reply.
        if ((stage == Stage::Online || stage == Stage::Closing) && error != QLocalSocket::PeerClosedError)
            fail();
    });
}

SessionClient::~SessionClient()
{
    disconnect(&socket, nullptr, this, nullptr);
    socket.abort();
}

void SessionClient::start()
{
    if (stage != Stage::Idle)
        return;
    stage = Stage::Connecting;
    retry.start(endpoint.retryMs);
    tryConnect();
}

void SessionClient::tryConnect()
{
    if (stage != Stage::Connecting)
        return;
    if (++attempts > endpoint.attempts)
        return fail(startupFailure(trDde(
            "Could not open the installation session. Check authorization and the Live environment.",
            "无法连接安装会话，请检查授权和 Live 环境。")));
    if (socket.state() != QLocalSocket::UnconnectedState)
        return;
    if (attempts >= 2 && !launched) {
        launched = true;
        launchedAt = QDateTime::currentMSecsSinceEpoch();
        if (!actions.launch())
            return fail(trDde("Could not start the installation service.", "无法启动安装服务。"));
    }
    if (recentStartupFailure())
        return fail(startupFailure(trDde("Anaconda failed to start. Check the session logs.",
                                         "Anaconda 启动失败，请检查会话日志。")));
    socket.connectToServer(endpoint.directory + "/session.sock");
}

void SessionClient::connected()
{
    if (stage != Stage::Connecting)
        return;
    ucred credentials{};
    socklen_t size = sizeof(credentials);
    if (getsockopt(socket.socketDescriptor(), SOL_SOCKET, SO_PEERCRED, &credentials, &size)
        || size != sizeof(credentials) || credentials.uid != endpoint.owner)
        return fail(trDde("Unexpected installation service owner.", "安装服务的所有者不符合预期。"));
    retry.stop();
    stage = Stage::Online;
    deadline.start(endpoint.replyMs);
}

void SessionClient::read()
{
    while ((stage == Stage::Online || stage == Stage::Closing) && socket.canReadLine()) {
        auto data = ProtocolCodec::decode(socket.readLine());
        if (!data)
            return fail(trDde("Invalid installation service reply.", "安装服务回复无效。"));
        if (stage == Stage::Closing) {
            if (!exit.task.isEmpty() && data->task != exit.task)
                return fail();
            if (data->state != SessionState::Installing) {
                if (!data->error.isEmpty())
                    return fail();
                const int code = data->state == SessionState::Succeeded ? 0 : data->state == SessionState::Failed ? 1 : 2;
                if (code != exit.code)
                    return fail();
                acknowledged = true;
                continue;
            }
            // A reconnect race can reveal an already-running installation.
            exit = {};
            stage = Stage::Online;
        }
        flow.receive(std::move(*data));
        if (flow.state() == SessionState::Disconnected)
            return fail(flow.notice());
        if (!flow.busy())
            deadline.stop();
    }
    if (socket.bytesAvailable() > ProtocolCodec::snapshotLimit)
        fail(trDde("Installation service reply is too large.", "安装服务回复过大。"));
}

void SessionClient::send(const Request &request)
{
    if ((stage != Stage::Online && stage != Stage::Closing) || socket.state() != QLocalSocket::ConnectedState)
        return fail();
    const auto frame = ProtocolCodec::encode(request);
    if (frame.size() > ProtocolCodec::requestLimit)
        return flow.notSent(trDde("The request is too large. Shorten the input and retry.",
                                  "请求过大，请缩短输入内容后重试。"));
    deadline.start(endpoint.replyMs);
    if (socket.write(frame) != frame.size())
        return fail();
    socket.flush();
}

void SessionClient::shutdown(ExitRequest request)
{
    retry.stop();
    if (stage != Stage::Online)
        return finish(request.code);
    stage = Stage::Closing;
    acknowledged = false;
    exit = request;
    send({{}, Close{}});
}

void SessionClient::disconnected()
{
    if (stage != Stage::Online && stage != Stage::Closing)
        return;
    if (socket.bytesAvailable() > 0)
        read();
    if (stage == Stage::Closing && acknowledged && !socket.bytesAvailable()) {
        deadline.stop();
        stage = Stage::Cleanup;
        cleanup();
    } else if (stage == Stage::Online || stage == Stage::Closing) {
        fail();
    }
}

void SessionClient::cleanup()
{
    QFile status(endpoint.directory + "/exit-status");
    if (!status.open(QIODevice::ReadOnly) && ++checks < endpoint.cleanupAttempts) {
        QTimer::singleShot(endpoint.cleanupMs, this, &SessionClient::cleanup);
        return;
    }
    // engine/session atomically publishes exactly the decimal exit code.
    if (!status.isOpen() || status.readAll() != QByteArray::number(exit.code))
        return finish(1, cleanupWarning());
    if (exit.code == 0 && exit.restart && !actions.restart())
        return finish(0, trDde("Restart from the desktop.", "请从桌面手动重启。"));
    finish(exit.code);
}

bool SessionClient::recentStartupFailure() const
{
    return launched && recentFile(endpoint.directory + "/exit-status", launchedAt)
           && recentFile(endpoint.directory + "/startup-error", launchedAt);
}

QString SessionClient::startupFailure(const QString &fallback) const
{
    const QString path = endpoint.directory + "/startup-error";
    if (!launched || !recentFile(path, launchedAt))
        return fallback;
    QFile error(path);
    if (!error.open(QIODevice::ReadOnly))
        return fallback;
    const QString details = QString::fromUtf8(error.read(8192)).trimmed();
    if (details.isEmpty())
        return fallback;
    return fallback + "\n\n" + details.left(2000);
}

void SessionClient::fail(const QString &reason)
{
    if (stage == Stage::Closing)
        return finish(1, cleanupWarning());
    if (stage == Stage::Detached || stage == Stage::Finished)
        return;
    retry.stop();
    deadline.stop();
    stage = Stage::Detached;
    socket.abort();
    flow.lost(reason);
}

void SessionClient::finish(int code, const QString &warning)
{
    if (stage == Stage::Finished)
        return;
    stage = Stage::Finished;
    retry.stop();
    deadline.stop();
    socket.abort();
    emit finished(code, warning);
}
