# Offline fixed 32-row BTT migration

Build the tool in an existing configured CMake build directory.

```powershell
cmake --build build --target BroTrackerBttMigrate
.\build\BroTrackerBttMigrate.exe "My Tune.btt"
.\build\BroTrackerBttMigrate.exe "My Tune.btt" "My Tune v2.btt"
```

On Linux use `./build/BroTrackerBttMigrate`. Omit the output path to preview
conversion and print the stable Pattern ID mapping without writing files.
Use a new output path to publish the conversion. The tool syncs and closes a
candidate in an exclusively acquired sibling staging directory, reopens it,
validates it using the shared BTT codec, and compares it against a fresh
conversion before publishing. The destination must be absent. Linux
publication requires hard-link support on the output filesystem. A staging
directory left by an interrupted run can be inspected and removed manually.

Keep the original file and a SHA-256 checksum before putting a converted copy
at its original path. This also keeps project-relative Sample references
working when the converted file is installed. Move or copy the named Tune
through the regular file workflow after verification. Retained `.btsession`,
`.bttwork` and draft files are outside this procedure. The tool expects a
standalone BTT payload, and boot and reconnect recover the accepted payload
without changing its version.

For a 32-row Pattern, the output retains the same ID and cell payload,
including all three FX lanes and OFF timing. For a 64-row Pattern, rows 1–32
keep the source ID and rows 33–64 receive a fresh ID from the source Tune's
next-Pattern counter. Allocation follows source directory order. Each Order
List occurrence expands independently into the same pair. The conversion
keeps Tune identity, metadata and instrument definitions, and leaves Sample
files at their existing paths.

The tool rejects 16-row and other unsupported geometries, overflows,
unresolved references, unknown resource bases and opaque extensions.
Unassigned FX IDs are preserved for Tunes with unchanged geometry. If any
Pattern splits, the tool rejects a Tune with any nonempty FX lane because an
unassigned ID could refer to a relocated row or Order List occurrence. The
current PAT player loops each selected 32-row Pattern independently. Full
arrangement playback of the converted Order List depends on future TUN
sequencing.
