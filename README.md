# CN-WoW Patcher

中文客户端修复工具：反和谐 + 载入界面修复（ClientDisplayExpansion 6 → 11），C / Win32 原生实现，单文件 exe **~120 KB**，零依赖。

国服客户端被暴雪锁在 Legion（值 6）载入界面，其他语言都是当前版本（值 11）；12.1.7 起 overrideArchive 的旧改法（Config.wtf / SetCVar）也已失效。本工具通过内存 patch 同时处理两者。

**适配客户端版本**：正式服 `12.1.7.71319`（`_retail_`），无限服 `1.60.1.71309`（`_forever_`）。所有偏移均按这两个版本核对。
反和谐按客户端 WTF 的 `SET portal` 判断区域：只有 `portal=CN` 才处理；美服/欧服等区域天然不和谐，直接跳过。
portal=CN 时还会校验注册代码签名，未适配的客户端版本（客户端更新后偏移变化）会被自动跳过，不写任何内存。

## 功能

- **反和谐**：启动时锁定 `overrideArchive` 默认值为 0，解除模型和谐
  - 正式服（`_retail_`）：`Wow.exe+0x8651C98`
  - 无限服（`_forever_`）：`Wow.exe+0x84A3608`
- **载入界面修复**：内存修改 Locale 记录，默认当前版本界面（12.0 至暗之夜）；按语言门控：仅当 WTF 的 `SET textLocale` 为 `zhCN` 时处理（外服客户端用简体同样生效），无限服不做
  - ≤12.1.5：位打包，byte3 = 0x40 + 值×2
  - 12.1.7+：直接修改 DB2 common_data（含运行时解析表）里的 `ClientDisplayExpansion` 6 → 11；行 ID 6、WowLocale 4 和 zhCN 字体全部保持原样
  - 启动期持续扫描，直到运行时解析表（真正被 UI 读取的副本）出现并修正；不会改到早期副本就停手
  - 运行期持续校验已修改的地址（每 10ms，被游戏改回立即重写）
- **战网检测**：未运行仅提示（可启动但只能看登录界面）
- **游戏路径自动侦测**：运行中进程 → 注册表（卸载表 InstallLocation / Blizzard 键）
- **托盘**：关闭窗口隐藏到右下角，右键菜单彻底退出
- **多进程 patch**（支持多开，每个进程独立处理）

## 反和谐

12.1.7 起，`overrideArchive` 的旧改法（Config.wtf / SetCVar / 控制台）全部失效：

- 客户端启动约 759ms 时，注册代码按 region==5 把 CVar 默认值字节（RVA `0x8651C98`）写成 1；
- StartupService 初始化随即读走该值存入服务对象，之后游戏只用这份拷贝，进游戏后再改 CVar 无效；
- 代码段（`sete bl`，RVA `0x313853`）在启动约 197ms 解密完成后受 SEC_NO_CHANGE 保护，无法直接 patch。

常驻监视 Wow.exe 启动，主写线程把默认值字节持续盲写为 0 一直到进程退出（游戏在登录时还会重新注册一次默认值，只写启动窗口不够）；按进程路径自动选择：正式服 `_retail_\Wow.exe+0x8651C98`，无限服 `_forever_\Wow.exe+0x84A3608`。
为避开微秒级的启动竞速，两个客户端都在启动窗口内把 region 全局持续压成 4：正式服 `0x5E5F014`，无限服 `0x5D34014`。注册代码按 region==5 判断，就会直接把默认值写成 0；服务对象创建后立即还原为 5。两边都不修改服务对象里的任何字段，改动面保持最小。
界面上无限服只做反和谐，载入界面修复仅作用于正式服（按进程路径 `_retail_` / `_forever_` 区分）。
无需改 Config.wtf，先运行 patcher，再从战网正常启动游戏即可；支持多开，每个进程独立处理。

## 使用

### C 版（推荐）

双击 `CN-WoW Patcher.exe` 启动（无需安装任何运行时）。启动后无需再操作，保持程序运行即可（关闭窗口会隐藏到托盘）。

之后直接从战网启动游戏，或点程序里的「进入游戏」（按钮通过 Battle.net 拉起客户端，保留登录会话），两种方式效果一致；状态区变绿并显示「已生效」即可。
「进入游戏」按钮支持右键：弹出菜单选择「正式服」或「无限服」，按钮文字随即切换；再左键点击按钮才启动对应客户端。两个客户端路径均为自动侦测（运行中进程 → 注册表遍历 → 安装目录同级扫描，不依赖固定安装路径）。

注意：支持多开，每个进程独立处理；前 10 秒 4 线程盲写默认值字节，之后主线程持续写到进程退出。两个客户端都靠 region 压制保证注册写 0。

### Python 版（参考）

环境要求：Python 3.8+（自带 tkinter），依赖 [pystray](https://pypi.org/project/pystray/)、[pillow](https://pypi.org/project/pillow/)、[pywin32](https://pypi.org/project/pywin32/)：

```sh
pip install pystray pillow pywin32
```

运行（双击或命令行均可）：

```sh
pythonw "CN-WoW Patcher.pyw"
```

功能与 C 版一致：启动后无需操作，从战网或程序按钮启动效果一致。

## 编译

需要 [w64devkit](https://github.com/skeeto/w64devkit)（免安装 MinGW）：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -mwindows
```

## 文件

- `src/patcher.c` — C 源码（Win32 GUI，约 1200 行）
- `CN-WoW Patcher.exe` — 编译产物（不在仓库，由 GitHub Actions 自动构建，从 Releases 下载）
- `CN-WoW Patcher.pyw` — Python/tkinter 版本（参考，需要 Python 3 + pystray + pillow + pywin32）

## 技术要点

- ≤12.1.5：Locale 表 WDC5 记录前缀 `64 62 96` + byte4==0x01 为 zhCN 记录；ClientDisplayExpansion 位打包在 byte3，值映射 byte3 = 0x40 + 值×2（0x4C=6 Legion，0x56=11 当前版本）
- 12.1.7+：Locale 行变为 8 字节（4 字节 `Name_lang` + 32 位打包 `ID | WowLocale<<6 | FontFileDataID<<10`）。zhCN 行 `00 00 00 00 06 99 98 25`（ID 6、WowLocale 4、字体 615974）。ClientDisplayExpansion 改由 DB2 common_data 稀疏表按行 ID 覆盖：ID 6 → 6（军团），无覆盖的行用默认 11
- 12.1.7 的正确修法：直接改 common_data 里的值，**不动行 ID**。客户端会把 common_data 解析成运行时 map；只改原始 common_data 副本不够，必须同时匹配运行时 map 中的 key 6 项（值是展开版本；后跟 `0xFFFFFFFE` 哨兵，附近有 Locale 的 `(6,5)`、`(8,4)` 配置项），在登录界面选图前把值改成目标版本。v1.9 同时补原始副本和解析表
- v1.8 曾把行 ID 6 改成 1 绕过 common_data；行 ID 是 Locale 记录标识，改成另一条语言行可能影响依赖它的逻辑，v1.9 已放弃该做法
- 混乱模式：12.1.7 直接写运行时 map；切换后需重开游戏或重进登录界面才会刷新美术
- 代码段被 Warden 反作弊保护，只能改数据段（堆区可写）
- 首屏（启动瞬间）读取在 patch 可介入窗口之外，热启动可能仍是 6
