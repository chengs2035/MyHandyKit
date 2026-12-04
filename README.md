# MyHandyKit

Windows 本地运维工具箱，C++17 + Win32 API，零第三方依赖，可后台服务运行。像瑞士军刀一样按模块扩展，各功能独立开关、互不干扰。

已内置的能力：

- **网卡守护**：指定网卡断网后等待可配置时长（默认 30 分钟），仍未恢复则自动重启；等待期内恢复则取消重启，窗口内超次数会熔断。
- **重启后验证**：重启完成延迟 3 分钟检测互联网，通过则发企业微信通知（演练状态一律抑制，避免误报）。
- **定时 IP 上报**：默认每小时把本机所有网卡的 IPv4 地址发到另一个企业微信机器人。
- **服务化**：可注册为 Windows 服务开机自启，配 `install-service.bat` 一键安装/卸载。

扩展点：`src/common/events.h` 的 `IEventSink` 让状态机不感知传输方式，未来接远程管理或新通道无需改动核心逻辑。

## 目录结构

```
src/
├── common/     公共层：platform / util / logger / httpclient / events
├── nicguard/   网卡守护：main / config / nic / health / controller / monitor / verify / ipreport / service
└── clipboard/  剪贴板历史工具：clip_*
```

新增工具时在 `src/` 下建同名目录，源文件加进 `CMakeLists.txt` 对应目标即可；include 统一带上模块前缀（如 `#include "common/util.h"`），不会和别的工具撞名。

## 状态流转

```
HEALTHY → SUSPECT → OUTAGE(计时) → RESTART → COOLDOWN → HEALTHY
                       ↓ 等待期恢复                ↓ 重启后 180s
                    HEALTHY(取消重启)       验证互联网 → 通知 / 告警
                                                     ↓ 重启次数超限
                                                  TRIPPED(熔断)
```

## 开始使用

```bat
:: 编译
cmake -S . -B build && cmake --build build --config Release

:: 准备配置
copy config.example.ini config.ini

:: 查网卡索引，填到 general.interface_ifindex
MyHandyKit.exe --list-nics

:: 只读自检：确认探测目标可达
powershell -ExecutionPolicy Bypass -File probe-check.ps1 -IfIndex <索引> -Target <网关IP>

:: 单次检测：退出码 0=健康，1=不健康
MyHandyKit.exe --check-once

:: 演练：outage_wait_sec 临时改成 20~30，观察状态机，不碰网卡也不发消息
MyHandyKit.exe

:: 验证机器人：会真的发一条测试消息到群里
MyHandyKit.exe --test-notify

:: 验证 IP 上报：列出所有网卡 IPv4 并发一条到 ip_report 的机器人
MyHandyKit.exe --test-ip-report
```

正式启用：把 `recovery.dry_run` 改成 `false`，以管理员身份运行。上线前把 `outage_wait_sec` 改回实际值。

## 以 Windows 服务运行

先配好 `config.ini`。双击 `install-service.bat` 可以菜单操作（安装、卸载、启停、查状态、控制台调试），非管理员时会自动请求提权。也支持命令行参数：

```bat
install-service.bat install     :: 注册并启动
install-service.bat uninstall   :: 停止并卸载
install-service.bat start       :: 启动
install-service.bat stop        :: 停止
install-service.bat status      :: 查看状态
install-service.bat console     :: 控制台模式（调试）
```

bat 是纯 ASCII 内容 + CRLF 换行，避免 cmd 代码页导致乱码，也兼容 `C:\Program Files (x86)\` 这类含空格和括号的路径。若改了 `config.ini` 的 `[service] name`，需同步改 bat 顶部的 `SERVICE_NAME`。

等价的手工命令：

```bat
MyHandyKit.exe --install-service     :: 注册服务
net start MyHandyKit                 :: 启动
MyHandyKit.exe --query-service       :: 查看状态
net stop MyHandyKit                  :: 停止
MyHandyKit.exe --uninstall-service   :: 卸载
```

`[service]` 段可配服务名、显示名、描述和启动方式（`auto` 开机自启 / `demand` 手动）。配置 `service.enabled=true` 后，直接运行 exe 也会按服务模式启动；`--console` 可强制回到交互式控制台。服务以 LocalSystem 运行，具备禁用/启用网卡的权限，输出只写日志文件。

命令行新增：`--install-service`、`--uninstall-service`、`--query-service`、`--service`（供 SCM 调用）、`--console`（强制控制台）。

## 编译

推荐直接用 CMake（两个目标一次编完）：

```bat
cmake -S . -B build
cmake --build build --config Release
```

需要 VS2019+ 或 MinGW-w64。手工编译主程序：

```bat
cl /std:c++17 /EHsc /W4 /utf-8 /I src /Fe:MyHandyKit.exe ^
   src\nicguard\*.cpp src\common\*.cpp ^
   /link iphlpapi.lib ws2_32.lib advapi32.lib shell32.lib winhttp.lib
