# Fedora Remix DDE Installer

Fedora Remix DDE 是社区维护的 Fedora Remix，包含修改过的 Fedora 软件和第三方软件。可从 [Fedora Project](https://fedoraproject.org/) 获取原版 Fedora。本项目与 Fedora Project 或 Red Hat 无隶属或背书关系。

## 0.4.0-0.3 开发版

面向 Fedora 45 Live 的 Qt 6 / DTK 6 安装器，恢复了原版 DDE 安装器界面，并继续由 Fedora 45 Anaconda 负责实际存储规划、系统配置和安装执行。全盘安装页提供文件系统选择（XFS 默认，另有 ext4 和 Btrfs），桥接层按用户选择显式生成 Anaconda `PLAIN`/`BTRFS` 方案，不再依赖 Fedora profile 的默认文件系统。当前 `0.4.0-0.3` 已在 Fedora 45 容器内通过完整 CTest（`simulation`、`controller`、`client`、`legacy-ui`、`anaconda45`、`boot-reference`、`storage-reference`、`queue-reference`）和 `rpmbuild -ba` `%check`。原版界面代码取自 `f7394a1`，包含语言选择、全盘/多盘/自定义/高级分区页面、分区编辑与新建对话框、容量滑块、加密口令、账户、区域格式、安装确认、安装进度动画、失败日志和完成页；`src/desktop/bridge.cpp` 只负责把这些页面操作转换为现有 Anaconda 会话请求。ISO-Build #51（run `50259778818`）已验证 `0.4.0-0.2` 后端在九个分区/加密场景中的真实安装、独立磁盘启动和 DDM 登录；恢复原版 UI 后的新 ISO 验证见对应 ISO-Build 运行记录。内核升级仍待单独验证。请勿把本开发版用于存有重要数据的设备。

1. Live 桌面用户启动 `fedora-dde-installer-launch`。界面保留在当前桌面会话中。受控入口经 polkit 启动一次带 `fedora` profile 的 Anaconda Live 会话。
2. 在恢复的原版分区页面中选择全盘安装（可选择 XFS/ext4/Btrfs，默认 XFS）、自定义或高级分区，按需设置加密口令；分区方案由 Anaconda 验证。原有磁盘、ESP 和空闲区信息来自 Anaconda 设备树，桌面进程不直接写盘。
3. 设置账户、语言、键盘布局、主机名、时区和区域设置。安装器仍提供简体中文和英文界面，官方组件消息按运行时语言显示。
4. 在“准备安装”页核对 Anaconda 返回的设备操作、保留对象、最终挂载、引导与账户设置；确认后由 Anaconda Boss 运行一次安装队列。保留文件系统仍可能改写其内容，安装期间中断可能留下部分写入。
5. 安装结束后在完成页明确选择重新启动或返回 Live 桌面。状态不明时先查看 `/tmp/anaconda.log`、`/tmp/storage.log` 和 `/tmp/program.log`。

在编辑或核对阶段关闭主窗口，会提示是否放弃设置。Esc 只取消当前弹窗或下拉列表。安装时如需回答 Anaconda 的问题，请在进度页明确选择“是”或“否”。重新扫描、成功解锁或接入 iSCSI 会刷新磁盘列表，请重新核对目标和布局。

扫描失败可以在进度页重试。若确认前配置发生变化，请再次预览并核对新方案。若提交后失联，窗口不会重新发送安装请求。只有同一任务已成功且会话清理得到核实，才会执行用户选择的重启。清理状态不明时请先检查日志。启动阶段失败时，窗口会直接显示从 `startup-error` 读取的原因；安装收尾会校验目标系统默认启动目标为图形界面。

## 容量与引导

| 对象 | 规则 |
|---|---|
| EFI 系统分区 | 新建和复用均至少 600 MiB。固件模式与分区角色由官方引擎判断 |
| 单独挂载的 `/boot` | 至少 2560 MiB，即 2.5 GiB。默认自动布局使用该目标 |
| 根内 `/boot` | 选择根内布局或仅分配可用的根。实际设备和文件系统必须通过引导器检查 |
| 根 | 至少 12288 MiB，同时满足 Live 源实际空间要求 |
| 安装盘 | 选择容量门槛为 14 GiB。额外分区、对齐和加密会占用空间 |

界面依据 Fedora 引导器能力提供根内布局。当前 x86_64 的 Fedora GRUB 支持通过校验的普通分区和 Btrfs 根，拒绝直接读取加密根或 LVM 根中的启动文件。可创建独立可读的 `/boot` 或选择符合条件的已有文件系统。ESP 不能替代该检查。

[构建与模拟测试](docs/BUILDING.md) · [与 Fedora 的接口和验收范围](docs/FEDORA_ALIGNMENT.md) · [来源和许可](UPSTREAM.md)

[安装器审查与实施记录](docs/安装器修复改进计划.md) · [0.4.0-0.2 模拟与构建验收记录（历史）](docs/安装器模拟验收记录.json)
