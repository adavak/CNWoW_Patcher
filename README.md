# CN-WoW Patcher CLI

国服《魔兽世界》客户端修复工具的无窗口版本：反和谐、暴力表现和正式服载入界面。C / Win32 单文件 exe，零依赖，只改内存。

> 作者：Adavak　来源：https://github.com/adavak/CNWoW_Patcher　再分发请保留本人信息和来源。

> 这是 `headless` 分支，只有 CLI（`CN-WoW Patcher CLI.exe`），无窗口/托盘/控制台/日志；GUI 版在 `master` 分支。

## 用法

运行 `CN-WoW Patcher CLI.exe`，在游戏启动前保持后台运行；无参数。

- 内置偏移数据库；客户端更新后自动扫描并写回 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher CLI.db`。
- 游戏/战网以管理员权限运行时，CLI 也必须以管理员身份运行。
- 默认开启正式服载入界面修复（仅正式服 + `textLocale=zhCN`）。
- 默认锁定暴力档位 2（zhCN/koKR 默认被钳到 1）；数据库缺 `violence_rva` 时自动扫描并写回。

## 时限

- 反和谐写入在启动后 20 秒内完成；除暴力外，对游戏进程的读写最长到进程启动后 2 分钟。
- exe 重启后只对已在运行的游戏做一次只读状态重探测。
- 暴力单独设置：初始写入 2 后每 5 秒等进世界那次钳回；补写成功后 30 秒再确认，仍为 2 就停止，不再操作。

## 偏移数据库

发版时 `CN-WoW Patcher CLI.db` 编译进 exe 作为内置默认；自动扫描的新偏移写到 `%LOCALAPPDATA%\CN-WoW Patcher\CN-WoW Patcher CLI.db`。手动覆盖的 db 放在 exe 同目录，比缓存新才生效。

二进制格式：24 字节头 + 192 字节定长记录 + CRC32，小端，零第三方依赖：

```text
header: magic[8]="CNWOWDB1", u32 version=1, u32 rec_size=192, u32 count, u32 crc32(records)
record: name[16], u32 uncensor_rva/svc_rva/region_rva/sig_rva/svc_value_off/violence_rva,
        u16 expan_pairs[2], u16 flags, char version[32], char sha256[64], ...
```

## 编译与测试

需要 [w64devkit](https://github.com/skeeto/w64devkit)：

```sh
windres -c 65001 src/cli.rc -O coff -o cli-resource.o
gcc -O2 -s -municode -mwindows -finput-charset=UTF-8 -o "CN-WoW Patcher CLI.exe" src/patcher.c cli-resource.o -lkernel32 -ladvapi32 -lbcrypt -lversion
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

正式服载入界面修复固定开启。`src/patcher.c` 是 CLI 单文件实现，`tests/selftest.c` 覆盖扫描/写入逻辑；headless 分支用 `cli-v*` tag 发布。

## 许可证

Apache License 2.0，见 [LICENSE](LICENSE) 和 [NOTICE](NOTICE)。

允许商用。再分发本软件或其衍生作品时，必须保留版权声明和 NOTICE 文件，附带许可证文本，并注明所做修改；删除作者署名属于违反许可证。
