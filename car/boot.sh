#!/bin/ksh
# MapProject boot hook: started at every boot from one line in /bin/start_screen.sh (added by "maptool.sh visit2-install").
# Makes Connectivity (BMW's CarPlay process) start through our wrapper, which preloads libcpmap.so (the cluster-map hook).
# The link is a path-manager link (ln -sP): it lives in RAM only and is gone after every restart; this script makes it again.
# It does nothing unless /fs/sda1/mapproject/enable exists. Crash fallback: each boot counts one try; the count is reset once
# the start was healthy (a CarPlay SETUP through the hook, or Connectivity running 2 minutes - see the end). After 3 tries in a
# row without that, the hook is switched off here (enable -> enable.auto-off) and the car starts exactly as before; after 20
# such stock starts it is tried again by itself (see "Automatic retry").
D=/fs/sda1/mapproject
LOG=/dev/shmem/mapproject-boot.log
log() { echo "mapproject boot: $*" >> $LOG; }

# Automatic retry: after an auto-off the car runs stock; every 20th start tries the hook again (a false alarm heals itself, a
# real crash loop costs at most 3 crashed starts per retry). A manual "hook off" (no enable.auto-off) never retries.
if [ ! -f $D/enable ] && [ -f $D/enable.auto-off ]; then
  s=0
  [ -f $D/auto_off_starts ] && s=$(cat $D/auto_off_starts 2>/dev/null)
  case "$s" in [0-9]|[0-9][0-9]) ;; *) s=0 ;; esac
  s=$((s + 1))
  if [ "$s" -ge 20 ]; then
    mv -f $D/enable.auto-off $D/enable
    rm -f $D/auto_off_starts $D/boot_tries
    log "auto-off for 20 starts: trying the map hook again"
  else
    echo $s > $D/auto_off_starts
    log "auto-off ($s of 20 starts until the map hook is tried again)"
    exit 0
  fi
fi
[ -f $D/enable ] || { log "off (no $D/enable)"; exit 0; }
for f in libcpmap.so Connectivity.sh bin/Connectivity cpmap.conf; do
  [ -f $D/$f ] || { log "missing $D/$f: not linked"; exit 0; }
done
# our copy must be BMW's 7.5 MB program, never a script (visit 2 bug); else no link: Connectivity starts as shipped
sz=$(wc -c < $D/bin/Connectivity 2>/dev/null)
[ "${sz:-0}" -gt 1000000 ] || { log "bin/Connectivity is not the program (size ${sz:-0}): not linked"; exit 0; }
n=0
[ -f $D/boot_tries ] && n=$(cat $D/boot_tries 2>/dev/null)
case "$n" in [0-9]|[0-9][0-9]) ;; *) n=0 ;; esac
if [ "$n" -ge 3 ]; then
  mv -f $D/enable $D/enable.auto-off
  rm -f $D/auto_off_starts
  log "3 boots without a healthy start: switched OFF automatically (enable.auto-off; tried again after 20 starts)"
  exit 0
fi
echo $((n + 1)) > $D/boot_tries
[ "$(pidin -p Connectivity 2>/dev/null | grep -c Connectivity)" != 0 ] && log "Connectivity already running: hook only from the next boot"
ln -sP $D/Connectivity.sh /opt/conn/bin/Connectivity && log "linked /opt/conn/bin/Connectivity -> $D/Connectivity.sh (try $((n + 1)))"
# the map player: started in the background as soon as the cluster network is up, no time limit
[ -f $D/mapsvc.sh ] && [ -f $D/libmapplayer.so ] && { ksh $D/mapsvc.sh boot < /dev/null > /dev/null 2>&1 & log "map player service starting"; }
# A healthy start also when no phone connects: Connectivity has run with the hook for 2 minutes. A crash caused by the hook
# makes the head unit reboot (Connectivity cannot restart alone), so a crash loop never gets this far and still ends in the
# auto-off above. Short wake-ups (unlocking, doors) and starts without the iPhone no longer add up to an auto-off.
(
  sleep 120
  if [ "$(pidin -p Connectivity 2>/dev/null | grep -c Connectivity)" != 0 ] && [ -f $D/enable ]; then
    echo 0 > $D/boot_tries
    log "Connectivity ran 2 minutes with the hook: boot fallback counter reset"
  fi
) < /dev/null > /dev/null 2>&1 &
exit 0
