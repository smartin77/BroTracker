# Offline MOD conversion (partial semantics)

Build using the existing host CMake toolchain, from the repository root:

```powershell
cmake -S . -B build/mod-import -G Ninja
cmake --build build/mod-import --target BroTrackerModConvert BroTrackerModConversionTests
build/mod-import/BroTrackerModConvert.exe D:/audio/Trax/MOD/Joes04.mod NEW_LOCAL_DIRECTORY BroTracker/Mod/Joes04
```

Accepts four-channel, 31-slot `M.K.` input. A normal output directory contains
`<input-stem>.btt`, `sample<source-slot>.wav` and required `IMPORT.md`.
The third argument is the **final SD-relative directory**, without a leading
slash; WAV references include that directory even while output is only local.
No device connection or active Tune replacement occurs.

Existing output or `<output>.partial` is a collision (exit 1). Writes are closed,
reopened and compared before directory promotion. Failures after directory
creation retain `.partial` for diagnosis; no automatic overwrite.

The existing native BTT reader validates the converted document. Unsupported
effects, loops, default-volume and tuning limitations are explicit in the report;
native FX lanes remain empty. Instrument-only cells retain selection without a
note trigger. Pattern/order preservation does not imply runtime song sequencing.
8363 Hz/root 60 with period 428 mapped to note 60 is a consistent native anchor,
with a documented pitch approximation relative to PAL period playback. No
faithful-playback claim is made.

Conversion tests (no rendering or device access):

```powershell
ctest --test-dir build/mod-import -R '^BroTrackerModConversionTests$' --output-on-failure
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
