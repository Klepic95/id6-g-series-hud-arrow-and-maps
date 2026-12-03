#!/bin/sh
# maptool.sh - CarPlay map in the cluster/HUD: laptop side (runs in the WSL "CarPlay" distro). One car visit = "visit1".
#   sh maptool.sh visit1      collect (read-only) -> upload test files -> preflight -> 55 s display test -> cleanup
#   sh maptool.sh collect     read-only: copies the CarPlay libraries + system facts to carfiles/<time>/
#   sh maptool.sh upload      puts the test files in /fs/sda1/mapproject (inert: nothing starts them at boot)
#   sh maptool.sh preflight   read-only checks on the unit
#   sh maptool.sh test        the display test (test video in the cluster map window, max 55 s, then auto-cleanup)
#   sh maptool.sh cleanup     stops leftovers, removes the temporary network alias (safe to repeat)
#   sh maptool.sh remove      cleanup + deletes /fs/sda1/mapproject: the car is exactly as before
#   sh maptool.sh status      what of ours is on the unit
#   sh maptool.sh livelog [s] live system log while the iPhone reconnects (default 90 s)
#   sh maptool.sh switch-install / switch-revert   the iDrive row "Map in cluster instead of arrows" (later, Phase 4)
#   sh maptool.sh zoom-in / zoom-out   one zoom step of the cluster map, live
#   sh maptool.sh update      the newest hook, settings, player service and st1ng menu/arrow files (verified)
#   sh maptool.sh visit2-install / visit2-reboot / visit2-check / visit2-start / visit2-logs / visit2-off / visit2-uninstall
# visit1 / switch-* never write to the system area. visit2-install adds ONE line to /bin/start_screen.sh (backed up, verified,
# removed again by visit2-uninstall). Nothing here touches the M5 pack or iDriveDeck files.

P=$(cd "$(dirname "$0")" && pwd)
HOST=${HU_HOST:-root@169.254.199.119}     # the head unit (iDrive 6 NBT Evo over ENET)
PW=${HU_PASSWORD:-}                             # root password of the head unit: asked when not set
UD=/fs/sda1/mapproject
ACTION=${1:-}
TS=$(date +%Y%m%d-%H%M%S)
mkdir -p "$P/logs"
LOG="$P/logs/$TS-$ACTION.log"
say() { echo "$*"; echo "$*" >> "$LOG"; }
die() { say "STOPPED: $*"; exit 1; }

SOCK=/tmp/maptool.ssh.$$
AP=/tmp/maptool.askpass.$$
echo '#!/bin/sh' > "$AP"; echo 'echo "$MAPTOOL_PW"' >> "$AP"; chmod 700 "$AP"
r()    { ssh -o LogLevel=ERROR -o ControlPath="$SOCK" -o BatchMode=yes "$HOST" "$1" < /dev/null; }
r_in() { ssh -o LogLevel=ERROR -o ControlPath="$SOCK" -o BatchMode=yes "$HOST" "$1"; }
CONNECTED=0
finish() {
    [ "$CONNECTED" = 1 ] && ssh -o ControlPath="$SOCK" -O exit "$HOST" >/dev/null 2>&1
    rm -f "$AP"
}
trap finish EXIT
trap 'exit 130' INT TERM

connect() {
    [ "$CONNECTED" = 1 ] && return 0
    say "Connecting to $HOST ..."
    if [ -z "$PW" ]; then  # not stored anywhere: asked once per run (install.sh asks once for the whole install)
        printf 'Head unit root password: ' > /dev/tty
        stty -echo < /dev/tty 2>/dev/null; IFS= read -r PW < /dev/tty; stty echo < /dev/tty 2>/dev/null; echo > /dev/tty
    fi
    MAPTOOL_PW="$PW" SSH_ASKPASS="$AP" SSH_ASKPASS_REQUIRE=force DISPLAY=none \
      ssh -o LogLevel=ERROR -o ControlMaster=yes -o ControlPath="$SOCK" -o HostKeyAlgorithms=+ssh-rsa \
          -o PreferredAuthentications=keyboard-interactive,password -o NumberOfPasswordPrompts=1 \
          -o StrictHostKeyChecking=accept-new -o ConnectTimeout=15 -fN "$HOST" < /dev/null \
      || die "cannot connect (ignition on? cable in? SSH open?)"
    CONNECTED=1
    say "  connected to $(r 'uname -n')"
}

