# MyHandyKit

Windows 本地运维工具箱，C++17 + Win32 API，零第三方依赖，可后台服务运行。像瑞士军刀一样按模块扩展，各功能独立开关、互不干扰。

已内置的能力：

- **网卡守护**：指定网卡断网后等待可配置时长（默认 30 分钟），仍未恢复则自动重启；等待期内恢复则取消重启，窗口内超次数会熔断。
- **重启后验证**：重启完成延迟 3 分钟检测互联网，通过则发企业微信通知（演练状态一律抑制，避免误报）。
- **定时 IP 上报**：默认每小时把本机所有网卡的 IPv4 地址发到另一个企业微信机器人。
- **服务化**：可注册为 Windows 服务开机自启，配 `install-service.bat` 一键安装/卸载。

扩展点：`src/events.h` 的 `IEventSink` 让状态机不感知传输方式，未来接远程管理或新通道无需改动核心逻辑。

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

需要 VS2019+ 或 MinGW-w64，链接 `iphlpapi ws2_32 advapi32 shell32 winhttp`。VS 的 x64 Native Tools 命令行可单命令编译：

```bat
cl /std:c++17 /EHsc /W4 /utf-8 /Fe:MyHandyKit.exe src\*.cpp ^
   /link iphlpapi.lib ws2_32.lib advapi32.lib shell32.lib winhttp.lib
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

## 其他

日志写 exe 同目录 `MyHandyKit.log`（UTF-8），同时输出到控制台。

`src/events.h` 的 `IEventSink` 是未来接远程管理的扩展点，状态机不感知传输方式。

限制：仅 Windows；检测精度受 `check_interval_sec` 影响（默认 ±10 秒）；虚拟网卡重启后若接口名也变了需重启工具；别用远程桌面操作目标网卡，会把自己踢下线。

## License

MIT，见 [LICENSE](LICENSE)。
