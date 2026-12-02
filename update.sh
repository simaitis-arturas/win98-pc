#!/bin/sh
# The drivers and programs that WIN98PC takes, already built, from its sister
# repositories. Each is one driver set, machines/<model>/<repository>/,
# grouped as on the stick:
#
#   win98-net/      drivers/wifi, drivers/ethernet, drivers/bluetooth,
#                        programs/network-tray, programs/bttray
#   win98-card/     drivers/sd-card, drivers/memory-stick
#   win98-cam/      drivers/webcam, programs/camera
#   win98-laptop/   programs/fnkeys, programs/laptop-manager
#
# Each set's SOURCE.TXT names the commit its files come from. Each
# repository builds byte-identical files from the same commit, so that is
# all it takes to check them.
#
# MACHINE picks the model (default sony-vaio-vpcw11s1e).
#
#   ./update.sh win98-net|win98-card|win98-cam|win98-laptop [checkout]
#       build that repository where it is checked out (default: next to
#       this one, ../win98-net and so on) and copy its files in here. The
#       checkout must have no uncommitted changes, and its commit must be
#       on GitHub.
#   ./update.sh --check win98-net|win98-card|win98-cam|win98-laptop [checkout]
#       build the commit SOURCE.TXT names (in a temporary worktree of the
#       checkout) and compare: fails if any file here differs.
set -eu
root=$(cd "$(dirname "$0")" && pwd)

check=0
if [ "${1:-}" = --check ]; then check=1; shift; fi
repo=${1:-}
case $repo in
# pairs: the file in that repository, the folder in its set it goes to
win98-net)
    files="build/wifi/W98ATH.SYS          drivers/wifi
           build/wifi/W98ATH.INF          drivers/wifi
           build/wifi/ATHLOOK.EXE         drivers/wifi
           build/ethernet/W98ALC.SYS      drivers/ethernet
           build/ethernet/W98ALC.INF      drivers/ethernet
           build/ethernet/ALCLOOK.EXE     drivers/ethernet
           build/bluetooth/W98BT.SYS      drivers/bluetooth
           build/bluetooth/W98BT.INF      drivers/bluetooth
           build/bluetooth/BTTRAY.EXE     programs/bttray
           build/nettray/NETTRAY.EXE      programs/network-tray
           build/nettray/W98WIFI.VXD      programs/network-tray" ;;
win98-card)
    files="build/sd/RICOHSD.MPD           drivers/sd-card
           build/sd/RICOHSD.INF           drivers/sd-card
           build/memstick/RICOHMS.MPD     drivers/memory-stick
           build/memstick/RICOHMS.INF     drivers/memory-stick" ;;
win98-cam)
    files="build/W98CAM.SYS               drivers/webcam
           build/W98CAM.INF               drivers/webcam
           build/README.TXT               drivers/webcam
           build/CAMERA.EXE               programs/camera" ;;
win98-laptop)
    files="build/FNKEYS.EXE               programs/fnkeys
           build/FNHOOK.DLL               programs/fnkeys
           build/W98KEYS.VXD              programs/fnkeys
           build/LAPMGR.EXE               programs/laptop-manager
           build/W98CPU.VXD               programs/laptop-manager" ;;
*)
    echo "usage: $0 [--check] win98-net|win98-card|win98-cam|win98-laptop [checkout]" >&2
    exit 2 ;;
esac
src=$(cd "${2:-$root/../$repo}" && pwd)
git -C "$src" rev-parse --git-dir >/dev/null
machine=${MACHINE:-sony-vaio-vpcw11s1e}
[ -d "$root/machines/$machine" ] || { echo "no machines/$machine" >&2; exit 1; }
rel=machines/$machine/$repo
dst=$root/$rel

if [ $check = 1 ]; then
    commit=$(tr -d '\r' < "$dst/SOURCE.TXT" | sed -n 's/^Commit: *//p')
    [ -n "$commit" ] || { echo "$rel/SOURCE.TXT names no commit" >&2; exit 1; }
    git -C "$src" cat-file -e "$commit^{commit}" 2>/dev/null || git -C "$src" fetch -q origin
    work=$(mktemp -d)
    trap 'git -C "$src" worktree remove --force "$work/tree" >/dev/null 2>&1 || true; rm -rf "$work"' EXIT
    git -C "$src" worktree add -q --detach "$work/tree" "$commit"
    (cd "$work/tree" && ./build.sh >"$work/build.log" 2>&1) || { tail -20 "$work/build.log" >&2; exit 1; }
    bad=0
    set -- $files
    while [ $# -ge 2 ]; do
        if cmp -s "$work/tree/$1" "$dst/$2/$(basename "$1")"; then
            echo "same      $2/$(basename "$1")"
        else
            echo "DIFFERENT $2/$(basename "$1")"
            bad=1
        fi
        shift 2
    done
    [ $bad = 0 ] && echo "$rel is what $repo $commit builds"
    exit $bad
fi

if [ -n "$(git -C "$src" status --porcelain --untracked-files=no)" ]; then
    echo "$src has uncommitted changes: commit (and push) them first" >&2
    exit 1
fi
commit=$(git -C "$src" rev-parse HEAD)
git -C "$src" fetch -q origin
if [ -z "$(git -C "$src" branch -r --contains "$commit")" ]; then
    echo "$repo $commit is not on GitHub yet: push it first" >&2
    exit 1
fi
(cd "$src" && ./build.sh)
set -- $files
while [ $# -ge 2 ]; do
    [ -f "$src/$1" ] || { echo "$repo has no $1 after its build" >&2; exit 1; }
    shift 2
done
# the set holds only this repository's files: empty it, then fill it
mkdir -p "$dst"
find "$dst" -type f -delete
find "$dst" -mindepth 1 -type d -empty -delete
set -- $files
while [ $# -ge 2 ]; do
    mkdir -p "$dst/$2"
    cp "$src/$1" "$dst/$2/"
    shift 2
done
url=$(git -C "$src" remote get-url origin)
{
    printf 'Built from %s\r\n' "$url"
    printf 'Commit: %s\r\n' "$commit"
    printf 'Date: %s\r\n' "$(git -C "$src" log -1 --format=%cs "$commit")"
    printf 'Subject: %s\r\n' "$(git -C "$src" log -1 --format=%s "$commit")"
    printf '\r\n'
    printf 'with its build.sh. The same commit builds these files byte for byte;\r\n'
    printf './update.sh --check %s compares them.\r\n' "$repo"
} > "$dst/SOURCE.TXT"
echo "$rel: $(git -C "$src" log -1 --format='%h %s' "$commit")"
(cd "$dst" && find . -type f | sort | xargs ls -l)