# Test mode (no car): MAPTOOL_TEST_ROOT=/some/dir -> commands run locally on a fake unit tree (upload/switch/remove logic only)
if [ -n "${MAPTOOL_TEST_ROOT:-}" ]; then
    UD=$MAPTOOL_TEST_ROOT/fs/sda1/mapproject
    r()    { sh -c "$1" < /dev/null; }
    r_in() { sh -c "$1"; }
    connect() { CONNECTED=0; say "TEST MODE on $MAPTOOL_TEST_ROOT"; }
fi

collect() {
    connect
    C="$P/carfiles/$TS"; mkdir -p "$C/files"
    say "== collect (read-only) -> carfiles/$TS"
    {
        for c in 'uname -a' 'cat /opt/hmi/ID5/data/ro/version.txt' 'ls -l /fs/sda0/info' 'ifconfig -a' 'arp -an' \
                 'route -n show' 'ls -la /dev/screen' 'ls -la /pps/services/multimedia/renderer/context' \
                 'ls -laR /opt/conn' 'ls -la /opt/mm /opt/mm/lib /opt/mm/bin' 'ls -la /net/hu-jacinto/var/opt/sys' \
                 'pidin arg' 'pidin -f anpN' 'which sleep env xargs sha256sum md5sum openssl' 'df -k' \
                 'cat /bin/start_screen.sh' 'ls -la /var/opt/hmi/data/ID5/Plugins' \
                 'ls -la /var/opt/hmi/data/rw/Plugins/CarPlayMenu /var/opt/hmi/data/rw/carplaymenu' \
                 'ls -laR /var/opt/conn' 'cat /var/opt/conn/carplay/carplay.ini' 'cat /opt/conn/data/carplay/carplay.ini' \
                 'cat /dev/shmem/carplaymenu.log' 'cat /var/iap/rghook.log' 'ls -la /pps/services' \
                 'ls -laR /pps/services/multimedia' 'pidin env' 'pidin mem' 'ls -la /dev/shmem'; do
            echo "################ $c"; r "$c" 2>&1
        done
    } > "$C/info.txt"
    say "  system facts: $(wc -l < "$C/info.txt") lines"
    r 'sloginfo' > "$C/sloginfo.txt" 2>&1; say "  system log: $(wc -l < "$C/sloginfo.txt") lines"
    # CarPlay stack (everything in /opt/conn) + the 3 system libraries our player links against
    r 'find /opt/conn /var/opt/conn -type f' > "$C/filelist.txt"
    # the multimedia renderer (it decodes CarPlay's H.264 and will decode the cluster map too)
    r 'find /opt/mm -type f' >> "$C/filelist.txt" 2>/dev/null
    # the installed st1ng plugin (to know full vs HUD-only menu, and as the exact "before" copy for the switch install)
    r 'find /var/opt/hmi/data/rw/Plugins/CarPlayMenu -type f' >> "$C/filelist.txt"
    for n in libc.so.3 libsocket.so.3 libscreen.so.1; do
        r "for d in /boot/lib /proc/boot /lib /usr/lib /lib/dll; do [ -f \$d/$n ] && echo \$d/$n; done" | sed -n 1p >> "$C/filelist.txt"
    done
    for n in mm-ipod mm-renderer io-media-generic; do
        r "for d in /opt/conn/bin /usr/sbin /usr/bin /bin /sbin /opt/mm/bin /proc/boot; do [ -f \$d/$n ] && echo \$d/$n; done" >> "$C/filelist.txt"
    done
    sort -u "$C/filelist.txt" -o "$C/filelist.txt"
    total=0; n=0
    while read -r f; do
        [ -n "$f" ] || continue
        mkdir -p "$C/files$(dirname "$f")"
        r "cat '$f'" > "$C/files$f" 2>/dev/null
        s=$(wc -c < "$C/files$f"); total=$((total + s)); n=$((n + 1))
    done < "$C/filelist.txt"
    ( cd "$C/files" && find . -type f -exec sha256sum {} + | sort -k2 ) > "$C/sha256.txt"
    say "  copied $n files, $((total / 1048576)) MB"
    lc=$(grep '/opt/conn/lib/carplay/devctrl/libconn_carplay.so$' "$C/sha256.txt" | cut -c1-16)
    say "  libconn_carplay.so sha256 starts: ${lc:-not found}"
    # offline check: does every function our player imports exist in the car's libraries?
    if [ -f "$P/build/out/libmapplayer.so" ]; then
        llvm-nm -D --undefined-only "$P/build/out/libmapplayer.so" | awk '{print $NF}' | sort -u > "$C/our-imports.txt"
        for f in $(grep -E 'libc\.so\.3|libsocket\.so\.3|libscreen\.so\.1' "$C/filelist.txt"); do
            llvm-nm -D --defined-only "$C/files$f" 2>/dev/null | awk '{print $NF}' | sed 's/@.*//'
        done | sort -u > "$C/car-exports.txt"
        miss=$(comm -23 "$C/our-imports.txt" "$C/car-exports.txt" | tr '\n' ' ')
        [ -z "$miss" ] && say "  import check: all $(wc -l < "$C/our-imports.txt") player imports exist in the car's libc/libsocket/libscreen" \
                       || say "  import check: MISSING in car libraries: $miss"
    fi
    echo "$C" > "$P/carfiles/LATEST"
}

