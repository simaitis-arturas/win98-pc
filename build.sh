#!/bin/sh
# Build every driver and package, run the host tests, and lay out the
# release in dist/ - what goes on the USB stick:
#
#   dist/WIN98PC/SETUP.EXE   the setup: every driver and program is a
#                               check box in its Select Components page.
#                               It installs from the two folders below.
#   dist/WIN98PC/Programs/       one folder per program, with its DLL / VxD
#   dist/WIN98PC/Drivers/        one folder per device: driver and INF
#   dist/WIN98PC/README.TXT
#
# and the same as one archive: release/win98pc-<version>.zip
#
# Intermediate files go to build/.
#
# Needs: clang, python3, perl, openssl, zip,
#        i686-w64-mingw32-gcc (brew install mingw-w64).
set -eu
root=$(cd "$(dirname "$0")" && pwd)
version=$(cat "$root/VERSION")
b=$root/build
dist=$root/dist
for t in clang python3 perl openssl zip i686-w64-mingw32-gcc; do
    command -v "$t" >/dev/null 2>&1 || { echo "missing tool: $t" >&2; exit 1; }
done
rm -rf "$b" "$dist"
mkdir -p "$b/sys"
crlf() { perl -pe 's/\r?\n/\r\n/' "$1" > "$2"; }

# machines/<model>/: everything one computer model gets, one folder per driver
# set: the drivers kept here (audio-hda, display-velocity9x, system-inf),
# and one for each sister repository (win98-net, win98-card, win98-cam, win98-laptop) with
# what it builds, grouped into drivers/ and programs/ as on the stick; its
# SOURCE.TXT names the commit (update.sh refreshes them, and checks them
# against their source)
# MACHINE picks the model; the VAIO VPCW11S1E is the only one so far.
machine=${MACHINE:-sony-vaio-vpcw11s1e}
L=$root/machines/$machine
[ -d "$L" ] || { echo "no machines/$machine" >&2; exit 1; }
D=$L
NET=$L/win98-net
CARD=$L/win98-card
CAM=$L/win98-cam
LAP=$L/win98-laptop
for f in "$NET/SOURCE.TXT" "$CARD/SOURCE.TXT" "$CAM/SOURCE.TXT" "$LAP/SOURCE.TXT"; do
    echo "== $(sed -n 's/^Built from //p;s/^Commit: //p' "$f" | tr -d '\r' | tr '\n' ' ')"
done

echo "== System"
s=$b/sys
crlf "$D/system-inf/SYSNUL98.INF" "$s/SYSNUL98.INF"
crlf "$D/system-inf/VAIOLCD.INF" "$s/VAIOLCD.INF"

S=$dist/WIN98PC
R=$S/Drivers
G=$S/Programs
mkdir -p "$G" "$R/System-Devices" "$R/Ricoh-SD" "$R/Webcam" "$R/Memory-Stick" \
         "$R/Ethernet" "$R/Wi-Fi-Atheros-AR9285" "$R/Bluetooth" "$R/Audio-HDA" "$R/Display-Velocity9x"
"$root/setup/build.sh" "$S"
# one folder per program, with the DLL and VxD it uses
mkdir -p "$G/Network-Tray" "$G/BtTray" "$G/Camera" "$G/Laptop-Manager" "$G/FnKeys"
cp "$NET/programs/network-tray/NETTRAY.EXE" "$NET/programs/network-tray/W98WIFI.VXD" "$G/Network-Tray/"
cp "$NET/programs/bttray/BTTRAY.EXE" "$G/BtTray/"
cp "$CAM/programs/camera/CAMERA.EXE" "$G/Camera/"
cp "$LAP/programs/laptop-manager/LAPMGR.EXE" "$LAP/programs/laptop-manager/W98CPU.VXD" "$G/Laptop-Manager/"
cp "$LAP/programs/fnkeys/FNKEYS.EXE" "$LAP/programs/fnkeys/FNHOOK.DLL" "$LAP/programs/fnkeys/W98KEYS.VXD" "$G/FnKeys/"
cp "$s/SYSNUL98.INF" "$s/VAIOLCD.INF" "$R/System-Devices/"
cp "$CARD/drivers/sd-card/RICOHSD.MPD" "$CARD/drivers/sd-card/RICOHSD.INF" "$R/Ricoh-SD/"
cp "$CARD/drivers/memory-stick/RICOHMS.MPD" "$CARD/drivers/memory-stick/RICOHMS.INF" "$R/Memory-Stick/"
cp "$CAM/drivers/webcam/W98CAM.SYS" "$CAM/drivers/webcam/W98CAM.INF" "$CAM/drivers/webcam/README.TXT" "$R/Webcam/"
# the two network drivers, each with its viewer: a program that shows how the
# driver's start went (Setup does not install the viewers)
cp "$NET/drivers/ethernet/W98ALC.SYS" "$NET/drivers/ethernet/W98ALC.INF" "$NET/drivers/ethernet/ALCLOOK.EXE" "$R/Ethernet/"
# WDMHDA by Andrew Hoffman (MIT), unchanged: see machines/<model>/audio-hda/README.md
hda=$D/audio-hda/vendor/WDMHDA-0.26
cp "$hda/HDA.sys" "$R/Audio-HDA/HDA.SYS"
cp "$hda/HDA.inf" "$R/Audio-HDA/HDA.INF"
crlf "$hda/LICENSE" "$R/Audio-HDA/LICENSE.TXT"
# Velocity9x by Michael Dale (GPL 3), the release's files unchanged: see
# machines/<model>/display-velocity9x/README.md
v9x=$D/display-velocity9x
cp "$v9x"/vendor/velocity9x-1.2.0-intel-gma/* "$R/Display-Velocity9x/"
mv "$R/Display-Velocity9x/LICENSE" "$R/Display-Velocity9x/LICENSE.TXT"
crlf "$v9x/SOURCE.TXT" "$R/Display-Velocity9x/SOURCE.TXT"
cp "$NET/drivers/wifi/W98ATH.SYS" "$NET/drivers/wifi/W98ATH.INF" "$NET/drivers/wifi/ATHLOOK.EXE" "$R/Wi-Fi-Atheros-AR9285/"
cp "$NET/drivers/bluetooth/W98BT.SYS" "$NET/drivers/bluetooth/W98BT.INF" "$R/Bluetooth/"
crlf "$root/setup/README.TXT" "$S/README.TXT"
crlf "$root/LICENSE" "$S/LICENSE.TXT"

echo "== Archive"
mkdir -p "$root/release"
zipf=$root/release/win98pc-$version.zip
rm -f "$zipf"
# The same commit gives the same archives, byte for byte: every file gets the
# commit's time (SOURCE_DATE_EPOCH overrides it) and goes in in sorted order.
stamp=${SOURCE_DATE_EPOCH:-$(git -C "$root" log -1 --format=%ct 2>/dev/null || echo 946684800)}
find "$dist" -name .DS_Store -delete
python3 -c 'import os, sys
t = int(sys.argv[2])
for d, dirs, files in os.walk(sys.argv[1]):
    for n in dirs + files:
        os.utime(os.path.join(d, n), (t, t))' "$dist" "$stamp"
pack() { (cd "$dist" && find "$2" | LC_ALL=C sort | TZ=UTC zip -q -X "$1" -@); }
pack "$zipf" WIN98PC
echo "done: $dist"
(cd "$dist" && find . -type f | sort | xargs ls -l)
ls -l "$zipf"
