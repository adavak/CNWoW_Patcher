# CN-WoW Patcher

中文客户端修复工具：反和谐 + 载入界面修复（ClientDisplayExpansion 6 → 11），C / Win32 原生实现，单文件 exe **~120 KB**，零依赖。

国服客户端被暴雪锁在 Legion（值 6）载入界面，其他语言都是当前版本（值 11）；12.1.7 起 overrideArchive 的旧改法（Config.wtf / SetCVar）也已失效。本工具通过内存 patch 同时处理两者。

**已适配客户端**：正式服 `12.1.7.71319`（`_retail_`）、无限服 `1.60.1.71309`（`_forever_`）。
**预留未适配**：经典旧世/永久 60（`_classic_era_`）、周年服（`_anniversary_`）、时光服（`_classic_titan_`）、熊猫人怀旧（`_classic_`）——进程为 `WowClassic.exe`。ini 里对应段填好 4 个 RVA 后自动启用；全 0 时识别到就跳过，不写任何内存，状态栏显示「该客户端尚未适配」。
所有偏移均按已适配版本核对，并集中在同目录的 `CN-WoW Patcher.ini` 里：客户端更新后改 ini 即可，无需重新编译。
反和谐按客户端 WTF 的 `SET portal` 判断区域：只有 `portal=CN` 才处理；美服/欧服等区域天然不和谐，直接跳过。
portal=CN 时还会校验注册代码签名，未适配的客户端版本（客户端更新后偏移变化）会被自动跳过，不写任何内存。

## 功能

- **反和谐**：启动时锁定 `overrideArchive` 默认值为 0，解除模型和谐
  - 正式服（`_retail_`）：`Wow.exe+0x8651C98`
  - 无限服（`_forever_`）：`Wow.exe+0x84A3608`
- **载入界面修复**：内存修改 Locale 记录，默认当前版本界面（12.0 至暗之夜）；按语言门控：仅当 WTF 的 `SET textLocale` 为 `zhCN` 时处理（外服客户端用简体同样生效），无限服与未适配的经典系不做
  - ≤12.1.5：位打包，byte3 = 0x40 + 值×2
  - 12.1.7+：直接修改 DB2 common_data（含运行时解析表）里的 `ClientDisplayExpansion` 6 → 11；行 ID 6、WowLocale 4 和 zhCN 字体全部保持原样
  - 启动后 2 分钟内持续扫描，直到运行时解析表（真正被 UI 读取的副本）出现并修正；窗口结束即完全放手
  - 只监视新启动的客户端，已处理的进程不再扫描、不再校验
- **战网检测**：未运行仅提示（可启动但只能看登录界面）
- **游戏路径自动侦测**：运行中进程 → 注册表（卸载表 InstallLocation / Blizzard 键）→ 安装目录同级扫描
- **托盘**：关闭窗口隐藏到右下角，右键菜单彻底退出
- **多进程 patch**（支持多开，每个进程独立处理）

## 反和谐

12.1.7 起，`overrideArchive` 的旧改法（Config.wtf / SetCVar / 控制台）全部失效：

- 客户端启动约 759ms 时，注册代码按 region==5 把 CVar 默认值字节（RVA `0x8651C98`）写成 1；
- StartupService 初始化随即读走该值存入服务对象，之后游戏只用这份拷贝，进游戏后再改 CVar 无效；
- 代码段（`sete bl`，RVA `0x313853`）在启动约 197ms 解密完成后受 SEC_NO_CHANGE 保护，无法直接 patch。

常驻监视 Wow.exe 启动，主写线程只在进程启动后的 2 分钟内盲写默认值字节（覆盖启动注册与登录时的重新注册），窗口结束即完全放手；按进程路径自动选择：正式服 `_retail_\Wow.exe+0x8651C98`，无限服 `_forever_\Wow.exe+0x84A3608`。
为避开微秒级的启动竞速，两个客户端都在启动窗口内把 region 全局持续压成 4：正式服 `0x5E5F014`，无限服 `0x5D34014`。注册代码按 region==5 判断，就会直接把默认值写成 0；服务对象创建后立即还原为 5。两边都不修改服务对象里的任何字段，改动面保持最小。
界面上无限服只做反和谐，载入界面修复仅作用于正式服（按进程路径 `_retail_` / `_forever_` 区分）。
无需改 Config.wtf，先运行 patcher，再从战网正常启动游戏即可；支持多开，每个进程独立处理。

## 偏移配置

`CN-WoW Patcher.ini` 与 exe / pyw 同目录，按客户端分 section：`[retail]`、`[forever]`，以及预留的 `[classic_era]`、`[anniversary]`、`[classic_titan]`、`[classic]`。每个段的键（均为相对 Wow.exe / WowClassic.exe 映像基址）：

| 键 | 含义 |
|----|------|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局（CN=5） |
| `sig_rva` | 注册代码 `sete bl`（0F 94 C3）版本签名 |

每个 `[retail]` / `[forever]` 段里还有以 `;` 开头的 `version` / `sha256` 注释行，只用于人工核对客户端版本，程序不读取。
客户端更新后，按新客户端修订 RVA（顺手更新这两行注释）并重启 patcher 即可；ini 缺失或值非法时使用内置默认值。`sig_rva` 处签名不匹配时自动跳过该客户端、不写任何内存。

## 自动抓取偏移

