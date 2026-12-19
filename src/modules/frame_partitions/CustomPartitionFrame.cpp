#include "CustomPartitionFrame.h"
#include "TitleWidget.h"
#include "globals.h"
#include "CommonFunc.h"
#include "CustomPartationListView.h"
#include "CreateNewSysDialog.h"
#include "EditPartitionDialog.h"
#include "PartitionCustomManager.h"
#include "PartitionSeniorManager.h"
#include "FormatDiskTipsDialog.h"
#include "EncryptionPasswordDialog.h"
#include "EncryptionSecret.h"

#include <QHBoxLayout>
#include <QScroller>
#include <QScrollArea>
#include <QScreen>
#include <QHeaderView>
#include <QLabel>
#include <DLabel>

CustomPartitionFrame::CustomPartitionFrame(const QMap<SDeviceInfo, QList<SPartitionInfo>> &devs, const QMap<SVGInfo, QList<SLVMInfo>> &vgs, QWidget *parent):
    PartitionFrameBase(parent), m_devs(devs), m_vgs(vgs)
{
    // 标题栏
    m_titleWidget = new TitleWidget(this);
    QHBoxLayout *titleLayout = new QHBoxLayout;
    titleLayout->addWidget(m_titleWidget);

    m_tableView = new CustomPartationListView(this);
    m_tableView->setSizePolicy(QSizePolicy::Expanding, QSizePolicy::Expanding);
    m_tableView->setMinimumHeight(100);
    m_model = new DataModel(this);
    Q_UNUSED(vgs);
    m_model->setDatas(devs, {});
    m_tableView->setModel(m_model);
    m_tableView->header()->setStretchLastSection(false);
    m_tableView->header()->setSectionResizeMode(0, QHeaderView::Stretch);
    m_tableView->setColumnWidth(1, CommonFunc::isBigScreen() ? customPartationInstall::kColumnWidth_1 : customPartationInstall::kColumnWidthSmall_1);
    m_tableView->setColumnWidth(2, CommonFunc::isBigScreen() ? customPartationInstall::kColumnWidth_2 : customPartationInstall::kColumnWidthSmall_2);
    m_tableView->setColumnWidth(3, CommonFunc::isBigScreen() ? customPartationInstall::kColumnWidth_3 : customPartationInstall::kColumnWidthSmall_3);
    m_tableView->setColumnWidth(4, CommonFunc::isBigScreen() ? customPartationInstall::kColumnWidth_4 : customPartationInstall::kColumnWidthSmall_4);
    m_tableView->setColumnWidth(5, CommonFunc::isBigScreen() ? customPartationInstall::kColumnWidth_5 : customPartationInstall::kColumnWidthSmall_5);

    connect(m_model, &DataModel::signalPartitionAdd, this, [=](const SPartitionInfo &partinfo) {
        SDeviceInfo dev = PartitionCustomManager::instance()->findDev(partinfo.device);
        if (!PartitionCustomManager::instance()->isFormatDisk(dev)) {

            if (PartitionCustomManager::instance()->isNewSystem(dev)) {
                SPartitionInfo free = PartitionCustomManager::instance()->find(dev, partinfo);
                QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionSeniorManager::instance()->getSystemPartitionInfo();
                if (devs.value(dev).size()<=1) {
                    free = PartitionSeniorManager::instance()->getEmptyDiskPartition(dev);
                }
                qint64 systemMinSpace = PartitionCustomManager::instance()->getSystemMinSpace(dev);
                if (m_encryptRoot->isChecked())
                    systemMinSpace += EncryptionSecret::MetadataMiB;
                qint64 dataMinSpace = 0; // /home shares Btrfs space unless a separate partition is requested.
                // 可自定义分区的最小空间要大于等于系统空间和数据空间最小值之和
                if (free.size >= (systemMinSpace + dataMinSpace)) {
                    CreateNewSysDialog newPartitionDlg(free);
                    newPartitionDlg.setSystemSpaceRange(systemMinSpace, free.size - dataMinSpace);
                    newPartitionDlg.setDataSpaceRange(dataMinSpace, free.size - systemMinSpace);
                    if (newPartitionDlg.exec() == DDialog::Accepted) {
                        free.isNeedFormat = newPartitionDlg.getFormatPartitionCheckStatus();
                        PartitionCustomManager::instance()->newPartition(dev, free, newPartitionDlg.getSystemSpaceSize(), newPartitionDlg.getDataSpaceSize());
                        QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionCustomManager::instance()->getSystemPartitionInfo();
                        QMap<SVGInfo, QList<SLVMInfo>> vgs = PartitionCustomManager::instance()->getSystemLVMInfo();
                        this->updateInstallInfo(devs, vgs);
                        this->updateTips("");
                        setFocus();
                    }
                } else {
                    this->updateTips(::QObject::tr("The partition size is less than the minimum disk space requirement (%1) for system installation.")
                                     .arg(QString("%1GiB").arg(QString::number((systemMinSpace / giDeviceUnitSize) + (dataMinSpace / giDeviceUnitSize)))));
                }
            } else {
                this->updateTips(::QObject::tr("There can only be four primary partitions for legacy boot. Please reserve enough primary partitions."));
            }
        } else {
            this->setFormatDisk(dev);
        }
    }, Qt::QueuedConnection);

    connect(m_model, &DataModel::signalPartitionEdit, this, [=](const SPartitionInfo &partinfo) {
        SDeviceInfo dev = PartitionCustomManager::instance()->findDev(partinfo.device);
        if (!PartitionCustomManager::instance()->isFormatDisk(dev)) {
            SPartitionInfo part = PartitionCustomManager::instance()->find(dev, partinfo);
            EditPartitionDialog editDialog(part);
            if (editDialog.exec() == DDialog::Accepted) {
                part = editDialog.getPartition();
                part.isNeedFormat = editDialog.getFormatPartitionCheckStatus();
                PartitionCustomManager::instance()->editPartition(dev, part);
            }
        } else {
            this->setFormatDisk(dev);
        }

        QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionCustomManager::instance()->getSystemPartitionInfo();
        QMap<SVGInfo, QList<SLVMInfo>> vgs = PartitionCustomManager::instance()->getSystemLVMInfo();
        this->updateInstallInfo(devs, vgs);
        this->updateTips("");
    }, Qt::QueuedConnection);

    connect(m_model, &DataModel::signalPartitionDelete, this, [=](const SPartitionInfo &partinfo) {
        SDeviceInfo dev = PartitionCustomManager::instance()->findDev(partinfo.device);
        if (!PartitionCustomManager::instance()->isFormatDisk(dev)) {
            PartitionCustomManager::instance()->delPartition(dev, partinfo);
        } else {
            this->setFormatDisk(dev);
        }

        QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionCustomManager::instance()->getSystemPartitionInfo();
        QMap<SVGInfo, QList<SLVMInfo>> vgs = PartitionCustomManager::instance()->getSystemLVMInfo();
        this->updateInstallInfo(devs, vgs);
        this->updateTips("");
    });

    connect(m_model, &DataModel::signalVGDelete, this, [=](const SVGInfo &vg) {
        PartitionCustomManager::instance()->delVG(vg);
        QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionCustomManager::instance()->getSystemPartitionInfo();
        QMap<SVGInfo, QList<SLVMInfo>> vgs = PartitionCustomManager::instance()->getSystemLVMInfo();
        this->updateInstallInfo(devs, vgs);
        this->updateTips("");
    });

    QVBoxLayout *listLayout = new QVBoxLayout;
    listLayout->setContentsMargins(0, 0, 0, 0);
    listLayout->setSpacing(8);
    listLayout->addWidget(m_tableView, 1);

    m_encryptRoot = new DCheckBox(this);
    m_encryptionTip = new DLabel(this);
    m_encryptionTip->setTextFormat(Qt::PlainText);
    m_encryptionTip->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    m_encryptionTip->setWordWrap(true);
    m_encryptionTip->setAlignment(Qt::AlignLeading | Qt::AlignTop);
    m_encryptionTip->hide();
    listLayout->addWidget(m_encryptRoot, 0, Qt::AlignLeading);
    listLayout->addWidget(m_encryptionTip);
    connect(m_encryptRoot, &DCheckBox::toggled, this, [this](bool checked) {
        m_encryptionTip->setVisible(checked);
        EncryptionSecret::clear();
        if (!checked) {
            QString error;
            PartitionSeniorManager::instance()->setRootEncryption(false, error);
            updateInstallInfo(PartitionCustomManager::instance()->getSystemPartitionInfo(), {});
        }
    });

    m_tipLabel = new DLabel(this);
    m_tipLabel->setAlignment(Qt::AlignCenter);
    m_tipLabel->setSizePolicy(QSizePolicy::Preferred, QSizePolicy::Minimum);
    m_tipLabel->setWordWrap(true);
    m_tipLabel->hide();
    DPalette pe = m_tipLabel->palette();
    pe.setColor(DPalette::WindowText, QColor("#FF7400"));
    m_tipLabel->setBackgroundRole(DPalette::Window);

    m_tipLabel->setPalette(pe);
    if (devs.isEmpty()) {
        // 错误显示
        updateTips(::QObject::tr("You need at least %1 GB disk space to install %2. To get better performance, %3 GB or more is recommended.")
                            .arg(CommonFunc::getSettingsString("DI_DEVICE_MIN_SIZE_CONFIG"),
                                 CommonFunc::isNameDeepin(),
                                 CommonFunc::getSettingsString("DI_DEVICE_MIN_SIZE_CONFIG")));
    }

    // 确认按钮
    m_nextBtn = new DSuggestButton(this);
    m_nextBtn->setFixedSize(gnextbuttonwidth, gnextbuttonheight);
    m_nextBtn->setFocusPolicy(Qt::FocusPolicy::TabFocus);
    m_nextBtn->setDefault(true);
    connect(m_nextBtn, &DSuggestButton::clicked, this, [=] {
        QString log;
        SPartitionInfo bootloader;
        if (!PartitionSeniorManager::instance()->setRootEncryption(m_encryptRoot->isChecked(), log)
                || !PartitionCustomManager::instance()->checkPartition(log)) {
            this->updateTips(log);
        } else if (!PartitionCustomManager::instance()->findFirstESP(bootloader)) {
            this->updateTips(QString(::QObject::tr("The %1 boot partition must be a primary partition and the first partition on the disk")).arg(bootloader.mountPoint));
        } else {
            if (m_encryptRoot->isChecked()) {
                EncryptionPasswordDialog password(this);
                if (password.exec() != QDialog::Accepted)
                    return;
            }
            Q_EMIT this->next();
        } });
    QHBoxLayout *okLayout = new QHBoxLayout;
    okLayout->addWidget(m_nextBtn, 0, Qt::AlignCenter);

    auto *body = new QWidget;
    auto *bodyLayout = new QVBoxLayout(body);
    bodyLayout->setContentsMargins(24, 0, 24, 0);
    bodyLayout->addLayout(titleLayout);
    bodyLayout->addLayout(listLayout, 1);
    bodyLayout->addWidget(m_tipLabel);

    auto *scrollArea = new QScrollArea(this);
    scrollArea->setFrameShape(QFrame::NoFrame);
    scrollArea->setWidgetResizable(true);
    scrollArea->setWidget(body);

    auto *mainLayout = new QVBoxLayout(this);
    mainLayout->setContentsMargins(0, 0, 0, 0);
    mainLayout->addWidget(scrollArea, 1);
    mainLayout->addLayout(okLayout);
}

