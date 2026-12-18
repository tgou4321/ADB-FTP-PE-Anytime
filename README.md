# ADB-FTP PE Anytime

> 让安卓设备变成 Windows 资源管理器里的可读写盘符，同时用 FTP 让手机读写电脑共享目录。

作者：**土狗（by土狗）**　许可证：**MIT**

---

## 项目简介

**ADB-FTP PE Anytime** 是一套面向局域网的电脑 ↔ 安卓文件互通工具，支持多设备自动发现、固定盘符、断线重连与后台守护。

- **电脑访问手机**：通过 ADB（无线调试 / USB）把安卓设备挂载为 Windows 本地盘符，在资源管理器“此电脑”里显示为“设备名 (盘符:)”，可直接读写手机存储。
- **手机访问电脑**：电脑端内置 FTP 服务器，手机用 MT 管理器添加 FTP 即可读写电脑共享目录；共享入口按电脑现有磁盘 C/D/E/G/I 自动创建。
- **单进程守护**：C++ 守护程序 `anytime_daemon.exe` 统一负责设备发现、连接、多设备挂载、FTP 与状态记录；每台手机由独立的 `AdbDrive.exe`（WinFsp 虚拟盘）挂载，无常驻 Python / wscript 外壳
- **手机端可选增强**：Magisk 模块让网络 ADB 端口常驻并提供 WebUI 开关（WebUI 内可直接查看手机无线调试地址、电脑 FTP 地址 / 用户名 / 密码并一键复制）；无 root 设备可使用基于 Shizuku 的守护 APP（Android 7.1+），v2.1.0 起内置同款轻量本地前端，可看状态 / 连接信息 / 改端口；另附轻量 WebUI 宿主 APK（minSdk 21），Android 7.x 旧设备也能打开模块 WebUI
- **脚本化操作**：提供 8 个 BAT 主脚本与 8 个纯界面演示脚本

## 主要功能

- **自动发现设备**：保存过的地址、ADB mDNS、局域网扫描（默认每 60 秒），发现新设备后自动连接、分配盘符并加入管理
- **多设备与去重**：按硬件序列号固定盘符；重复设备按硬件序列号去重，不会重复挂载
- **连接优先级**：同一台设备 USB 与无线同时在线时优先使用 USB；拔掉数据线后自动恢复无线连接
- **断线重连**：设备掉线后自动卸载对应盘符，重新出现后自动恢复原盘符。
- **手机存储推送**：运行 `0-一键使用.bat` 或 `4-重启服务.bat` 时，会把守护 APK、Magisk 模块 zip 与 WebUI 宿主 APK 放到在线手机的 `/storage/emulated/0/ADB-FTP PE Anytime/`，只放置不自动安装，按需选择安装或刷入；同时把电脑端连接信息（电脑 IP / FTP 端口 / 用户名 / 密码）同步进模块目录的 `pc_info.ini`（仅 root 可读），供模块 WebUI 的「连接信息」卡片显示；如果手机装了无 root 守护 APK（`com.tugou.adbfp`），还会通过显式广播同步进 APP 私有配置（不写手机存储明文），打开 APP 即可查看并复制
- **开机守护**：计划任务 `ADB-FTP PE Anytime - Daemon` 在用户登录后自动启动，并每分钟检查守护状态
- **独立的一键备份 / 一键卸载**：备份只打包不中断服务；卸载只停止服务、移除任务并卸载本项目安装的 WinFsp 驱动来恢复安装前环境，**不会删除项目文件和配置**；以后运行 0 即可重新安装驱动恢复使用

## 界面展示

**Windows 资源管理器里的手机盘符**：`K70 Pro (P:)`、`MI PAD (Q:)` 与本地磁盘并列显示在“此电脑”，可直接复制、粘贴、读写手机存储。

![资源管理器中的手机盘符](docs/images/01-explorer-drives.jpg)

**手机用 MT 管理器通过 FTP 访问电脑**：根目录按电脑现有磁盘自动生成 `C盘 / D盘 / E盘 / G盘 / I盘`，点进去即可读写电脑共享目录。

![MT 管理器 FTP 查看电脑磁盘](docs/images/02-mt-ftp-root.jpg)

![MT 管理器读写电脑 C 盘](docs/images/03-mt-ftp-cdrive.jpg)

