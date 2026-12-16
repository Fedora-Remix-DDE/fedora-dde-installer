#include "pages.h"

ProgressPage::ProgressPage(WizardController &flow)
{
    auto *stack = new QVBoxLayout(this);
    // Allow scrolling instead of raising the window minimum when Yes/No
    // appear on a small logical screen. Keep at least two lines readable.
    status->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Ignored);
    status->setMinimumHeight(2 * (status->fontMetrics().lineSpacing() + status->frameWidth()
                                  + qCeil(status->document()->documentMargin())));
    stack->addWidget(status, 1);
    auto *choices = new QHBoxLayout(answers);
    choices->setContentsMargins(0, 0, 0, 0);
    choices->addStretch();
    for (bool yes : {false, true}) {
        auto *answer = new QPushButton(yes ? trDde("Yes", "是") : trDde("No", "否"));
        answer->setObjectName(yes ? "answerYes" : "answerNo");
        choices->addWidget(answer);
        connect(answer, &QPushButton::clicked, &flow, [&flow, yes] { flow.answer(yes); });
    }
    stack->addWidget(answers);
    stack->addWidget(progress);
}

QString ProgressPage::render(SessionState state, const Progress &activity)
{
    using State = SessionState;
    const bool running = state == State::Installing;
    const bool asking = running && !activity.questionId.isEmpty();
    answers->setVisible(asking);
    progress->setVisible(state == State::Starting || running || state == State::Closing);
    progress->setRange(0, activity.steps);
    progress->setValue(qBound(0, activity.step, activity.steps));
    QString title, text;
    switch (state) {
    case State::Starting:
        title = trDde("Preparing installation", "准备安装");
        text = trDde("Starting Anaconda and scanning storage…", "正在启动 Anaconda 并扫描存储设备…");
        break;
    case State::Installing:
        title = asking ? trDde("Anaconda needs a decision", "Anaconda 等待您的选择") : trDde("Installing", "正在安装");
        text = asking ? activity.question : activity.message;
        if (!activity.problem.isEmpty())
            text.prepend(activity.problem + "\n\n");
        break;
    case State::Succeeded:
        title = trDde("Installation complete", "安装完成");
        text = trDde("Remove the Live medium when restarting.", "重启时请移除安装介质。");
        break;
    case State::Disconnected:
        title = trDde("Disconnected", "安装会话已断开");
        text = trDde("The installation state is unknown. Reopen the installer to reconnect. "
                     "Check /tmp/anaconda.log before starting a new session.",
                     "目前无法确定安装状态。重新打开安装器可尝试重连。开始新会话前请检查 /tmp/anaconda.log。");
        break;
    case State::Closing:
        title = trDde("Closing installer", "正在退出安装器");
        text = trDde("Waiting for session cleanup…", "正在等待会话清理完成…");
        break;
    case State::ScanFailed:
    case State::Failed:
        title = state == State::ScanFailed ? trDde("Scan incomplete", "扫描未完成")
                                          : trDde("Installation incomplete", "安装未完成");
        text = activity.problem + "\n/tmp/anaconda.log    /tmp/storage.log";
        break;
    default:
        Q_UNREACHABLE();
    }
    if (status->toPlainText() != text)
        status->setPlainText(text);
    return title;
}
