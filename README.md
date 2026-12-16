# CN-WoW Patcher

国服《魔兽世界》客户端修复工具：解除模型和谐、恢复暴力表现和当前版本载入界面。C / Win32 单文件 exe，零依赖，只改内存。

## 使用

**黑盒工坊、大脚已内置本软件功能，使用时不要重复开启；其集成的版本较旧，功能可能落后。**

**推荐 Mac 用户使用：[vecelli12/CNWoW-Patcher-Mac](https://github.com/vecelli12/CNWoW-Patcher-Mac)。**

运行 `CN-WoW Patcher.exe` 并保持后台运行，游戏从战网启动。

- **状态栏指示灯：绿色表示全部生效；橙色表示有部分未生效或需要处理（按状态栏文字提示操作）；灰色表示等待或检测中。**
- 支持全部国服客户端；首次运行自动扫描偏移，客户端更新后自动重扫。
- 本工具自身只运行一个实例；重复启动不会开新窗口，只会把已有窗口置于前台。
- 游戏以管理员权限运行时，本工具也必须以管理员身份运行，否则无法写入。
- 游戏可多开，本工具会同时处理所有客户端。
- 齿轮菜单或托盘右键菜单里的「开机自启动（托盘运行）」会写入当前用户注册表启动项（`HKCU\Software\Microsoft\Windows\CurrentVersion\Run` 下的 `CN-WoW Patcher` 值，内容为当前 exe 路径加 `--tray`）：不需要管理员权限，关闭时删除该值即完全还原；登录后以 `--tray` 静默驻留托盘、不弹窗，exe 移动或改名后下次启动会自动修正。游戏以管理员身份运行时，自动启动也需要提权，请在「任务计划程序」里以最高权限运行本程序。
- 检测到出生窗口抢不过时，会提示到设置开启进程内注入，由用户决定；左下角齿轮图标悬停显示「设置/反馈」，点击打开设置菜单；注入可能需给杀软加白名单。
- 同一菜单可开启「游戏正常运行 2 分钟后退出」：功能验证通过后开始计时，到点本程序自动退出（多开时关闭会影响游戏效果）。
- 鼠标移出窗口时，右下角的混乱模式开关（滑块+图标）会隐藏，移入后恢复显示；右键开关可选择固定资料片版本。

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
