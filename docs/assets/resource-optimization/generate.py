"""Regenerate the documentation SVGs with Python 3 and the adjacent JSON."""
from html import escape
import json
from pathlib import Path

HERE = Path(__file__).resolve().parent
DATA = json.loads((HERE / "data.json").read_text(encoding="utf-8-sig"))
COLORS = {
    "canvas": "#0D1117",
    "card": "#161B22",
    "primary": "#F0F6FC",
    "secondary": "#8B949E",
    "grid": "#30363D",
    "positive": "#2DD4A0",
    "baseline": "#64748B",
    "static": "#F59E0B",
    "dynamic": "#A78BFA",
    "series": "#38BDF8",
    "error": "#F87171",
}


def chart(name, title, caption, panels):
    body = []
    y = 110

    def label(x, baseline, value, size=17, weight=400, color="primary"):
        body.append(
            f'<text x="{x}" y="{baseline}" font-size="{size}" '
            f'fill="{COLORS[color]}" font-weight="{weight}">{escape(value)}</text>'
        )

    label(32, 43, title, 26, 700)
    label(32, 72, caption, 15, color="secondary")
    for heading, maximum, unit, rows in panels:
        label(32, y, heading, 18, 700)
        y += 28
        for row, start, end, color, value in rows:
            label(32, y, row)
            body.append(f'<rect x="320" y="{y - 14}" width="420" height="15" rx="3" fill="{COLORS["grid"]}"/>')
            x = 320 + 420 * start / maximum
            width = 420 * (end - start) / maximum
            if width:
                body.append(f'<rect x="{x:.3f}" y="{y - 14}" width="{width:.3f}" height="15" fill="{COLORS[color]}"/>')
            label(756, y, value, 17, 700, "positive" if color == "positive" else "primary")
            y += 28
        label(320, y - 4, "0", 13, color="secondary")
        label(663, y - 4, f"{maximum:,} {unit}", 13, color="secondary")
        y += 35
    svg = [
        f'<svg xmlns="http://www.w3.org/2000/svg" width="940" height="{y - 12}" viewBox="0 0 940 {y - 12}" role="img">',
        f'<title>{escape(title)}</title><desc>{escape(caption)}</desc>',
        f'<rect width="100%" height="100%" fill="{COLORS["canvas"]}"/>',
        f'<rect x="12" y="12" width="916" height="{y - 36}" rx="12" '
        f'fill="{COLORS["card"]}" stroke="{COLORS["grid"]}"/>',
        '<g font-family="system-ui, sans-serif">',
        *body, '</g></svg>',
    ]
    (HERE / f"{name}.svg").write_text("\n".join(svg) + "\n", encoding="utf-8")


def row(label, value, unit, color="series"):
    return label, 0, value, color, f"{value:,} {unit}"


production = DATA["production"]
chart("production", "Teensy production resource comparison",
      "Step 7A and final 7H production links. Byte scales are local to each resource.",
      [(label, limit, "B", [row("Step 7A", before, "B", "baseline"), row("Final 7H", after, "B", "positive" if after < before else "static")])
       for label, limit, before, after in production])

dtcm_before, dtcm_after = production[2][2:]
midi_saving, notice_saving = DATA["dtcm_savings"]
intermediate = dtcm_before - midi_saving
chart("dtcm", "Static DTCM savings",
      "Floating bars show bytes removed from the previous linked total.",
      [("Production static DTCM", 120000, "B", [
          row("Step 7A", dtcm_before, "B", "baseline"),
          ("7D · MIDI queue reduction", intermediate, dtcm_before, "positive", f"−{midi_saving:,} B"),
          ("7G · Typed Pattern FIFO", dtcm_after, intermediate, "positive", f"−{notice_saving:,} B"),
          row("Final 7H", dtcm_after, "B", "static"),
      ])])

midi = DATA["midi"]
chart("midi", "MIDI queue occupancy by effective delay",
      "Eight-channel dense 300 BPM hardware fixture. Identical peaks in 7C and 7D.",
      [("Observed high-water · detail", midi["final"], "entries",
        [row(f"{delay} ms", peak, "entries") for delay, peak in midi["observations"]]),
       ("Configured capacity · common scale", midi["original"], "entries",
        [row("Original ring", midi["original"], "entries", "baseline"),
         row("Production ring", midi["final"], "entries", "series")])])

chart("notice", "Pattern notice queue storage",
      "Linked queue objects. Both versions retain 51 entries and reserve 44 for admission.",
      [("Static DTCM", 6500, "B",
        [row("Generic byte queue", DATA["notice"][0], "B", "baseline"),
         row("Typed FIFO", DATA["notice"][1], "B", "positive")])])

chart("btt", "Named BTT overwrite",
      "Read work from native fake SD. Host timing from six warmed physical trials per image.",
      [(label, limit, unit, [row("7G · Before", before, unit, "baseline"), row("7H · After", after, unit, "positive")])
       for label, limit, unit, before, after in DATA["btt"]])

memory = DATA["memory"]
bank, itcm, static_dtcm, guard, stack, residual, static_ram2, heap, uncommitted = memory
chart("memory", "Final internal RAM allocation",
      "Address order increases left to right within each region. Stack grows toward the guard.",
      [("ITCM: 0x00000000 to 0x00040000", bank, "B", [
          ("ITCM code (size tool)", 0, itcm, "static", f"{itcm:,} B"),
          ("ITCM tail (size tool)", itcm, bank, "positive", f"{bank - itcm:,} B"),
      ]),
       ("DTCM: 0x20000000 to 0x20040000", bank, "B", [
           row("Static DTCM", static_dtcm, "B", "static"),
           ("MPU guard (below pixel scale)", static_dtcm, static_dtcm + guard, "baseline", f"{guard} B"),
           ("Guarded headroom", static_dtcm + guard, bank - stack, "positive", f"{residual:,} B"),
           ("Observed stack at high end", bank - stack, bank, "dynamic", f"{stack:,} B"),
       ]),
       ("RAM2: 0x20200000 to 0x20280000", static_ram2 + heap + uncommitted, "B", [
           row("Static RAM2", static_ram2, "B", "static"),
           ("Observed committed extent", static_ram2, static_ram2 + heap, "dynamic", f"{heap:,} B"),
           ("Uncommitted heap capacity", static_ram2 + heap, static_ram2 + heap + uncommitted,
            "positive", f"{uncommitted:,} B"),
       ])])

chart("ram2", "Selected static RAM2 reservations",
      "Production linked objects, independent of observed runtime occupancy.",
      [("Object size", 150000, "B", [row(label, value, "B", "static") for label, value in DATA["ram2"]])])

callback, budget = DATA["callback"]
chart("callback", "Observed Pattern source callback",
      "Step 7I mixed probe. Maximum in captured PERF snapshots, not a worst-case bound.",
      [("Elapsed cycles within a single callback budget", budget, "cycles",
        [row("Captured maximum", callback, "cycles", "dynamic"),
         row("Callback budget", budget, "cycles", "baseline")])])
