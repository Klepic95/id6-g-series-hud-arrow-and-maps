#!/bin/ksh
# MapProject boot hook: started at every boot from one line in /bin/start_screen.sh (added by "maptool.sh visit2-install").
# Makes Connectivity (BMW's CarPlay process) start through our wrapper, which preloads libcpmap.so (the cluster-map hook).
# The link is a path-manager link (ln -sP): it lives in RAM only and is gone after every restart; this script makes it again.
# It does nothing unless /fs/sda1/mapproject/enable exists. Crash fallback: each boot counts one try; the hook resets the count
# once CarPlay works (a CarPlay SETUP, or 5 minutes running). After 3 tries in a row without that, the hook is switched off
# here (enable -> enable.auto-off) and the car starts exactly as before.
D=/fs/sda1/mapproject
LOG=/dev/shmem/mapproject-boot.log
log() { echo "mapproject boot: $*" >> $LOG; }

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
  log "3 boots without a working CarPlay session: switched OFF automatically (enable.auto-off)"
  exit 0
fi
echo $((n + 1)) > $D/boot_tries
[ "$(pidin -p Connectivity 2>/dev/null | grep -c Connectivity)" != 0 ] && log "Connectivity already running: hook only from the next boot"
ln -sP $D/Connectivity.sh /opt/conn/bin/Connectivity && log "linked /opt/conn/bin/Connectivity -> $D/Connectivity.sh (try $((n + 1)))"
# the map player: started in the background as soon as the cluster network is up, no time limit
[ -f $D/mapsvc.sh ] && [ -f $D/libmapplayer.so ] && { ksh $D/mapsvc.sh boot < /dev/null > /dev/null 2>&1 & log "map player service starting"; }
exit 0
