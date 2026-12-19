# CN-WoW Patcher CLI

国服《魔兽世界》客户端修复工具的无窗口版本：解除模型和谐、恢复暴力表现和当前版本载入界面。C / Win32 单文件 exe，零依赖，只改内存。

> 作者：Adavak　来源：https://github.com/adavak/CNWoW_Patcher　再分发请保留本人信息和来源。

> 这是 `headless` 分支，只有 CLI（`CN-WoW Patcher CLI.exe`），无窗口/托盘/控制台/日志；GUI 版在 `master` 分支。

## 使用

~~**黑盒工坊、大脚已内置本软件功能，使用时不要重复开启；其集成的版本较旧，功能可能落后。**~~

**推荐 Mac 用户使用：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。**

运行 `CN-WoW Patcher CLI.exe`，在游戏启动前保持后台运行；无参数。

- 支持全部国服客户端；首次运行自动扫描偏移，客户端更新后自动重扫。
- CLI 自身不限制实例数；请只运行一个，重复启动会重复写入。
- 游戏以管理员权限运行时，CLI 也必须以管理员身份运行，否则无法写入。
- 游戏可多开，CLI 会同时处理所有客户端。

## 编译与测试

需要 [w64devkit](https://github.com/skeeto/w64devkit)：

```sh
windres -c 65001 src/cli.rc -O coff -o cli-resource.o
gcc -O2 -s -municode -mwindows -finput-charset=UTF-8 -o "CN-WoW Patcher CLI.exe" src/patcher.c cli-resource.o -lkernel32 -ladvapi32 -lbcrypt -lversion
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

发布工作流打包前会跑同一套自测；headless 分支用 `v*-cli` tag 发布。

## 许可证

Apache License 2.0，见 [LICENSE](LICENSE) 和 [NOTICE](NOTICE)。

允许商用。再分发本软件或其衍生作品时，必须保留版权声明和 NOTICE 文件，附带许可证文本，并注明所做修改；删除作者署名属于违反许可证。
