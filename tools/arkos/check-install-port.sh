#!/usr/bin/env bash
# Isolated package/upgrade checks; never write /roms or run packaged binaries.
set -euo pipefail
repo=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")/../.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
mkdir -p "$work/repo/tools/arkos/port" "$work/repo/deploy" "$work/ports/brotracker"
cp -a "$repo/deploy/arkos" "$work/repo/deploy/"
cp "$repo/tools/arkos/port/BroTracker Terminal.sh" "$repo/tools/arkos/port/BroTracker Diagnostics.sh" "$repo/tools/arkos/port/BroTracker MIDI Connect.sh" "$work/repo/tools/arkos/port/"
cp "$repo/tools/arkos/midi-connect.py" "$work/repo/tools/arkos/"
# Change only the destination in a disposable copy; production paths stay fixed.
sed "s|^ports=/roms/ports$|ports=$work/ports|" "$repo/tools/arkos/install-port.sh" > "$work/repo/tools/arkos/install-port.sh"
export HOME="$work/user-home" XDG_DATA_HOME="$work/persistent-data"
printf '[btx]\nschema_version=1\nnew_pattern_length=64\n[logging]\nmode=debug\npreserve_last=5\n[editing]\nvalue_step_direction=reversed\n[audio]\noutput=pt8211\n[midi]\noutput_channel=9\n[display]\nrow_numbering=h0\n[diagnostics]\nbridge_audible_test=yes\n[midi_connect]\ndestination=h4midi\n' > "$work/config-original"
installer="$work/repo/tools/arkos/install-port.sh"
app="$work/ports/brotracker"
new_launcher="$work/ports/BroTracker Terminal.sh"
legacy_launcher="$work/ports/BroTracker.sh"
printf "preserved backup\n" > "$work/ports/BroTracker.sh.bak.saved"
printf 'user data\n' > "$app/user-song.json"
printf 'unrelated executable\n' > "$app/custom-tool"
cp "$app/user-song.json" "$work/user-original"
cp "$app/custom-tool" "$work/tool-original"
# A genuinely clean install must succeed using only delivered package files.
bash "$installer" > "$work/clean-install" 2>&1
for file in BroTrackerTerminal BroTrackerAlsaBridge launch.sh config/config.ini.example SHA256SUMS assets/dummy_my_tune.json assets/fonts/brotracker.btf assets/fonts/brotracker.bfm assets/fonts/terminus/ter-u12n.bdf assets/fonts/terminus/ter-u14n.bdf assets/fonts/terminus/ter-u14b.bdf assets/fonts/terminus/OFL-bitmap.txt assets/fonts/terminus/SOURCES.md assets/translations/en_US.ini assets/icons/disable-cross-1.png assets/icons/font-preview-warning.svg licenses/stb_image.txt licenses/NanoSVG.txt; do
    cmp "$repo/deploy/arkos/$file" "$app/$file"
