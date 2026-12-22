#!/bin/sh
# Host test of the Lumia colour code in display/patches and of the display
# options. Needs a JDK and python3. It does not build the framework.
set -e
here=$(cd "$(dirname "$0")" && pwd)
root=$here/../../..
tmp=$(mktemp -d)
trap 'rm -rf "$tmp"' EXIT
python3 "$here/check_wiring.py"
mkdir "$tmp/src" "$tmp/out"
python3 "$here/extract.py" "$root/display/patches/frameworks/base" "$tmp/src"
javac -d "$tmp/out" $(find "$here/stubs" -name '*.java') "$here/ColorTest.java" "$tmp/src"/*.java
LC_ALL=C java -cp "$tmp/out" com.android.server.display.color.ColorTest "$tmp/calibration.bin"
