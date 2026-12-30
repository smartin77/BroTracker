#!/usr/bin/env bash
# Validate the linked protocol before installing or accepting a terminal.
set -euo pipefail
export LC_ALL=C
terminal=$1

if ! nm -C --defined-only "$terminal" | awk '
    / [Tt] BroTracker::BinaryBtt::Link::StartHost\(/ { start=1 }
    / [Tt] BroTracker::BinaryUsb::Host::Receive\(/ { receive=1 }
    / [Tt] BroTracker::BinaryUsb::Decoder::Feed\(/ { decode=1 }
    END { exit !(start && receive && decode) }
'; then
    echo 'Binary USB v2 handshake or decoder missing from delivered BTX' >&2
    exit 1
fi

if ! strings "$terminal" | awk '
    /BTBULK1 (ENTER|READY) |BTTEST1 (HELLO|START|STOP)($| )|BTINS1 EDIT |BTMIDI1 SET |BTCLOCK1 (GET|SET) |BTPATTERN1 (BEGIN|CELL|END|GET|SNAPERR) [12] |BTWAVE1 (GET|RANGE|CANCEL) |BTBTT1 (EXPORT|RESTART|RECOVER|PREAD|PEXPORTED|HANDED) [A-Z0-9%]/ { legacy=1 }
    END { exit legacy }
'; then
    echo 'Legacy USB application protocol found or terminal strings could not be read' >&2
    exit 1
fi
