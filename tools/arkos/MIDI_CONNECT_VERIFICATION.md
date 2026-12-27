# dArkOS MIDI Connect verification

Run the isolated tests from the checkout on Linux or WSL.

```sh
python3 -B tools/arkos/check-midi-connect.py
bash tools/arkos/check-install-port.sh
bash tools/arkos/check-port-launcher.sh
```

For a physical FM-1 run, use the same known-good Pattern, receiver channel
and audio route as the [qualification run](../../docs/MIDI_SUPPORT.md#m-vave-fm-1-qualification).
Prepare BTX with transport stopped. With Teensy unplugged, keep FM-1 and Wi-Fi
attached. Use `aconnect -l` and `amidi -l` to confirm that FM-1 is present.
Confirm the keeper is stopped with `--status` before using a staged helper.
Keep a single keeper on the normal runtime path so it can observe BTX health.

The following commands run on the handheld. Set `helper` to the installed
helper or an isolated staged copy with its own adjacent
`config/config.ini`. Confirm that `[midi_connect]` selects `fm1`.

```sh
helper=/roms/ports/brotracker/midi-connect.py
log=$(mktemp "$HOME/midi-connect-playback.XXXXXX")
nohup sh -c '
    date -Is
    sleep 60
    python3 -B "$1" || exit
    for delay in 10 20 20 20 20 20; do
        sleep "$delay"
        date -Is
        aconnect -l
        python3 -B "$1" --status
    done
' sh "$helper" </dev/null >"$log" 2>&1 &
printf 'Launch time %s; evidence %s\n' "$(date -Is)" "$log"
```

Use the printed launch time as +0 seconds.

| Time | Owner action |
| --- | --- |
| +0 to +30 s | Replace Wi-Fi with Teensy. Leave FM-1 attached. Open BTX and prepare the fixture with transport stopped. |
| +75 s | Press START and listen for FM-1 onset and releases. |
| +85 s | Press STOP. Confirm BTX reports STOPPED and cleanup complete. |
| +95 s | Unplug FM-1 while playback is stopped. Leave Teensy connected. |
| +105 s | Replug FM-1. Keep Teensy connected. |
| +130 s | Press START and listen again. |
| +140 s | Press STOP. Confirm STOPPED and cleanup complete. |
| +180 s or later | Exit BTX and replace Teensy with Wi-Fi. |

If BTX is still preparing the fixture at +75 s, keep transport stopped and
reschedule the playback windows. Record actual START, STOP and audible results.
Collect the launch evidence, keeper log and BTX log before rebooting. For
recovery, look for a verified route, missing FM-1, then a verified route with
fresh USB/address observations under the same keeper PID. The periodic
`aconnect -l` snapshots should show one selected subscription and any older
unrelated subscriptions still present. Match audible results with the BTX
transport timestamps. Verify status before terminating that specific keeper
with TERM when the test ends.

Repeat with `h4midi` or absent keeper configuration, H4MIDI externally powered
and the WASP connected for the default-path physical regression. Repeat both
playback windows if checking H4MIDI recovery as well.
