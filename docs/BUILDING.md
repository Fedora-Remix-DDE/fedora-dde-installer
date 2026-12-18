# 构建与隔离验证

## 只测会话和容量规则

```sh
cmake -S . -B build-tests -DFEDORA_DDE_BUILD_GUI=OFF -DBUILD_TESTING=ON
cmake --build build-tests
ctest --test-dir build-tests --output-on-failure
```

该目标使用 Python 标准库，覆盖选择、授权、设备变化、重放、回收、保留、容量边界和失败状态。

## Fedora 45 构建

依赖以 [RPM spec](../packaging/fedora-dde-installer.spec) 为准。使用 Qt 6、DTK 6、Python 3、patch 和 `anaconda-core-45.30-1.fc45`。构建时从该 RPM 读取源码，严格匹配版本，按序应用 `engine/f45` 中的补丁。私有包通过 `pkgutil.extend_path` 复用未改动的官方模块。

```sh
cmake -S . -B build -GNinja -DCMAKE_INSTALL_PREFIX=/usr -DBUILD_TESTING=ON
cmake --build build --parallel 2
ctest --test-dir build --output-on-failure
DESTDIR="$PWD/stage" cmake --install build
```

若使用临时目录解包的同版本 RPM，将 `ANACONDA_SOURCE` 作为 CMake 参数指向其中的 `pyanaconda` 目录。设置测试进程的 `PYTHONPATH`、`LD_LIBRARY_PATH` 使其能加载对应 Python 模块和库，`ANACONDA_CONFIG_TMP` 指向解包的 `etc/anaconda/anaconda.conf`。构建和测试无需启动安装器、授权 pkexec 或接入硬盘。发布构建使用 RPM 的正式 BuildRequires 和 %check。

## 检查范围

- `controller` 在 Qt Core 下驱动 `WizardController`。校验导航、草稿、确认与过期任务，在每一步截获类型化请求，断言失败后的状态、可选操作及清理结果。
- `client` 用临时 Unix 套接字控制报文分段、合并、损坏、延迟及断开，替换服务启动和重启回调。检查本地拒绝、回复超时、退出应答和退出码不一致。
- `desktop` 运行 Qt offscreen。编辑 A、改派给 B、返回、切换方法、复核和双击确认，截获发往会话的消息。
- `window-zh`、`window-en-scaled`、`window-en-2x` 运行 DTK 主窗口。覆盖 100%、150% 和 200% 缩放，含提问时的最小高度、编辑弹窗、重装目标、长文本和关闭事件。
- `ui-session` 在两个普通用户进程间运行真实 Qt 向导、`SessionClient`、Python `serve` 和 `Session`。手动分区用 F45 模块和内存设备。另从界面选择 Btrfs 根内引导和加密根独立引导，调用进程内的 F45 Storage 服务。覆盖明确回答是或否、扫描失败、复核后模型变化、安装中重开窗口，以及任务未能启动。每条路径核对授权、启动与恢复次数和退出码。
- `simulation` 在可控模型中检查一次性确认、重扫、断线、失败，以及以字节比较的容量上下界。
- `anaconda45` 加载私有包与官方 RPM，构造内存设备、真实 Anaconda 请求和信号替身。设备扫描与写盘使用夹具，`do_it` 仅记录调用。另测临时 Unix 套接字、EFI 复制参数、保留 BLS、用户数据、错误传播、目标清理、账户 chroot 命令、默认图形目标、预览事务回滚、启动错误记录和 GLib 回调异常隔离。
- `boot-reference` 在不同 Python 进程中分别加载原版与私有包，逐项比较 18 个 stage2 结果。`ctest --test-dir build -V` 可查看模拟动作和阶段顺序。
- 构建容器不一定有宿主内核的模块目录。仅在测试中为 Blivet 提供 Fedora 客体的文件系统驱动列表，并模拟 Btrfs 内核模块存在。用户空间插件、工具和安装器操作校验仍须通过。实际内核挂载、格式化和冷启动由 ISO 虚拟机验收。
- `storage-reference` 分别加载 F45 原版与私有包的 Fedora profile。用临时稀疏文件模拟磁盘，不提交分区表。64 组自动方案保留拓扑、加密、挂载、引导目标、动作顺序和拒绝原因，忽略容量定制和随机标识。另测高级分区、已有分区、缩容和双盘。对每组通过的主场景，比较复核内容和写盘前由 Storage 重新读取的内容。
- `queue-reference` 构建并运行官方 Live 安装队列，在实际任务入口记录次序，分别向每个入口注入中断。比较有无订阅模块的两组结果，仅允许增加图形默认目标校验和卸载 Remix 安装器两个收尾步骤。测试不会调用实际部署命令。