```

剪贴板程序是独立的 GUI 进程（需 `wWinMain`），链接库不同：

```bat
cl /std:c++17 /EHsc /W4 /utf-8 /I src /DUNICODE /D_UNICODE /Fe:MyHandyKit.Clipboard.exe ^
   src\clipboard\*.cpp src\common\util.cpp ^
   /link user32.lib gdi32.lib gdiplus.lib shell32.lib comctl32.lib ole32.lib uuid.lib advapi32.lib
```

## 命令行

| 参数 | 说明 |
|---|---|
| `--config <path>` | 配置文件，默认 exe 同目录的 `config.ini` |
| `--list-nics` | 列出网卡 ifIndex / 状态 / MAC / 名称 |
| `--check-once` | 单次检测，0=健康、1=不健康 |
| `--test-notify` | 探测互联网并发一条 webhook 测试消息 |
| `--test-ip-report` | 列出所有网卡 IPv4 并发一条到 ip_report 机器人 |
| `--dry-run` / `--no-dry-run` | 强制演练 / 强制实跑（含通知和 IP 上报；实跑需管理员） |
| `-h`, `--help` | 帮助 |

常驻运行按 `Ctrl+C` 退出。

## 配置

所有配置项及默认值见 `config.example.ini` 注释。要点：

- `general.interface_ifindex` 必填，用 `--list-nics` 查；示例值 0 是哨兵，不填会报错。
- `probe.mode` 默认 `link_and_icmp`；内网禁 ping 时改用 `link_and_tcp`，`target` 通常是默认网关。
- `recovery.dry_run` 默认 `true`，演练时绝不禁用网卡。
- `post_restart_verify.delay_sec` 默认 180 秒；`tcp` 模式直连不走代理，需代理时用 `mode=http` 并配 `notify.proxy`。
- `notify.url` 填企业微信机器人 webhook；`notify.dry_run=true` 可抑制发送。
- `[ip_report]` 定时上报所有网卡 IPv4：`enabled` 开关，`interval_sec` 间隔（默认 3600 秒），`url` 是另一个机器人的 webhook，`dry_run=true` 可抑制。程序启动即发一次，之后按间隔发；消息格式 `网卡1 <别名>：IP`。跳过回环、169.254、未启用的网卡。
- `[service] enabled` 决定是否以服务方式运行；安装服务用 `--install-service`，需管理员。

## 安全设计

1. 两个 webhook key（重启通知、IP 上报）都只在 `config.ini`，仓库仅含脱敏模板；日志中 key 显示为 `?<redacted>`。
2. 演练默认开启；模拟重启或重启失败时即使检测通过也不会发「已恢复」，避免误报。
3. 真实禁用/启用网卡需管理员权限，启动时检查。
4. 禁用后必然尝试启用，失败重试 3 次并打 CRITICAL 日志。
5. 统计窗口内重启达上限后熔断，只告警不再动作。

## 剪贴板历史工具（MyHandyKit.Clipboard.exe）

独立的 GUI 子程序，与网卡守护共用一套工程和工具函数，但**独立进程**。原因：Windows 服务运行在 Session 0，拿不到交互式用户的剪贴板，所以不能塞进守护进程。

功能（对照 Windows 自带 Win+V）：

| 能力 | 系统 Win+V | 本工具 |
|---|---|---|
| 历史条数 | 固定 25 | 默认 500，可配 10..5000 |
| 重启保留 | 仅固定项 | 全部落盘保留 |
| 内容类型 | 文本/HTML/位图 | 文本/HTML/图片/文件路径 |
| 固定项 | 支持 | 支持 |
| 搜索 | 无 | 有 |
| 跨设备同步 | 有（微软账户） | 无（纯本地） |

交互：托盘图标 + 全局热键（默认 `Ctrl+Shift+V`，可配）唤出浮层面板；单击托盘也可打开；右键托盘菜单含清空/退出。

热键语义：**面板关闭时按热键 = 打开面板；面板已打开时再按 = 选中下一项（到末尾循环回第一项）**。这样一个热键就能连续浏览历史，选中后按 `Enter` 粘贴。其余按键：

| 按键 | 动作 |
|---|---|
| `Ctrl+Shift+V` | 打开面板 / 选中下一项 |
| `Enter` | 写回剪贴板，**自动恢复原窗口焦点并粘贴**（可用 `ui.auto_paste=false` 关掉） |
| `↑` / `↓` | 上/下一项（到末尾循环） |
| `PgUp` / `PgDn` | 上/下翻 5 项 |
| `Home` / `End` | 第一项 / 最后一项 |
| `F2` | 固定 / 取消固定选中项 |
| `Del` | 删除选中项 |
| `Esc` | 关闭面板 |

搜索框输入文本时仍可正常打字（字母数字、退格、Home/End 保留），上述导航键在焦点位于搜索框时也生效。列表项**右键菜单**提供固定、删除、清空未固定项。面板底部状态栏实时显示当前快捷键提示。

```
MyHandyKit.Clipboard.exe                 :: 启动托盘常驻
MyHandyKit.Clipboard.exe --history [n]    :: 查最近 n 条（默认 20）
MyHandyKit.Clipboard.exe --clear-history  :: 清空全部（含固定项）
MyHandyKit.Clipboard.exe --install-autostart    :: 写入 HKCU Run，开机自启（无需管理员）
MyHandyKit.Clipboard.exe --uninstall-autostart  :: 移除开机自启
MyHandyKit.Clipboard.exe --query-autostart      :: 查询自启状态
MyHandyKit.Clipboard.exe --config <path>        :: 指定配置文件（默认 clipboard.ini）
```

也可以双击 `install-service-clipboard.bat` 菜单化管理（注册自启、启停、查状态、查/清历史），或用命令行参数：

```bat
install-service-clipboard.bat install    :: 注册开机自启并立即启动
install-service-clipboard.bat uninstall  :: 停止并移除开机自启
install-service-clipboard.bat status     :: 查看自启与进程状态
```

剪贴板工具运行在用户会话，**不走 Windows 服务**（服务在 Session 0 拿不到剪贴板），自启注册在 `HKCU\...\Run`，无需管理员权限。

配置在独立的 `clipboard.ini`（模板 `clipboard.example.ini`），不共用 `config.ini`——现有守护进程的配置解析对未知键是严格拒绝的，共用会导致守护启动失败。关键项：`history_limit`（默认 500）、`max_item_kb`（默认 4096）、`dedupe`、`persist`、`hotkey`、`data_dir`、`ui.auto_paste`（默认 true，选中后自动粘贴到原窗口；关掉则只写回剪贴板）、`[log]`（`file` 日志文件名，留空不落盘；`level` debug/info/warn/error）。日志记录捕获成败（含 GDI+ 错误码）与落盘错误，**不记录文本内容**，避免密码进日志。

图片捕获兼容截图工具产生的各种 DIB 变体：V4/V5 头、`BI_BITFIELDS` 掩码（含 40 字节头内联掩码）、负高度 top-down、16/24/32bpp，先转内存流编码 PNG 再落盘，失败不会留下 0 字节文件。

自动粘贴实现要点：面板打开前记录前台窗口及其焦点控件（`GetGUIThreadInfo`），选中后先恢复焦点（`AttachThreadInput` + `SetForegroundWindow` + `SetFocus`），再用 `SendInput` 发送 `Ctrl+V`。若焦点恢复失败则降级为直接向焦点控件发 `WM_PASTE`。部分提权窗口或特殊程序可能拒绝合成输入，此时关掉 `auto_paste` 手动粘贴即可。

历史数据写在 `clipboard-data\history.json` + `clipboard-data\media\*.png`，这两项都已加入 `.gitignore`，不会进仓库。内容含明文密码风险，请按需用 `--clear-history` 清理；敏感窗口过滤规划在 P2。

编译（Zig 便携工具链，注意 `-municode`、GDI+ 库和 `-Wl,/subsystem:windows`——GUI 子系统避免启动闪黑框；zig 会丢弃 `-mwindows`，必须直接传链接器参数）：

```
zig c++ -target x86_64-windows-gnu -std=c++17 -municode -O2 ^
  src\clipboard\*.cpp src\common\util.cpp -Isrc ^
  -o MyHandyKit.Clipboard.exe ^
  -luser32 -lgdi32 -lgdiplus -lshell32 -lcomctl32 -lole32 -luuid -ladvapi32 ^
  -Wl,/subsystem:windows
```

注意：zig 链接时总会在 exe 旁边生成一个 `MyHandyKit.Clipboard.pdb`（约 4 MB 的调试符号文件，运行不需要）。建议在 ASCII 中间目录（如 `C:\Users\ycdf\ngbuild`）编译，只把 exe 复制进项目目录；`*.pdb` 已加入 `.gitignore` 兜底。

## 其他

日志写 exe 同目录 `MyHandyKit.log`（UTF-8），同时输出到控制台。

`src/common/events.h` 的 `IEventSink` 是未来接远程管理的扩展点，状态机不感知传输方式。

限制：仅 Windows；检测精度受 `check_interval_sec` 影响（默认 ±10 秒）；虚拟网卡重启后若接口名也变了需重启工具；别用远程桌面操作目标网卡，会把自己踢下线。

## License

MIT，见 [LICENSE](LICENSE)。