upload_one() {  # <local> <remote>
    sha=$(sha256sum < "$1" | cut -d' ' -f1)
    r_in "cat > $2.tmp" < "$1" || die "upload failed: $2"
    got=$(r "cat $2.tmp" | sha256sum | cut -d' ' -f1)
    [ "$got" = "$sha" ] || { r "rm -f $2.tmp"; die "verify failed: $2"; }
    r "mv -f $2.tmp $2" || die "could not move $2 into place"
    say "  $2  ok (${sha%"${sha#????????????}"}...)"
}
upload() {
    connect
    [ -f "$P/build/out/libmapplayer.so" ] || die "player not built (run build/build.sh)"
    say "== upload to $UD (data partition; nothing references it at boot)"
    r "mkdir -p $UD" || die "cannot create $UD"
    upload_one "$P/build/out/libmapplayer.so" $UD/libmapplayer.so
    upload_one "$P/car/maptest-unit.sh" $UD/maptest-unit.sh
    upload_one "$P/testmedia/maptest.acp1" $UD/maptest.acp1
}
unit() { connect; r "ksh $UD/maptest-unit.sh $1 $2" 2>&1 | tee -a "$LOG"; }

# ---- the iDrive switch "Map in cluster instead of arrows" (st1ng menu + arrow hand-off). Install only once the CarPlay map
# stream works (Phase 4); with the switch OFF everything behaves exactly as st1ng's original.
PL=${MAPTOOL_TEST_ROOT:-}/var/opt/hmi/data/rw/Plugins/CarPlayMenu
SW="$P/st1ng-switch"
lsha() { sha256sum < "$1" | cut -d' ' -f1; }
usha() { r "cat $PL/$1" 2>/dev/null | sha256sum | cut -d' ' -f1; }
switch_install() {
    connect
    lib=$(usha libCarPlayMenu.so); rg=$(usha librghook.so)
    if   [ "$lib" = "$(lsha "$SW/shipped/libCarPlayMenu.so")" ]; then menu=full
    elif [ "$lib" = "$(lsha "$SW/shipped/libCarPlayMenu-hud.so")" ]; then menu=hud
    elif [ "$lib" = "$(lsha "$SW/ours/libCarPlayMenu.so")" ] || [ "$lib" = "$(lsha "$SW/ours/libCarPlayMenu-hud.so")" ]; then
        say "switch already installed"; return 0
    else die "installed CarPlayMenu is not the st1ng version we built against - nothing changed"; fi
    [ "$rg" = "$(lsha "$SW/shipped/librghook-kombi.so")" ] || die "installed librghook.so is not st1ng's KOMBI version - nothing changed"
    say "== installing the map switch into st1ng's $menu menu (backup first)"
    r "mkdir -p $UD/st1ng-backup" || die "no backup folder"
    if r "[ -f $UD/st1ng-backup/libCarPlayMenu.so ]"; then say "  backup already there (kept)"
    else
        for f in libCarPlayMenu.so CarPlayMenu.xml CarPlayMenu_ALL_Texts.zip librghook.so; do
            r "cp $PL/$f $UD/st1ng-backup/$f" || die "backup of $f failed - nothing changed"
        done
        say "  backup in $UD/st1ng-backup"
    fi
    sfx=; [ $menu = hud ] && sfx=-hud
    upload_one "$SW/ours/libCarPlayMenu$sfx.so" $PL/libCarPlayMenu.so
    upload_one "$SW/ours/CarPlayMenu$sfx.xml" $PL/CarPlayMenu.xml
    upload_one "$SW/ours/CarPlayMenu_ALL_Texts.zip" $PL/CarPlayMenu_ALL_Texts.zip
    upload_one "$SW/ours/librghook-kombi.so" $PL/librghook.so
    say "  done. In iDrive: CarPlay Advanced Settings > Restart to apply. New row: 'Map in cluster instead of arrows' (off by default)."
}
switch_revert() {
    connect
    r "[ -f $UD/st1ng-backup/libCarPlayMenu.so ]" || die "no backup on the unit ($UD/st1ng-backup) - nothing to revert"
    say "== putting st1ng's original files back"
    for f in libCarPlayMenu.so CarPlayMenu.xml CarPlayMenu_ALL_Texts.zip librghook.so; do
        r "cp $UD/st1ng-backup/$f $PL/$f.tmp && mv -f $PL/$f.tmp $PL/$f" || die "restore of $f failed (backup kept)"
        a=$(r "cat $UD/st1ng-backup/$f" | sha256sum | cut -d' ' -f1); b=$(usha "$f")
        [ "$a" = "$b" ] || die "restored $f does not match the backup (backup kept)"
        say "  $f restored (verified)"
    done
    r "rm -f ${MAPTOOL_TEST_ROOT:-}/var/opt/hmi/data/rw/carplaymenu/cluster_map ${MAPTOOL_TEST_ROOT:-}/var/opt/hmi/data/rw/carplaymenu/cluster_turns /dev/shmem/carplaymap-request /dev/shmem/carplaymap-failed"
    r "rm -rf $UD/st1ng-backup"   # every file verified identical to the backup: it is no longer needed
    say "  done. In iDrive: CarPlay Advanced Settings > Restart to apply."
}

# ---- visit 2: the CarPlay cluster hook in Connectivity ------------------------------------------------------------------
# One line in /bin/start_screen.sh runs $UD/boot.sh at boot; boot.sh links /opt/conn/bin/Connectivity to our wrapper (RAM-only
# link, made again at every boot) while $UD/enable exists, with an automatic switch-off after 3 boots without working CarPlay.
R0=${MAPTOOL_TEST_ROOT:-}
SS=$R0/bin/start_screen.sh
MARK='# MapProject boot hook (maptool.sh)'
HOOKLINE='MAP_BOOT=/fs/sda1/mapproject/boot.sh; [ -f $MAP_BOOT ] && /bin/ksh $MAP_BOOT > /dev/null 2>&1   '"$MARK"
LIBCONN_SHA=0e12c12ee972cf07   # the libconn_carplay.so the hook was built and tested for
# BMW's Connectivity, read from the system partition itself: /opt/conn/bin/Connectivity may be our own redirect (visit 2 bug:
# a re-install copied the wrapper script over the binary). Must match the visit-1 copy exactly.
CONN_SRC=$R0/fs/sda0/opt/conn/bin/Connectivity
CONN_SHA=6c0b2b369404da1668005a2571258ba6c98b0f18fd238e3773a2bf217e789755
remount_sys() {  # rw|ro for the partition holding start_screen.sh (as st1ng's installer and carmod.sh do it)
    [ -n "$R0" ] && return 0
    mp=$(r "df -P $SS 2>/dev/null" | awk 'NR==2{print $NF}')
    mp=${mp%/}; case "$mp" in /?*) ;; *) mp=/fs/sda0 ;; esac
    if [ "$1" = rw ]; then r "mount -o remount rw $mp 2>/dev/null; mount -uw qnx6 /net/hu-omap$mp 2>/dev/null; true"
    else r "mount -ur qnx6 /net/hu-omap$mp 2>/dev/null; mount -o remount ro $mp 2>/dev/null; true"; fi
}
ss_write() {  # <local new file>: next to the original, verified, then one rename (rollback = the backup)
    n=$(dirname "$SS")/.start_screen.sh.mapproject
    remount_sys rw
    r_in "cat > $n" < "$1" || { remount_sys ro; die "could not write $n"; }
    [ "$(r "cat $n" | sha256sum | cut -c1-64)" = "$(sha256sum < "$1" | cut -c1-64)" ] || { r "rm -f $n"; remount_sys ro; die "verify failed: $n"; }
    r "chmod 755 $n && mv -f $n $SS" || { remount_sys ro; die "could not move $n into place"; }
    remount_sys ro
}
visit2_install() {
    connect
    for f in build/out/libcpmap.so build/out/libmapplayer.so car/boot.sh car/Connectivity.sh car/cpmap.conf car/mapsvc.sh car/maptest-unit.sh; do
        [ -f "$P/$f" ] || die "missing $f (build first)"
    done
    [ "$(wc -c < "$P/car/cpmap.conf")" -lt 2000 ] || die "car/cpmap.conf is over 2000 bytes: the hook reads only the first 2047 (shorten the comments)"
    s=$(r "cat $R0/opt/conn/lib/carplay/devctrl/libconn_carplay.so" | sha256sum | cut -c1-16)
    [ "$s" = "$LIBCONN_SHA" ] || die "this car's libconn_carplay.so ($s) is not the analysed one ($LIBCONN_SHA): nothing changed"
    say "== visit 2 install (libconn_carplay.so is the analysed build)"
    r "mkdir -p $UD/bin $UD/orig" || die "cannot create $UD"
    upload_one "$P/build/out/libcpmap.so" $UD/libcpmap.so
    upload_one "$P/build/out/libmapplayer.so" $UD/libmapplayer.so
    for f in boot.sh Connectivity.sh cpmap.conf mapsvc.sh maptest-unit.sh; do upload_one "$P/car/$f" $UD/$f; done
    r "chmod 755 $UD/boot.sh $UD/Connectivity.sh $UD/mapsvc.sh"
    # a byte-exact copy of BMW's Connectivity (the wrapper runs it; the system path itself becomes the link)
    src=$(r "cat $CONN_SRC" | sha256sum | cut -c1-64)
    [ "$src" = "$CONN_SHA" ] || die "$CONN_SRC is not BMW's Connectivity as copied in visit 1 ($src): nothing changed"
    if [ "$(r "cat $UD/bin/Connectivity 2>/dev/null" | sha256sum | cut -c1-64)" != "$src" ]; then
        r "cp $CONN_SRC $UD/bin/Connectivity.tmp && chmod 755 $UD/bin/Connectivity.tmp && mv -f $UD/bin/Connectivity.tmp $UD/bin/Connectivity" || die "copy of Connectivity failed"
    fi
    [ "$(r "cat $UD/bin/Connectivity" | sha256sum | cut -c1-64)" = "$src" ] || die "Connectivity copy does not match the original"
    say "  Connectivity copied to $UD/bin (verified identical)"
    # the boot line
    tmp=$(mktemp -d); r "cat $SS" > "$tmp/cur" || die "cannot read $SS"
    n=$(grep -cF "$MARK" "$tmp/cur" || true)
    if [ "$n" -ge 1 ]; then say "  $SS already has our boot line"
    else
        head -1 "$tmp/cur" | grep -q '^#!' || die "$SS does not start with a shebang: not changed"
        r "[ -f $UD/orig/start_screen.sh ]" || { r_in "cat > $UD/orig/start_screen.sh" < "$tmp/cur"; cp "$tmp/cur" "$P/logs/$TS-start_screen.sh.before"; }
        # after st1ng's hook line if present (line 2), else right after the shebang
        if sed -n 2p "$tmp/cur" | grep -q 'CarPlayMenu boot hook'; then at=2; else at=1; fi
        { head -$at "$tmp/cur"; echo "$HOOKLINE"; tail -n +$((at + 1)) "$tmp/cur"; } > "$tmp/new"
        grep -vF "$MARK" "$tmp/new" | cmp -s - "$tmp/cur" || die "the new $SS would differ by more than our line: not changed"
        ksh -n "$tmp/new" || die "the new $SS does not parse: not changed"
        ss_write "$tmp/new"
        r "grep -cF '$MARK' $SS" | grep -qx 1 || die "boot line not found after writing"
        say "  boot line added to $SS (line $((at + 1))); original kept in $UD/orig and logs/"
    fi
    rm -rf "$tmp"
    r "echo 1 > $UD/enable; rm -f $UD/boot_tries $UD/enable.auto-off $UD/auto_off_starts"
    say "  enabled. Takes effect at the next head-unit restart (sh maptool.sh visit2-reboot)."
}
visit2_uninstall() {
    connect
    tmp=$(mktemp -d); r "cat $SS" > "$tmp/cur" || die "cannot read $SS"
    if grep -qF "$MARK" "$tmp/cur"; then
        grep -vF "$MARK" "$tmp/cur" > "$tmp/new"
        [ $(wc -l < "$tmp/new") -eq $(( $(wc -l < "$tmp/cur") - 1 )) ] || die "removing our line would change more: not changed"
        ksh -n "$tmp/new" || die "result does not parse: not changed"
        ss_write "$tmp/new"
        say "  boot line removed from $SS"
        if r "[ -f $UD/orig/start_screen.sh ]"; then
            [ "$(r "cat $UD/orig/start_screen.sh" | sha256sum)" = "$(r "cat $SS" | sha256sum)" ] && say "  $SS is byte-identical to before the install" \
                || say "  note: $SS differs from our pre-install copy by more than our line (changed by something else since)"
        fi
    else say "  no boot line of ours in $SS"; fi
    rm -rf "$tmp"
    r "rm -f $UD/enable $UD/boot_tries; [ -f $UD/mapsvc.sh ] && ksh $UD/mapsvc.sh stop >/dev/null 2>&1; true"
    say "  hook off from the next restart; files stay in $UD until 'remove'."
}

