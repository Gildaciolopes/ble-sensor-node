#!/usr/bin/env bash
# Builds docs/media/ios-hil.gif from the screenshots that the hardware-in-the-loop UI tests keep
# in build/hil-ios.xcresult (run scripts/hil-ios.sh first). One frame per test step, real
# screenshots of the iPhone; nothing is staged or edited.
set -euo pipefail
cd "$(dirname "$0")/.."

RESULT="${RESULT:-build/hil-ios.xcresult}"
OUT="${OUT:-docs/media/ios-hil.gif}"
[ -d "$RESULT" ] || { echo "missing $RESULT: run scripts/hil-ios.sh first" >&2; exit 2; }

WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT
xcrun xcresulttool export attachments --path "$RESULT" --output-path "$WORK" >/dev/null

# Steps shown, in this order (matched against the BSN-HIL mark names).
python3 - "$WORK" <<'PY' > "$WORK/frames.txt"
import json, sys
work = sys.argv[1]
steps = [
    ("testConnectSendCommandAndDownloadLog", "IDLE", 1.5),
    ("testConnectSendCommandAndDownloadLog", "BSN-HIL READY", 2.0),
    ("testConnectSendCommandAndDownloadLog", "threshold", 2.2),
    ("testConnectSendCommandAndDownloadLog", "fan on refused", 2.5),
    ("testConnectSendCommandAndDownloadLog", "log Done", 2.2),
    ("testReconnectsAfterDeviceRestart", "link lost", 2.2),
    ("testReconnectsAfterDeviceRestart", "reconnected", 2.5),
]
shots = []
for test in json.load(open(f"{work}/manifest.json")):
    for a in test["attachments"]:
        shots.append((test["testIdentifier"], a.get("suggestedHumanReadableName", ""), a["exportedFileName"]))
last = None
for test, needle, secs in steps:
    match = [f for t, n, f in shots if test in t and needle in n]
    if not match:
        sys.exit(f"no screenshot for {test} / {needle}")
    last = f"{work}/{match[0]}"
    print(f"file '{last}'\nduration {secs}")
print(f"file '{last}'")  # concat demuxer: the last duration needs a trailing entry
PY

ffmpeg -v error -y -f concat -safe 0 -i "$WORK/frames.txt" \
  -vf "fps=10,scale=360:-1:flags=lanczos,split[a][b];[a]palettegen=max_colors=96[p];[b][p]paletteuse=dither=none" \
  -loop 0 "$OUT"
echo "wrote $OUT"
