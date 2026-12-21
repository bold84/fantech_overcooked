#!/bin/zsh
set -euo pipefail

LABEL="local.fantech-overcooked"
BIN_PATH="$HOME/.local/bin/fantech-overcooked"
PLIST_PATH="$HOME/Library/LaunchAgents/$LABEL.plist"
LOG_PATH="$HOME/Library/Logs/fantech-overcooked.log"
UID_NUM="$(id -u)"

RESTORE_DLL=0
CUSTOM_DLL=""

while [[ $# -gt 0 ]]; do
  case "$1" in
    --restore-overcooked) RESTORE_DLL=1; shift ;;
    --dll) CUSTOM_DLL="${2:?missing path after --dll}"; shift 2 ;;
    -h|--help)
      echo "Usage: ./uninstall.sh [--restore-overcooked] [--dll <path>]"
      exit 0
      ;;
    *) echo "Unknown option: $1" >&2; exit 2 ;;
  esac
done

if [[ $RESTORE_DLL -eq 1 && -x "$BIN_PATH" ]]; then
  ARGS=(--restore)
  [[ -n "$CUSTOM_DLL" ]] && ARGS+=(--dll "$CUSTOM_DLL")
  "$BIN_PATH" patch-overcooked "${ARGS[@]}" || true
fi

echo "==> Stopping and removing LaunchAgent ($LABEL)..."
launchctl bootout "gui/$UID_NUM/$LABEL" 2>/dev/null || true
rm -f "$PLIST_PATH" "$BIN_PATH" "$LOG_PATH"
echo "Uninstalled $LABEL."
