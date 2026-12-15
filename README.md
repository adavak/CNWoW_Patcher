# WoW Harmonizer

Use CN archive models on international World of Warcraft clients. C / Win32 single exe, no dependencies, memory-only.

## Usage

Run `WoW Harmonizer.exe` in the background; start the game from Battle.net.

- **Status light: green = everything applied; orange = something not applied or needs action (follow the status text); gray = waiting or checking.**
- Supports Retail, Classic Era / SoD, Anniversary, Classic and Forever. First run scans offsets; client updates rescan.
- Only one WoW Harmonizer runs at a time; relaunching brings the existing window forward.
- If the game runs elevated, run WoW Harmonizer as administrator too; otherwise it cannot write to the game process.
- Multiple game clients can run at once; WoW Harmonizer processes all of them.
- Hover the gear icon in the lower-left corner for the "Settings / Feedback" hint; left-click it to open the feedback menu.

## Build

Requires [w64devkit](https://github.com/skeeto/w64devkit):

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "WoW Harmonizer.exe" src/patcher.c resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

The release workflow runs the same self-test before packaging.

## License

Apache License 2.0, see [LICENSE](LICENSE) and [NOTICE](NOTICE).

Commercial use is permitted. Redistribution in source or binary form must keep the copyright notice and the NOTICE file, include a copy of the license, and state significant changes. Removing the author attribution is a license violation.
