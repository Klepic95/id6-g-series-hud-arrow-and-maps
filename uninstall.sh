#!/bin/sh
# uninstall.sh - removes everything install.sh put on the head unit, in a safe order:
#   1. st1ng's original menu / arrows back if the map switch package replaced them (maptool.sh switch-revert)
#   2. the map hook's boot line out of /bin/start_screen.sh (maptool.sh visit2-uninstall: verified, byte-identical restore)
#   3. st1ng's CarPlay Advanced uninstalled with its own installer (restores what it backed up) - unless --keep-arrows
#   4. restart of the head unit (Connectivity starts from the original again)
#   5. our folder /fs/sda1/mapproject deleted (maptool.sh remove)
# Usage: sh uninstall.sh [--host root@<ip>] [--keep-arrows]
#   --keep-arrows  remove only the map; keep st1ng's CarPlay Advanced (arrows) with this repo's menu
set -eu
cd "$(dirname "$0")"
HOST=${HU_HOST:-}
KEEP=0
while [ $# -gt 0 ]; do
    case "$1" in
        --host) HOST=$2; shift ;;
        --keep-arrows) KEEP=1 ;;
        -h|--help) sed -n '2,10p' "$0"; exit 0 ;;
        *) echo "unknown option: $1"; exit 2 ;;
    esac
    shift
done
. tools/prereqs.sh   # prerequisites on this computer: checked, and installed when missing
[ -n "$HOST" ] || HOST=$(sh tools/find_host.sh) || { echo "No head unit found (ignition on, ENET cable in, SSH enabled?). Known address: --host root@<ip>"; exit 1; }
echo "Head unit: $HOST"
if [ -z "${HU_PASSWORD:-}" ]; then
    printf 'Root password of the head unit (%s): ' "$HOST" > /dev/tty
    stty -echo < /dev/tty 2>/dev/null; IFS= read -r HU_PASSWORD < /dev/tty; stty echo < /dev/tty 2>/dev/null; echo > /dev/tty
fi
HU_HOST=$HOST
export HU_PASSWORD HU_HOST
printf 'This removes the CarPlay map%s from %s and restarts the head unit. Type YES: ' "$([ $KEEP = 1 ] || echo ' and the arrows (st1ng)')" "$HOST" > /dev/tty
read -r ok < /dev/tty; [ "$ok" = YES ] || { echo "nothing changed"; exit 0; }

echo "=== 1/5 st1ng's original menu and arrows back (if this repo's switch package replaced them)"
sh maptool.sh switch-revert || true
echo "=== 2/5 map hook boot line"
sh maptool.sh visit2-uninstall
if [ "$KEEP" = 0 ]; then
    echo "=== 3/5 st1ng's CarPlay Advanced, then 4/5 restart (st1ng's installer restarts the unit: its restart helper is gone after)"
    (cd st1ng && sh carplay-advanced.sh uninstall --host "$HOST" --yes --restart-hmi) \
        || echo "If the head unit did not restart: hold the volume knob ~30 s, then run: sh maptool.sh remove"
else
    echo "=== 4/5 restart"
    sh maptool.sh visit2-reboot || echo "Restart the head unit by hand (hold the volume knob ~30 s), then run: sh maptool.sh remove"
fi
sleep 40
tries=0
until sh maptool.sh status > /dev/null 2>&1; do
    tries=$((tries + 1)); [ $tries -lt 30 ] || { echo "Head unit not back: when it is, run: sh maptool.sh remove"; exit 1; }
    sleep 10
done
echo "=== 5/5 our folder on the head unit"
sh maptool.sh remove
echo "Uninstalled."
