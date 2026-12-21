# fantech_overcooked

macOS fix for using **Fantech Revolver GP12** (and other SHANWAN `045e:028e` Xbox 360 clone controllers — 1, 2, 3, or 4 at once) with **Steam** and **Overcooked! 2**.

Zero external dependencies on target Macs: ships a universal (`arm64` + `x86_64`) native binary built solely against macOS `IOKit`, `CoreFoundation`, and system `sqlite3` (no Homebrew, no `libusb`, no Python, no Xcode CLT required to install).

## What This Fixes

1. **SHANWAN Xbox 360 clone silence on macOS (`XboxGamepad.dext`):**
   In PC/X-Input mode (LED 1+2), Fantech Revolver GP12 controllers spoof Microsoft's wired Xbox 360 ID (`045e:028e`, Manufacturer `SHANWAN`). Apple's built-in `XboxGamepad.dext` driver attaches to them but never sends Windows XUSB's endpoint-0 control transfer (`0xC1, 0x01, 0x0100, 0x0000, 20`), so the controller appears connected in macOS/Steam while emitting zero button/stick reports.
   - `fantech-overcooked daemon` runs as a user LaunchAgent (`local.fantech-overcooked`), watches `IOUSBHostDevice` hotplug events via pure IOKit, verifies `USB Vendor Name == "SHANWAN"`, and wakes **every** connected SHANWAN controller automatically on login and plug-in.

2. **Overcooked! 2 (Unity / InControl) + macOS Steam virtual gamepad bugs:**
   - Overcooked! 2's InControl 1.5.12 library matches macOS controllers by exact product name and doesn't recognize `"SHANWAN Controller"`.
   - Routing through Steam Input's macOS virtual `GamePad-1`/`GamePad-2` (`IOHIDUserDevice`) triggers two macOS Steam bugs: dropped D-pad release packets (character keeps walking after release) and zeroed stick axes whenever one axis stays at full tilt while the other moves.
   - `fantech-overcooked patch-overcooked` backs up `Assembly-CSharp.dll` to `Assembly-CSharp.dll.bak`, maps `Xbox360MacProfile` directly to `"SHANWAN Controller"` (matching 1–4 connected GP12s straight from Apple's `XboxGamepad.dext`, just like a native Logitech controller), and patches `Xbox360MacProfile::.ctor` IL (`Scale = -1.0f` on Left/Right Stick Y) so Apple's raw `+Y = up` axis matches InControl's `-Y = up` convention. Logitech and all other profiles stay untouched.

## Quick Install (Including Transfer to Another Mac)

Clone or copy this folder to the Mac and run:

```bash
./install.sh
```

Useful flags:
- `./install.sh --open-settings` — also opens **System Settings → Privacy & Security → Input Monitoring** at the end.
- `./install.sh --build` — recompile `dist/fantech-overcooked` from source before installing.
- `./install.sh --steam-input` — legacy mode targeting Steam Input's `Microsoft GamePad-1..4` instead of direct HID.

Then complete the manual macOS permission step printed by the installer:
1. **System Settings → Privacy & Security → Input Monitoring**: enable **Overcooked2** (required so Unity can open `IOHIDManager`) and restart the game.
2. *(Optional / recommended)* In Steam Library → **Overcooked! 2 → Properties → Controller**, set Override to **Disable Steam Input** (Overcooked! 2 ignores Steam's virtual `GamePad-1`/`GamePad-2` either way).

## CLI Commands

After installation, `~/.local/bin/fantech-overcooked` is available directly:

```bash
~/.local/bin/fantech-overcooked status
~/.local/bin/fantech-overcooked wake
~/.local/bin/fantech-overcooked patch-overcooked [--steam-input] [--disable-native-profiles] [--restore] [--dll <path>]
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
