# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复当前版本的载入界面。C / Win32 单文件 exe（约 120KB），零依赖，只改内存、不改游戏文件。

## 支持的客户端

国服全部客户端均支持。首次运行会自动扫描正在运行的客户端并写回偏移，无需手动配置；客户端更新后也会自动重扫。

## 使用

运行 `CN-WoW Patcher.exe` 并保持后台运行（关闭窗口隐藏到托盘），之后从战网正常启动游戏，或点「进入游戏」由程序拉起。两种方式效果一致；「进入游戏」（正式服 `WoW`、无限服 `WoWF`）通过战网的 `--exec` 启动，带登录会话，战网不可用时回退直接启动。经典系（时光/熊猫人/周年/经典旧世）共用 `WoWC` 家族 ID，战网侧不提供命令行直接启动——在 patcher 里选中经典系时按钮置灰（仍可右击切换客户端），点击会提示从战网启动（具体版本在战网启动器里选择）。

- 反和谐按客户端 WTF 的 `SET portal` 判断区域，只有 `portal=CN` 才处理；处理前校验注册代码签名，版本不匹配自动跳过。
- 「进入游戏」右键可切换客户端，路径自动侦测；支持多开，每个进程独立处理。
- Python 版（参考）：需要 Python 3.8+、`pystray`、`pillow`，运行 `pythonw "CN-WoW Patcher.pyw"`。反和谐机制与启动方式与 C 版一致；不含客户端更新后的偏移自动扫描（更新后需手动跑 `tools/scan_offsets.py --write`）。
- macOS 可用社区移植：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。

## 原理

**反和谐**：客户端启动时会按区域把 `overrideArchive` 的默认值设成 1，而且马上就被读走存起来，几毫秒内就固定了，事后再改已经来不及（改了模型反而会缺材质）。工具在进程启动后的 2 分钟里一直高频把默认值字节写回 0，让这个值从一开始就是 0；服务对象里的字符串和数值也跟着改成 0（字符串只是把指针指到游戏里现成的 "0"，不改共享内容）。登录时客户端会再设一次默认值，同样会被盖掉。全程不碰 region。

**载入界面**：仅正式服、且 WTF 的 `SET textLocale` 为 `zhCN` 时处理。12.1.7+ 修改 DB2 common_data 里的 `ClientDisplayExpansion` 6 → 11（同时补原始副本和运行时 map，不动行 ID）；≤12.1.5 修改 Locale 记录的位打包字段。启动后 2 分钟内持续扫描，运行时表出现并修正后放手；界面可切换固定版本或混乱模式。

代码段受 Warden 保护，只能改数据段；启动首屏的读取在 patch 窗口之外，热启动可能仍是旧界面。

## 偏移配置

`CN-WoW Patcher.ini` 与 exe / pyw 同目录，按客户端分 section。每个段 5 个键（相对 exe 映像基址）：

| 键 | 含义 |
|---|---|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局 |
| `sig_rva` | 注册代码 `sete bl`（`0F 94 C3`）签名 |
| `svc_value_off` | 服务对象内默认值字段偏移（默认 `0x120`） |

段内 `version` / `sha256` 注释仅供人工核对，程序不读取。客户端更新后签名校验失败会自动重扫新偏移并写回 ini（弹窗提示，重启游戏生效），无需重编译；缺失或非法值回落到内置默认。

## 扫描

新客户端先启动到登录界面（`.text` 已解密），再运行：

```sh
pip install pefile
python tools/scan_offsets.py                 # 自动识别运行中的客户端，只输出
python tools/scan_offsets.py --write         # 自动识别并写入 ini
python tools/scan_offsets.py "X:\...\_retail_\Wow.exe" --write   # 也可显式指定
```

不带参数时自动识别运行中的 `Wow.exe` / `WowClassic.exe`；显式指定时换成对应客户端目录即可。

脚本只读进程，`--write` 只改 ini；`region_rva` 选错会写坏内存，写入前先看候选列表。

## 编译

需要 [w64devkit](https://github.com/skeeto/w64devkit)：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
```

## 文件

- `src/patcher.c` — C 源码（Win32 GUI）
- `CN-WoW Patcher.exe` — Actions 构建，Releases 下载
- `CN-WoW Patcher.ini` — 偏移配置
- `tools/scan_offsets.py` — 偏移扫描（需 `pefile`）
- `CN-WoW Patcher.pyw` — Python/tkinter 参考实现
