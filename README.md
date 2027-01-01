# BroTracker

BroTracker is an open-source, hardware-oriented realtime music sequencer for
live editing, jamming, sample playback and external MIDI instruments.
Tracker-style Pattern editing is central to the instrument. PAT and TUN both
require realtime editing. LIVE arrangement is a separate future design.

**Teensy-powered (HW). Human driven, AI-assisted (OpenAI).**

The project is designed and developed with AI assistance (OpenAI), under human
direction, review and hardware validation.

## How it works

**Teensy 4.1 runs the central BroTracker application.** It owns realtime
playback, scheduling and the musical clock. Audio and MIDI timing take priority
over screen updates and auxiliary work.

**BroTracker Terminal (BTX)** runs on Windows and ArkOS handhelds. It handles
visualization, user interaction, editing, file parsing, conversion and suitable
playback preparation. Teensy remains the authority for when events play.

Desktop Linux and macOS support are planned for the near future.
The existing Linux-based handheld implementation provides a
foundation for desktop Linux builds. Community contributions
are especially welcome for macOS porting, testing and validation.

Keeping internal sample audio and external MIDI instruments musically aligned
takes priority over minimizing audio latency alone. The design calls for
measuring or calculating path delays and compensating for stable offsets where
needed. Configurable MIDI delay has been exercised on specific audio/MIDI
setups. Automatic calibration and full timing qualification across routes
remain open. See [audio architecture](docs/TEENSY_AUDIO_ARCHITECTURE.md) and
[MIDI foundation](docs/MIDI_FOUNDATION.md).

## Current status

BroTracker is functional and in active development. Windows and ArkOS BTX
support native Tune and Pattern file workflows and realtime Pattern editing.
Production PAT playback loops the active Pattern and can hand off at a Pattern
boundary to a prepared target while playback continues. BTX supports accelerated
PAT browsing and keeps edits scoped to their Pattern context. Teensy provides
Sample playback, SD streaming and MIDI instrument foundations.

Production Teensy and BTX use binary-only USB application protocol 2.1 over CDC.
It includes priority STOP handling under device TX backpressure. BTX supports
contextual checkpoints and checked same-boot session recovery. Production accepts exactly 32 rows per
Pattern and requires BTT v2 for Tune playback and authoring. Offline tools can
validate and migrate BTT v1 files. Native BTX shows one 32-row view per Pattern
and numeric PAT labels. Complete Tune sequencing, seamless mode changes and
Sample slicing remain future work.
See [BTX controls](docs/BTX_CONTROLS.md), [native file formats](docs/FILE_FORMATS.md)
and the [development checklist](docs/TODO_LIST.md). The [Teensy resource report](docs/TEENSY_RESOURCE_OPTIMIZATION_REPORT.md) records the completed eight-channel, PSRAM-free Step 7 baseline and qualification.

## MOD and legacy formats

MOD import is designed as an integrated BroTracker feature. BTX will convert
imported content to native BroTracker formats before Teensy plays it. The
partially implemented conversion currently runs offline in the repository's
[MOD conversion tool](tools/mod_import/README.md). Integrated BTX import is
future work, and XM is deferred.

BroTracker's native architecture and realtime sequencing model take precedence.
Import maps features that fit native behavior and reports unsupported features
and approximations, including effects that have no native equivalent. Exact
legacy playback and reproduction of traditional desktop tracker workflows are
outside the project's goals.

## Runtime configuration

BTX reads `config/config.ini` beside the installed executable: Windows
`deploy/windows/config/config.ini`, ArkOS/dArkOS
`/roms/ports/brotracker/config/config.ini`. The launch working directory does not
matter. Missing config uses built-in defaults; `config.ini.example` is a template
only. Installers preserve the existing file. Remove the retired
`new_pattern_length` key manually. If it remains, strict validation rejects
the entire file and BTX uses built-in defaults. Restart BTX to apply edits.
See the [Windows](tools/windows/README.md#runtime-configuration) and
[ArkOS](tools/arkos/README.md#installed-runtime-configuration-arkos-and-darkos) guides.
The planned `keep_session_forever=false` directive is described in the
[Session lifecycle decision](docs/ARCHITECTURE_DECISIONS.md#d0069---session-validity-and-lifecycle).
It is unavailable in the current configuration schema.
Standalone MIDI Connect on Windows and dArkOS reads `[midi_connect]` from the shared
`config/config.ini`. It defaults to CME H4MIDI and can select M-VAVE FM-1,
the current test device. See the [Windows](tools/windows/README.md#standalone-midi-connect) and
[dArkOS](tools/arkos/README.md#selecting-the-midi-connect-destination) setup guides.

## Repository structure

- `firmware/teensy/` contains the realtime application and hardware integration.
- `src/core/` and `libraries/` contain shared tracker logic and reusable components.
- `ui/windows/` and `ui/arkos/` contain the BTX platform clients. `src/ui/` and
  `src/renderer/` contain shared UI and rendering code.
- `tools/` contains conversion, preview, packaging and diagnostic tools.
- `assets/`, `tests/` and `docs/` contain UI resources, automated checks and
  project documentation.

Start with the [documentation index](docs/README.md) and
[architecture decisions](docs/ARCHITECTURE_DECISIONS.md).

## Contributing

BroTracker is developed as an open-source community project. Contributions,
ideas and constructive discussions are welcome. The modular design allows for
optional instrument and hardware controller extensions alongside the open core.

## License

BroTracker is licensed under the GNU General Public License v3.0 (or later).
See [LICENSE](LICENSE).
