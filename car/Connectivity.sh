#!/bin/ksh
# Started in place of /opt/conn/bin/Connectivity (path-manager link made by boot.sh): BMW's own Connectivity, a byte-exact copy
# in /fs/sda1/mapproject/bin, with the cluster-map hook preloaded. Everything else (arguments, environment) is unchanged.
# If st1ng's CarPlayMenu has its own Connectivity hook switched on (knob / touchpad), that one is preloaded too.
D=/fs/sda1/mapproject
PRE=$D/libcpmap.so
CPM=/fs/sda1/opt/hmi/data/ID5/carplaymenu
P=/fs/sda1/opt/hmi/data/ID5/Plugins/CarPlayMenu
[ -f $CPM/Connectivity ] && [ -f $P/libcppinch.so ] && PRE=$PRE:$P/libcppinch.so
export LD_PRELOAD=$PRE${LD_PRELOAD:+:$LD_PRELOAD}
BIN=$D/bin/Connectivity
sz=$(wc -c < $BIN 2>/dev/null)
if [ "${sz:-0}" -lt 1000000 ]; then  # never run anything but BMW's program: fall back to the original, without the hook
  echo "mapproject wrapper: bad copy (size ${sz:-0}), starting the original" >> /dev/shmem/mapproject-boot.log
  unset LD_PRELOAD
  exec /fs/sda0/opt/conn/bin/Connectivity "$@"
fi
exec $BIN "$@"
