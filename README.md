# WoW Harmonizer

Use the CN (archive) models on international World of Warcraft clients. C / Win32 single exe, no dependencies, memory-only: it never modifies game files.

## Supported clients

Retail, Classic Era (Classic Era / Hardcore / Season of Discovery), Anniversary, Classic and Forever are supported. The first run automatically scans the running client and writes the offsets back to the ini; after a client update the tool rescans.

## Usage

Run `WoW Harmonizer.exe` and leave it in the background (closing the window hides it to the tray), then start the game normally through Battle.net, or click "Launch Game". Both paths work the same; "Launch Game" (Retail `WoW`, Forever `WoWF`) starts through the Battle.net `--exec` command, which carries the login session, and falls back to a direct launch when Battle.net is unavailable. The classic family (Classic / Anniversary / Classic Era) shares the `WoWC` family id, and Battle.net does not offer a command-line launch for it — when a classic client is selected the button is drawn disabled (right-click still switches clients) and clicking it shows a prompt to launch from Battle.net instead (choose the version in the Battle.net app).

- The tool checks the registration code signature before touching a client and skips unknown versions automatically.
- Right-click "Launch Game" to switch clients; paths are auto-detected. Multiple clients can run at once; each process is handled independently.
- Python reference (`WoW Harmonizer.pyw`): Python 3.8+, `pystray`, `pillow`; run `pythonw "WoW Harmonizer.pyw"`. Same pinning and launch behavior as the C version; no automatic offset scan (run `tools/scan_offsets.py --write` after a client update).

## How it works

The client writes the `overrideArchive` default according to the region at startup (1 on CN clients, 0 elsewhere), and StartupService reads it back immediately — within milliseconds, so changing it afterwards is too late. For the first 2 minutes after the process starts the tool keeps writing the default byte back to 1, so it is already 1 when it is read; the service object's string, float and integer views are normalized to 1 as well (the strings are only repointed to an existing "1" literal; shared contents are never modified). The client re-registers the default at login, and those writes are overridden too. Region is never touched.

The code section is Warden-protected, so only data can be changed. If the client reads the default before the write lands, that session stays uncensored — restart the game.

## Offsets

`WoW Harmonizer.ini` lives next to the exe / pyw and is split into per-client sections. Each section has five keys:

| Key | Meaning |
|---|---|
| `uncensor_rva` | overrideArchive default byte |
| `svc_rva` | StartupService object pointer |
| `region_rva` | region global |
| `sig_rva` | registration code `sete bl` (`0F 94 C3`) signature |
| `svc_value_off` | default-value field offset inside the service object (default `0x120`) |

The `version` / `sha256` comment lines are for manual reference only (the program does not read them). When the signature check fails after a client update, the tool automatically rescans the new offsets, writes them to the ini and asks you to restart the game — no rebuild needed. Missing or invalid values fall back to the built-in defaults.

## Scanning

Start a new client to the login screen (its `.text` must be decrypted), then run:

```sh
pip install pefile
python tools/scan_offsets.py                 # auto-detect the running client, print only
python tools/scan_offsets.py --write         # auto-detect and write the ini
python tools/scan_offsets.py "X:\...\_retail_\Wow.exe" --write   # or pass the exe explicitly
```

Without arguments it detects a running `Wow.exe` / `WowClassic.exe`; with an explicit path, point it at the matching client directory.

The script only reads the process; `--write` only edits the ini. A wrong `region_rva` can corrupt memory — check the candidate list before writing.

## Build

Requires [w64devkit](https://github.com/skeeto/w64devkit):

```sh
windres -c 65001 src/resource.rc -O coff -o resource.o
gcc -O2 -s -municode -finput-charset=UTF-8 -o "WoW Harmonizer.exe" src/patcher.c \
    resource.o -luser32 -lkernel32 -ladvapi32 -lshell32 -lcomctl32 -lole32 -loleaut32 -lwbemuuid -lbcrypt -lversion -mwindows
```

## Files

- `src/patcher.c` — C source (Win32 GUI)
- `WoW Harmonizer.exe` — built by Actions, downloaded from Releases
- `WoW Harmonizer.ini` — offset config
- `tools/scan_offsets.py` — offset scanner (requires `pefile`)
- `WoW Harmonizer.pyw` — Python/tkinter reference implementation
