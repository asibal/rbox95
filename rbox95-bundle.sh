#!/bin/sh
# Rebuild the effect packs + rbox95 app, bundle them, and install on a
# connected box. Safe to launch from any directory (e.g. ~): the script
# cds into the project itself, so the relative paths below resolve.
# Stops at the first failing step (set -e) so a failed build never
# installs a stale bundle.
set -eu

printf "THIS WILL CLEAR YOUR APP_DATA. ARE YOU SURE? [Y/N] "
if ! read -r answer; then
    echo ""
    echo "Aborted."
    exit 1
fi
case "$answer" in
    Y|y) ;;
    *)
        echo "Aborted."
        exit 1
        ;;
esac

LAB="/Applications/ResonaLab.app/Contents/MacOS/resona-lab"
PROJECT="/Users/asibal/Documents/Resona Lab/box3"

if [ ! -x "$LAB" ]; then
    echo "error: Resona Lab CLI not executable: $LAB" >&2
    exit 1
fi

cd "$PROJECT"

# 1. Rebuild the eight bundled effect packs (App-owned algorithms/) and the app
echo "==> 1/5 Rebuilding effect packs and app"
"$LAB" pack build algorithms/micro-gain
"$LAB" pack build algorithms/micro-eq
"$LAB" pack build algorithms/micro-delay
"$LAB" pack build algorithms/micro-reverb
"$LAB" pack build algorithms/micro-room
"$LAB" pack build algorithms/micro-chorus
"$LAB" pack build algorithms/micro-flanger
"$LAB" pack build algorithms/micro-tremolo
"$LAB" app build .

# 2. Create the bundle (packs first, app .rpk last)
echo "==> 2/5 Creating bundle"
"$LAB" app bundle \
  --algorithm algorithms/micro-gain/build/org-tonio-rbox95-fx-gain.rpk \
  --algorithm algorithms/micro-eq/build/org-tonio-rbox95-fx-eq.rpk \
  --algorithm algorithms/micro-delay/build/org-tonio-rbox95-fx-delay.rpk \
  --algorithm algorithms/micro-reverb/build/org-tonio-rbox95-fx-reverb.rpk \
  --algorithm algorithms/micro-room/build/org-tonio-rbox95-fx-room.rpk \
  --algorithm algorithms/micro-chorus/build/org-tonio-rbox95-fx-chorus.rpk \
  --algorithm algorithms/micro-flanger/build/org-tonio-rbox95-fx-flanger.rpk \
  --algorithm algorithms/micro-tremolo/build/org-tonio-rbox95-fx-tremolo.rpk \
  --out rbox95-bundle.bin \
  build/org-tonio-rbox95.rpk

# 3. Get the bundle's CRC32 (changes on every rebuild — use the new number)
echo "==> 3/5 Computing bundle CRC32"
CRC32=$(python3 -c "import zlib;print(zlib.crc32(open('rbox95-bundle.bin','rb').read())&0xffffffff)")
echo "CRC32: $CRC32"

# 4. Clear rbox95's app data, then install the bundle locally
echo "==> 4/5 Clearing app data and installing bundle"
"$LAB" app clear-data
"$LAB" app install-checked rbox95-bundle.bin --crc32 "$CRC32"

# 5. Verify (app running, empty chain = clean data)
echo "==> 5/5 Verifying"
"$LAB" app info
"$LAB" app effects

echo "Done."