done
(cd "$app" && sha256sum -c SHA256SUMS)
[[ ! -e "$app/config/config.ini" ]]
[[ ! -e "$app/config/midi-connect.ini" ]]
printf '[midi_connect]\ndestination=fm1\n' > "$work/midi-config-original"
cp "$work/midi-config-original" "$app/config/midi-connect.ini"
cp "$work/config-original" "$app/config/config.ini"
# Remove only fixture launchers so the upgrade backup assertions start as before.
rm -- "$new_launcher" "$work/ports/BroTracker Diagnostics.sh" "$work/ports/BroTracker MIDI Connect.sh"
# Missing MIDI helper must reject before touching the installed user files.
mv "$work/repo/tools/arkos/midi-connect.py" "$work/midi-helper.saved"
if bash "$installer" > "$work/missing-midi" 2>&1; then echo 'Accepted missing MIDI helper' >&2; exit 1; fi
grep -q 'MIDI helper is missing' "$work/missing-midi"
cmp "$app/config/config.ini" "$work/config-original"
cmp "$app/config/midi-connect.ini" "$work/midi-config-original"
mv "$work/midi-helper.saved" "$work/repo/tools/arkos/midi-connect.py"
# Missing config must fail preflight; the test must never repair the package.
mv "$work/repo/deploy/arkos/config/config.ini.example" "$work/template.saved"
if bash "$installer" > "$work/missing-config" 2>&1; then echo 'Accepted missing config example' >&2; exit 1; fi
grep -q 'Package file is missing: config/config.ini.example' "$work/missing-config"
mv "$work/template.saved" "$work/repo/deploy/arkos/config/config.ini.example"
# Corruption must also reject before replacing anything.
printf 'corrupt executable' >> "$work/repo/deploy/arkos/BroTrackerTerminal"
if bash "$installer" > "$work/corrupt-package" 2>&1; then echo 'Accepted corrupt package' >&2; exit 1; fi
grep -q 'Package checksum verification failed' "$work/corrupt-package"
cp "$repo/deploy/arkos/BroTrackerTerminal" "$work/repo/deploy/arkos/BroTrackerTerminal"
# Restore the legacy fixture after clean installation.
printf 'old launcher\n' > "$legacy_launcher"
printf 'old executable\n' > "$app/BroTrackerArkOSUI"
# Simulate sudo installation for a non-root runtime account, without group changes.
mkdir -p "$work/advisory-bin"
cat > "$work/advisory-bin/getent" <<'STUB'
#!/bin/bash
[[ ${TEST_NO_DIALOUT:-0} == 0 && "$*" == 'group dialout' ]] && echo 'dialout:x:20:'
STUB
cat > "$work/advisory-bin/id" <<'STUB'
#!/bin/bash
[[ "$*" == '-nG ark' ]] || exit 1
echo "ark video ${TEST_GROUPS:-}"
STUB
chmod +x "$work/advisory-bin/"*
PATH="$work/advisory-bin:$PATH" SUDO_USER=ark USER=root bash "$installer" > "$work/advisory" 2>&1
grep -q 'runtime user ark lacks dialout' "$work/advisory"
grep -q 'sudo usermod -aG dialout ark' "$work/advisory"
grep -q 'restart existing sessions or reboot' "$work/advisory"
[[ ! -e "$app/BroTrackerArkOSUI" ]]
backups=("$work/ports/"BroTracker.sh.bak.*)
[[ ${#backups[@]} == 2 ]]
[[ ! -e "$legacy_launcher" ]]
[[ -f "$new_launcher" ]]
old_backup=$(find "$work/ports" -name 'BroTracker.sh.bak.*' ! -name '*.saved')
printf 'old launcher\n' | cmp - "$old_backup"
for file in BroTrackerTerminal BroTrackerAlsaBridge launch.sh config/config.ini.example SHA256SUMS assets/dummy_my_tune.json assets/fonts/brotracker.btf assets/fonts/brotracker.bfm assets/fonts/terminus/ter-u12n.bdf assets/fonts/terminus/ter-u14n.bdf assets/fonts/terminus/ter-u14b.bdf assets/fonts/terminus/OFL-bitmap.txt assets/fonts/terminus/SOURCES.md assets/translations/en_US.ini assets/icons/disable-cross-1.png assets/icons/font-preview-warning.svg licenses/stb_image.txt licenses/NanoSVG.txt; do
    cmp "$repo/deploy/arkos/$file" "$app/$file"
done
for file in BroTrackerTerminal BroTrackerAlsaBridge launch.sh; do
    [[ $(stat -c %a "$app/$file") == 755 ]]
done
cmp "$repo/tools/arkos/port/BroTracker Terminal.sh" "$new_launcher"
[[ $(stat -c %a "$new_launcher") == 755 ]]
cmp "$repo/tools/arkos/port/BroTracker Diagnostics.sh" "$work/ports/BroTracker Diagnostics.sh"
[[ $(stat -c %a "$work/ports/BroTracker Diagnostics.sh") == 755 ]]
cmp "$repo/tools/arkos/port/BroTracker MIDI Connect.sh" "$work/ports/BroTracker MIDI Connect.sh"
cmp "$repo/tools/arkos/midi-connect.py" "$app/midi-connect.py"
[[ $(stat -c %a "$work/ports/BroTracker MIDI Connect.sh") == 755 ]]
cmp "$app/user-song.json" "$work/user-original"
cmp "$app/custom-tool" "$work/tool-original"
# Repeated update backs up only the new entry and preserves legacy backups.
bash "$installer"
backups=("$work/ports/"BroTracker.sh.bak.*)
[[ ${#backups[@]} == 2 ]]
new_backups=("$work/ports/"BroTracker\ Terminal.sh.bak.*)
[[ ${#new_backups[@]} == 1 ]]
midi_backups=("$work/ports/"BroTracker\ MIDI\ Connect.sh.bak.*)
[[ ${#midi_backups[@]} == 1 ]]
[[ ! -e "$legacy_launcher" ]]
printf "preserved backup\n" | cmp - "$work/ports/BroTracker.sh.bak.saved"
cmp "$app/user-song.json" "$work/user-original"
cmp "$app/custom-tool" "$work/tool-original"
# A failed new-launcher install must retain and back up the legacy entry.
printf 'legacy retained on failure\n' > "$legacy_launcher"
mkdir "$work/bin"
cat > "$work/bin/install" <<'STUB'
#!/bin/bash
if [[ "${@: -1}" == *"/BroTracker Terminal.sh" ]]; then exit 42; fi
exec /usr/bin/install "$@"
STUB
chmod +x "$work/bin/install"
if PATH="$work/bin:$PATH" bash "$installer" > "$work/failure" 2>&1; then
    echo 'Expected launcher installation failure' >&2; exit 1
fi
printf 'legacy retained on failure\n' | cmp - "$legacy_launcher"
failed_backup=$(find "$work/ports" -name 'BroTracker.sh.bak.*' ! -name '*.saved' ! -path "$old_backup")
printf 'legacy retained on failure\n' | cmp - "$failed_backup"
# When both entries exist, successful upgrade retains one active launcher.
bash "$installer"
[[ ! -e "$legacy_launcher" && -f "$new_launcher" ]]
cmp "$repo/tools/arkos/port/BroTracker Terminal.sh" "$new_launcher"
printf "preserved backup\n" | cmp - "$work/ports/BroTracker.sh.bak.saved"
backup_count=$(find "$work/ports" -name '*.bak.*' | wc -l)
# An unsafe obsolete destination must reject the upgrade before any writes.
ln -s "$work/user-original" "$app/BroTrackerArkOSUI"
if bash "$installer" > "$work/error" 2>&1; then echo 'Accepted obsolete symlink' >&2; exit 1; fi
grep -q 'Refusing a symlink destination' "$work/error"
[[ $(find "$work/ports" -name '*.bak.*' | wc -l) == "$backup_count" ]]
cmp "$app/user-song.json" "$work/user-original"
# Direct and Ports launchers must resolve the current packaged executable.
grep -q 'exec ./BroTrackerTerminal' "$app/launch.sh"
grep -q 'BROTRACKER_APPEND_LOG=1 ./BroTrackerTerminal' "$new_launcher"
! grep -q 'BroTrackerArkOSUI' "$app/launch.sh" "$new_launcher"
# Membership and absent group suppress the advisory; root is not assumed runtime.
rm -- "$app/BroTrackerArkOSUI" # remove the disposable unsafe-destination fixture
PATH="$work/advisory-bin:$PATH" TEST_GROUPS=dialout SUDO_USER=ark USER=root bash "$installer" > "$work/member" 2>&1
! grep -q 'Advisory:' "$work/member"
PATH="$work/advisory-bin:$PATH" TEST_NO_DIALOUT=1 SUDO_USER=ark USER=root bash "$installer" > "$work/no-group" 2>&1
! grep -q 'Advisory:' "$work/no-group"
PATH="$work/advisory-bin:$PATH" SUDO_USER=root USER=root bash "$installer" > "$work/unknown-user" 2>&1
grep -q 'runtime user is unknown' "$work/unknown-user"
cmp "$work/repo/deploy/arkos/config/config.ini.example" "$app/config/config.ini.example"
cmp "$app/config/config.ini" "$work/config-original"
cmp "$app/config/midi-connect.ini" "$work/midi-config-original"
# The new entry/helper receive the same unsafe-destination protection.
for target in "$work/ports/BroTracker MIDI Connect.sh" "$app/midi-connect.py"; do
    mv "$target" "$work/midi-target.saved"
    ln -s "$work/user-original" "$target"
    if bash "$installer" > "$work/unsafe-midi" 2>&1; then echo 'Accepted MIDI symlink destination' >&2; exit 1; fi
    grep -q 'Refusing a symlink destination' "$work/unsafe-midi"
    cmp "$app/config/config.ini" "$work/config-original"
    rm -- "$target"
    mv "$work/midi-target.saved" "$target"
done
echo 'Installer/package upgrade and executable-relative user-config preservation checks passed (isolated temporary destination)'