构建时也需要 Blivet 存储插件、文件系统工具和匹配的 `profile.d/fedora.conf`。详见 `packaging/fedora-dde-installer.spec`。离线使用解包的 Anaconda 时，保留 `anaconda.conf` 和 `profile.d` 的相对位置。

安装包内容仅有桌面程序、启动脚本、图标、桌面项、polkit 策略和 `/usr/libexec/fedora-dde-installer` 下的私有模块。不得将测试替身、临时设备或环境变量开关加入生产入口。

## Fedora 45 本地测试容器

工作区已持久化一个测试容器镜像 `localhost/fedora-dde-test:45` 和容器 `dde-test`（挂载本仓库为只读 `/src`），内含 `anaconda-core-45.30-1.fc45`、Qt 6 / DTK 6 开发依赖、Python 运行库和 RPM 构建工具。若容器已停止，可先执行 `podman start dde-test`，再在容器内复制 `/src` 到 `/tmp/src` 进行构建和 CTest；不在仓库中保留构建产物。

```sh
podman exec dde-test sh -lc 'rm -rf /tmp/src /tmp/build && cp -a /src /tmp/src && \
  cmake -S /tmp/src -B /tmp/build -GNinja -DFEDORA_DDE_BUILD_GUI=ON -DBUILD_TESTING=ON \
    -DANACONDA_SOURCE=/usr/lib64/python3.15/site-packages/pyanaconda && \
  cmake --build /tmp/build --parallel 2 && ctest --test-dir /tmp/build --output-on-failure'
```

## 单独复查界面

```sh
cmake --build build --target controller-test client-test desktop-test window-test --parallel 2
ctest --test-dir build -R '^(controller|client|desktop|window-)' --output-on-failure
ctest --test-dir build -R '^(controller|client|window-)' --repeat until-fail:10 --output-on-failure
cmake --build build --target roundtrip-test anaconda-overlay --parallel 2
ctest --test-dir build -R '^ui-session$' -V
```

以离屏插件发送 Qt 窗口关闭、应用退出、鼠标、滚轮、Esc、回车和空格事件。复查坐标时可加 `-V`，日志中的 `quit-cancel`、`storage-cancel`、`long-error` 和 `question` 用 Qt 逻辑像素记录基准。测试在每次取消后对照窗口、页面、输入框、滚动条和按钮位置。若需查看控件截图，可用以下命令将合成数据的离屏截图保存到独立临时目录。

```sh
shots=$(mktemp -d)
UI_CAPTURE_DIR="$shots" UI_TEST_LOCALE=zh_CN QT_SCALE_FACTOR=1 \
  build/window-test -platform offscreen
printf '%s\n' "$shots"
```

CTest 的离屏目标固定使用 Qt Compose，避免测试输入进入当前桌面的输入法会话。直接执行 `window-test` 仍使用调用者环境。生产程序沿用 Live 配置。这些测试可在没有窗口管理器的环境运行。它们无法验证 Treeland、XWayland 和窗口装饰转发快捷键的行为。跨进程测试替换了总线、源镜像、块设备、授权落盘和安装任务，不会启动 polkit、完整 Anaconda 主程序或重启进程。

## 内存与未定义行为检查

在同一 Fedora 45 开发环境下使用单独的构建目录。使用解包 RPM 时同样要传入 `ANACONDA_SOURCE` 并配置上述路径。

```sh
cmake -S . -B build-sanitize -GNinja -DBUILD_TESTING=ON \
  -DCMAKE_CXX_FLAGS="-g1 -fno-omit-frame-pointer -fsanitize=address,undefined -Wall -Wextra -Wpedantic"
cmake --build build-sanitize --parallel 2
ASAN_OPTIONS=detect_leaks=1:halt_on_error=1 UBSAN_OPTIONS=halt_on_error=1:print_stacktrace=1 \
  ctest --test-dir build-sanitize -R '^(controller|client|desktop|window-|ui-session)' --output-on-failure
```

本地 DTK 6.7.57 的离屏进程偶尔在退出时报告 `OrgDeepinDTKPreference` 初始化的 352 字节泄漏。仅构造 `DApplication` 并由定时器正常退出的独立程序也复现过。继承桌面输入法时，还观察到 Fcitx 5 Qt 6 插件 5.1.17 的 `FcitxTheme` 文件监听器报告 4760 字节泄漏。仅用 `QApplication` 和 `QLineEdit` 切换焦点也可复现。两项都保留实际记录，未使用泄漏豁免。

## 升级引擎

同时更新 spec、`engine/build_overlay.py`、私有补丁及 ISO-Build 的版本断言。对照发行包的接口、返回结构、配置和补丁上下文。上游已实现的改动应删除对应回移。重新跑模拟及一次性虚拟磁盘的安装和冷启动验证。
