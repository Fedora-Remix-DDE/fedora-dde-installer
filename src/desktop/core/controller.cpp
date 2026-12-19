#include "controller.h"

using State = SessionState;
using Page = WizardPage;

WizardPage WizardController::page() const
{
    if (phase == State::Ready)
        return editingProfile ? Page::Profile : Page::Storage;
    if (phase == State::Reviewing)
        return Page::Review;
    return Page::Progress;
}

bool WizardController::busy() const
{
    return pending != Pending::None || phase == State::Closing;
}

bool WizardController::mayClose() const
{
    return !busy() && phase != State::Installing;
}

bool WizardController::hasDraft() const
{
    return phase == State::Ready || phase == State::Reviewing;
}

bool WizardController::canApprove() const
{
    return phase == State::Reviewing && !busy() && preview && !token.isEmpty();
}

bool WizardController::canAdvance() const
{
    if (busy())
        return false;
    switch (phase) {
    case State::Reviewing: return canApprove() && consent;
    case State::Ready:
    case State::ScanFailed:
    case State::Failed:
    case State::Disconnected:
    case State::Succeeded: return true;
    default: return false;
    }
}

bool WizardController::canGoBack() const
{
    return !busy() && (page() == Page::Profile || page() == Page::Review || phase == State::Succeeded);
}

void WizardController::report(const QString &text)
{
    message = text;
    emit changed();
}

void WizardController::send(Pending action, const Request &request)
{
    pending = action;
    report(trDde("Waiting for Anaconda…", "正在等待 Anaconda…"));
    if (pending == action)
        emit submit(request);
}

void WizardController::notSent(const QString &reason)
{
    // Only a local, pre-write rejection is safe to correct in place.
    if (pending != Pending::Preview && pending != Pending::Devices)
        return lost(reason);
    pending = Pending::None;
    report(reason);
}

void WizardController::approve(bool value)
{
    if (canApprove() && consent != value) {
        consent = value;
        emit changed();
    }
}

void WizardController::advance()
{
    if (!canAdvance())
        return;
    switch (page()) {
    case Page::Storage:
        if (const auto error = layout.error(); !error.isEmpty())
            return report(error);
        editingProfile = true;
        return report({});
    case Page::Profile:
        if (const auto error = layout.error(); !error.isEmpty()) {
            editingProfile = false;
            return report(error);
        }
        if (const auto error = account.error(layout.catalog().settings); !error.isEmpty())
            return report(error);
        return send(Pending::Preview, {scan, Preview{layout, account}});
    case Page::Review: {
        // Consume authorization before notifying observers, even when a reply
        // or disconnect is delivered synchronously.
        const auto approval = std::exchange(token, {});
        consent = false;
        return send(Pending::Commit, {scan, Commit{approval}});
    }
    case Page::Progress:
        if (phase == State::ScanFailed)
            return rescan();
        return close(false, phase == State::Succeeded);
    }
}

bool WizardController::requestPreview()
{
    if (busy() || phase != State::Ready)
        return false;
    if (const auto error = layout.error(); !error.isEmpty()) {
        report(error);
        return false;
    }
    if (const auto error = account.error(layout.catalog().settings); !error.isEmpty()) {
        report(error);
        return false;
    }
    send(Pending::Preview, {scan, Preview{layout, account}});
    return true;
}

bool WizardController::commitPreview()
{
    if (phase != State::Reviewing || !canApprove())
        return false;
    const auto approval = std::exchange(token, {});
    consent = false;
    send(Pending::Commit, {scan, Commit{approval}});
    return true;
}

void WizardController::back()
{
    if (!canGoBack())
        return;
    if (phase == State::Succeeded)
        return close(false, false);
    if (phase == State::Reviewing) {
        consent = false;
        return send(Pending::Back, {scan, Back{}});
    }
    editingProfile = false;
    report({});
}

void WizardController::rescan()
{
    if (!busy() && (phase == State::ScanFailed || page() == Page::Storage))
        send(Pending::Devices, {scan, Rescan{}});
}

void WizardController::unlock(const Unlock &request)
{
    if (busy() || page() != Page::Storage)
        return;
    const auto &catalog = layout.catalog();
    const auto *entry = catalog.find(request.id);
    if (!entry || entry->fs != "luks" || !entry->availableOn(catalog.usable) || request.password.isEmpty())
        return report(trDde("Check the encrypted device and passphrase.", "请检查加密设备和口令。"));
    send(Pending::Devices, {scan, request});
}

