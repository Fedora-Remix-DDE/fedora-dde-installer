#pragma once

#include "model.h"
#include <variant>

enum class SessionState {
    Starting, ScanFailed, Ready, Reviewing, Installing, Succeeded, Failed, Disconnected, Closing
};
enum class WizardPage { Storage, Profile, Review, Progress };

struct Progress {
    int step = 0, steps = 0;
    QString message, problem, question, questionId;
};

struct Snapshot {
    SessionState state = SessionState::Starting;
    QString scan, token, task, error;
    Progress progress;
    std::optional<DeviceCatalog> catalog;
    std::optional<InstallationPlan> plan;
};

struct Rescan {};
struct Unlock { QString id, password; };
struct Attach { QString address, target, initiator, user, password; };
struct Preview { StorageDraft layout; ProfileDraft profile; };
struct Back {};
struct Commit { QString token; };
struct Respond { QString token; bool answer; };
struct Close {};

struct Request {
    QString scan;
    std::variant<Rescan, Unlock, Attach, Preview, Back, Commit, Respond, Close> command;
};

struct ExitRequest {
    int code;
    bool restart;
    QString task;
};