void CustomPartitionFrame::updateInstallInfo(const QMap<SDeviceInfo, QList<SPartitionInfo>> &devs, const QMap<SVGInfo, QList<SLVMInfo>> &vgs)
{
    Q_UNUSED(vgs);
    m_model->setDatas(devs, {});

    this->update();
}

void CustomPartitionFrame::updateTips(const QString &text)
{
    m_tipLabel->setText(text);
    m_tipLabel->setVisible(!text.isEmpty());
}

void CustomPartitionFrame::setFormatDisk(const SDeviceInfo &dev)
{
    // 格式化磁盘界面
    FormatDiskTipsDialog dialog(dev);
    if (dialog.exec() == DDialog::Accepted) {
        PartitionCustomManager::instance()->setFormatDisk(dev);
        QMap<SDeviceInfo, QList<SPartitionInfo>> devs = PartitionCustomManager::instance()->getSystemPartitionInfo();
        QMap<SVGInfo, QList<SLVMInfo>> vgs = PartitionCustomManager::instance()->getSystemLVMInfo();
        this->updateInstallInfo(devs, vgs);
        this->updateTips("");
    }
}

void CustomPartitionFrame::updateTs()
{
    setFocus();
    m_titleWidget->setTitleLabelProperty(::QObject::tr("Custom"), "");
    m_titleWidget->setTipsLabelProperty(::QObject::tr("Choose a disk partition to install the system, while the data on other partitions will be preserved."), "font-size:16px;font-weight:Medium;");

    m_nextBtn->setText(::QObject::tr("Next"));
    m_encryptRoot->setText(::QObject::tr("Encrypt the root filesystem (LUKS2)"));
    m_encryptionTip->setText(::QObject::tr("Root and /home are encrypted with LUKS2; a separate swap partition uses the same passphrase. /boot and the EFI System Partition stay unencrypted. You will enter the passphrase at every start."));
}

void CustomPartitionFrame::initDeviceInfo(const QMap<SDeviceInfo, QList<SPartitionInfo>> &devs, const QMap<SVGInfo, QList<SLVMInfo>> &vgs)
{
    EncryptionSecret::clear();
    m_encryptRoot->setChecked(PartitionSeniorManager::instance()->rootEncryptionEnabled());
    updateInstallInfo(devs, vgs);
    updateTips("");
}
