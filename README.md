# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复暴力表现和当前版本载入界面。C / Win32 单文件 exe，零依赖，只改内存。

## 使用

运行 `CN-WoW Patcher.exe` 并保持后台运行，游戏从战网启动。

- 支持全部国服客户端；首次运行自动扫描偏移，客户端更新后自动重扫。
- 游戏以管理员权限运行时，本工具也必须以管理员身份运行，否则无法写入。
- 游戏可多开；本工具只允许一个实例，重复启动会把已有窗口叫到前面。
- 慢机器检测到出生窗口抢不过时，会自动开启进程内注入（INI `inject=1`）；左下角齿轮图标悬停显示「设置/反馈」，点击打开设置菜单；注入可能需给杀软加白名单。
- 同一菜单可开启「游戏正常运行 2 分钟后退出」：游戏功能验证通过后计时 120 秒，到点本程序自动退出（多开时可能无效）。
- 鼠标移出窗口时，右下角的混乱模式开关（滑块+图标）会隐藏，移入后恢复显示。
- 状态栏显示最新客户端的回读结果；日志在 `%LOCALAPPDATA%\CN-WoW Patcher\cnwow_pin.log`。
- macOS 移植：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。

## 原理

- **反和谐**：只处理 `portal=CN`；启动后前 10 秒满速、后 10 秒每 50ms 补写 `overrideArchive` 默认值和服务对象视图；经典系只改验证过的数值字段；不碰 region。慢机器用进程内注入在服务对象出生瞬间写 0。
- **暴力**：运行时 `violenceLevel` 档位写 2（zhCN/koKR 会钳回 1）。初始写入后每 5 秒等进世界那次钳回；补写成功后 30 秒再确认，仍为 2 就停止，不再操作。
- **载入界面**：仅正式服 + `textLocale=zhCN`；DB2 `ClientDisplayExpansion` 6 → 11。
- **时限**：除暴力外，对游戏进程的读写最长到进程启动后 2 分钟；exe 重启后只对已在运行的游戏做一次只读状态重探测。

## 偏移配置

发版时 `CN-WoW Patcher.ini` 编译进 exe 作为内置默认值；自动扫描到的新偏移写到 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher.ini`，程序放在只读、中文或 Program Files 目录也能自更新。

手动覆盖时把 ini 放到 exe 同目录，必须比当前 exe 和缓存都新才生效。两份文件都按客户端分段：

| 键 | 含义 |
|---|---|
| `uncensor_rva` | overrideArchive 默认值字节 |
| `svc_rva` | StartupService 服务对象指针 |
| `region_rva` | region 全局（仅诊断，不参与写入） |
| `sig_rva` | 注册代码 `sete bl`（`0F 94 C3`）签名 |
| `svc_value_off` | 服务对象默认值字段偏移（默认 `0x120`） |
| `violence_rva` | `violenceLevel` 运行时档位（2 = 国际服正常档）；缺失时启动扫描并写回 |

`version` / `sha256` 记录当前适配的客户端构建；sig 校验通过即直接引用，不重算 Wow.exe 哈希。更新检测靠签名和地址守卫，失败自动重扫。扫描前缀在 `[retail] expan_pairs`。手动扫描：先到登录界面，再运行 `python tools/scan_offsets.py --write`（需 `pefile`）。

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
