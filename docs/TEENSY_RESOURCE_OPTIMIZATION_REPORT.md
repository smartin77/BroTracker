# BroTracker
## Teensy 4.1 Production Resource Optimization Report
### Roadmap Step 7 — Measurement, Analysis and Optimization

## Executive summary

Step 7 established the resource budget for BroTracker’s eight-channel, PSRAM-free Teensy target and tested three focused improvements before further playback work. The final production link uses **14,336 B less Flash, 384 B less ITCM code and 17,440 B less static DTCM** than Step 7A. It retains eight ITCM banks and 223,744 B of static RAM2. The MIDI ring and Pattern notice FIFO account for the DTCM savings. A separate storage optimization removed a duplicate validation pass and reduced the median host-observed named overwrite from **47.698 to 40.785 ms** in six warmed trials per build.

The memory probe observed a 16,372 B cumulative stack watermark with 146,092 B of guarded headroom. It observed 1,536 B of committed heap and 299,008 B still uncommitted. These figures describe the exercised workloads and linked capacity. The deepest stack reservation and peak instantaneous live heap remain unknown. Qualification covered dense MIDI, active Sample streaming, USB traffic, Pattern transitions and reversible edits, STOP, Tune lifecycle and checked checkpoints. Sustained device TX saturation, physical dArkOS coverage for the priority STOP path, external MIDI/audio alignment and operation beyond eight channels remain outside that evidence.

## Production platform

The Teensy 4.1 uses an i.MX RT1062 Cortex-M7 at 600 MHz during qualification. The production PlatformIO target is `teensy41_dev`. RAM1 assigns sixteen 32 KiB FlexRAM banks in an 8/8 split. ITCM holds timing-sensitive code and linked unwind data. DTCM holds initialized data, BSS and the shared foreground/exception stack. RAM2 holds statically reserved DMA and foreground buffers, followed by the general heap. Linked EXTMEM occupancy is zero. The streaming budget includes eight playback channels and a separate audition ring.

Teensy owns realtime rendering, playback position and Pattern handoff, scheduled MIDI dispatch, and foreground SD Sample refill. BTX owns the editor, user interaction and suitable host-side preparation. USB application protocol 2.1 carries requests, telemetry, notices and transfers through bounded ownership paths. Audio must meet a block deadline while MIDI and Sample data must arrive in time for playback. Quotas, admission gates and audio-owner acknowledgements limit foreground interference even when the host pauses. [Memory placement](TEENSY_MEMORY_ARCHITECTURE.md) · [Audio architecture](TEENSY_AUDIO_ARCHITECTURE.md) · [USB contract](USB_APPLICATION_PROTOCOL.md)

## Method and engineering history

The sequence was to establish a reproducible link, inventory concrete consumers, derive requirements from current production behavior, and observe representative workloads. The owner then approved small changes with explicit preservation requirements. Native regressions checked deterministic behavior, physical tests exercised the affected path, and equivalent production links verified the savings. Temporary probes answered specific sizing questions and were removed from the production path. This kept unrelated qualification and speculative refactoring out of the decision.

In this report, **linked** means measured at build/link time, **observed** means captured in a named workload, and **modeled** means calculated under stated assumptions. Disassembly frame estimates describe individual paths. Theoretical remaining capacity comes from linker bounds and does not represent workload-proven reserves. Historical failure mechanisms and unanswered workload questions are identified separately.

