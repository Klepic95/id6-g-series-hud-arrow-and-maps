#!/bin/sh
# tools/prereqs.sh - sourced by install.sh, uninstall.sh and tools/map-menu.sh before anything is done on the car.
# Checks every tool those scripts (and st1ng's installer) need on this computer and installs the missing ones with the
# computer's package manager: apt (Debian/Ubuntu/WSL), dnf/yum (Fedora/RHEL), zypper (openSUSE), pacman (Arch),
# apk (Alpine) or Homebrew (macOS). Stops with a clear list when something cannot be installed.
# (Windows: install.cmd / uninstall.cmd / map-menu.cmd first make sure WSL with a Linux distro exists.)
PREREQ_TOOLS="ssh ssh-keyscan cmp mktemp od tr wc tee sed awk sha256sum ksh stty"
prereq_missing() {
    m=
    for t in $PREREQ_TOOLS; do
        if [ "$t" = sha256sum ]; then command -v sha256sum >/dev/null 2>&1 || command -v shasum >/dev/null 2>&1 || m="$m $t"
        else command -v "$t" >/dev/null 2>&1 || m="$m $t"; fi
    done
    echo "$m"
}
prereq_install() {
    S=; [ "$(id -u)" = 0 ] || S=sudo
    if command -v apt-get >/dev/null 2>&1; then
        $S apt-get update -qq && $S env DEBIAN_FRONTEND=noninteractive apt-get install -y -qq openssh-client diffutils coreutils sed gawk ksh netcat-openbsd >/dev/null
    elif command -v dnf >/dev/null 2>&1; then $S dnf install -y -q openssh-clients diffutils coreutils sed gawk ksh nmap-ncat
    elif command -v yum >/dev/null 2>&1; then $S yum install -y -q openssh-clients diffutils coreutils sed gawk ksh nmap-ncat
    elif command -v zypper >/dev/null 2>&1; then $S zypper -q -n install openssh-clients diffutils coreutils sed gawk ksh netcat-openbsd
    elif command -v pacman >/dev/null 2>&1; then $S pacman -S --needed --noconfirm openssh diffutils coreutils sed gawk mksh openbsd-netcat \
        && { command -v ksh >/dev/null 2>&1 || $S ln -sf "$(command -v mksh)" /usr/local/bin/ksh; }
    elif command -v apk >/dev/null 2>&1; then $S apk add -q openssh-client diffutils coreutils sed gawk loksh netcat-openbsd
    elif command -v brew >/dev/null 2>&1; then brew install -q coreutils ksh
    else return 1; fi
}
_m=$(prereq_missing)
if [ -n "$_m" ]; then
    echo "This computer is missing:$_m - installing them now (your Linux/macOS password may be asked)..."
    prereq_install || true
    _m=$(prereq_missing)
    if [ -n "$_m" ]; then
        echo "Could not install:$_m"
        echo "Install them with your system's package manager, then run this again."
        exit 1
    fi
    echo "All tools are installed."
fi
unset _m
