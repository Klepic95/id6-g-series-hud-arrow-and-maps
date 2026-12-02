#!/bin/ksh
# mapsvc.sh - the map player as a service for the CarPlay cluster stream (visit-2 test: started by hand from the laptop).
#   ksh mapsvc.sh start [minutes]   checks, temporary network alias, player in service mode (restarted after every stream)
#   ksh mapsvc.sh stop              stops it and removes the alias (also done by itself after the minutes run out)
#   ksh mapsvc.sh boot              at boot (boot.sh): waits for the cluster network, then starts with no time limit
# The hook in Connectivity connects to the player on 127.0.0.1:34980 whenever the iPhone sends the cluster stream.
D=/fs/sda1/mapproject
ALIAS=160.48.199.120
IF=vlan73
export LD_LIBRARY_PATH=/opt/mm/lib:/opt/conn/lib/carplay:/opt/conn/lib/carplay/mmedia:/boot/lib:/lib:/usr/lib:/opt/os/lib:/opt/sys/lib:/opt/core/lib:/opt/car/lib:/lib/graphics/omap5430
say() { echo "$*"; echo "$*" >> /dev/shmem/mapsvc.log; }
has_alias() { ifconfig -a 2>/dev/null | grep -qE "inet (alias )?$ALIAS "; }

svc_stop() {
  echo 1 > $D/svc_stop
  for f in svc.pid timer.pid player.pid; do
    [ -f $D/$f ] && for p in $(cat $D/$f); do kill -TERM $p 2>/dev/null; done
  done
  sleep 4
  for f in svc.pid timer.pid player.pid; do
    [ -f $D/$f ] && for p in $(cat $D/$f); do kill -0 $p 2>/dev/null && kill -KILL $p 2>/dev/null; done
    rm -f $D/$f
  done
  has_alias && ifconfig $IF inet $ALIAS -alias && say "alias removed"
  rm -f /dev/shmem/nbt-aad-kombi-video.active
  say "MAPSVC_STOPPED"
}

svc_start() {
  mins=${1:-30}
  ifconfig $IF 2>/dev/null | grep -q "inet 160.48.199.119 " || { say "FAIL: $IF missing"; exit 1; }
  has_alias && { say "alias already there: run stop first"; exit 1; }
  rm -f $D/svc_stop
  ifconfig $IF inet $ALIAS netmask 255.255.255.255 alias || { say "FAIL: alias"; exit 1; }
  say "alias $ALIAS added; player service for $mins minutes"
  (
    while [ ! -f $D/svc_stop ]; do
      ( export MAP_MODE=service; LD_PRELOAD=$D/libmapplayer.so exec /bin/cat < /dev/null ) >> /dev/shmem/mapsvc.log 2>&1 &
      echo $! > $D/player.pid
      wait $!
      sleep 1
    done
    has_alias && ifconfig $IF inet $ALIAS -alias
    rm -f /dev/shmem/nbt-aad-kombi-video.active
    echo "service loop ended, alias removed" >> /dev/shmem/mapsvc.log
  ) < /dev/null > /dev/null 2>&1 &
  echo $! > $D/svc.pid
  if [ "$mins" -gt 0 ]; then
    ( sleep $((mins * 60)); ksh $D/mapsvc.sh stop ) < /dev/null > /dev/null 2>&1 &
    echo $! > $D/timer.pid
    say "MAPSVC_STARTED (stops by itself after $mins minutes)"
  else
    rm -f $D/timer.pid
    say "MAPSVC_STARTED (no time limit)"
  fi
}

svc_boot() {  # at boot (from boot.sh): wait up to 3 minutes for the cluster network, then start without a time limit
  i=0
  while [ $i -lt 90 ]; do
    ifconfig $IF 2>/dev/null | grep -q "inet 160.48.199.119 " && break
    sleep 2; i=$((i + 1))
  done
  sleep 5
  svc_start 0
}

case "$1" in
  start) svc_start "$2" ;;
  boot) svc_boot ;;
  stop) svc_stop ;;
  *) echo "usage: $0 start [minutes] | stop"; exit 2 ;;
esac