| Step | Objective, action and disposition | Verification and scope |
| --- | --- | --- |
| 7A | Establish the production baseline at [cbbfd1d](https://github.com/smartin77/BroTracker/commit/cbbfd1d3eefe297eecbf4159170dee96adc6c12d), including priority STOP and pre-merge fixes. | Rebuilt production HEX matched prior deployment. Map replay matched the normal ELF. Runtime observations came from the prior run. The local PR #58 merge tree predates the additional priority STOP/review commit. |
| 7B | Analyze MIDI queue ownership, batch geometry, delay horizon and timer path. No production change. | Source and linked symbols established the 16 B entry and a conditional density model. Next decision required physical data. |
| 7C | Profile the production MIDI path with temporary instrumentation. Owner approved the physical continuation. | Stock polls gave sampled occupancy only. The temporary probe captured true high-water, timer classes and handoff costs. Dense and mixed fixtures informed the sizing decision. |
| 7D | Owner approved a 128-entry production ring with the same delay support. [09e1928](https://github.com/smartin77/BroTracker/commit/09e1928b38a0642b7d1ddf4920495523cf0efbe2) | Native scheduler tests retained a separate 1,024-slot stress case and exercised the production limit. Matched instrumented dense and mixed hardware windows preserved observed behavior. Production link confirmed the savings. |
| 7E | Investigate issue #50 on committed 7D. Owner disposition was **Cannot reproduce** for historical checkpoint blockage. [24ffd9d](https://github.com/smartin77/BroTracker/commit/24ffd9d4ae83ac827b8290150eb4dee70d45693f) documents the investigation. | Windows readiness and actual BTX edit/checkpoint and Load/Save runs reproduced the MIDI stall and transient Busy. Bounded checkpoint admission succeeded. |
| 7F | Establish what enters the USB TX queue and whether the production path justifies dedicated storage. No production change. | Source and temporary counters separated Pattern notices from packet and block paths. A read pause produced CDC backpressure. Queue observations did not establish the minimum safe capacity. |
| 7G | Owner approved O2, a typed FIFO retaining capacity and admission rules. [77decee](https://github.com/smartin77/BroTracker/commit/77deceecbeb75545c2b69bd8932568fb0cc226df) | Native FIFO/Pattern and binary BTT regressions, production and legacy build checks, and dense physical PAT, edit, reconnect, STOP and readback checks. Production link verified RAM1 and ITCM changes. |
| 7H | Owner approved O1, carrying the raw CRC out of the initial named-target validation. [0286fb8](https://github.com/smartin77/BroTracker/commit/0286fb84d8c7658f4b4d77b7b822e223c70c58d8) | Fake-SD read accounting and byte-equivalence checks, physical CDC A/B overwrites and stale-CRC rejection, matched production footprints. |
| 7I | Profile stack, heap and static audio pool under selected production-path workloads. Temporary diagnostics only. | Startup, dense and mixed playback, Tune lifecycle, transfers, editing and checkpoint continuation; restored unchanged 7H production artifact. Limits include pre-paint stack use and unmeasured instantaneous heap peak. |

## MIDI scheduling and queue capacity

The original 1,024 slots reserved 16,384 B. A generic model allowed 16 commands per 128-frame block over the 160 ms compensation horizon, plus margin, giving 928 entries rounded to 1,024. Current production admission limits tempo to 300 BPM. At four rows per quarter note, rows are at least 50 ms apart. At 44,100 Hz a render block spans about 2.9025 ms. Eight channels can generate up to 16 entries at a row boundary when previous-row releases coincide with incoming commands. Adjacent boundaries cannot both sustain that burst under current cell semantics. Counting arrivals with two blocks of service margin gave modeled populations of 16, 24 and 40 at 25, 82 and 160 ms, and an allowance of 32 at zero delay including control releases. Those estimates depend on timely service and current event semantics.

| Effective delay | Dense peak, 7C and 7D | Timer elapsed share, 7C → 7D | Dispatch-class mean, 7C → 7D |
| ---: | ---: | ---: | ---: |
| 0 ms | 16 | 1.132% → 1.104% | 4.010 → 4.001 µs |
| 25 ms | 16 | 1.148% → 1.120% | 3.971 → 3.963 µs |
| 82 ms | 24 | 1.166% → 1.139% | 3.975 → 3.959 µs |
| 160 ms | 40 | 1.174% → 1.148% | 3.977 → 3.963 µs |

![MIDI occupancy and original and final capacities](assets/resource-optimization/midi.svg)

The approved 128 entries reserve 2,048 B and give 88 slots above the observed dense peak, allowing margin for workload and service variation. The reduction saved 14,336 B of linked DTCM and 64 B of ITCM code, while retaining the 160 ms compensation range. Forty is an observed peak and the conditional model result at 160 ms. Arbitrary transport refusal, IRQ starvation and future command density remain outside that sizing result.

Timer readings are elapsed instrumented intervals at a nominal 10 kHz service cadence and may include preemption. In a separate 7C 160 ms interval, nonempty waiting averaged 1.053 µs and dispatch/lifecycle averaged 1.239 µs, with an attributed maximum of 3.232 µs for that class. In the dense delay matrix, USB submission averaged 1.36–1.37 µs. Balanced WinMM ON/OFF counts verified host delivery for those runs. Physical receiver jitter and alignment to audible output were not measured. [MIDI design](MIDI_FOUNDATION.md)

## Issue #50 — checkpoint admission

In the controlled readiness trials, closing or omitting the WinMM consumer reproduced MIDI completion stall/cleanup and transient storage Busy. Bounded WaitReady returned OK in 39.23–79.40 ms for the Busy cases. In a separate Windows BTX trial series under varied receiver conditions, four runs verified changed checkpoint acknowledgements in 329–421 ms from the STOP request and exercised Load/Save entry. The BTX captures did not establish that fault 8 was latched at storage admission in every trial. The historical checkpoint and Load/Save blockage was not reproduced. The owner recorded **Cannot reproduce**. The production binary checkpoint workflow likely mitigates the historical admission problem. Its original root cause remains unconfirmed and the MIDI completion stall remains reproducible. [Issue #50](https://github.com/smartin77/BroTracker/issues/50) · [Project disposition](TODO_LIST.md#btx-005)

## USB TX — typed Pattern notices (O2)

The generic byte-oriented FIFO reserved 6,144 B of payload plus descriptor and control storage. Production used it for Pattern notices. Ordinary responses use application packet ownership and the encoded TX suffix, while block transfers use paced senders and transfer credits. Step 7F observed zero queued notices during idle, readback and Diagnostics bursts; stopped sparse previews reached two notices (128 B of the old payload). During a 20 s host read pause, CDC returned 2,380,057 zero-progress calls while notice occupancy stayed at zero. That window did not exercise accumulating notices under congestion.

The ordinary admission gate reserves 44 entries, derived from five eight-entry allowances plus four extra entries. At 0–7 occupied entries the notice gate permits admission, subject to other owners. At 8–51 it pauses ordinary admission. Priority STOP has independent reply and matched audio acknowledgement ownership. An already-started encoded suffix still drains in wire order. O2 kept those contracts and stores whole typed records in FIFO order.

| Parameter | Generic | Typed |
| --- | ---: | ---: |
| Capacity | 51 | 51 |
| Queue object | 6,376 B | 3,272 B |
| Static DTCM saved | | 3,104 B |
| ITCM code reduced | | 320 B |

![Generic and typed Pattern notice storage](assets/resource-optimization/notice.svg)

The 51-entry FIFO uses 64 B per record plus 8 B of bookkeeping. A per-pass drain limit of eight gives a local bound and can repeat while TX is blocked. The owner retained capacity because the measured ordinary traffic did not constrain outstanding fan-out across consecutive blocked passes. [FIFO implementation](../src/bringup/binary_pattern_notice_queue.h) · [Protocol ordering](USB_APPLICATION_PROTOCOL.md)

## BTT named overwrite — one validation pass (O1)

Named overwrite validated the existing destination on open and then performed a second validation to obtain its raw CRC. Step 7H extracts that CRC during the existing validation. The change retains backup checks, rotation ordering, stale-target checks and independent verification of reopened output. The linked production resource totals were identical to 7G.

| Measurement | 7G | 7H |
| --- | ---: | ---: |
| Existing target validations, native fake SD | 2 | 1 |
| Existing target read calls, native fake SD | 144 | 72 |
| Existing target read volume, native fake SD | 6,624 B | 3,312 B |
| Median OPEN → ACCEPT, physical | 24.303 ms | 17.309 ms |
| Median OPEN → successful RESULT, physical | 47.698 ms | 40.785 ms |

![Named overwrite read work and physical host timings](assets/resource-optimization/btt.svg)

The deterministic regression used a 1,187 B target. Values count validator read calls and total bytes returned, including revisits. On physical Teensy the Windows CDC client ran six timed overwrites per build on the same SD card, with separate equal-name-length targets. Each series warmed up with one mixed overwrite to seed the backup, alternated dense and mixed BTT files, and pre-inspected each target. OPEN → ACCEPT improved by 6.994 ms (28.78%) and OPEN → RESULT by 6.913 ms (14.49%). Admission ranges were 24.191–41.041 and 16.875–17.665 ms; complete ranges were 47.250–64.061 and 40.169–41.321 ms. These host intervals include USB scheduling and storage/backup work. SdFat and card caches, file placement and the baseline outlier limit generalization. Isolated device validation execution and cold-cache timing remain unmeasured. [Storage code](../tools/btt/direct_storage.h) · [Native regression](../tests/test_btt_stopped_load.cpp)

## Stack, heap and audio pool

| Step 7I result | Bytes or blocks |
| --- | ---: |
| Linker-available RAM1 gap | 162,496 B |
| MPU stack guard | 32 B |
| Usable guarded stack interval | 162,464 B |
| Maximum observed stack watermark | 16,372 B |
| Minimum observed guarded headroom | 146,092 B |
| RAM2 theoretical heap capacity | 300,544 B |
| Maximum committed heap extent | 1,536 B |
| Sampled settled live allocator data | 1,096 B |
| Free committed top chunk | 440 B |
| Uncommitted heap capacity | 299,008 B |
| Observed peak AudioMemory pool occupancy | 3 of 8 blocks |

Production uses Teensyduino 1.62. Its Teensy 4.1 linker script places DTCM data through `_edata` at `0x20007ec0` and BSS through `_ebss` at `0x20018540`. Startup sets MSP to `_estack` at `0x20040000`. The descending stack shares MSP between foreground and handlers. A basic hardware frame uses 32 B, an extended FP frame uses 104 B, and alignment can add 4 B. On the measured USB Bridge path, audio and MIDI ran at priority 208, with USB at 128 and SysTick/PendSV at 32. Higher-priority work can preempt where unmasked. The probe did not census nesting on other output routes.

The one-time startup paint ran after DTCM/MPU and basic board initialization, before USB and C++ constructors. It used the region above the guard and stopped 128 B below the active MSP. Foreground scans tracked the lowest changed word and included sampled MSP. Foreground and exception handling share MSP. An interrupt can add frames while foreground frames remain active. Lazy floating-point stacking may reserve space before writing it. Unwritten slots, matching paint values, early startup and the scan’s own stack use limit the watermark as a measure of peak stack-pointer depth. The probe added 1,024 B of Flash and 192 B of ITCM code, preserved static RAM1/RAM2 totals, reserved a 152 B snapshot frame before callees and added an 8 B `_sbrk` wrapper frame. No scan ran in the audio or MIDI callbacks.

The `_sbrk` wrapper tracked committed extent, and foreground allocator snapshots described settled chunks including allocator accounting. The 1,096 B figure is allocator-accounted space rather than requested payload. The 440 B sampled free top chunk describes sampled topology, with long-run fragmentation still open. **Peak instantaneous live heap allocation was not independently measured.** The static AudioStream pool and the Sample streaming pools sit outside the general heap. Linked allocator analysis found 8 B rounding, a 24 B minimum small chunk and an effective 4 B size charge before rounding for ordinary in-use chunks. Each completed boot recorded two nonzero break calls and zero break failures. The reviewed render, MIDI timer, USB ISR and Sample refill call paths showed no general-heap calls. Within-arena allocation activity remains outside the probe's event coverage.

The probe observed startup and restored checkpoints, three dense playback/STOP cycles, named Tune create/overwrite, mixed active refill and PAT transition, edits and undo, stopped mixed → dense → mixed Tune loading with Sample preparation, Pattern transfer/readback, Tune-map traffic and a verified changed contextual checkpoint. The cumulative watermark was 16,372 B in the dense and mixed captures and 16,356 B in the storage/lifecycle captures. These workloads do not establish exhaustive coverage or a worst-case bound.

## Realtime qualification

| Workload and instrumentation | Representative outcome |
| --- | --- |
| Pre-Step-7 Windows priority STOP, production protocol 2.1 | One physical audio-confirmed reply in 58 ms and clean close with unchanged checkpoint in 139 ms. Native modeled backpressure fixture admitted at 12 ms and applied at 15 ms; reply arrived at 53–518 ms depending on modeled TX recovery and write quantum. These are separate runs with different instrumentation. |
| 7C/7D matched temporary MIDI probes, mixed Sample/MIDI at 160 ms | About 8.77 s per window, 88 SD reads each, 4,072 frames minimum observed readiness and zero underruns. Read maxima 1,419/1,418 µs. Pattern source maxima 155,762/155,727 cycles; whole-graph boot-relative maxima 156,544/156,416 cycles. Verified PAT handoff, reversible live edit, mute, Pause/Continue, restart and audio-confirmed STOP; 7D observed 222 matched WinMM ON/OFFs. The mixed high-water inherited the prior dense peak of 40. |
| 7G typed FIFO production telemetry, dense MIDI | Nine-second host read hold across a PAT target replacement followed by ordered notifications and verified readback. Sparse edit/undo and same-boot stopped reconnect succeeded. Captured PERF maximum 128,225 cycles; 1,104 MIDI messages with no reported late, overflow, disconnect or transport failures. Separate Windows BTX STOP took 42 ms and reused unchanged checkpoint. |
| 7I temporary memory probe, mixed Sample/MIDI | Four active Sample voices, 32 Sample refill reads, 4,072 frames sampled minimum readiness per voice and 196 MIDI submissions. Greatest captured callback duration **155,482 cycles** against **1,741,496 cycles**. No reported underruns, audio-block allocation failures, MIDI transport failures or callback overruns. Legal USB queries, Pattern target upload, transition, reversible live edit/readback and priority STOP were checked. Changed checkpoint verification was a separate continuation workload. |

![Captured Step 7I mixed Pattern source callback against its budget](assets/resource-optimization/callback.svg)

The 7I maximum is 8.93% of the Pattern source callback budget. It is an elapsed callback observation. Total CPU utilization, whole-graph cost and output/IRQ work require their own measurements. Step 7 did not establish sustained physical device TX saturation with on-device frame retention. Native modeled backpressure and physical host read pauses cover different conditions.

## Consolidated production budget

| Resource | Step 7A | Final Step 7H | Change relative to 7A |
| --- | ---: | ---: | ---: |
| Flash including headers | 377,852 B | 363,516 B | −14,336 B (−3.79%) |
| ITCM code by size-tool accounting | 244,604 B | 244,220 B | −384 B (−0.16%) |
| ITCM banks | 8 | 8 | 0 (0%) |
| Static RAM1 / DTCM | 117,088 B | 99,648 B | −17,440 B (−14.89%) |
| Static RAM2 | 223,744 B | 223,744 B | 0 B (0%) |
| Available RAM1 gap | 145,056 B | 162,496 B | +17,440 B (+12.02%) |
| RAM2 heap capacity | 300,544 B | 300,544 B | 0 B (0%) |

![Production resource totals at 7A and 7H](assets/resource-optimization/production.svg)

![Linked DTCM savings bridge](assets/resource-optimization/dtcm.svg)

The linked Flash reduction occurred in 7D, alongside a smaller initialized DTCM layout. BSS uses runtime addresses without carrying the zero-filled bytes in the Flash image. Shrinking it can therefore leave Flash unchanged, as the 7G production totals illustrate. ITCM dropped by 64 B in 7D and 320 B in 7G. The final 244,220 B occupies 93.16% of the eight assigned banks by size-tool accounting, leaving 17,924 B by that convention (17,920 B after the separately linked 4 B `.fini`). The code still exceeds seven banks (229,376 B). Flash, DTCM and RAM2 budgets are distinct. Step 7A already includes the protocol 2.1 priority STOP and pre-merge fixes, so the earlier binary cutover is outside this comparison.

![Final bank allocation, observed stack and committed heap](assets/resource-optimization/memory.svg)

The 7H map places the usable stack at `0x20018560..0x20040000` and the heap at `0x20236a00..0x20280000`. The final DTCM gap contains the guard, observed stack and residual guarded headroom. Final RAM2 covers 524,288 B including static sections and the heap range. Heap capacity is a linker bound subject to allocator behavior. Major reservations below are object sizes; parent and child objects must not be added twice.

| Owner | Region | Reservation and role |
| --- | --- | --- |
| Sample streaming memory | RAM2 | 143,360 B for nine 8,192 B rings, sixteen 4,096 B prefixes and one 4,096 B read staging buffer |
| BTT load/save coordinator | RAM2 | 43,208 B for projection, candidate and serialization/validation workspaces |
| Legacy working session files | RAM2 | 10,509 B of fallback serialization scratch |
| USB CDC core | RAM2 | 4,096 B RX and 8,192 B TX |
| Link buffers and audio blocks | RAM2 | 3,200 B of link buffers and a 2,080 B eight-block audio pool |
| Pattern/audio owner and working view | DTCM | 14,272 B in `g_control` and 3,088 B in `g_working`; additional Pattern data lives in other owners |
| Resource path pool | DTCM | 10,240 B reserved |
| Working session and live visit | DTCM | 5,308 B and 5,184 B respectively |

![Selected static RAM2 consumers](assets/resource-optimization/ram2.svg)

Disassembly estimates identify startup/platform init at 10,080 B (+448 B on the direct restore path), RenderBlock at 6,688 B (+1,432 B on the ApplyLogicalRows branch), and PrepareCandidate at 5,696 B (+1,432 B on that branch). Callers, deeper calls, preemption and hardware stacking can contribute additional bytes. The local frames explain where scratch-lifetime work might help. They cannot be summed across unrelated branches to predict peak use.

There is room to evaluate synthesis, DSP and more instruments within the current architecture. Additional voices and 9–16 channels will change render cost, Sample reservations and refill pressure, MIDI arrival patterns and possibly notice fan-out. They need a linked resource budget and new physical timing and stress evidence. The eight-channel qualification gives no guarantee of sixteen-channel PSRAM-free operation.

## Closeout and deferred opportunities

The owner closed Step 7 after the targeted savings and qualification were accepted. The changes retained the production wire contract, eight channels without PSRAM and the same ITCM bank count. They provide resource and storage-time benefits within existing functionality. Step 8 remains the next implementation stage under D0063, simplifying playback and BTX navigation for fixed 32-row Patterns. Step 9 remains direct MOD import into native BTT v2. [Roadmap sequence](TODO_LIST.md#approved-implementation-roadmap) · [Architecture decisions](ARCHITECTURE_DECISIONS.md)

- **RAM1 vector alignment and initializer.** The historical link added 244 B of net read-only data and 780 B of net padding, with an estimated 47 B reduction needed before the table. The 7A map had pre-vector data ending at `0x2000b107` and table at `0x2000b400`, a verified 263 B reduction to reach `0x2000b000`. The 7H map independently puts the end at `0x20007907` and the table at `0x20007c00`, also 263 B from the preceding boundary at `0x20007800`. The 308 B recovery initializer merits an independent implementation and link experiment if approved. The possible 1,024 B step is unrealized.
- **Pattern notices.** Prove outstanding fan-out under physical blockage before shrinking capacity or changing admission. A modeled 40 B record representation needs range, copy-cost and link checks.
- **Static pools and scratch.** Measure path and Sample pool occupancy before resizing. Review startup and render frames, scratch lifetimes and Pattern duplication across playback, publication, checkpoint and restore ownership.
- **Targeted timing and heap.** If needed, isolate foreground execution and CDC service/tail latency, correlate external MIDI and audio, and use per-allocation profiling for instantaneous peaks and long-duration fragmentation.

These opportunities remain optional and owner-scoped. [Deferred work and pending qualification](TODO_LIST.md)

## Human-directed AI engineering

The owner set scope, approved changes and hardware work, accepted results and retained control of Git operations. ChatGPT served as technical lead and independent reviewer of actual diffs and evidence. Codex implemented scoped tasks and gathered the agreed code, link and physical verification. The maintained architecture decisions and wire documentation recorded durable constraints so each task could be reproduced and reviewed against the same source of truth.

The MIDI analysis produced a model but left capacity untouched until the physical dense and mixed runs supported a decision. USB profiling supported typed storage while the absence of a proven congestion bound kept capacity at 51. The memory probe supported closing the stage while the vector-table initializer remained a separate candidate. Those boundaries kept measured improvements attributable to their individual changes.

## Evidence and reproducibility

The tracked source, commit identities, workload definitions, tables and chart generator data make the conclusions readable from this repository. Step 7I checked the retained 7H production ELF and mapped replay against the 7H artifacts. Restoration used production HEX SHA-256 `6CF3FDDAFFA8BA29765A5A50E86BDFB9BD698A430E2099554C53BC3DB4D714CB` and checked device responses. Internal Flash readback was outside that verification. The final continuation boot matched intake device settings and retained the authorized mixed test session and changed checkpoint.

Historical raw data is local-only under `_backyard/`. These directory names identify provenance even when the raw files are unavailable to readers.

| Source directory under `_backyard/` | Primary records |
| --- | --- |
| teensy-production-resource-baseline | REPORT.md, firmware.map, build.log, sections.txt, symbols.txt |
| teensy-midi-scheduling-resource-analysis | REPORT.md and the static density model |
| teensy-midi-runtime-profiling; teensy-midi-queue-capacity | REPORT.md in each, dense-mixed-summary.json, 7D firmware.map |
| midi-completion-stall-issue-50 | REPORT.md and readiness/BTX traces |
| teensy-usb-tx-queue-profiling; teensy-usb-tx-typed-queue | REPORT.md in each, 7G firmware.map, bench-physical.json and realtime-telemetry.json |
| btt-named-overwrite-validation | REPORT.md, firmware.map, timing-summary.json, physical-before.json and physical-after.json |
| teensy-stack-heap-profiling | REPORT.md, measurement-summary.json, production-frame-estimates.csv |
| binary-usb-production-cutover; binary-usb-protocol-optimization; pre-merge-review; priority-stop-backpressure | Historical configuration, deployment provenance and scoped backpressure evidence in REPORT.md and retained traces |

Regenerate all eight SVGs from the repository root with `python docs/assets/resource-optimization/generate.py`. [Chart data](assets/resource-optimization/data.json) · [Generator](assets/resource-optimization/generate.py)