void WizardController::attach(const Attach &request)
{
    if (!busy() && page() == Page::Storage && layout.catalog().iscsi && !request.address.isEmpty())
        send(Pending::Devices, {scan, request});
}

void WizardController::answer(bool value)
{
    if (!busy() && phase == State::Installing && !activity.questionId.isEmpty())
        send(Pending::Answer, {scan, Respond{activity.questionId, value}});
}

void WizardController::clearReview()
{
    preview.reset();
    token.clear();
    consent = false;
}

void WizardController::clearSecrets()
{
    layout.clearSecrets();
    account.clearSecrets();
}

void WizardController::applyCatalog(Snapshot &data)
{
    if (scan != data.scan) {
        if (!scan.isEmpty() && message.isEmpty())
            message = trDde("Storage refreshed. Select installation disks again.",
                            "存储已重新扫描，请重新选择安装盘。");
        layout.reset(std::move(*data.catalog));
        account.refresh(layout.catalog().settings);
        scan = data.scan;
        editingProfile = false;
    }
}

bool WizardController::acceptReview(const Snapshot &data) const
{
    return data.plan && !scan.isEmpty() && data.scan == scan && !data.token.isEmpty()
           && (pending == Pending::Preview || phase == State::Reviewing)
           && data.plan->matches(layout, account);
}

void WizardController::receive(Snapshot data)
{
    const State next = data.state;
    if (phase == State::Disconnected || phase == State::Failed || phase == State::Succeeded)
        return;
    // The session can reject close on a race with a running installation.
    if (phase == State::Closing && next != State::Installing && data.error.isEmpty())
        return;
    // A new connection may attach to an existing task. Once attached,
    // progress, completion and the final close must refer to that same task.
    const bool started = next == State::Installing || next == State::Succeeded;
    if (phase == State::Installing && ((!started && next != State::Failed) || activeTask != data.task))
        return lost();
    if (started && (data.task.isEmpty() || (phase != State::Starting && phase != State::Installing
                    && phase != State::Closing && pending != Pending::Commit)))
        return lost();
    if (pending == Pending::Commit && (next == State::Ready || next == State::ScanFailed)
        && data.error.isEmpty())
        return lost();
    if (pending == Pending::Answer && next == State::Installing && data.error.isEmpty()
        && activity.questionId == data.progress.questionId) {
        // An older progress frame can already be in the socket.
        activity = std::move(data.progress);
        emit changed();
        return;
    }

    const auto previous = pending;
    message = data.error;
    if (next == State::Reviewing) {
        if (!acceptReview(data))
            return lost(trDde("The installation plan is stale or incomplete.", "安装方案已过期或不完整。"));
        consent = false;
        preview = std::move(data.plan);
        if (!message.isEmpty() || previous == Pending::Commit || previous == Pending::Back
            || (phase == State::Reviewing && token.isEmpty())) {
            // Do not retry a consumed approval. Only Back and a new preview can re-arm it.
            token.clear();
            if (message.isEmpty())
                message = trDde("Go back and preview the changes again.", "请返回并重新预览变更。");
        } else {
            token = data.token;
        }
    } else {
        clearReview();
        if (next == State::Ready) {
            if (data.scan.isEmpty() || !data.catalog)
                return lost();
            applyCatalog(data);
        } else {
            clearSecrets();
            if (next == State::ScanFailed) {
                scan.clear();
                layout.reset({});
            } else if (next != State::Installing && next != State::Succeeded && next != State::Failed) {
                return lost();
            }
        }
    }
    activeTask = data.task;
    phase = next;
    activity = std::move(data.progress);
    pending = Pending::None;
    emit changed();
}

void WizardController::lost(const QString &reason)
{
    if (phase == State::Disconnected)
        return;
    clearReview();
    clearSecrets();
    activity = {};
    scan.clear();
    phase = State::Disconnected;
    pending = Pending::None;
    report(reason);
}

void WizardController::close(bool discard, bool restart)
{
    if (!mayClose() || (hasDraft() && !discard) || (restart && phase != State::Succeeded))
        return;
    const int code = phase == State::Succeeded ? 0
                     : phase == State::Failed || phase == State::Disconnected ? 1 : 2;
    phase = State::Closing;
    clearSecrets();
    clearReview();
    activity = {};
    report(trDde("Closing the installation session…", "正在结束安装会话…"));
    emit exitRequested({code, restart, activeTask});
}
