#!/usr/bin/env bash
# scratchvm.sh -- disposable Win98 guests for testing, several at once.
#
#   scratchvm.sh start N [ISO]   boot instance N (1-9); the CD is ISO, or
#                                vm/scratch/kit.iso
#   scratchvm.sh stop N          hard stop (QMP quit). The disk is kept.
#   scratchvm.sh reset N         stop, and throw the disk away: the next
#                                start is a scratch system again
#   scratchvm.sh status          what is running, and on which ports
#   scratchvm.sh env N           the variables that point tools at N
#
# Each instance is a qcow2 overlay on vm/scratch/base.qcow2, which is itself
# an overlay on a read-only pre-Gaston image. Nothing here opens
# vm/win98.qcow2 or touches a libvirt domain -- the development guest and
# these never share a disk.
#
# HARDWARE COPIED FROM THE libvirt DOMAIN, NOT FROM runvm.sh. The disk has a
# driver for an ne2k_isa at 0x200/irq 3 and for nothing else: runvm.sh's
# pcnet boots to "network adapter not working" (see the note there).
#
# PORTS, per instance N:
#   host 127.0.0.1:74N1 -> guest 7401    gremote, once installed
#   spice 127.0.0.1:591N                 to watch it: remote-viewer spice://...
# The guest reaches the HOST at 10.0.2.2 (slirp), so a bridge for instance N
# listens on the host's loopback and the guest's gaston.ini says 10.0.2.2.
set -euo pipefail

. "$(dirname "${BASH_SOURCE[0]}")/../vmlib.sh"
DIR="$REPO/vm/scratch"
# BASE picks the image a NEW instance overlays; an existing disk keeps
# whatever it was made from. tester-base.qcow2 has the kit installed.
BASE="$(realpath -m "${BASE:-$DIR/base.qcow2}")"  # qemu-img reads a relative backing path against the OVERLAY

die() { echo "scratchvm: $*" >&2; exit 1; }

inst() {
    case "${1:-}" in [1-9]) ;; *) die "instance must be 1-9, got '${1:-}'" ;; esac
    N="$1"
    I="$DIR/inst-$N"
    DISK="$I/disk.qcow2"
    SOCK="$I/qmp.sock"
    PIDF="$I/qemu.pid"
    GPORT="74${N}1"
    SPICE="591${N}"
}

running() { [ -f "$PIDF" ] && kill -0 "$(cat "$PIDF")" 2>/dev/null; }

cmd_start() {
    inst "$1"
    local iso="${2:-$DIR/kit.iso}"
    [ -f "$BASE" ] || die "no $BASE -- it is a qcow2 overlay on a Windows 98 install (see the header of this script)"
    [ -f "$iso" ] || die "no CD image $iso"
    running && die "instance $N is already running (pid $(cat "$PIDF"))"
    mkdir -p "$I"
    [ -f "$DISK" ] || qemu-img create -q -f qcow2 -F qcow2 -b "$BASE" "$DISK"
    rm -f "$SOCK"
    qemu-system-i386 \
        -machine pc-i440fx-9.2 \
        -cpu pentium2 \
        -m "${MEM:-32}" \
        -drive file="$DISK",format=qcow2,if=ide,index=0,media=disk \
        -drive file="$iso",format=raw,if=ide,index=2,media=cdrom,readonly=on \
        -boot order=c \
        -vga cirrus \
        -netdev user,id=n0,hostfwd=tcp:127.0.0.1:"$GPORT"-:7401 \
        -device ne2k_isa,netdev=n0,iobase=0x200,irq=3,mac=52:54:00:ab:cd:0"$N" \
        -rtc base=localtime \
        -serial file:"$I/serial.log" \
        -qmp unix:"$SOCK",server=on,wait=off \
        -spice port="$SPICE",addr=127.0.0.1,disable-ticketing=on \
        -display none \
        -name "gaston-scratch-$N" \
        -pidfile "$PIDF" \
        -daemonize
    echo "instance $N up: pid $(cat "$PIDF"), gremote 127.0.0.1:$GPORT, spice $SPICE"
    echo "  drive it with: QMP_SOCK=$SOCK python3 tools/vm/qmp.py shot x.ppm"
}

cmd_stop() {
    inst "$1"
    if running; then
        local pid; pid="$(cat "$PIDF")"
        QMP_SOCK="$SOCK" python3 "$REPO/tools/vm/qmp.py" quit >/dev/null 2>&1 \
            || kill "$pid" 2>/dev/null || true
        for _ in $(seq 50); do kill -0 "$pid" 2>/dev/null || break; sleep 0.1; done
        kill -0 "$pid" 2>/dev/null && kill -9 "$pid"
        echo "instance $N stopped"
    else
        echo "instance $N was not running"
    fi
    rm -f "$PIDF" "$SOCK"
}

cmd_reset() {
    inst "$1"
    cmd_stop "$N"
    # Kept aside rather than deleted: the disk of a run that went wrong is
    # the evidence of how.
    if [ -f "$DISK" ]; then
        mv "$DISK" "$I/disk.qcow2.discarded-$(date +%Y%m%d-%H%M%S)"
    fi
    echo "instance $N reset: the next start is a scratch system"
}

cmd_status() {
    local n
    for n in 1 2 3 4 5 6 7 8 9; do
        inst "$n"
        [ -d "$I" ] || continue
        if running; then
            echo "$n: running pid $(cat "$PIDF")  gremote :$GPORT  spice :$SPICE"
        else
            echo "$n: stopped$([ -f "$DISK" ] && echo ", disk kept")"
        fi
    done
}

cmd_env() {
    inst "$1"
    echo "export QMP_SOCK=$SOCK GREMOTE_PORT=$GPORT"
}

case "${1:-}" in
    start)  shift; cmd_start "$@" ;;
    stop)   cmd_stop "${2:-}" ;;
    reset)  cmd_reset "${2:-}" ;;
    status) cmd_status ;;
    env)    cmd_env "${2:-}" ;;
    *)      sed -n '2,12p' "$0" | sed 's/^# \{0,1\}//'; exit 2 ;;
esac