# ---- update: the newest hook + settings + player service + st1ng menu/arrow files, in one verified step -------------------
# The st1ng files are replaced only while st1ng's originals are safe in $UD/st1ng-backup (made by switch-install), and with
# the variant (full / HUD-only menu) that matches those originals. switch-revert puts the originals back as before.
update_all() {
    visit2_install
    r "[ -f $UD/st1ng-backup/libCarPlayMenu.so ]" || { say "  st1ng menu: no backup on the unit, so not touched (run switch-install once)"; return 0; }
    b=$(r "cat $UD/st1ng-backup/libCarPlayMenu.so" | sha256sum | cut -d' ' -f1)
    if   [ "$b" = "$(lsha "$SW/shipped/libCarPlayMenu-hud.so")" ]; then sfx=-hud
    elif [ "$b" = "$(lsha "$SW/shipped/libCarPlayMenu.so")" ]; then sfx=
    else die "the st1ng backup is not a version we know: st1ng files not touched"; fi
    say "== st1ng menu + arrow sender (${sfx:+HUD-only }menu; originals stay in $UD/st1ng-backup)"
    upload_one "$SW/ours/libCarPlayMenu$sfx.so" $PL/libCarPlayMenu.so
    upload_one "$SW/ours/CarPlayMenu$sfx.xml" $PL/CarPlayMenu.xml
    upload_one "$SW/ours/CarPlayMenu_ALL_Texts.zip" $PL/CarPlayMenu_ALL_Texts.zip
    upload_one "$SW/ours/librghook-kombi.so" $PL/librghook.so
    say "  done. Restart the head unit (visit2-reboot) to load everything."
}

