# fantech_overcooked

macOS fix for using **Fantech Revolver GP12** (and other SHANWAN `045e:028e` Xbox 360 clone controllers — 1, 2, 3, or 4 at once) with **Steam** and **Overcooked! 2**.

Zero external dependencies on target Macs: ships a universal (`arm64` + `x86_64`) native binary built solely against macOS `IOKit`, `CoreFoundation`, and system `sqlite3` (no Homebrew, no `libusb`, no Python, no Xcode CLT required to install).

## What This Fixes

1. **SHANWAN Xbox 360 clone silence on macOS (`XboxGamepad.dext`):**
   In PC/X-Input mode (LED 1+2), Fantech Revolver GP12 controllers spoof Microsoft's wired Xbox 360 ID (`045e:028e`, Manufacturer `SHANWAN`). Apple's built-in `XboxGamepad.dext` driver attaches to them but never sends Windows XUSB's endpoint-0 control transfer (`0xC1, 0x01, 0x0100, 0x0000, 20`), so the controller appears connected in macOS/Steam while emitting zero button/stick reports.
   - `fantech-overcooked daemon` runs as a user LaunchAgent (`local.fantech-overcooked`), watches `IOUSBHostDevice` hotplug events via pure IOKit, verifies `USB Vendor Name == "SHANWAN"`, and wakes **every** connected SHANWAN controller automatically on login and plug-in.

2. **Overcooked! 2 (Unity / InControl) ignoring Steam Input on macOS:**
   Overcooked! 2's InControl 1.5.12 library matches macOS controllers by exact product name and doesn't know Steam Input's virtual names (`Microsoft GamePad-1` .. `Microsoft GamePad-4`).
   - `fantech-overcooked patch-overcooked` backs up `Assembly-CSharp.dll` to `Assembly-CSharp.dll.bak` and patches the 4 `Xbox360MacProfile` strings to `Microsoft GamePad-1` .. `Microsoft GamePad-4` (supporting up to 4 controllers, auto-detecting default and custom Steam library folders from `libraryfolders.vdf`).

## Quick Install (Including Transfer to Another Mac)

Clone or copy this folder to the Mac and run:

```bash
./install.sh
```

Useful flags:
- `./install.sh --open-settings` — also opens **System Settings → Privacy & Security → Input Monitoring** at the end.
- `./install.sh --disable-native-profiles` — disables Overcooked! 2's built-in native macOS controller profiles (use this if mixing a Logitech Dual Action with GP12s in co-op causes double inputs).
- `./install.sh --build` — recompile `dist/fantech-overcooked` from source before installing.

Then complete the two macOS / Steam UI steps printed by the installer:
1. **System Settings → Privacy & Security → Input Monitoring**: enable **Overcooked2** (and **Steam** if listed).
2. **Steam**: enable **Steam Input for Xbox controllers** (Settings → Controller) and set **Overcooked! 2 → Properties → Controller → Enable Steam Input**.

## CLI Commands

After installation, `~/.local/bin/fantech-overcooked` is available directly:

```bash
~/.local/bin/fantech-overcooked status
~/.local/bin/fantech-overcooked wake
~/.local/bin/fantech-overcooked patch-overcooked [--disable-native-profiles] [--restore] [--dll <path>]
```

## Rebuild Universal Binary

Requires Xcode Command Line Tools (`clang`):

```bash
make universal
```

## Uninstall

```bash
./uninstall.sh                       # removes LaunchAgent & binary
./uninstall.sh --restore-overcooked  # also restores Assembly-CSharp.dll from .bak
```
