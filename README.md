# WoW Harmonizer

Use CN archive models on international World of Warcraft clients. C / Win32 single exe, no dependencies, memory-only.

## Usage

Run `WoW Harmonizer.exe` in the background; start the game from Battle.net.

- Supports Retail, Classic Era / SoD, Anniversary, Classic and Forever. First run scans offsets; client updates rescan.
- If the game runs elevated (launched as administrator through Battle.net or a launcher), run WoW Harmonizer as administrator too; otherwise it cannot write to the game process.
- Multiple game clients can run at once; only one WoW Harmonizer, relaunching brings the existing window forward.
- Signature and writable-section checks before writing; failures rescan the offsets.
- Status line shows the newest client's read-back result; log: `%LOCALAPPDATA%\WoW Harmonizer\wowharmonizer_pin.log`.

## How it works

- **Harmonize**: for 20 seconds after launch (10 seconds full-speed, then a 50 ms low-frequency tail), keep writing the `overrideArchive` default byte to 1 and normalize the service-object views to 1; Classic-family clients only get validated numeric fields. Region is never touched.
- **Safety**: the code section is Warden-protected, so only data is changed; targets are checked against writable PE sections. After the window, read back the default byte and value triple. If the read landed before the write, restart the game.

## Offsets

At release time `WoW Harmonizer.ini` is compiled into the exe as the built-in defaults; offsets found by auto-scan are written to `%LOCALAPPDATA%\WoW Harmonizer\WoW Harmonizer.ini`, so the program can live in a read-only, non-ASCII or Program Files folder and still update itself.

To override manually, put `WoW Harmonizer.ini` next to the exe; it is used only when newer than both the current exe and the cache (a leftover ini from a previous install is ignored). Both files use the same per-client sections:

| Key | Meaning |
|---|---|
| `uncensor_rva` | overrideArchive default byte |
| `svc_rva` | StartupService object pointer |
| `region_rva` | region global (diagnostic only; never written) |
| `sig_rva` | registration code `sete bl` (`0F 94 C3`) signature |
| `svc_value_off` | default-value field offset inside the service object (default `0x120`) |

`version` / `sha256` comments are for manual reference only; `.build.info` is read only while scanning, to fill them. A signature failure triggers a rescan. Manual scan: reach the login screen, then run `python tools/scan_offsets.py --write` (requires `pefile`); `region_rva` is diagnostic only.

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
