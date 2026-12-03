# CN-WoW Patcher

中文客户端载入界面修复工具（ClientDisplayExpansion 6 → 11），C / Win32 原生实现，单文件 exe **~100 KB**，零依赖。

国服客户端被暴雪锁在 Legion（值 6）载入界面，其他语言都是当前版本（值 11）。本工具通过内存 patch 解除限制，固定为当前版本界面。

## 更新日志

- **v1.8.1**：移除混乱模式；12.1.7 固定当前版本界面
- **v1.8**：适配 12.1.7 Locale 行（ID 6→1，中文界面 + 当前版本登录美术）
- **v1.7**：适配 12.1.5 Locale 表多份拷贝（15 秒 settle 扫描）

## 功能

- **载入界面修复**：内存修改 Locale 记录，默认当前版本界面（12.0 至暗之夜）
  - ≤12.1.5：位打包，byte3 = 0x40 + 值×2
  - 12.1.7+：把 zhCN 行的 ID 从 6 改为 1，走 DB2 common_data 的默认 ClientDisplayExpansion 11；WowLocale 4 和 zhCN 字体不变
- **战网检测**：未运行仅提示（可启动但只能看登录界面）
- **游戏路径自动侦测**：运行中进程 → 注册表（卸载表 InstallLocation / Blizzard 键）
- **托盘**：关闭窗口隐藏到右下角，右键菜单彻底退出
- **多进程 patch**（支持多开，每个进程独立处理）

## 使用

### C 版（推荐）

双击 `CN-WoW Patcher.exe`（无需安装任何运行时），点「进入游戏」或自行通过战网启动游戏，状态区变绿「已生效」即可。

注意：支持多开，每个进程独立处理；若多开或重开后未生效，请反馈。

### Python 版（参考）

环境要求：Python 3.8+（自带 tkinter），依赖 [pystray](https://pypi.org/project/pystray/)、[pillow](https://pypi.org/project/pillow/)、[pywin32](https://pypi.org/project/pywin32/)：

```sh
pip install pystray pillow pywin32
```

运行（双击或命令行均可）：

```sh
pythonw "CN-WoW Patcher.pyw"
```

功能与 C 版一致：WMI 事件驱动侦测游戏启动（非管理员自动回退轮询），自动启用 DPI 感知，界面布局与 C 版对齐。

## 编译

需要 [w64devkit](https://github.com/skeeto/w64devkit)（免安装 MinGW）：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -mwindows
```

## 文件

- `src/patcher.c` — C 源码（Win32 GUI，约 700 行）
- `CN-WoW Patcher.exe` — 编译产物（不在仓库，由 GitHub Actions 自动构建，从 Releases 下载）
- `CN-WoW Patcher.pyw` — Python/tkinter 版本（参考，需要 Python 3 + pystray + pillow + pywin32；WMI 事件驱动侦测游戏启动，非管理员自动回退轮询）

## 技术要点

- ≤12.1.5：Locale 表 WDC5 记录前缀 `64 62 96` + byte4==0x01 为 zhCN 记录；ClientDisplayExpansion 位打包在 byte3，值映射 byte3 = 0x40 + 值×2（0x4C=6 Legion，0x56=11 当前版本）
- 12.1.7+：Locale 行变为 8 字节（4 字节 `Name_lang` + 32 位打包 `ID | WowLocale<<6 | FontFileDataID<<10`）。zhCN 行 `00 00 00 00 06 99 98 25`（ID 6、WowLocale 4、字体 615974）。ClientDisplayExpansion 改由 DB2 common_data 稀疏表按行 ID 覆盖：ID 6 → 6（军团），ID 1 无覆盖 → 默认 11。把 ID 改成 1（值 `0x25989901`），保留 WowLocale 4 和字体 615974，即可中文界面 + 当前版本登录美术
- 12.1.7 内存版只能改行 ID：ClientDisplayExpansion 的 common_data 在 patch 可介入前已被客户端消费；不修改 locale.db2/CASC
- 混乱模式已移除：工具固定走默认 11，不提供随机值
- 代码段被 Warden 反作弊保护，只能改数据段（堆区可写）
- 首屏（启动瞬间）读取在 patch 可介入窗口之外，热启动可能仍是 6
