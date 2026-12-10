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

# 1. Rebuild the four effect packs and the app
echo "==> 1/5 Rebuilding effect packs and app"
"$LAB" pack build "/Users/asibal/Documents/Resona Lab/gain1"
"$LAB" pack build "/Users/asibal/Documents/Resona Lab/eq1"
"$LAB" pack build "/Users/asibal/Documents/Resona Lab/delay1"
"$LAB" pack build "/Users/asibal/Documents/Resona Lab/reverb_freeverb"
"$LAB" app build .

# 2. Create the bundle (packs first, app .rpk last)
echo "==> 2/5 Creating bundle"
"$LAB" app bundle \
  --algorithm ../gain1/build/org-tonio-gain.rpk \
  --algorithm ../eq1/build/org-tonio-eq.rpk \
  --algorithm ../delay1/build/org-tonio-delay.rpk \
  --algorithm ../reverb_freeverb/build/org-tonio-reverb.rpk \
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