case "$ACTION" in
    update) update_all ;;
    zoom-in|zoom-out)  # one zoom step for the cluster map, live (the hook sends changeMapZoomLevel to the iPhone)
        connect; r "echo 1 > /dev/shmem/cpmap-$ACTION" && say "$ACTION requested (the map zooms within a second)" ;;
    visit2-install) visit2_install ;;
    visit2-uninstall) visit2_uninstall ;;
    visit2-off) connect; r "rm -f $UD/enable $UD/enable.auto-off $UD/auto_off_starts; [ -f $UD/mapsvc.sh ] && ksh $UD/mapsvc.sh stop" | tee -a "$LOG"; say "hook off from the next restart" ;;
    visit2-reboot)
        connect
        rb=/var/opt/hmi/data/rw/Plugins/CarPlayMenu/libcpreboot.so
        r "[ -f $rb ]" || die "st1ng's libcpreboot.so not found: restart the head unit by hand (hold the volume knob ~30 s)"
        say "== restarting the head unit (st1ng's libcpreboot: sync + sysmgr_reboot); the connection drops now"
        r "LD_PRELOAD=$rb /bin/cat < /dev/null" 2>&1 | tee -a "$LOG" || true ;;
    visit2-check)
        connect
        r "echo '--- boot log'; cat /dev/shmem/mapproject-boot.log 2>/dev/null; echo '--- link'; ls -l /opt/conn/bin/Connectivity;
           echo '--- Connectivity libraries'; pidin -p Connectivity mem 2>/dev/null | grep -E 'cpmap|cppinch|Connectivity' | head;
           echo '--- tries'; cat $UD/boot_tries 2>/dev/null; ls $UD/enable* 2>/dev/null; echo '--- hook log'; cat /dev/shmem/cpmap.log 2>/dev/null | tail -60" | tee -a "$LOG" ;;
    visit2-start) connect; r "ksh $UD/mapsvc.sh start ${2:-30}" | tee -a "$LOG" ;;
    visit2-stop) connect; r "ksh $UD/mapsvc.sh stop" | tee -a "$LOG" ;;
    visit2-logs)
        connect
        D=$(cat "$P/carfiles/LATEST")/visit2-$TS; mkdir -p "$D"
        r "cat /dev/shmem/cpmap.log" > "$D/cpmap.log" 2>/dev/null; r "cat /dev/shmem/mapsvc.log" > "$D/mapsvc.log" 2>/dev/null
        r "cat /dev/shmem/mapproject-boot.log" > "$D/boot.log" 2>/dev/null; r "sloginfo" > "$D/sloginfo.txt" 2>/dev/null
        say "logs -> ${D#$P/}: hook $(wc -l < "$D/cpmap.log") lines, player $(wc -l < "$D/mapsvc.log"), system $(wc -l < "$D/sloginfo.txt")" ;;
    collect) collect ;;
    upload) upload ;;
    preflight) unit preflight ;;
    test) unit test 55 ;;
    cleanup) unit cleanup ;;
    status) connect; r "ls -la $UD 2>/dev/null || echo 'nothing of ours on the unit'; ifconfig -a | grep 160.48.199.120 || echo 'no alias'" | tee -a "$LOG" ;;
    defaults)  # first install only: tick "CarPlay directions in HUD" + "Map in cluster instead of arrows"; later runs keep the driver's choice
        connect
        C=${MAPTOOL_TEST_ROOT:-}/var/opt/hmi/data/rw/carplaymenu
        r "if [ -f $UD/defaults_done ]; then echo '  menu rows left as they are (set at the first install)'; \
           else mkdir -p $C && echo 1 > $C/hud_guidance && echo 1 > $C/cluster_map && echo 1 > $UD/defaults_done && \
           echo '  menu rows ticked: CarPlay directions in HUD, Map in cluster instead of arrows'; fi" | tee -a "$LOG" ;;
    firmware-ok)  # read-only: is this head unit's CarPlay library the build the map hook was made for? (exit 0 yes, 1 no)
        connect
        s=$(r "cat $R0/opt/conn/lib/carplay/devctrl/libconn_carplay.so" | sha256sum | cut -c1-16)
        [ "$s" = "$LIBCONN_SHA" ] && say "  CarPlay library $s: the tested build" || { say "  CarPlay library $s: not the tested build ($LIBCONN_SHA)"; exit 1; } ;;
    livelog)  # live system log while the iPhone (re)connects: shows what the head unit and the iPhone agree on
        connect
        D=$(cat "$P/carfiles/LATEST" 2>/dev/null); [ -d "$D" ] || D="$P/carfiles/$TS"; mkdir -p "$D"
        secs=${2:-90}
        say "== live log for $secs s -> ${D#$P/}/livelog-$TS.txt  (unplug the iPhone now, plug it back in after 10 s)"
        r "sloginfo -w & p=\$!; sleep $secs; kill \$p" > "$D/livelog-$TS.txt" 2>&1   # bounded on the unit itself
        say "  captured $(wc -l < "$D/livelog-$TS.txt") lines; CarPlay lines: $(grep -ciE 'carplay|airplay|iap|screen|stream' "$D/livelog-$TS.txt")" ;;
    switch-install) switch_install ;;
    switch-revert) switch_revert ;;
    remove)
        connect
        r "[ -f $UD/st1ng-backup/libCarPlayMenu.so ]" && die "the map switch is installed - run 'switch-revert' first (keeps st1ng's originals safe)"
        r "grep -qF '$MARK' $SS" && die "the visit-2 boot line is installed - run 'visit2-uninstall' first"
        r "[ -f $UD/maptest-unit.sh ] && ksh $UD/maptest-unit.sh cleanup; rm -rf $UD; ls $UD 2>/dev/null || echo 'MAPTEST_REMOVED: car is as before'" | tee -a "$LOG" ;;
    visit1)
        collect
        upload
        say "== preflight"; unit preflight | grep -q MAPTEST_PREFLIGHT_OK || die "preflight failed - nothing was started; send me logs/$TS-visit1.log"
        say "== display test: WATCH THE CLUSTER for up to 55 s (colour bars + 'MAP TEST' + counter)"
        unit test 55
        say "== cleanup (again, to be sure)"; unit cleanup
        say "== done. Log: logs/$TS-visit1.log  Car files: $(cat "$P/carfiles/LATEST")" ;;
    *) sed -n '2,17p' "$0"; exit 2 ;;
esac
