# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复当前版本载入界面。C / Win32 单文件 exe，零依赖，只改内存。

> 作者：Adavak　来源：https://github.com/adavak/CNWoW_Patcher　再分发请保留本人信息和来源。

> **headless 分支**：提供无 GUI 的 `CN-WoW Patcher CLI.exe`，只保留常驻运行（含正式服载入界面修复，偏移数据库自动更新）；无窗口、无日志、无参数。配置为二进制数据库 `CN-WoW Patcher CLI.db`。这是 CLI 专用分支，无 GUI 代码；GUI 版本在 `master` 分支。

## CN-WoW Patcher CLI（headless 分支）

没有窗口、托盘、控制台和日志，做反和谐和正式服载入界面修复，适合被第三方启动器调用。

### 用法

```text
CN-WoW Patcher CLI.exe
```

- 后台常驻，无参数；数据库已内置在 exe 里，客户端更新后自动扫描并写回 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher CLI.db`。
- 要在游戏启动前运行；游戏已超过 20 秒写入窗口时只能读回状态。
- 游戏/战网以管理员权限运行时，CLI 也必须以管理员身份运行。
- 默认包含正式服载入界面修复（仅正式服 + `textLocale=zhCN`）。

### 偏移数据库

发版时 `CN-WoW Patcher CLI.db` 会编译进 exe 作为内置默认值；运行时自动扫描到的新偏移写到 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher CLI.db`，所以程序放在只读目录、中文目录或 Program Files 下都能自动更新。需要手动覆盖时，把 `CN-WoW Patcher CLI.db` 放在 exe 同目录；它比缓存新时才生效。

数据库格式是 24 字节头 + 192 字节定长记录 + CRC32，小端，零第三方依赖：

```text
header: magic[8]="CNWOWDB1", u32 version=1, u32 rec_size=192, u32 count, u32 crc32(records)
record: name[16], u32 uncensor_rva/svc_rva/region_rva/sig_rva/svc_value_off,
        u16 expan_pairs[2], u16 flags, char version[32], char sha256[64], ...
```

发布包不再携带 db 文件；客户端更新后运行模式会自动扫描并写回新的缓存 db。

### 编译

需要 [w64devkit](https://github.com/skeeto/w64devkit)。

```sh
windres -c 65001 src/cli.rc -O coff -o cli-resource.o
gcc -O2 -s -municode -mwindows -finput-charset=UTF-8 -o "CN-WoW Patcher CLI.exe" src/patcher.c cli-resource.o -lkernel32 -ladvapi32 -lbcrypt -lversion
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

正式服载入界面修复固定开启。

`src/patcher.c` 是 CLI 单文件实现，`tests/selftest.c` 覆盖扫描/写入逻辑；headless 分支用 `cli-v*` tag 发布 CLI 包。

## 原理

- **反和谐**：启动后前 10 秒满速、后 10 秒每 50ms 补写，把 `overrideArchive` 默认值持续写回 0，并把服务对象视图归零；经典系只改验证过的数值字段。不碰 region。
- **载入界面**：CLI 固定开启，仅正式服 + `textLocale=zhCN`。DB2 `ClientDisplayExpansion` 6 → 11；启动后私有堆优先、8 MB 分片队列、SSE2 同时找原始副本和描述符，t2 命中后补扫 1.5 秒。

## 许可证

Apache License 2.0，见 [LICENSE](LICENSE) 和 [NOTICE](NOTICE)。

允许商用。再分发本软件或其衍生作品时，必须保留版权声明和 NOTICE 文件，附带许可证文本，并注明所做修改；删除作者署名属于违反许可证。
