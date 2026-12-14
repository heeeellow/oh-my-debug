# 当前状态

[README](../README.md) · [产品说明](PRODUCT.md) · [开发手册](DEVELOPMENT.md)

## 版本与发布

更新于 2026-12-14。桌面版本为 **0.20.1**，配套 Agent 为 **0.3.14**，控制协议为 **1**。

- 版本与下载见 [v0.20.1](https://github.com/heeeellow/oh-my-debug/releases/tag/v0.20.1)。默认分支为 `master`。便携包根目录的 `manifest.json` 记录源码提交与逐文件摘要，ZIP 的 SHA-256 校验文件随 Release 提供。
- 提供 Windows 10 1809 及以上、Windows 11 x64 的完整目录便携 ZIP，包含 Qt、MSVC 运行库、ADB、scrcpy、iperf3 与 Agent。
- 公司版权署名为陕西瑞迅电子信息技术有限公司，开发者署名为 Yanzhaohui。
- 第三方许可与 Cygwin 对应源码随包提供，版本和来源见 [第三方说明](THIRD_PARTY.md)。
- 源码以发布标签为准，附件记录构建输入及文件摘要。单文件 EXE 和安装器尚未实现。

## 0.20.1 设备维护修复

修复 ADB 冷启动、维护后同序列号重连和状态显示。Linux Loader 兼容只提供 PTY 的旧版 adbd，通过固件支持的重启接口传递参数并读取回执。
行为和验收见 [ADB 发现](features/ADB_TERMINAL.md) 与 [设备维护](features/DEVICE_MAINTENANCE.md)。

| 项目 | 本轮结果 |
| --- | --- |
| 构建与交付 | Windows x64 Release 生成于 `build/public-release-0.20.1/runtime/OhMyDebug.exe`，复用 Agent 0.3.14。Debug 未验证。 |
| 核心与静态 | 无 Qt 回归 8/8 通过。文档入口、链接、分层、VS 工程同步及 Git 差异格式通过。 |
| ADB 与维护异常 | 独立端口从无服务状态完成启动和列表读取。模拟测试覆盖超过 5 秒的启动、关闭窗口时取消、启动错误、共享服务复用、Android 与 Linux 命令选择、权限不足、重新识别失败、旧版 PTY 回执、回执前断线、同序列号恢复和不同序列号接入。 |
| 原生界面与相邻回归 | Windows 原生回归 15/15 通过，先前未通过的串口和文件后端用例均已复测通过。检查了 1120×720、1366×768 和 1920×1080 的窗口，系统缩放 125%。 |
| 实机 | 默认 5037 复用共享 ADB 服务，Linux MTB-710 和 Android RTD-XL01 均通过 Loader 只读识别。MTB-710 通过新版界面切到 Loader，Windows 在原 USB 端口枚举 `2207:350a`，瑞芯微开发工具 v3.41 确认为 `LOADER`。界面保留原操作并提示确认 Loader，另一台设备保持在线。 |
| 压力及其他实机场景 | MTB-710 退出 Loader 后自动选回原设备、真实 USB 冷启动、Android 实际 Loader 切换、长时压力未验证。 |

实机修复验证证据位于 `build/maintenance-refresh-local/`，版本构建及回归位于 `build/public-release-0.20.1/`。

## 0.20.0 功能与验证

网络工具新增板端 WLAN 管理和未接线时的固定 IPv4 预设。网口清单可直接进入对应的配置或有线测速。工具箱新增独立的 PWM 调试页，支持查看通道、设置频率和占空比、限时输出及提前停止。适用范围见[工具箱契约](features/TOOLBOX.md)，具体操作见[使用手册](USAGE.md#工具箱)。

| 检查 | 本轮结果 |
| --- | --- |
| 构建与交付 | Windows x64 Release 程序版本 0.20.0。Android armeabi-v7a、arm64-v8a 和 Linux aarch64/glibc-2.31 的 Agent 0.3.14 均已交叉构建。已核对运行目录中三个包的大小与 SHA-256。Debug 未验证。 |
| 核心回归 | Windows 无 Qt 核心 8/8、Agent 请求契约 1/1 通过。Linux 板端适配器独立夹具 1/1 通过。 |
| 网口与无线异常 | Linux 夹具覆盖无载波创建和复用专用配置、重复保存、歧义配置、配置被其他网口使用、MAC 改变、有载波后激活、激活失败和读回不符。WLAN 夹具区分读取缓存和主动扫描，验证热点变更、密码独立传输、连接后等待 IPv4、断开与关闭。Android Wi-Fi 服务的 Java 模拟覆盖旧版配置、新版 Binder 连接、开放热点、权限拒绝、接口变化和断开。 |
| PWM 异常与清理 | 在临时 sysfs 上验证只读枚举、占用拒绝、纳秒换算、使能读回、定时结束和主动停止。两个输出任务均核对停止与释放。 |
| 原生界面 | Qt 回归 15/15 通过。模拟网口接线后地址与测速入口自动更新，跳转沿用所选网口且未启动测速。模拟热点从已关联、等待地址更新到取得 IPv4，全程未增加连接请求。已检查网口和 PWM 主窗口的 1120×720、1366×768 和 1920×1080 快照，系统缩放 125%。 |
| 静态检查 | 文档入口和相对链接、Qt 分层、Visual Studio 项目同步、Git 差异格式检查通过。 |
| 实机只读 | 两块 RK3568 MTB-710 均读到未接线以太网口的专用配置和 wlan0 开启状态。每块有一个 PWM 通道可申请，另一个被背光驱动占用。RK3562 RTD-XL01（Android 13）读到 WLAN 关闭及六个 PWM 通道，其中背光与 NPU 电源各占一个，另外四个在当前身份下无输出权限。 |
| 实机写入与压力 | 真实热点认证与 DHCP、无网线写入后接线及重启持久化、PWM 引脚波形和驱动极限、长时压力均未验证。 |

一次并行构建期间，既有设备维护夹具的 Remount 重启提示断言失败，随后完整回归通过。该夹具只访问模拟 ADB。

模拟板界面快照见[板端网口与路由](reviews/assets/board-tools-0.20.0/network-board-overview.png)、[无网线时保存固定 IPv4](reviews/assets/board-tools-0.20.0/ethernet-offline-form.png)、[WLAN 关联与地址](reviews/assets/board-tools-0.20.0/wlan-connected.png)和 [PWM 通道与输出参数](reviews/assets/board-tools-0.20.0/pwm-channels.png)。

本地构建入口为 `build/windows/x64/Release/OhMyDebug.exe`，构建与验证日志位于 `build/board-tools-020/`。

2026-12-07 已生成 Windows x64 本地预览 ZIP，压缩包与 SHA-256 校验文件位于 `build/packages/0.20.0-local/`。从 ZIP 解压后校验了清单中的 270 个文件和三个 Agent 包。桌面目录已从 0.18.1 替换为 0.20.0，并在仅使用系统 PATH 的环境下离线启动了网络工具和 PWM 调试页。旧版目录完整备份于 `build/desktop-backups/20261207/`，预览版交付核验记录位于 `build/desktop-upgrade-0.20.0/verification.json`。[随包更新说明](releases/0.20.0.md)

## 0.19.0 本地迭代

工具箱新增“网口与路由”，可查看电脑网络，在开发板以太网口配置固定 IPv4 或切回 DHCP。原测速功能位于同一页的“网络测速”标签。支持范围、系统服务和读回语义见 [工具箱契约](features/TOOLBOX.md#网口与路由)，操作方法见 [使用手册](USAGE.md#查看网络和设置板端-ip)。

已修复多板首次选板、自动扫描期间的手动刷新、切板后结果归属、双向验证中断和后台菜单进度。双端小窗口的端口选择和发送栏重新排布，远程调试窄屏首屏可见投屏主动作。Windows 本地串口增加设备移除检测。原问题与复现条件见 [迭代前审核](reviews/project-audit-2026-12-07.md)。

| 检查 | 本轮结果 |
| --- | --- |
| 构建与交付 | Windows x64 Release 可运行。Android armeabi-v7a、arm64-v8a 和 Linux aarch64/glibc-2.31 交叉构建通过，三个包的清单、文件大小及 SHA-256 已核对。Debug 未验证。 |
| 自动化与静态检查 | 核心 8/8、原生 Qt 界面 15/15、Agent 1/1 通过。工具箱核心检查另连续通过四次。文档与相对链接、分层、Visual Studio 工程同步和 Git 差异格式检查通过。 |
| 状态回归 | 模拟双板启动保持待选择，自动扫描中点一次刷新即可选中唯一替换设备。GPIO 和测速交换执行顺序后都保留原设备。A 端中断后保留已通过方向，重连可完成双向验证。任务菜单保持打开，950 毫秒内发送计数从 2 更新到 11。[观测记录](reviews/assets/network-tools-0.19.0/status-regression.json) |
| 配置与异常 | Linux 原生适配器经文件模拟的系统命令验证 8 种场景，覆盖固定 IP、DHCP、错 MAC、活动配置变化、共享配置、激活失败、读回不一致和取消。Android Java 接口模拟覆盖固定 IP、空网关和 DNS、切回 DHCP、保留代理和搜索域、权限拒绝和错误网口。 |
| Windows 与界面 | 在本机只读枚举了 IPv4、前缀、网关、DNS 和路由。原生窗口检查 1120×720、1366×768、1920×1080，实际缩放 125%。模拟开发板验证表单校验、应用、读回刷新和只读退化。 |
| 板端只读实测 | 两块 RK3568 MTB-710 均通过 Agent 0.3.13 枚举 eth0、eth1。其中一块的 eth1 实测为千兆链路，读到 DHCP 模式、带前缀的 IPv4、默认网关、1 个 DNS 和 5 条 IPv4 路由。未接线且无活动配置的网口能查询，并标明只读。RK3562 RTD-XL01（Android 13）能读取回环与 WLAN 的地址和路由，当时未枚举到物理以太网口。 |
| 实机写入与压力 | 真实板写入、DHCP 重新获租、重启持久化、当前版本真实双端测速、USB 转串口实物拔插及长时压力均未验证。 |

界面快照包括[模拟板卡的网口与路由](reviews/assets/network-tools-0.19.0/network-board-overview.png)、[固定 IPv4 配置表单](reviews/assets/network-tools-0.19.0/network-static-form.png)和 [1120×720 双端串口](reviews/assets/network-tools-0.19.0/dual-1120.png)。

本机 Ninja 增量构建曾在工具箱测试中异常退出，其测试对象未登记头文件依赖。上表的核心结果来自独立目录的干净构建。本地日志位于 `build/network-tools-iteration/`。桌面程序为 `build/windows/x64/Release/OhMyDebug.exe`。

## 0.18.1 主要变化

GPIO 使用一份物理引脚列表，关联设备名称、Linux 号、占用状态和备注。
后台按已确认能力选择字符设备或驱动接口，多映射不明确时禁止操作。
限时保持与持续设置分别说明，设置输出会持续生效，不自动恢复。

网络测速重新排列两端地址、方向、协议和时长，高级数字项支持键盘、手输及上下箭头。
Loader 入口始终显示，后台只读判断接口支持情况；请求前再次检查，执行需要确认。
ADB 离线只能说明结果待确认，不能视为已进入 Loader。

操作规则见 [工具箱契约](features/TOOLBOX.md) 和 [维护契约](features/DEVICE_MAINTENANCE.md)，
设计原因见 [ADR-0009](decisions/0009-unified-gpio-controls-and-maintenance-plan.md)。

## 0.18.1 已有验证

以下记录对应 0.18.1 的构建与发布检查，不能代替后续源码改动后的验证。

| 项目 | 结果 |
| --- | --- |
| 桌面构建 | Release、Debug 通过；MSVC 14.44、Qt 6.11.2，隔离构建目录 |
| 核心与界面 | 核心 8/8、原生 UI 15/15；2026-11-06 复跑既有 Agent 检查 1/1 |
| 分辨率与 DPI | 1366×768、1920×1080、最小 1120×720；100%、125%、150% 检查通过 |
| 公司署名成品 | Release 构建及 EXE 公司、版权、开发者和版本属性核对通过 |
| 便携包 | 公司包 268 项载荷逐项核对；清除 Qt 环境变量、限制 PATH 后离线启动及配套工具版本检查通过 |
| 发布附件 | 公开下载、大小和 SHA-256 已核对；源码标签与附件版本对应 |
| 文档与静态检查 | 文档入口、相对链接、分层和 VS 导航检查通过 |

核心与 Agent 的复跑使用既有检查程序，不是最终公司版全部构建对象的重新测试，
也未覆盖下述已知问题的故障注入。

界面与逻辑验证见 [0.18.1 验证记录](reviews/ui-refinement-0.18.1-validation.md)。
本地证据目录为 `build/ui-refinement-0.18.1/` 和 `build/public-release-0.18.1/`。

## 实机验证范围

- MTB-720（RK3568）：11 个已适配 GPIO 端点只读检查通过；gpio1 对应 GPIO3_B5 / Linux 109。
- RTD-XL01（RK3562）：otg_drv_vbus 只读检查通过，对应 GPIO2_A0 / Linux 64。
- 两板已识别 Rockchip 兼容项、syscon-reboot-mode 与 Loader 模式值 `0x5242c301`；这不代表实际切换成功。
- 0.18.1 只读检查没有执行 GPIO 输出、脉冲、网络测速、Root/Remount、重启或 Loader 请求。
- [0.17.1 网络实测](reviews/toolbox-0.17.1-feedback-validation.md)记录 TCP 接收约 949/947 Mbps、UDP 20 Mbps 双向零丢包；0.18.1 改版后未重复该实测。

## 已知问题

- 同一设备使用多个实例时，转发清理可能影响其他实例；建议每台设备只由一个实例操作。
- 普通 ADB 命令超时的子进程处理可能影响共享进程。
- GPIO 监听终态前积压较多事件时，报告可能未取完最后的事件。
- Agent 尚缺控制连接数量与空闲期限限制。

这些问题来自静态代码审查，尚未进行实机故障注入复现。

## 未验证项目

- Loader 实际切换、USB 模式确认及退出恢复。
- GPIO 输出、电压、负载、物理边沿、断线、休眠、外部并发和长时状态。
- 0.18.1 改版后的真实以太网测速，以及更多驱动、SELinux、权限和固件组合。
- 全新 Windows 环境、长时压力，以及公司署名构建后的完整异常回归。

后续设计见 [原生终端与工具箱](decisions/0007-native-terminal-gpio-and-iperf3-plan.md)。
历史验证见 [0.18.0](reviews/board-gpio-0.18.0-validation.md) 和
[0.17.1](reviews/toolbox-0.17.1-feedback-validation.md)。
