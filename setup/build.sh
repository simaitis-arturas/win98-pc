#!/bin/sh
# Build VAIOSETUP.EXE: the setup wizard. It installs the drivers and programs
# from the Programs and Drivers folders next to it, and runs the host tests.
#   src/vaiosetup.c   the wizard, the programs and their registry records
#   src/drvplan.c     which drivers this computer still needs (host-tested)
#   src/drvinst.c     installs them
#   src/wifi.c        the Wi-Fi card's IRQ
#   src/bt.c          Bluetooth driver
# The list of devices comes from the device scan in src/scan.c.
# Usage: build.sh OUT_DIR
# Needs i686-w64-mingw32-gcc / windres, clang.
set -eu
here=$(cd "$(dirname "$0")" && pwd)
top=$(cd "$here/.." && pwd)
# the network drivers' INFs, from the computer model it is built for
net=$top/machines/${MACHINE:-sony-vaio-vpcw11s1e}/win98-net/drivers
out=$(cd "$1" && pwd)
work=$(mktemp -d)
trap 'rm -rf "$work"' EXIT

# Only the icon is inside VAIOSETUP.EXE; everything it installs is read from
# the Programs and Drivers folders next to it (src_files[] in src/vaiosetup.c).
printf '1 ICON "%s"\n' "$here/vaiosetup.ico" > "$work/vaiosetup.rc"
i686-w64-mingw32-windres "$work/vaiosetup.rc" -O coff -o "$work/vaiosetup_res.o"
CC=i686-w64-mingw32-gcc
s=$here/src
# the device scan's classification and text report
clang -O1 -Wall -Wextra -I"$s" -o "$work/test_scan" "$here/tests/test_scan.c" "$s/devinfo.c" "$s/report.c"
"$work/test_scan"
clang -O1 -Wall -Wextra -I"$s" -I"$here/src" -o "$work/test_drvplan" \
      "$here/tests/test_drvplan.c" "$here/src/drvplan.c" "$s/devinfo.c" "$s/report.c"
# with the two network drivers' INFs as the release ships them
"$work/test_drvplan" "$net/wifi/W98ATH.INF" "$net/ethernet/W98ALC.INF"
# drvinst.c and wifi.c themselves, on a registry and a disk in memory
# (tests/fakewin.c behind tests/win32/windows.h): what an install and an
# uninstall write and remove for the two network adapters
clang -O1 -Wall -Wextra -Wno-unused-parameter -Wno-missing-field-initializers -DVERSION="\"$(cat "$top/VERSION")\"" \
      -I"$here/tests/win32" -I"$here/tests" -I"$s" -I"$here/src" -o "$work/test_drvinst" \
      "$here/tests/test_drvinst.c" "$here/tests/fakewin.c" "$here/src/drvinst.c" "$here/src/wifi.c" \
      "$here/src/drvplan.c" "$s/devinfo.c" "$s/report.c"
"$work/test_drvinst" "$net/wifi/W98ATH.INF" "$net/ethernet/W98ALC.INF"
CFLAGS="-Os -march=i586 -mno-sse -mno-mmx -fno-stack-protector -fno-asynchronous-unwind-tables
        -mno-stack-arg-probe -fno-builtin -Wall -Wextra -Wno-unused-parameter -Wno-cast-function-type
        -Wno-missing-field-initializers -DWINVER=0x0400 -D_WIN32_WINNT=0x0400 -D_WIN32_IE=0x0400
        -DRT_GUI -DVERSION=\"$(cat "$top/VERSION")\" -I$s"
LDFLAGS="-nostdlib -mwindows -Wl,--subsystem,windows:4.0 -Wl,--major-os-version,4
         -Wl,--minor-os-version,0 -Wl,--disable-dynamicbase -Wl,--disable-nxcompat -Wl,--no-insert-timestamp -Wl,--strip-all
         -e _WinMainCRTStartup"
# shellcheck disable=SC2086
$CC $CFLAGS -I$here/src -o "$out/VAIOSETUP.EXE" "$here/src/vaiosetup.c" "$here/src/wifi.c" "$here/src/bt.c" "$here/src/drvplan.c" "$here/src/drvinst.c" \
    "$s/scan.c" "$s/devinfo.c" "$s/report.c" "$here/src/rt.c" "$work/vaiosetup_res.o" \
    $LDFLAGS -lcomctl32 -lavicap32 -lole32 -loleaut32 -lshell32 -ladvapi32 -lgdi32 -luser32 -lkernel32 -lgcc
ls -l "$out/VAIOSETUP.EXE"
