# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复当前版本的载入界面。C / Win32 单文件 exe，零依赖，只改内存、不改游戏文件。

## 支持的客户端

国服全部客户端均支持。首次运行会自动扫描正在运行的客户端并写回偏移，无需手动配置；客户端更新后也会自动重扫。

## 使用

运行 `CN-WoW Patcher.exe` 并保持后台运行（关闭窗口隐藏到托盘），游戏一律从战网正常启动；本程序只负责在后台处理。界面上的「打开战网」按钮仅用于拉起战网启动器。

- 反和谐按客户端 WTF 的 `SET portal` 判断区域，只有 `portal=CN` 才处理；处理前校验注册代码签名，签名或数据偏移不对会自动重扫，重扫失败才跳过。
- 支持多开，每个进程独立处理。
- 同一时间只能运行一个实例；重复启动会把已有窗口叫到前面。
- 状态栏只显示最新启动客户端的回读结果（界面 / 默认值 / CVar），区分「已验证 / 部分验证 / 写入失败 / 未读回」；细节在 `%TEMP%\cnwow_pin.log`。
- macOS 可用社区移植：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。

## 原理

**反和谐**：客户端启动时会按区域把 `overrideArchive` 的默认值设成 1，而且马上就被读走存起来，几毫秒内就固定了，事后再改已经来不及（改了模型反而会缺材质）。工具在进程启动后的前 10 秒里一直满速把默认值字节写回 0，让这个值从一开始就是 0；服务对象里的字符串和数值也跟着改成 0（字符串只是把指针指到游戏里现成的 "0"，不改共享内容）；经典系布局不同，只改扫描验证过的数值字段，避免动到指针。全程不碰 region。写前会确认目标在可写数据节；10 秒结束后回读默认值字节和服务对象三元组，状态栏显示最终结果。

**载入界面**：仅正式服、且 WTF 的 `SET textLocale` 为 `zhCN` 时处理。修改 DB2 common_data 里的 `ClientDisplayExpansion` 6 → 11（同时补原始副本和运行时 map，不动行 ID）。只在进程启动后的前 10 秒扫描：全量扫描在客户端之间轮转，按 8 MB 片段分给 8 个线程取任务，优先私有堆；扫描用 SSE2 单遍同时找原始副本和 0.75f 描述符，两条路径都能定位运行时表。一旦发现原始副本，就在它附近的堆区高频复查，赶在载入界面生成前改到运行时表。10 秒后完全放手。界面可切换固定版本或混乱模式。客户端解析 DB2 太晚（多开时可能拖到进世界前后）就来不及，本次载入界面保持原样。

## 偏移配置

`CN-WoW Patcher.ini` 与 exe 同目录，按客户端分 section。每个段 5 个键：

| 键 | 含义 |
|---|---|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局（仅日志诊断，不参与写入） |
| `sig_rva` | 注册代码 `sete bl`（`0F 94 C3`）签名 |
| `svc_value_off` | 服务对象内默认值字段偏移（默认 `0x120`） |

段内 `version` / `sha256` 注释仅供人工核对，程序不读取。客户端更新检测完全依赖注册代码签名和地址守卫，失败会自动重扫并写回 ini（弹窗提示，重启游戏生效），无需重编译；缺失或非法值按未配置处理，首次运行会自动扫描。

## 扫描

新客户端先启动到登录界面（`.text` 已解密），再运行：

```sh
pip install pefile
python tools/scan_offsets.py                 # 自动识别运行中的客户端，只输出
python tools/scan_offsets.py --write         # 自动识别并写入 ini
python tools/scan_offsets.py "X:\...\_retail_\Wow.exe" --write   # 也可显式指定
```

不带参数时自动识别运行中的 `Wow.exe` / `WowClassic.exe`；显式指定时换成对应客户端目录即可。

脚本只读进程，`--write` 只改 ini；`region_rva` 仅用于诊断，不参与写入，找不到候选时会写 0。

## 编译与测试

需要 [w64devkit](https://github.com/skeeto/w64devkit)：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c \
    -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

`tests/selftest.c` 覆盖 WTF 解析、t2/t3 表识别、描述符写入、可写节判断，以及扫描后写 ini 注释用的 `.build.info` 产品行解析（启动流程不读 `.build.info`）；发布工作流在打包前会先跑同一套自测，测试失败不会发 Release。

## 文件

- `src/patcher.c` — C 源码（Win32 GUI）
- `tests/selftest.c` — 无游戏进程依赖的自测
- `.github/workflows/release.yml` — 打 tag 时构建、自测、打包并发布
- `CN-WoW Patcher.exe` — Actions 构建，Releases 下载
- `CN-WoW Patcher.ini` — 偏移配置
- `tools/scan_offsets.py` — 偏移扫描（需 `pefile`）
