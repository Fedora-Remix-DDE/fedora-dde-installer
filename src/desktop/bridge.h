#pragma once

#include "core/controller.h"

#include <QObject>
#include <QString>

// Adapter between the restored DDE installer pages and the Anaconda session.
// All disk planning, system configuration and installation execution remain in
// the privileged Anaconda session; this class only translates the legacy page
// state into the existing typed session requests.
class InstallerBridge final : public QObject
{
    Q_OBJECT

public:
    static InstallerBridge *instance();

    WizardController &controller() { return flow; }
    const WizardController &controller() const { return flow; }

    bool isReady() const;
    const DeviceCatalog *catalog() const;
    bool isPreviewReady() const;
    bool isInstalling() const;
    bool isComplete() const;
    bool isFailed() const;
    QString failureMessage() const;
    int progressPercent() const;
    QString progressLabel() const;
    QString questionText() const;
    QString questionId() const;
    QString planSummary() const;
    QString prepareMessage() const;

    void applyLanguage(const QString &locale);
    void applyRegion(const QString &locale, const QString &layout, const QString &variant,
                     const QString &timezone, const QString &regionLocale);
    bool applyAccount(const QString &user, const QString &password, const QString &confirmation,
                      const QString &root, const QString &rootConfirmation,
                      const QString &hostname, const QString &avatar, bool quickLogin);
    void requestPreview();
    bool requestCommit();
    void requestBackFromPreview();
    void requestRescan();
    void requestUnlock(const QString &id, const QString &password);
    void answerQuestion(bool answer);
    void requestClose(bool restart, bool discard = false);
    void requestQuit();

signals:
    void catalogChanged();
    void stateChanged();
    void progressChanged();
    void previewChanged();
    void questionChanged();
    void errorChanged(const QString &message);
    void languageChanged(const QString &locale);

private slots:
    void onControllerChanged();

private:
    explicit InstallerBridge(QObject *parent = nullptr);
    void seedFromCatalog();
    bool buildStorageLayout(QString &error);
    bool buildAdvancedLayout(QString &error);
    bool syncProfile(QString &error);
    static QString localeForAnaconda(const QString &legacyCode, const DeviceCatalog &catalog);

    WizardController flow;
    QString appliedScan;
    bool catalogSeeded = false;
    bool languageChosen = false;
    bool regionChosen = false;
    QString lastNotice;
};
