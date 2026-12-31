#!/bin/sh
# Download the microG Services (GmsCore) APK that microg/Android.mk installs.
# The file is 108 MB, above the 100 MB limit of a normal GitHub repository, so it is not
# stored here. It is the unmodified official release signed by the microG project
# (https://github.com/microg/GmsCore, Apache-2.0). The SHA-256 below is checked.
#
# Usage (from anywhere): device/msft/talkman/microg/fetch-microg.sh
set -eu

VERSION="v0.3.19.252432"
FILE="com.google.android.gms-252432038.apk"
SHA256="9538d04e2a9dec0d4bc6bf1fdc6f10fa1d538633b5c2bef828f4225ab3fe2390"
HERE="$(cd "$(dirname "$0")" && pwd)"
OUT="$HERE/prebuilt/GmsCore.apk"

mkdir -p "$HERE/prebuilt"
if [ -f "$OUT" ] && [ "$(sha256sum "$OUT" | cut -d' ' -f1)" = "$SHA256" ]; then
    echo "GmsCore.apk already present and correct."
    exit 0
fi
curl -fL --retry 3 -o "$OUT.part" \
    "https://github.com/microg/GmsCore/releases/download/$VERSION/$FILE"
GOT="$(sha256sum "$OUT.part" | cut -d' ' -f1)"
if [ "$GOT" != "$SHA256" ]; then
    rm -f "$OUT.part"
    echo "SHA-256 mismatch for $FILE (got $GOT)" >&2
    exit 1
fi
mv "$OUT.part" "$OUT"
echo "GmsCore.apk OK ($VERSION)."
