#pragma once

#include "session.h"
#include <QObject>

// The presenter owns navigation, authorization and outstanding requests.
// It runs without a window or an Anaconda process.
class WizardController final : public QObject
{
    Q_OBJECT

public:
    SessionState state() const { return phase; }
    WizardPage page() const;
    bool busy() const;
    bool mayClose() const;
    bool hasDraft() const;
    bool canAdvance() const;
    bool canGoBack() const;
    bool approved() const { return consent; }
    bool canApprove() const;
    const QString &notice() const { return message; }
    const QString &scanId() const { return scan; }
    const Progress &progress() const { return activity; }
    const InstallationPlan *plan() const { return preview ? &*preview : nullptr; }
    StorageDraft &storage() { return layout; }
    const StorageDraft &storage() const { return layout; }
    ProfileDraft &profile() { return account; }
    const ProfileDraft &profile() const { return account; }

    void receive(Snapshot snapshot);
    void lost(const QString &reason = {});
    void report(const QString &text);
    void notSent(const QString &reason);
    void advance();
    void back();
    void approve(bool value);
    bool requestPreview();
    bool commitPreview();
    void rescan();
    void unlock(const Unlock &request);
    void attach(const Attach &request);
    void answer(bool value);
    void close(bool discard, bool restart);

signals:
    void changed();
    void submit(const Request &request);
    void exitRequested(ExitRequest request);

private:
    enum class Pending { None, Devices, Preview, Back, Commit, Answer };
    void send(Pending action, const Request &request);
    void clearReview();
    void clearSecrets();
    bool acceptReview(const Snapshot &data) const;
    void applyCatalog(Snapshot &data);

    SessionState phase = SessionState::Starting;
    bool editingProfile = false;
    Pending pending = Pending::None;
    StorageDraft layout;
    ProfileDraft account;
    Progress activity;
    std::optional<InstallationPlan> preview;
    QString message, scan, token, activeTask;
    bool consent = false;
};
