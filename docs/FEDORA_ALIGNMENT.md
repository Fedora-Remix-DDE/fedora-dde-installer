# Anaconda 接口和维护边界

以 Fedora 45 的 `anaconda-core-45.30-1.fc45` 和 Blivet 3.14.2 为运行基线。行为参照为本地 Anaconda 46.12 的 `72d462d`。未把不同版本的 Python 模块混装到系统目录。

| 责任 | 实现 |
|---|---|
| 桌面 | `src/desktop` 保持普通用户身份，编辑意图，显示官方动作和任务状态。普通用户通过有权限限制的本地套接字连接 |
| 生命周期 | `engine/session` 固定程序、参数、环境和 Live 锁，保留 `PKEXEC_UID`、`XDG_RUNTIME_DIR`、`DBUS_SESSION_BUS_ADDRESS` 后启动官方主程序。`engine/f45/display.py` 替换本会话的显示入口，只等待存储扫描与 payload 初始化，进程退出由 Anaconda 执行清理。启动错误写入 `startup-error`，客户端优先展示该错误 |
| 扫描和规划 | `dde_session/storage.py` 使用官方选择、设备树和 AUTOMATIC、MANUAL、INTERACTIVE。先 Configure、Validate、Apply，再读回布局。Apply 只切换模型 |
| 授权 | `scope.py` 比较声明的范围和实际效果。`transaction.py` 维护扫描代次和单次确认。`guard.py` 在 Storage 提交前校验同一动作、布局、启动角色、持久 swap、设备和源身份 |
| 系统设置 | `settings.py` 使用 Users、Localization、Network、Timezone 数据。口令通过本机会话交给引擎，用户密码按 Fedora 算法处理。`prepare()` 先完成不修改模块的校验，存储规划成功后再由 `apply()` 原子提交并在失败时恢复旧设置。Live 源为 LIVE_OS 与 LIVE_OS_IMAGE |
| 执行 | `engine.py` 只调用一次 Boss 的 InstallWithTasks。订阅进度、错误与终态。失败不重试写盘。只有官方成功、Finish 无错且确认已消费才进入成功页；安装队列在收尾阶段校验目标系统的 `default.target` 必须指向 `graphical.target` |
| 发行包 | `product.py` 在目标最终队列中卸载 DDE 安装器，保留通用 Anaconda 依赖与镜像配置包。Live 专用授权、账户与自动登录由制镜仓库的 Live 覆盖层提供 |

## 桌面端的职责

- [核心模型](../src/desktop/core/model.h)保存存储和系统设置草稿。[卷编辑](../src/desktop/core/volume.cpp)仅操作临时副本，接受后再替换原行。分区下限由扫描得到的容量表提供。设备可用性、分区策略和最终执行仍由 Anaconda 与会话的范围校验确定。
- [控制器](../src/desktop/core/controller.cpp)从会话阶段和编辑步骤推导当前页，持有唯一的待处理操作、提问和确认状态。控制器和模型仅依赖 Qt Core。[协议](../src/desktop/core/protocol.h)把类型化请求与快照转换为会话使用的逐行 JSON。只有编解码文件访问 JSON。
- [本地连接](../src/desktop/transport/client.cpp)检查套接字对端、收发边界、超时和清理回执。首帧、每个在途操作及关闭应答的等待上限为 10 分钟。无请求在途的正常安装没有这个超时。建立连接最多约 3 分钟，断开后等待退出码最多约 60 秒。
- [窗口](../src/desktop/ui/window.cpp)处理关闭入口，[向导](../src/desktop/ui/wizard.cpp)负责导航控件和渲染。页面只绑定草稿并展示状态。存储、解锁、iSCSI 和退出共用一个非阻塞弹窗管理器。页码、控件可见性、滚动位置均不参与请求生成。
- [生产入口](../src/desktop/main.cpp)固定生产套接字和进程启动方式。重启须由用户在成功页选择，且收到同一任务的成功关闭应答、连接关闭和匹配的清理退出码。连接中断或结果未知时，不能从原窗口重发确认。重新打开安装器可以接回仍在运行的原任务。

## 分区和恢复

