# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复当前版本载入界面。C / Win32 单文件 exe，零依赖，只改内存。

## 使用

运行 `CN-WoW Patcher.exe` 并保持后台运行，游戏从战网启动。

- 支持全部国服客户端；首次运行自动扫描偏移，客户端更新后自动重扫。
- 游戏若以管理员权限运行（战网或启动器提权启动），本工具也需「以管理员身份运行」，否则无法写入游戏内存。
- 游戏可多开；CN-WoW Patcher 只能运行一个，重复启动会把已有窗口叫到前面。
- 反和谐只处理 `portal=CN`；写前校验签名和可写节，失败自动重扫。
- 状态栏显示最新启动客户端的回读结果（界面 / 默认值 / CVar），日志在 `%LOCALAPPDATA%\CN-WoW Patcher\cnwow_pin.log`。
- macOS 移植：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。

## 原理

- **反和谐**：启动后前 10 秒满速、后 10 秒每 50ms 补写，把 `overrideArchive` 默认值持续写回 0，并把服务对象视图归零；经典系只改验证过的数值字段。不碰 region。
- **载入界面**：仅正式服 + `textLocale=zhCN`。DB2 `ClientDisplayExpansion` 6 → 11；启动后私有堆优先、8 MB 分片队列、SSE2 同时找原始副本和描述符，t2 命中后补扫 1.5 秒。

## 偏移配置

发版时 `CN-WoW Patcher.ini` 会编译进 exe 作为内置默认值；运行时自动扫描到的新偏移写到 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher.ini`，所以程序放在只读目录、中文目录或 Program Files 下都能自动更新偏移。

需要手动覆盖时，把 `CN-WoW Patcher.ini` 放在 exe 同目录；它必须比当前 exe 和缓存都新才生效（升级后忘删的旧 ini 会被忽略）。两份文件都按客户端分段：

| 键 | 含义 |
|---|---|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局（仅诊断，不参与写入） |
| `sig_rva` | 注册代码 `sete bl`（`0F 94 C3`）签名 |
| `svc_value_off` | 服务对象默认值字段偏移（默认 `0x120`） |

`version` / `sha256` 注释仅供人工核对；`.build.info` 只在扫描后写注释时读。更新检测靠签名和地址守卫，失败自动重扫。扫描前缀在 `[retail] expan_pairs`。手动扫描：先到登录界面，再运行 `python tools/scan_offsets.py --write`（需 `pefile`）；`region_rva` 仅诊断。

## 编译与测试

需要 [w64devkit](https://github.com/skeeto/w64devkit)：

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "CN-WoW Patcher.exe" src/patcher.c resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

发布工作流打包前会跑同一套自测。

## 许可证

Apache License 2.0，见 [LICENSE](LICENSE) 和 [NOTICE](NOTICE)。

允许商用。再分发本软件或其衍生作品时，必须保留版权声明和 NOTICE 文件，附带许可证文本，并注明所做修改；删除作者署名属于违反许可证。
