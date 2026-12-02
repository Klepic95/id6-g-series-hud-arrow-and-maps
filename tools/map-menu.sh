#!/bin/sh
# map-menu.sh - everyday menu for the CarPlay map in the cluster / HUD (the head unit over ENET). Asks the password once.
cd "$(dirname "$0")/.."
. tools/prereqs.sh   # prerequisites on this computer: checked, and installed when missing
HU_HOST=$(sh tools/find_host.sh) || { echo "No head unit found (ignition on, ENET cable in, SSH enabled?). Address known? HU_HOST=root@<ip>"; exit 1; }
if [ -z "${HU_PASSWORD:-}" ]; then
    printf 'Root password of the head unit (%s): ' "$HU_HOST"
    stty -echo 2>/dev/null; IFS= read -r HU_PASSWORD; stty echo 2>/dev/null; echo
fi
export HU_PASSWORD HU_HOST
yes_or_back() { printf '%s Type YES: ' "$1"; read -r ok; [ "$ok" = YES ]; }
pause() { printf '\nPress Enter for the menu...'; read -r _; }
while :; do
    clear 2>/dev/null
    cat <<'EOF'
================================================================
  CarPlay map in the cluster + HUD     (car: ignition on, cable in)
================================================================
  1  Update to this repo's build    (arrows, menu, map; settings kept; then 2)
  2  Restart the head unit          (about 1-2 minutes)
  3  Check                          (hook loaded? map? log)
  4  Collect the logs               (copied to logs/)
  ----------------------------------------------------------------
  5  Map hook OFF from next restart (keeps the files)
  6  Uninstall the map hook         (removes the boot line, verified)
  7  st1ng's original menu back     (only if the switch package was used)
  8  Status
  +  Zoom the map in one step       -  Zoom the map out one step
  0  Exit
EOF
    printf 'Choice: '; read -r c
    case "$c" in
        1) yes_or_back 'Update the car to this build (arrows, menu, map; settings kept)?' && sh ./install.sh --no-restart; pause ;;
        2) yes_or_back 'Restart the head unit now?' && { sh maptool.sh visit2-reboot; echo 'Wait until CarPlay is back (1-2 minutes).'; }; pause ;;
        3) sh maptool.sh visit2-check; pause ;;
        4) sh maptool.sh visit2-logs; pause ;;
        5) sh maptool.sh visit2-off; pause ;;
        6) yes_or_back 'Uninstall the map hook (then restart)?' && sh maptool.sh visit2-uninstall; pause ;;
        7) yes_or_back "Put st1ng's original menu and arrows back?" && sh maptool.sh switch-revert; pause ;;
        8) sh maptool.sh status; pause ;;
        +) sh maptool.sh zoom-in ;;
        -) sh maptool.sh zoom-out ;;
        0|q) exit 0 ;;
    esac
done
