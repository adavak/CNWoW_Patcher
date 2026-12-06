# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复当前版本的载入界面。C / Win32 单文件 exe（约 120KB），零依赖，只改内存、不改游戏文件。

## 已适配客户端

| 客户端 | 版本 | 目录 | 产品 ID |
|---|---|---|---|
| 正式服 | 12.1.7.71319 | `_retail_` | `wow` |
| 无限服 | 1.60.1.71309 | `_forever_` | `wowf` |
| 经典旧世 | 1.15.9.71313 | `_classic_era_` | `wow_classic_era` |
| 时光服 | 3.80.2.71312 | `_classic_titan_` | `wow_classic_titan` |

周年服、熊猫人怀旧（`WowClassic.exe`）预留未适配：在 `CN-WoW Patcher.ini` 对应段填好 4 个 RVA 后自动启用；全 0 时识别到直接跳过。

## 使用

运行 `CN-WoW Patcher.exe` 并保持后台运行（关闭窗口隐藏到托盘），之后从战网正常启动游戏，或点「进入游戏」由程序拉起。两种方式效果一致。

- 反和谐按客户端 WTF 的 `SET portal` 判断区域，只有 `portal=CN` 才处理；处理前校验注册代码签名，版本不匹配自动跳过。
- 「进入游戏」右键可切换客户端，路径自动侦测；支持多开，每个进程独立处理。
- Python 版（参考）：需要 Python 3.8+、`pystray`、`pillow`，运行 `pythonw "CN-WoW Patcher.pyw"`。
- macOS 可用社区移植：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。

## 原理

**反和谐**：客户端启动约 759ms 时，注册代码按 `region == 5` 把 `overrideArchive` 的 CVar 默认值写成 1，StartupService 随即读走并缓存。工具在进程启动后 2 分钟内持续写默认值字节（覆盖启动注册和登录时的重新注册）；同时在启动窗口内把 region 全局压成 `0`，让注册直接写 0，服务对象创建后还原 5。

**载入界面**：仅正式服、且 WTF 的 `SET textLocale` 为 `zhCN` 时处理。12.1.7+ 修改 DB2 common_data 里的 `ClientDisplayExpansion` 6 → 11（同时补原始副本和运行时 map，不动行 ID）；≤12.1.5 修改 Locale 记录的位打包字段。启动后 2 分钟内持续扫描，运行时表出现并修正后放手；界面可切换固定版本或混乱模式。

代码段受 Warden 保护，只能改数据段；启动首屏的读取在 patch 窗口之外，热启动可能仍是旧界面。

## 偏移配置

`CN-WoW Patcher.ini` 与 exe / pyw 同目录，按客户端分 section。每个段 4 个键（相对 exe 映像基址）：

| 键 | 含义 |
|---|---|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局 |
| `sig_rva` | 注册代码 `sete bl`（`0F 94 C3`）签名 |

段内 `version` / `sha256` 注释仅供人工核对，程序不读取。客户端更新后改 ini 即可，无需重编译；缺失或非法值回落到内置默认。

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
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -mwindows
```

## 文件

- `src/patcher.c` — C 源码（Win32 GUI）
- `CN-WoW Patcher.exe` — Actions 构建，Releases 下载
- `CN-WoW Patcher.ini` — 偏移配置
- `tools/scan_offsets.py` — 偏移扫描（需 `pefile`）
- `CN-WoW Patcher.pyw` — Python/tkinter 参考实现
