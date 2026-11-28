# Complete accepted-BTT SD session verification

Production format and limits: [BTSC v1](../../../docs/FILE_FORMATS.md#complete-accepted-btt-sd-session-btsc-version-1).
Raw evidence, report and cumulative patch: `build/sd-session-complete-btt/`.

Run with PlatformIO Python/pyserial and UCRT64 g++ available. The driver imports
the established BTT export wire/uploader/staging workflow; it never rewrites earlier
export evidence. Every physical action exclusively creates its own evidence folder.
No uncertain protocol/write/upload is automatically retried. Do not reuse a folder
or invoke this on the owner's original card.

1. `run.py prepare` creates a private fixture/path, independent codec Rewrite golden,
   fixed-path helper configuration and manifest. No device access.
2. `run.py preflight` verifies unique USB serial 17681760, actual dedicated card CID
   `6f0303534441424310aa001504018b00`, 61076480 sectors, FAT32/64-sector clusters,
   and IDLE. It confirms output route without STOP/load/save.
3. Build the generated helper with PlatformIO `-c build/sd-session-complete-btt/helper.ini
   -e teensy41`, then `run.py upload-helper`, `run.py stage`. Identity is rechecked.
   Legacy/recovery/invalid paths are inventoried; stage exclusively creates a fresh
   private fixture and verifies it. Recovery siblings prohibit archival/replacement.
   The helper can archive a canonical file in the private directory, but this
   driver's current checkpoint action deliberately requires all inventoried legacy
   files absent; a nonempty card needs separate review before musical replacement.
4. Build normal `teensy41_dev`; `run.py upload-normal` then `run.py exercise-initial`
   load the staged fixture and export with the real Windows BTX. Only positively
   inventoried exclusive-create collisions authorize the existing LOAD loop.
5. `run.py checkpoint` performs existing READY and stopped snapshot SAVE, requiring
   confirmed success and durable lineage. `run.py upload-normal-reboot` restarts the
   same normal image; `run.py reboot-export` requires SD session boot/view/lineage,
   performs no LOAD, exports with real BTX, and compares every input byte.
6. `run.py postboot-save` exercises explicit BTT Save. `run.py upload-helper-readback`
   installs the helper for read-only `run.py verify-saved-file`: original destination
   bytes must equal independent native Rewrite and have no recovery siblings.
7. `run.py upload-normal-final`, `run.py final` must restore/check normal firmware,
   board/card/build identity, IDLE and serial closed. A helper must never be left
   installed. Boot facts may explicitly be `unavailable`; no fabricated UUID.

The native tests use the real codec/store/loader/export client and isolated fake SD
for short/sync/close/reopen/corruption/capacity/promotion failures, unsupported FX,
unavailable resources and legacy reading. Run separate CMake Debug/Release roots
and verify actual optimized flags. `memory.py prepare/measure` reuses the existing
read-only HEAD archive/ELF measurement workflow, with this task's separate output.

No electrical power-cut test, physical listening, ArkOS hardware run, full flash
readback, FAT atomicity or realtime deadline guarantee is established by this tool.
The restart test uses normal firmware re-upload/reset; it does not claim a power
interruption during a write. Broader portable UI, automatic retained-document
checkpointing, ordinary working overlays and editing remain outside this slice.
