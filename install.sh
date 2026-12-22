#!/bin/zsh
set -euo pipefail

SCRIPT_DIR="${0:A:h}"
LABEL="local.fantech-overcooked"
LEGACY_LABEL="local.shanwan-x360-wake"
BIN_DIR="$HOME/.local/bin"
BIN_PATH="$BIN_DIR/fantech-overcooked"
PLIST_DIR="$HOME/Library/LaunchAgents"
PLIST_PATH="$PLIST_DIR/$LABEL.plist"
LOG_DIR="$HOME/Library/Logs"
LOG_PATH="$LOG_DIR/fantech-overcooked.log"
UID_NUM="$(id -u)"

USE_STEAM_INPUT=0
DISABLE_NATIVE=0
FORCE_BUILD=0
SKIP_PATCH=0
OPEN_SETTINGS=0
CUSTOM_DLL=""

usage() {
  cat <<'EOF'
Usage: ./install.sh [options]

Options:
  --steam-input              Patch for Steam Input (Microsoft GamePad-1..4) instead of
                             direct SHANWAN HID (not recommended on macOS due to Steam
                             virtual GamePad-1/2 stuck D-pad & dropped stick bugs)
  --disable-native-profiles  Disable native profiles (only with --steam-input)
  --dll <path>               Custom path to Overcooked! 2 Assembly-CSharp.dll
  --skip-patch               Only install/start the SHANWAN controller wake LaunchAgent
  --build                    Recompile from source instead of using dist/fantech-overcooked
  --open-settings            Open macOS System Settings -> Input Monitoring when finished
  -h, --help                 Show this help
EOF
}

while [[ $# -gt 0 ]]; do
  case "$1" in
    --steam-input) USE_STEAM_INPUT=1; shift ;;
    --disable-native-profiles) DISABLE_NATIVE=1; shift ;;
    --dll) CUSTOM_DLL="${2:?missing path after --dll}"; shift 2 ;;
    --skip-patch) SKIP_PATCH=1; shift ;;
    --build) FORCE_BUILD=1; shift ;;
    --open-settings) OPEN_SETTINGS=1; shift ;;
    -h|--help) usage; exit 0 ;;
    *) echo "Unknown option: $1" >&2; usage >&2; exit 2 ;;
  esac
done

echo "==> Installing fantech_overcooked (macOS)"

# 1. Obtain binary: use prebuilt universal binary if available and valid, else compile.
PREBUILT="$SCRIPT_DIR/dist/fantech-overcooked"
if [[ $FORCE_BUILD -eq 1 || ! -x "$PREBUILT" ]] || ! "$PREBUILT" --help >/dev/null 2>&1; then
  if ! command -v clang >/dev/null 2>&1; then
    echo "Error: prebuilt binary unavailable and clang is not installed." >&2
    echo "Install Xcode Command Line Tools (xcode-select --install) or copy dist/fantech-overcooked." >&2
    exit 1
  fi
  echo "==> Building binary from source..."
  (cd "$SCRIPT_DIR" && make native)
fi

mkdir -p "$BIN_DIR" "$PLIST_DIR" "$LOG_DIR"
cp "$PREBUILT" "$BIN_PATH"
chmod 755 "$BIN_PATH"
# Clear quarantine attribute if transferred via AirDrop / browser download
xattr -d com.apple.quarantine "$BIN_PATH" 2>/dev/null || true

# 2. Remove legacy prototype LaunchAgent if present
if launchctl print "gui/$UID_NUM/$LEGACY_LABEL" >/dev/null 2>&1; then
  echo "==> Removing legacy LaunchAgent ($LEGACY_LABEL)..."
  launchctl bootout "gui/$UID_NUM/$LEGACY_LABEL" 2>/dev/null || true
fi
rm -f "$PLIST_DIR/$LEGACY_LABEL.plist" "$BIN_DIR/shanwan-x360-wake" "$LOG_DIR/shanwan-x360-wake.log"
rm -rf "$HOME/.local/share/shanwan-x360-wake"

# 3. Install & start LaunchAgent
cat > "$PLIST_PATH" <<EOF
<?xml version="1.0" encoding="UTF-8"?>
<!DOCTYPE plist PUBLIC "-//Apple//DTD PLIST 1.0//EN" "http://www.apple.com/DTDs/PropertyList-1.0.dtd">
<plist version="1.0">
<dict>
	<key>Label</key>
	<string>$LABEL</string>
	<key>ProgramArguments</key>
	<array>
		<string>$BIN_PATH</string>
		<string>daemon</string>
	</array>
	<key>RunAtLoad</key>
	<true/>
	<key>KeepAlive</key>
	<true/>
	<key>StandardOutPath</key>
	<string>$LOG_PATH</string>
	<key>StandardErrorPath</key>
	<string>$LOG_PATH</string>
