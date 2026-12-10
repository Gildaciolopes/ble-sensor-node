#!/usr/bin/env bash
# Hardware-in-the-loop test: BSNMonitor UI tests on a physical iPhone over real BLE against the
# macOS simulator (sim-macos) on this Mac. The iPhone must be paired, unlocked, in Developer Mode
# and near the Mac; ios-app/Config/Local.xcconfig must hold your DEVELOPMENT_TEAM.
#
#   scripts/hil-ios.sh                    # first connected iPhone, all HIL tests
#   IPHONE=<udid> SIM_APP=/path/BSNSimulator.app scripts/hil-ios.sh
#
# The reconnect test prints "BSN-HIL QUIT_MAC_APP" and "BSN-HIL RELAUNCH_MAC_APP"; this script
# quits and relaunches the Mac app when it sees them.
set -euo pipefail
cd "$(dirname "$0")/.."

IPHONE="${IPHONE:-$(xcrun xctrace list devices 2>/dev/null | grep -E '^iPhone' | grep -v Simulator | head -1 | grep -oE '\(([0-9A-F]{8}-[0-9A-F]{16}|[0-9a-f]{40})\)' | tr -d '()' || true)}"
[ -n "$IPHONE" ] || { echo "no connected iPhone found (set IPHONE=<udid>)" >&2; exit 2; }
[ -f ios-app/Config/Local.xcconfig ] || { echo "missing ios-app/Config/Local.xcconfig (see Local.xcconfig.example)" >&2; exit 2; }

if [ -z "${SIM_APP:-}" ]; then
  SIM_APP="$(ls -d "$HOME"/Library/Developer/Xcode/DerivedData/BSNSimulator-*/Build/Products/Debug/BSNSimulator.app 2>/dev/null | head -1 || true)"
fi
[ -d "${SIM_APP:-}" ] || { echo "BSNSimulator.app not found: run sim-macos once from Xcode or set SIM_APP" >&2; exit 2; }

quit_sim() { pkill -x BSNSimulator 2>/dev/null || true; }
launch_sim() { open -g "$SIM_APP"; }

if ! pgrep -x BSNSimulator >/dev/null; then
  echo "starting $SIM_APP"
  launch_sim
  sleep 3
fi

(cd ios-app && xcodegen generate --quiet)
LOG="build/hil-ios.log"
RESULT="build/hil-ios.xcresult"  # screenshots of every BSN-HIL step (see scripts/hil-gif.sh)
mkdir -p build
rm -rf "$RESULT"
echo "running HIL tests on iPhone $IPHONE (log: $LOG)"

set +e
xcodebuild test -project ios-app/BSNMonitor.xcodeproj -scheme BSNMonitor \
  -destination "id=$IPHONE" -derivedDataPath build/ios-device -resultBundlePath "$RESULT" \
  -allowProvisioningUpdates 2>&1 |
  tee "$LOG" | while IFS= read -r line; do
    case "$line" in
      *"BSN-HIL QUIT_MAC_APP"*) pgrep -x BSNSimulator >/dev/null && { echo ">> quitting sim-macos"; quit_sim; } ;;
      *"BSN-HIL RELAUNCH_MAC_APP"*) pgrep -x BSNSimulator >/dev/null || { echo ">> relaunching sim-macos"; launch_sim; } ;;
    esac
    case "$line" in
      *BSN-HIL* | *"Test Case"* | *"error:"* | *"** TEST"*) echo "$line" ;;
    esac
  done
status=${PIPESTATUS[0]}
set -e

pgrep -x BSNSimulator >/dev/null || launch_sim
exit "$status"