- 方案来自 Anaconda 可用列表及 Fedora profile。首次扫描仅在官方已选中唯一可用盘时预选，显式重扫清空选择。保留家目录重装按现有 `/home` 的设备类型固定方案。手动指定分区时不自动初始化新盘。交互式创建由 Anaconda 的交互模块自行准备盘标。
- 仅在原设备没有文件系统或只有盘标、原有子设备列表为空或子设备已全部明确申请删除、动作构成完整的空盘初始化且结果为盘标时，允许空闲区模式的初始化。删除和缩容需有对应设备动作。复核界面按删除前、创建后分别显示扇区，避免同号分区混淆。
- 每种分区方法复用一个官方对象。返回编辑时丢弃模型并清除上一次自动分区口令。存储和键盘的准备任务使用同一轮询回调，五分钟后停止使用该会话。安装任务不套用这个时限。
- 安装中每五秒核对原 Boss 任务，弥补信号丢失。联系中断时保持等待，不重发启动和用户的回答。任务完成后只有官方成功、确认记录被消费且未发生失败或拒绝继续，才允许进入成功页。

## 私有差异

- `01-upstream.patch` 回移重装时的 boot 复用判断、自动布局排除项处理、efivars 检查及同一上游检查器的 OPAL 最低版本修正。
- `02-remix.patch` 连接默认容量、只读设备信息、写入前确认与最终清理任务。保留其他系统的 BLS、已有 EFI 回退目录，遇到 EFI 复制或 kernel-install 失败时停止。保留分区仍会写入系统启动文件，同厂商 EFI 路径及同名固件项存在共享风险。收尾队列增加图形默认目标校验，再移除 Live 安装器。
- `03-esp.patch` 在选择已有 EFI 候选时排除小于 600 MiB 的设备。`capacity.py` 是生产容量值的唯一来源。独立 boot 的下限也在应用后的模型校验。
- `04-users-chroot.patch`（Fedora 45 账户 SELinux 修复 / account SELinux fix）：把 `pyanaconda/core/users.py` 的 `groupadd`、`useradd`、`chpasswd`、`chage` 从 `-R <sysroot>` 改为 Anaconda 的 `root=` chroot 执行，不传 `-R`。Fedora 45 的 shadow-utils 4.20 在 `-R` 模式下不按目标策略标记新建的 `/etc/passwd`、`/etc/group`、`/etc/shadow`、`/etc/gshadow`，Enforcing 安装会在 `chpasswd` 处失败或留下错误标签；chroot 内执行保持 `passwd_file_t` / `shadow_t`，并保留原有 home 目录 `restorecon`。
- `05-payload-network-wait.patch`（本地 Live 启动等待修复 / local Live startup wait fix）：让 `pyanaconda/payload/manager.py` 只在 `payload.needs_network` 时等待 `THREAD_WAIT_FOR_CONNECTING_NM`。本地 `LIVE_OS_IMAGE` 不需要网络，原无条件等待会在 DHCP connecting 状态阻塞最多 46 秒；该补丁不改变需要网络的 payload 行为。网络线程仍独立运行，失败不会阻止桌面安装器打开。
- 已移除 0.3 的分区 JSON、独立 libparted 工具、分阶段 hook、后台服务和自制目标系统执行器。旧界面源码可在 `f7394a1` 查看，旧翻译资源保留备查。当前页面提供简体中文及英文，官方组件的消息按运行时语言显示。

## 验证限制

使用原版与私有包的独立进程、临时稀疏普通文件、内存设备树和进程内接口进行对照。模拟不会调用真实的创建分区、文件系统写入、挂载、启动项写入或部署命令。离屏 Qt 还通过临时套接字调用了 Python 会话、自动和手动分区模块，尚无一条从 Treeland 到安装后登录的完整录制。2026-12-18 的启动与事务修复已在 Fedora 45 容器内用 `anaconda-core-45.30-1.fc45` 跑通全部 12 组 CTest（含 27 个 F45 Python 用例、界面至会话、队列/存储/引导对照）。ISO-Build #51（run `50259778818`）在该提交上完成九个场景的真实安装、磁盘独立冷启动、Enforcing SELinux、LUKS 解锁和 DDM 登录验证，全部通过。

重装快捷方式只处理可唯一定位且有独立 `/home` 的系统，复杂情况需明确选择设备。高级存储的实际支持取决于发行包、设备及可用组件。iSCSI 当前提供默认端口、指定 IQN 和可选 CHAP。默认自动方案仅显示官方当前可用的选项。尚未实测多路径、Stratis、RAID、真实缩容、LUKS 解锁和用户目录迁移。网络连接的具体编辑使用 Live 桌面。安装器账户页提供一个普通用户与可选 root。界面没有独立的区域格式或任意控制台键盘选择器。

只可把同一制品的独立虚拟磁盘、未选盘与保留文件对照、固件启动、DDM 登录、内核更新和第二次冷启动结果作为最终验收。ISO-Build #51 已覆盖九个场景的独立磁盘、保留文件、LUKS、DDM 登录和冷启动；内核更新及更多真实硬件仍需单独验收。旧制品的测试记录只说明旧版本行为。
