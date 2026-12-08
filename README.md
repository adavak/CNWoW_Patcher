# WoW Harmonizer

Use the CN (archive) models on international World of Warcraft clients. C / Win32 single exe, no dependencies, memory-only: it never modifies game files.

## Supported clients

Retail, Classic Era (Classic Era / Hardcore / Season of Discovery), Anniversary, Classic and Forever are supported. The first run automatically scans the running client and writes the offsets back to the ini; after a client update the tool rescans.

## Usage

Run `WoW Harmonizer.exe` and leave it in the background (closing the window hides it to the tray). Start the game from Battle.net; the tool only runs in the background. The "Open Battle.net" button just brings up the Battle.net app.

- The tool checks the registration code signature before touching a client and skips unknown versions automatically.
- Multiple clients can run at once; each process is handled independently.
- Only one instance can run at a time; launching it again brings the existing window forward.
- The status line shows the newest running client and its read-back result (harmonized / partial / unread); details go to `%TEMP%\wowharmonizer_pin.log`.

## How it works

The client writes the `overrideArchive` default according to the region at startup (1 on CN clients, 0 elsewhere), and StartupService reads it back immediately — within milliseconds, so changing it afterwards is too late. For the first 10 seconds after the process starts the tool keeps writing the default byte back to 1, so it is already 1 when it is read; the service object's string, float and integer views are normalized to 1 as well (the strings are only repointed to an existing "1" literal; shared contents are never modified). On Classic-family clients (Classic, Classic Era / SoD, Anniversary) the object layout differs: only the numeric value fields at the default-value offset are written; the retail float/integer/string views are skipped. Region is never touched.

The code section is Warden-protected, so only data can be changed. Before writing, the tool verifies that the target addresses are inside writable PE sections and rescans the offsets if they are not. After the window it reads the default byte and the value triple back and reports the result. If the client reads the default before the write lands, that session stays uncensored — restart the game.

## Offsets

`WoW Harmonizer.ini` lives next to the exe and is split into per-client sections. Each section has five keys:

| Key | Meaning |
|---|---|
| `uncensor_rva` | overrideArchive default byte |
| `svc_rva` | StartupService object pointer |
| `region_rva` | region global (diagnostic only; never written) |
| `sig_rva` | registration code `sete bl` (`0F 94 C3`) signature |
| `svc_value_off` | default-value field offset inside the service object (default `0x120`) |

The `version` / `sha256` comment lines are for manual reference only (the program does not read them). `.build.info` is read only while scanning, to fill those comment lines; the startup path never reads it. When the signature check fails after a client update, the tool automatically rescans the new offsets, writes them to the ini and asks you to restart the game — no rebuild needed. Missing or invalid values are treated as unconfigured and trigger an automatic scan on the next launch.

## Scanning

Start a new client to the login screen (its `.text` must be decrypted), then run:

```sh
pip install pefile
python tools/scan_offsets.py                 # auto-detect the running client, print only
python tools/scan_offsets.py --write         # auto-detect and write the ini
python tools/scan_offsets.py "X:\...\_retail_\Wow.exe" --write   # or pass the exe explicitly
```

Without arguments it detects a running `Wow.exe` / `WowClassic.exe`; with an explicit path, point it at the matching client directory.

The script only reads the process; `--write` only edits the ini. `region_rva` is diagnostic only and never used for writes; if no candidate is found the scanner writes 0.

## Build

Requires [w64devkit](https://github.com/skeeto/w64devkit):

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "WoW Harmonizer.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
gcc -O2 -mconsole -finput-charset=UTF-8 -o selftest.exe tests/selftest.c \
    -luser32 -lgdi32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion
./selftest.exe
```

The release workflow runs the same self-test before packaging; a failing test blocks the release.

## Files

- `src/patcher.c` — C source (Win32 GUI)
- `tests/selftest.c` — dependency-free self-test
- `.github/workflows/release.yml` — build, self-test, package and publish on tags
- `WoW Harmonizer.exe` — built by Actions, downloaded from Releases
- `WoW Harmonizer.ini` — offset config
- `tools/scan_offsets.py` — offset scanner (requires `pefile`)
