# Offline MOD conversion (partial semantics)

Build using the existing host CMake toolchain, from the repository root:

```powershell
cmake -S . -B build/mod-import -G Ninja
cmake --build build/mod-import --target BroTrackerModConvert BroTrackerModConversionTests
build/mod-import/BroTrackerModConvert.exe D:/audio/Trax/MOD/Joes04.mod NEW_LOCAL_DIRECTORY BroTracker/Mod/Joes04
```

Accepts four-channel, 31-slot `M.K.` input. The host converter writes native
BTT v2 directly. A successful conversion publishes a single Tune directory
containing `<input-stem>.btt`, `sample<source-slot>.wav` and `IMPORT.md`.
The third argument is the **final SD-relative directory**, without a leading
slash; WAV references include that directory even while output is only local.
No device connection or active Tune replacement occurs.

Existing output or `<output>.partial` is a collision (exit 1). Writes are closed,
reopened and compared before atomic promotion to an absent destination. Failures
after staging retain `.partial` for diagnosis. The local filesystem must support
atomic directory promotion without replacement.

## Read-only USB diagnostic

`BroTrackerModDownload PORT SD_RELATIVE_MOD PRIVATE_LOCAL_DIRECTORY` uses the
existing USB 2.1 link to download an SD MOD while the device is Stopped. Supply
an absolute private host directory. The tool prints the verified host file,
source size and raw CRC32. Its optional `cancel` or `stop` argument exercises
the matching control during transfer. An explicit fresh run starts from byte
zero. Use the existing offline converter on the reported host path. This
diagnostic leaves the source, active Tune and session alone.

## Shared host workflow

The CLI uses the [shared workflow API](workflow.h). `PrepareImport` reads a
regular host-local source file of at most 8 MiB, parses and converts it, and
returns a prepared import with the validated native candidate, WAV bytes,
diagnostics and source counts. Failed preparation preserves the caller's
previous result. `PublishImport` writes the prepared files to a new local
directory. Both return a failure category and a message suitable for display.
The [staging client](staging_client.h) uses the verified, reservation-bound
SD download as input to `PrepareImport`. It submits the prepared bytes
serially and checks the manifest status through Ready. The client
retains the source path and CRC, import ID, CID, destination and manifest.
The native binary-link harness exercises it. Production CAPS currently
enable standalone download. SD publication and BTX Load/Save integration
remain pending. [Staging contract](../../docs/USB_APPLICATION_PROTOCOL.md#private-mod-import-staging)

`CompletedStaging()` records a successful observation for the client
instance. `ReadyObserved` is the latest checked STATUS on the admitting
connection. Missing or contradictory status and connection loss retire
the observation. Same-boot inspection can still retrieve retained facts.

Each 64-row MOD Pattern produces two independent 32-row Patterns, including
empty and identical halves. For source index `p` and `N` source Patterns,
the stable IDs are `p+1` for rows 0-31 and `p+1+N` for rows 32-63. The Order
List expands every occurrence to that pair, in sequence. The native limit
of 32 Patterns admits 16 source Patterns. The 1,024-entry native Order List
limit also applies to the expanded list. The parser admits at most 128 source
entries, so accepted MOD files expand to at most 256. Capacity failures occur
before staging a directory.

`IMPORT.md` records the BTT version, counts, stable ID mapping, Order Lists,
Sample facts and conversion limitations. The existing native BTT reader
validates the converted document. The report lists unsupported effects, loops,
default volume and tuning limitations. Native FX lanes remain empty. Instrument-only cells retain selection without a
note trigger. Pattern/order preservation does not imply runtime song sequencing.
8363 Hz/root 60 with period 428 mapped to note 60 is a consistent native anchor,
with a documented pitch approximation relative to PAL period playback. No
faithful-playback claim is made.

Conversion tests (no rendering or device access):

```powershell
ctest --test-dir build/mod-import -R '^BroTrackerMod(Import|Conversion|Workflow)Tests$' --output-on-failure
# Optional owner JOES04 source and existing generated output verification:
build/mod-import/BroTrackerModConversionTests.exe D:/audio/Trax/MOD/Joes04.mod LOCAL_JOES04_OUTPUT
```

The existing parser tests are separate (`BroTrackerModImportTests`).

Sample names use existing optional INST Name tag 6 for nonempty PCM slots only.
All nonblank labels are retained, including opaque/hexadecimal text; no
Description tag 7 is inferred. Name bytes use an explicit ISO-8859-1 assumption
(MOD declares no charset), converted to UTF-8 through the first NUL. Blank names
are omitted; nonzero bytes after that NUL and replaced control characters are
reported as lossy. All 22 original bytes plus readable decoded text are in
`IMPORT.md`, including text-only slots. No source name is length-truncated.
The host writer checks the existing 65,536-byte section and 1,048,576-byte total
document profile during composition preflight, before resizing/writing, rather
than truncating names. Existing BTT validation/acceptance rules are unchanged.

The current UI still derives Sample Name from the WAV basename. Stored Name
does not add UI/runtime/protocol behavior. Future user-written instrument
descriptions, including MIDI synth settings and patch notes, remain a separate
requirement; MOD supplies no separate Description data.