新客户端适配时，先把它启动到登录界面（`.text` 已解密），再运行仓库里的扫描脚本：

```sh
pip install pefile
python tools/scan_offsets.py "D:\...\_classic_era_\WowClassic.exe"           # 只输出，不改文件
python tools/scan_offsets.py "D:\...\_classic_era_\WowClassic.exe" --write   # 写入同目录的 CN-WoW Patcher.ini
```

识别依据：

- 在内存里找 `overrideArchive` 字符串，反向定位注册函数（`lea` 引用），再找 `sete bl` 和 `mov [rip+disp], bl`，得到 `sig_rva` / `uncensor_rva`
- `svc_rva` = `uncensor_rva - 0xB8`（同一 CVar 块布局，12.1.7 与 wowf 一致）
- `region_rva`：扫描返回值为 5（CN）的极小 getter，按直接调用次数排序；输出会列出全部候选

脚本只读游戏进程，`--write` 只改 ini。`region_rva` 选错会写坏内存：写入前先看候选列表（正式服实测正确 getter 的调用次数远高于其他候选），拿不准就不加 `--write`，手动核对。

## 使用

macOS 用户可以使用社区移植的 [vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)，感谢 vecelli12 的移植工作。

### C 版（推荐）

双击 `CN-WoW Patcher.exe` 启动（无需安装任何运行时）。启动后无需再操作，保持程序运行即可（关闭窗口会隐藏到托盘）。

之后直接从战网启动游戏，或点程序里的「进入游戏」（按钮通过 Battle.net 拉起客户端，保留登录会话），两种方式效果一致；状态区变绿并显示「已生效」即可。
「进入游戏」按钮支持右键：正式服/无限服始终在菜单里；经典旧世/周年服/时光服/熊猫人怀旧在 ini 里填好 4 个 RVA 后自动出现。选中后按钮文字随即切换，再左键点击启动对应客户端。路径均为自动侦测（运行中进程 → 注册表遍历 → 安装目录同级扫描，不依赖固定安装路径）；战网产品 ID 按 `wow` / `wowf` / `wow_classic_era` / `wow_anniversary` / `wow_classic_titan` / `wow_classic` 传入。

注意：支持多开，每个进程独立处理；前 10 秒 4 线程盲写默认值字节，之后主线程降到 50ms 周期写到进程启动满 2 分钟。两个客户端都靠 region 压制保证注册写 0。

### Python 版（参考）

环境要求：Python 3.8+（自带 tkinter），依赖 [pystray](https://pypi.org/project/pystray/)、[pillow](https://pypi.org/project/pillow/)：

```sh
pip install pystray pillow
```

运行（双击或命令行均可）：

```sh
pythonw "CN-WoW Patcher.pyw"
```

功能与 C 版一致：启动后无需操作，从战网或程序按钮启动效果一致。偏移配置同样读取脚本同目录的 `CN-WoW Patcher.ini`。

## 编译

需要 [w64devkit](https://github.com/skeeto/w64devkit)（免安装 MinGW）：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -mwindows
```

## 文件

- `src/patcher.c` — C 源码（Win32 GUI，约 1900 行）
- `CN-WoW Patcher.exe` — 编译产物（不在仓库，由 GitHub Actions 自动构建，从 Releases 下载）
- `CN-WoW Patcher.ini` — 偏移配置（与 exe 同目录，客户端更新后改这里）
- `tools/scan_offsets.py` — 新客户端偏移自动扫描（运行时读内存，需 `pefile`）
- `CN-WoW Patcher.pyw` — Python/tkinter 版本（参考，需要 Python 3 + pystray + pillow）

## 技术要点

- ≤12.1.5：Locale 表 WDC5 记录前缀 `64 62 96` + byte4==0x01 为 zhCN 记录；ClientDisplayExpansion 位打包在 byte3，值映射 byte3 = 0x40 + 值×2（0x4C=6 Legion，0x56=11 当前版本）
- 12.1.7+：Locale 行变为 8 字节（4 字节 `Name_lang` + 32 位打包 `ID | WowLocale<<6 | FontFileDataID<<10`）。zhCN 行 `00 00 00 00 06 99 98 25`（ID 6、WowLocale 4、字体 615974）。ClientDisplayExpansion 改由 DB2 common_data 稀疏表按行 ID 覆盖：ID 6 → 6（军团），无覆盖的行用默认 11
- 12.1.7 的正确修法：直接改 common_data 里的值，**不动行 ID**。客户端会把 common_data 解析成运行时 map；只改原始 common_data 副本不够，必须同时匹配运行时 map 中的 key 6 项（值是展开版本；后跟 `0xFFFFFFFE` 哨兵，附近有 Locale 的 `(6,5)`、`(8,4)` 配置项），在登录界面选图前把值改成目标版本。v1.9 同时补原始副本和解析表
- v1.8 曾把行 ID 6 改成 1 绕过 common_data；行 ID 是 Locale 记录标识，改成另一条语言行可能影响依赖它的逻辑，v1.9 已放弃该做法
- 混乱模式：12.1.7 直接写运行时 map；切换后需重开游戏或重进登录界面才会刷新美术
- 代码段被 Warden 反作弊保护，只能改数据段（堆区可写）
- 首屏（启动瞬间）读取在 patch 可介入窗口之外，热启动可能仍是 6