**演示视频（初始化配置 → 一键启动）**：完整录屏约 90 秒，从 `1-初始化配置.bat` 一路走到 `4-重启服务.bat`，双设备挂载为 `P:` / `Q:` 盘符（画面中的 FTP 密码、局域网 IP、设备序列号均已打码）。

▶ [点击观看 / 下载演示视频 ADB-FTP-PE-Anytime-demo-v2.0.0.mp4（约 11 MB）](https://github.com/tgou4321/ADB-FTP-PE-Anytime/releases/download/v2.0.0/ADB-FTP-PE-Anytime-demo-v2.0.0.mp4)

## 仓库说明

本仓库只包含**源代码、脚本与文档**

- 不包含 `config.ini`、`data/`、`logs/`、`电脑端/` 等本机配置和运行时文件。
- 不包含 `tools/`、`bin/`、`legacy_backup/` 等成品、第三方二进制和旧归档。
- **完整可运行包**（含 ADB platform-tools、便携 .NET 运行时、WinFsp 安装包、AdbDrive、预编译守护程序、APK 与 Magisk 模块 zip）请从本仓库的 **Releases** 下载，例如 `ADB-FTP PE Anytime_v2.0.0.zip`。
- 仓库内含：`src/daemon/`（C++ 守护源码）、`android-app/`（Shizuku 守护 APP 源码）、`magisk/`（Magisk 模块源码，v2.1.0 起含连接信息 WebUI）、`webui-host/`（轻量 WebUI 宿主源码与 APK，Android 5.0+）、`scripts/`（辅助脚本）、根目录 8 个 BAT 主脚本、`演示脚本/` 下的 8 个纯界面演示脚本，以及使用说明与第三方组件许可说明。

## 快速开始（使用完整发布包）

1. 打开仓库的 **Releases** 页面，下载完整包并解压到固定目录（建议不要放在会被清理工具删除的临时目录）。
2. 准备手机：
   - 打开开发者选项与 USB 调试，或用数据线连接电脑并在手机上允许调试；
   - 无线调试设备请确保手机与电脑在同一局域网，Android 11+ 可直接使用原生无线调试配对；
   - Android 7–10 通常需要先通过 USB 执行一次 `adb tcpip 5555`，或刷入本项目的 Magisk 模块 / 使用 Shizuku 守护 APP 让网络 ADB 端口保持可用。
3. 运行 `0-一键使用.bat`。首次运行会自动进入 `1-初始化配置.bat`：
   - 手机网络 ADB 端口：默认 `5555`，没有特殊需求直接回车；
   - 电脑端 FTP 端口：默认 `2121`；
   - 是否设置 FTP 密码：直接回车为无密码；选 `Y` 则只能输入字母和数字；
   - 设备检测表格：多选用 `d` 分隔序号（例如 `1d2d3`，空格会报格式错误），直接回车默认管理全部在线设备；
   - 最后确认：正确填 `T`，不正确填 `F` 会回滚重填。
4. 开始使用：
   - **电脑访问手机**：打开资源管理器 → “此电脑”，找到对应设备名称的盘符（如 `手机 (P:)`、`平板 (Q:)`），可直接复制、粘贴、读写手机存储。
   - **手机看电脑**：MT 管理器 → 添加 FTP → 地址 `ftp://电脑局域网IP:2121/`，用户名默认 `anytime`，密码按初始化时设置的填写。
5. 可选安装手机端增强（不影响当前挂载，按需选择）：
   - 守护 APP：在手机打开 `/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_by土狗.apk` 安装（v2.1.0，包名 `com.tugou.adbfp`，Android 7.1+）；需先安装 Shizuku，并在首次弹窗点“允许”。打开 APP 是同款深色卡片面板：显示 Shizuku / 守护 / 端口状态、手机无线调试地址（`手机IP:端口`）、电脑端 `ftp://电脑IP:端口`、用户名、密码（每项可一键复制），并可修改无线 ADB 端口；电脑端运行过 `0-一键使用.bat` / `4-重启服务.bat` 后连接信息会自动同步进 APP。界面为纯本地 HTML，无外网依赖，已避开旧版 WebView 不支持的 CSS 语法。
   - Magisk 模块：在 Magisk 中刷入 `/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP PE Anytime_Magisk_by土狗.zip`；重启后可在模块 WebUI 中开关无线 ADB，关闭后守护进程停止，不占后台资源。WebUI 的「连接信息」卡片会显示手机无线调试地址（`手机IP:5555`）和电脑端 `ftp://电脑IP:端口`、用户名、密码，并支持一键复制。
   - WebUI 宿主：Android 8.0+ 可用 KsuWebUI / MMRL 等宿主打开模块页面；Android 7.x 等旧设备可安装 `/storage/emulated/0/ADB-FTP PE Anytime/ADB-FTP WebUI_by土狗.apk`（约 21 KB，minSdk 21，仓库 `webui-host/` 内有源码），首次使用在 Magisk 里允许 root，打开后会列出系统里所有带 WebUI 的模块并显示页面。

## 脚本说明

| 文件 | 说明 |
|---|---|
| `0-一键使用.bat` | 首次自动初始化；随后重启服务并显示 FTP 地址与当前挂载状态 |
| `1-初始化配置.bat` | 配置 ADB 端口、FTP 端口、密码与管理设备范围，保存到 `config.ini` |
| `2-启动电脑FTP.bat` | 守护未运行时启动全部服务；守护已运行时仅开启电脑端 FTP |
| `3-停止电脑FTP.bat` | 仅停止电脑端 FTP，守护与手机盘挂载继续运行 |
| `4-重启服务.bat` | 检查 WinFsp → 停止旧服务 → 注册计划任务并启动 → 等待 FTP 与手机盘就绪 |
| `7-一键备份.bat` | **只做备份**：把整个项目打包到项目旁的备份文件夹，不停止服务、不修改或删除原项目 |
| `8-一键卸载.bat` | **只卸载环境**：停止全部服务并移除守护任务，卸载本项目安装的 WinFsp 驱动，清理临时文件；项目文件、配置和工具全部保留，以后运行 0 可恢复 |
| `9-停止全部.bat` | 停止守护、FTP 与手机盘挂载并暂停后台任务（再次运行 0 或 4 可恢复） |
| `演示脚本/` | 8 个与主脚本对应的纯界面演示脚本，只显示文本；不调用服务/ADB、不写配置、不改系统，窗口内不出现“演示”字样   纯是给那些好奇心重又怕麻烦的人看的啦awa|
| `scripts/` | 设备检测、保存配置、注册任务、停止服务、检查 WinFsp、推送 APK/模块、一键备份、一键卸载等 PowerShell 辅助脚本 |

### 一键备份与一键卸载（两个独立功能）

**一键备份 `7-一键备份.bat`**

- 将整个项目（含 `config.ini`、`data/`、脚本、APK、Magisk 模块与源码，不含盘符联接）打包为 zip，保存到项目旁的 `ADB-FTP PE Anytime_备份\` 文件夹，文件名形如 `ADB-FTP PE Anytime_备份_日期时间.zip`。
- 备份期间**不会停止服务**，也**不会修改或删除原项目文件**。
- 备份包内附 `_备份说明.txt`；恢复时把压缩包全部内容解压覆盖回原项目目录，再运行 `0-一键使用.bat` 或 `4-重启服务.bat` 即可。

**一键卸载 `8-一键卸载.bat`**

- 输入 `Y` 确认后，停止全部服务、移除开机守护任务与旧计划任务，结束本项目启动的 adb 服务并清理 `adbfp_*` 临时文件。
- 如果 WinFsp 驱动是由本项目首次安装的（初始化时写入安装标记），会一并卸载 WinFsp 并清理本项目专用防火墙规则；该步骤可能弹出管理员确认框。如果 WinFsp 原本已存在或没有安装标记，则保留系统现有驱动。
- **项目文件夹、配置、工具和 `GitHub发布` 工作区都会完整保留，不会自动删除任何项目文件**。卸载后直接运行 `0-一键使用.bat` 即可重新安装 WinFsp 驱动并启动服务，无需重新配置。
- 如果驱动卸载被取消或失败，项目文件和配置仍会保留，重新运行 `8-一键卸载.bat` 可重试。
- 卸载不会影响个人磁盘文件；手机里的 APK 与 Magisk 模块不会自动卸载。

## 兼容性说明

- **电脑端**：Windows 10 / 11；首次挂载需要 WinFsp 驱动（完整发布包内附带安装包，脚本会自动检查并引导安装）。
- **Android 版本**：
  - Android 11 及以上原生支持无线调试配对；
  - Android 7–10 一般需要 USB 执行 `adb tcpip 5555`，或通过 Magisk 模块 / Shizuku 守护 APP 让网络 ADB 端口常驻；
  - 安卓守护 APP 最低要求 Android 7.1（minSdk 25），Android 7.0 暂不支持；
  - 已在 Android 7.1.2（Magisk 25.2）与 Android 16 设备上实机验证；Android 17 按通用逻辑适配，尚未实机测试。
- **Magisk 模块**：需要 Magisk 或兼容 Magisk 模块脚本与 `resetprop` 的管理器；不同厂商的 adbd、SELinux 与属性权限可能影响 5555 端口常驻，不能保证每台设备都稳定后台运行。已在 Android 7.1.2 + Magisk 25.2 实机验证（v2.1.0）。
- **WebUI 宿主（webui-host）**：minSdk 21（Android 5.0+ 可安装）；自动扫描 `/data/adb/modules/*/webroot/index.html`（跳过已禁用模块），复制整个 `webroot` 目录后加载，支持单文件与多文件页面；提供 `window.ksu.exec(cmd, 回调名)` 与 `window.ksu.toast(msg)`，可开关本项目模块及大多数使用 `ksu.exec` 的简单模块 WebUI；不实现 KernelSU 的全部扩展 JS API（如 `moduleInfo`、`fullScreen` 等）。
- **厂商差异**：个别系统会限制无线 ADB、USB 调试授权或后台自启，属于系统限制，无法保证所有设备完全一致。

## 性能消耗

**实测环境**：Windows 电脑（20 线程 CPU），同时连接小米平板 1（Android 7.1.2）和 Redmi K70 Pro（Android 16），双设备在线待机。

### 电脑端（Windows）

| 进程 | 内存占用 | CPU 占用（待机） |
|---|---|---|
| `anytime_daemon.exe`（守护主程序） | 约 2.7 MB | 约 0.02%（10 秒采样 47 ms） |
| `adb.exe` | 约 4.6 MB | 0%（10 秒采样 0 ms） |
| `AdbDrive.exe`（每个手机盘一个） | 约 5～12 MB / 个 | 接近 0%（10 秒采样 0～16 ms） |
| **电脑端合计** | **约 25 MB** | **待机几乎为 0** |

### 手机 / 平板端

| 进程 | 内存占用 | CPU 占用（待机） |
|---|---|---|
| 系统 `adbd`（无线 ADB） | 约 1～10 MB | 约 0.1% |
| 模块 `watchdog.sh`（每 20 秒检查一次端口） | 脚本，可忽略 | 约等于 0 |
| **手机端合计** | **约 1～10 MB** | **约 0.1%** |

- WebUI 页面平时不驻留，关闭即释放资源；FTP 服务运行在电脑上，不占手机电量。
- 仅在大量传文件、或电脑资源管理器给手机盘生成大文件夹缩略图时，CPU 和网络占用会随传输量短时上升，属于正常现象。
- 待机后台几乎不耗电，不影响手机/平板正常使用和游戏性能。

总而言之 真的性能需求和消耗约等于0 放心用啦awa

## 目录结构

```text
ADB-FTP-PE-Anytime/
├─ 0-一键使用.bat
├─ 1-初始化配置.bat
├─ 2-启动电脑FTP.bat
├─ 3-停止电脑FTP.bat
├─ 4-重启服务.bat
├─ 7-一键备份.bat
├─ 8-一键卸载.bat
├─ 9-停止全部.bat
├─ config.template.ini
├─ README.md
├─ README_使用说明_by土狗.txt
├─ 第三方组件与许可_by土狗.txt
├─ LICENSE
├─ src/daemon/          C++ 守护与控制程序源码
├─ android-app/         Shizuku 守护 APP 源码（包名 com.tugou.adbfp）
├─ magisk/              Magisk 模块源码（含连接信息 WebUI）
├─ webui-host/          轻量 WebUI 宿主源码与 APK（Android 5.0+ / minSdk 21）
├─ scripts/             PowerShell 辅助脚本
├─ 演示脚本/            8 个纯界面演示脚本
└─ 说明/                项目介绍与兼容性说明
```

## 从源码 / 二次开发

- **Windows 守护程序**：源码在 `src/daemon/`（Win32 / C++，负责设备发现、ADB 挂载管理、FTP 服务与状态记录）；预编译的 `bin\anytime_daemon.exe` 和 `bin\anytime_ctl.exe` 随完整发布包提供。
- **安卓守护 APP**：源码在 `android-app/`，使用 Android SDK + Gradle 构建，包名 `com.tugou.adbfp`，v2.1.0 / versionCode 3 / minSdk 25 / targetSdk 34；前端页面在 `android-app/app/src/main/assets/index.html`（纯本地 HTML/CSS/ES5，不依赖外部资源），通过 `ADBApp` JavaScript 桥与 `MainActivity` 交互；`InfoReceiver` 接收电脑端 `com.tugou.adbfp.action.PC_INFO` 广播；签名密钥与构建环境请自行配置，**不要把签名密钥或 `local.properties` 上传到仓库**。
- **Magisk 模块**：源码在 `magisk/`，包含 `module.prop`、`service.sh`、`control.sh`、`watchdog.sh`、`uninstall.sh` 与 `webroot/index.html`，可直接打包为 Magisk 模块 zip。`control.sh status` 会额外输出 `PHONE_IP` / `PHONE_ADB_ADDR` 以及从模块目录 `pc_info.ini` 读取的 `PC_IP` / `FTP_PORT` / `FTP_USER` / `FTP_PASSWORD` / `PC_INFO_UPDATED`。
- **WebUI 宿主**：源码在 `webui-host/src/`（纯 Android SDK，无第三方依赖），包名 `com.tugou.webui`，minSdk 21 / targetSdk 25；用 aapt2 + javac + d8 + zipalign + apksigner 构建，APK 为 `webui-host/ADB-FTP WebUI_by土狗.apk`。
- **脚本**：根目录 BAT 与 `scripts/` 下的 PowerShell 脚本均为可读文本，可按需修改端口、路径或提示语。

## 安全提醒

- 本项目仅用于**本人拥有或已获授权**的设备与局域网环境，请遵守当地法律法规。
- ADB 与 FTP 权限较高：默认 FTP 为明文传输，请设置 FTP 密码并仅在可信局域网使用；**不要把 2121、5555 等端口暴露到公网**。
- 首次无线调试配对完成后，Android 可能弹出“允许无线调试”确认，请只在可信网络下确认。
- 公共网络或多人共用网络下，建议使用后运行 `3-停止电脑FTP.bat` 或 `9-停止全部.bat`。

## 第三方组件与许可

本项目的自有代码与脚本采用 **MIT License**（见根目录 `LICENSE`）。完整发布包中包含以下第三方组件，版权归各自作者所有：

- **Android platform-tools（adb.exe 等）**：Google LLC，保留原 `NOTICE.txt` 与 `source.properties`；
- **WinFsp**：WinFsp 作者，包含未修改的安装包与 `winfsp_LICENSE.txt`；
- **Microsoft .NET 9 Runtime（便携版）**：Microsoft Corporation，保留 `LICENSE.txt` 与 `ThirdPartyNotices.txt`；
- **AndroidFiles / AdbDrive**：Copyright (c) 2026 mnow.dev，MIT License；
- **Shizuku API / Provider**：Copyright RikkaW，Apache License 2.0。

详细说明见 `第三方组件与许可_by土狗.txt`；源码仓库不直接收录上述第三方二进制，完整发布包内保留原始许可文件。

## 常见问题

- **看不到手机盘符**：确认已运行 `0-一键使用.bat` 或 `4-重启服务.bat`；确认 WinFsp 已安装、手机已允许调试、无线调试保持开启；查看 `logs\daemon.log`。
- **手机重启后连不上**：无线调试端口可能变化；项目会自动尝试 mDNS 与局域网扫描发现，必要时重新打开无线调试或重新运行 `1-初始化配置.bat`。
- **MT 管理器提示 530 Login incorrect**：检查用户名是否为配置中的用户名（默认 `anytime`），以及是否填写了正确的 FTP 密码。
- **想临时停止**：运行 `3-停止电脑FTP.bat` 只停 FTP；运行 `9-停止全部.bat` 全部停止并暂停任务。
- **想修改密码 / 端口 / 管理设备**：重新运行 `1-初始化配置.bat`，再运行 `4-重启服务.bat`。
- **想恢复安装前环境**：运行 `8-一键卸载.bat`（只停服务、卸驱动，不删项目文件）；以后运行 `0-一键使用.bat` 即可恢复。

## 作者

**土狗awa**

## License

本项目自有代码采用 [MIT License](LICENSE)。