</dict>
</plist>
EOF

plutil -lint "$PLIST_PATH" >/dev/null
launchctl bootout "gui/$UID_NUM/$LABEL" 2>/dev/null || true
# bootout returns before the old job is fully torn down; an immediate
# bootstrap can then fail with "Bootstrap failed: 5: Input/output error".
BOOTSTRAPPED=0
for _ in 1 2 3 4 5 6; do
  if launchctl bootstrap "gui/$UID_NUM" "$PLIST_PATH" 2>/dev/null; then
    BOOTSTRAPPED=1
    break
  fi
  sleep 0.5
done
if [[ $BOOTSTRAPPED -eq 0 ]]; then
  launchctl bootstrap "gui/$UID_NUM" "$PLIST_PATH"
fi
# launchd can leave a freshly bootstrapped RunAtLoad job pended
# (`launchctl print` shows "pended nondemand spawn = speculative", runs = 0)
# and never execute it. An explicit kickstart demand-starts the job.
for _ in 1 2 3 4 5 6 7 8 9 10; do
  launchctl print "gui/$UID_NUM/$LABEL" 2>/dev/null | grep -q 'state = running' && break
  launchctl kickstart "gui/$UID_NUM/$LABEL" 2>/dev/null || true
  sleep 0.2
done
if ! launchctl print "gui/$UID_NUM/$LABEL" 2>/dev/null | grep -q 'state = running'; then
  echo "Warning: wake daemon did not start; run: launchctl kickstart gui/$UID_NUM/$LABEL" >&2
fi

# 4. Patch Overcooked! 2 Assembly-CSharp.dll (if installed)
if [[ $SKIP_PATCH -eq 0 ]]; then
  echo ""
  echo "==> Patching Overcooked! 2 Assembly-CSharp.dll..."
  PATCH_ARGS=()
  [[ $USE_STEAM_INPUT -eq 1 ]] && PATCH_ARGS+=(--steam-input)
  [[ $DISABLE_NATIVE -eq 1 ]] && PATCH_ARGS+=(--disable-native-profiles)
  [[ -n "$CUSTOM_DLL" ]] && PATCH_ARGS+=(--dll "$CUSTOM_DLL")
  if ! "$BIN_PATH" patch-overcooked "${PATCH_ARGS[@]}"; then
    echo "Note: Overcooked! 2 was not patched (install Overcooked! 2 first, then re-run ./install.sh or:"
    echo "      $BIN_PATH patch-overcooked)"
  fi
fi

# 5. Print current status
echo ""
STATUS_ARGS=()
[[ -n "$CUSTOM_DLL" ]] && STATUS_ARGS+=(--dll "$CUSTOM_DLL")
"$BIN_PATH" status "${STATUS_ARGS[@]}"

# 6. Clear manual checklist for macOS & Steam UI settings
cat <<EOF

========================================================================
REQUIRED MANUAL STEPS (macOS & Steam)
========================================================================
macOS and Steam do not allow scripts to change privacy permissions or
Steam UI toggles automatically. Complete these steps once on this Mac:

1. Enable macOS Input Monitoring for Overcooked! 2 (REQUIRED):
   - Open: System Settings -> Privacy & Security -> Input Monitoring
   - Enable the toggle for "Overcooked2" (click '+' to add
     ~/Library/Application Support/Steam/steamapps/common/Overcooked! 2/Overcooked2.app
     if it is not listed yet).
   - Restart Overcooked! 2 after toggling it on.
   - Quick command to open that settings pane:
       open "x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"

2. Steam Input for Overcooked! 2 (Direct HID mode):
   - Overcooked! 2 now reads all connected Fantech Revolver GP12 controllers
     directly from macOS (bypassing Steam's buggy macOS virtual GamePad-1/2).
   - Recommended: in Steam Library -> right-click "Overcooked! 2" ->
     Properties -> Controller -> set Override to "Disable Steam Input"
     (or leave at default; Overcooked! 2 ignores GamePad-1/2 either way).

3. Connect your Fantech Revolver GP12 controller(s) in PC mode (LED 1+2):
   - All connected GP12 controllers (1, 2, 3, or 4) are woken automatically
     on login and whenever plugged in.
   - If a controller was already plugged in before install and does not
     respond, unplug and reconnect it once.
   - Check live status anytime: $BIN_PATH status

Daemon log: $LOG_PATH
========================================================================
EOF

if [[ $OPEN_SETTINGS -eq 1 ]]; then
  open "x-apple.systempreferences:com.apple.preference.security?Privacy_ListenEvent"
fi
