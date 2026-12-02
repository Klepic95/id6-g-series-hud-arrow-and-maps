#!/bin/sh
# install.sh - installs (or updates) everything on an iDrive 6 (NBT Evo) G-series head unit, over ENET + SSH:
#   1. st1ng's CarPlay Advanced in HUD mode (turn arrows in the cluster + HUD), with this repo's menu rows
#      (Map in cluster instead of arrows, Map zoom in / out, Map with turns and street names) and map-aware arrows
#   2. the CarPlay map in the cluster + HUD: hook libcpmap.so in Connectivity + map player (maptool.sh visit2-install);
#      only on the tested CarPlay software build - on another build this step is skipped safely and the arrows still work
#   3. first install only: ticks "CarPlay directions in HUD" and "Map in cluster instead of arrows" (later runs keep your choice)
#   4. restart of the head unit, then a check
# Running it again updates to this repo's build and keeps all settings. Every change is backed up first. Undo: sh uninstall.sh
#
# Usage: sh install.sh [--host root@<ip>] [--dry-run] [--no-restart] [--map-only] [--arrows-only] [-- <st1ng installer options>]
#   --host        the head unit (default: found automatically, or $HU_HOST)
#   --dry-run     all checks, nothing changed
#   --no-restart  install, but restart later (sh maptool.sh visit2-reboot)
#   --map-only    only the map (st1ng's CarPlay Advanced already installed)    --arrows-only  only step 1
# The root password is asked once (or taken from $HU_PASSWORD); it is never stored.
set -eu
cd "$(dirname "$0")"
HOST=${HU_HOST:-}
DRY=0 RESTART=1 DO_ARROWS=1 DO_MAP=1
while [ $# -gt 0 ]; do
    case "$1" in
        --host) HOST=$2; shift ;;
        --dry-run) DRY=1 ;;
        --no-restart) RESTART=0 ;;
        --map-only) DO_ARROWS=0 ;;
        --arrows-only) DO_MAP=0 ;;
        --) shift; break ;;
        -h|--help) sed -n '2,19p' "$0"; exit 0 ;;
        *) echo "unknown option: $1 (see: sh install.sh --help)"; exit 2 ;;
    esac
    shift
done
step() { echo; echo "=== $*"; }

# --- prerequisites on this computer (WSL / Linux / macOS): checked, and installed when missing ------------------------------
. tools/prereqs.sh
[ -f build/out/libcpmap.so ] && [ -f build/out/libmapplayer.so ] && [ -f st1ng/plugin/libCarPlayMenu-hud.so ] \
    || { echo "Prebuilt files missing (build/out, st1ng/plugin): is this the complete repository?"; exit 1; }

# --- the head unit: the given address, else the known NBT Evo addresses over ENET -------------------------------------------
if [ -z "$HOST" ]; then
    for ip in 169.254.199.119 169.254.199.99; do
        if ssh-keyscan -T 3 "$ip" 2>/dev/null | grep -q ssh; then HOST=root@$ip; break; fi
    done
    [ -n "$HOST" ] || { echo "No head unit found at 169.254.199.119 / .99: ignition on, iDrive awake, ENET cable in, SSH enabled?"
                        echo "If its address is different: sh install.sh --host root@<address>"; exit 1; }
fi
echo "Head unit: $HOST"
if [ -z "${HU_PASSWORD:-}" ]; then
    printf 'Root password of the head unit: ' > /dev/tty
    stty -echo < /dev/tty 2>/dev/null; IFS= read -r HU_PASSWORD < /dev/tty; stty echo < /dev/tty 2>/dev/null; echo > /dev/tty
fi
HU_HOST=$HOST
export HU_PASSWORD HU_HOST

# --- 1. arrows + menu ---------------------------------------------------------------------------------------------------------
if [ "$DO_ARROWS" = 1 ]; then
    step "1/4 st1ng's CarPlay Advanced (HUD mode) with the map / zoom / turns rows and map-aware arrows"
    if [ "$DRY" = 1 ]; then (cd st1ng && sh carplay-advanced.sh install --host "$HOST" --hud --dry-run "$@")
    else (cd st1ng && sh carplay-advanced.sh install --host "$HOST" --hud --yes "$@"); fi
fi

# --- 2. map ---------------------------------------------------------------------------------------------------------------------
MAP=0
if [ "$DO_MAP" = 1 ]; then
    step "2/4 CarPlay map in the cluster + HUD (hook in Connectivity, map player, boot line)"
    if ! sh maptool.sh firmware-ok; then
        echo "  This head unit runs a different CarPlay software build than the one the map hook was made and tested for."
        echo "  The map is NOT installed (nothing changed for it); the arrows and the menu work as installed above."
    elif [ "$DRY" = 1 ]; then
        echo "  (dry run: the map would be installed now)"
    else
        sh maptool.sh visit2-install
        MAP=1
    fi
fi
if [ "$DRY" = 1 ]; then echo; echo "Dry run finished: nothing was changed."; exit 0; fi

# --- 3. menu rows on the first install ------------------------------------------------------------------------------------------
if [ "$MAP" = 1 ]; then
    step "3/4 menu rows (first install only)"
    sh maptool.sh defaults
fi
if [ "$RESTART" = 0 ]; then echo; echo "Installed. Restart the head unit to start it: sh maptool.sh visit2-reboot"; exit 0; fi

# --- 4. restart + check ---------------------------------------------------------------------------------------------------------
step "4/4 restart of the head unit (about 1-2 minutes)"
sh maptool.sh visit2-reboot || true
sleep 40
tries=0
until sh maptool.sh status > /dev/null 2>&1; do
    tries=$((tries + 1)); [ $tries -lt 30 ] || { echo "The head unit did not come back within ~6 minutes: check it, then: sh maptool.sh visit2-check"; exit 1; }
    sleep 10
done
echo "Head unit is back. Waiting for CarPlay to connect..."
sleep 60
[ "$MAP" = 1 ] && sh maptool.sh visit2-check | tail -25
cat <<'EOF'

Done. With the iPhone connected: iDrive > CarPlay Advanced Settings
  - CarPlay directions in HUD             turn arrows in the cluster + HUD
  - Map in cluster instead of arrows      the CarPlay map in the cluster + HUD (arrows whenever no map is available)
  - Map zoom in / Map zoom out            zoom of the cluster map, remembered (routes, app switches, restarts)
  - Map with turns and street names       the iPhone's page with the turn card (off by default)
EOF
