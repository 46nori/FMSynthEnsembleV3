#!/usr/bin/env python3
"""Generate FM tone set ROM data (src/drivers/fm/tone/tone_set_<name>.inc) from banks/*.wopn.

  generate_tone_table.py              generate every set
  generate_tone_table.py gm xg        generate the named sets only
  generate_tone_table.py --list       list the sets

To add a set: put the WOPN and its readme in banks/ (see banks/README.md), add the license
text to licenses.py, and add a ToneSet to TONE_SETS below.
"""

from __future__ import annotations

import argparse
import re
import statistics
import sys
from dataclasses import dataclass
from pathlib import Path
from typing import Callable

from gm_names import GM_NAMES
from licenses import LICENSES
from wopn import (
    WopnInstrument,
    attenuation,
    clamp_note_offset,
    parse_wopn,
    round_half_away,
    wopn_to_tone,
)

ROOT = Path(__file__).resolve().parents[2]
BANKS = Path(__file__).resolve().parent / "banks"
TONE_DIR = ROOT / "src" / "drivers" / "fm" / "tone"

# Output layouts
#   program_map: Program N -> entry N. Bank 0 (MSB=0, LSB=0) only; all 128 programs are required.
#   banked:      every melodic bank, as FmToneRomEntry (msb, lsb, program, FmTone) sorted for
#                binary search. The TL trim that matches the level of the built-in tones is baked in.
KIND_PROGRAM_MAP = "program_map"
KIND_BANKED = "banked"


@dataclass(frozen=True)
class ToneSet:
    name: str            # output is tone_set_<name>.inc
    wopn: str            # file name in banks/
    upstream: str        # path in libOPNMIDI, written to the generated comments
    kind: str
    array: str           # C++ array name in the generated file
    license: str         # key of licenses.LICENSES
    level_trim: bool     # banked only: bake in the TL trim that matches the built-in tones
    header: tuple[str, ...]  # comment lines before the license text (without "// ")

    @property
    def output(self) -> Path:
        return TONE_DIR / f"tone_set_{self.name}.inc"


TONE_SETS = [
    ToneSet(
        name="gm",
        wopn="fmmidi.wopn",
        upstream="fm_banks/fmmidi.wopn",
        kind=KIND_PROGRAM_MAP,
        array="fm_tone_table",
        license="bsd3-fmmidi",
        level_trim=False,
        header=(
            "FM tone parameter table (General MIDI Level 1, 128 programs)",
            "Program Change N -> fm_tone_table[N] (note offset and 29-byte OPN register values)",
            "",
            "Instrument data provenance:",
            "  (1) fmmidi — hardcoded GM instruments in program.h",
            "      https://github.com/supercatexpert/fmmidi/blob/master/program.h",
            "  (2) libOPNMIDI — fm_banks/fmmidi.wopn (bank MSB=0, LSB=0), converted from (1)",
            "      https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/fmmidi.wopn",
            "      https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/fmmidi-readme.txt",
            "  (3) This file — OPN register bytes extracted from (2) by",
            "      tools/gen_tone_table/generate_tone_table.py",
            "",
            "License for instrument data in (1)–(3): BSD 3-Clause License",
            "  (also stated in fmmidi-readme.txt for the fmmidi.wopn bank)",
            "Full text (from https://github.com/supercatexpert/fmmidi/blob/master/license.txt):",
        ),
    ),
    ToneSet(
        name="xg",
        wopn="xg.wopn",
        upstream="fm_banks/xg.wopn",
        kind=KIND_BANKED,
        array="fm_tone_set_xg",
        license="mit-wohlstand",
        level_trim=True,
        header=(
            "FM tone set (XG), melodic banks only",
            "Each entry: msb, lsb, program, then FmTone { 29-byte OPN register values, TL trim,",
            "note offset (semitones) }. The register order is the same as fm_tone_table in",
            "tone_set_gm.inc. The TL trim matches the level of the built-in tones (see",
            "generate_tone_table.py). Tone names are not kept.",
            "",
            "Instrument data provenance:",
            '  (1) libOPNMIDI — fm_banks/xg.wopn by Vitaliy Novichkov "Wohlstand"',
            "      https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/xg.wopn",
            "      https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/readme.txt",
            "  (2) This file — OPN register bytes extracted from (1) by",
            "      tools/gen_tone_table/generate_tone_table.py xg",
            "",
            "License for instrument data in (1)-(2): MIT License",
            "  (stated in fm_banks/readme.txt for the xg.wopn bank)",
        ),
    ),
]


# ---------------------------------------------------------------- selection

def select_program_map(insts: list[WopnInstrument], spec: ToneSet) -> list[WopnInstrument]:
    by_index = {
        i.index: i
        for i in insts
        if not i.is_percussion and i.bank_msb == 0 and i.bank_lsb == 0 and i.bank_index == 0
        and 0 <= i.index < 128
    }
    missing = [n for n in range(128) if n not in by_index]
    if missing:
        raise ValueError(f"{spec.upstream}: missing melodic bank 0 programs: {missing}")
    return [by_index[n] for n in range(128)]


def select_banked(insts: list[WopnInstrument], spec: ToneSet) -> list[WopnInstrument]:
    """Melodic instruments with the same rules as the firmware's WopnReader.

    Empty slots are skipped, and when several banks share an MSB/LSB the first one wins.
    """
    banks: dict[int, list[WopnInstrument]] = {}
    for inst in insts:
        if not inst.is_percussion:
            banks.setdefault(inst.bank_index, []).append(inst)

    seen: set[tuple[int, int]] = set()
    result: list[WopnInstrument] = []
    for bank_index in sorted(banks):
        bank = banks[bank_index]
        address = (bank[0].bank_msb, bank[0].bank_lsb)
        if address in seen:
            continue
        seen.add(address)
        result.extend(i for i in bank if not i.blank)
    result.sort(key=lambda i: (i.bank_msb, i.bank_lsb, i.index))
    return result


# ---------------------------------------------------------------- formatting

def format_program_map(insts: list[WopnInstrument], spec: ToneSet) -> list[str]:
    if len(GM_NAMES) != 128:
        raise ValueError("internal GM table size mismatch")
    groups = ("0x30 DT_MULTI", "0x40 TL", "0x50 KS_AR", "0x60 DR", "0x70 SR", "0x80 SL_RR", "0x90 SSG-EG")
    lines: list[str] = []
    for no, inst in enumerate(insts):
        tone = wopn_to_tone(inst)
        lines += [
            f"    {{// No.{no} GM:{GM_NAMES[no]}",
            f"        // source: libOPNMIDI/{inst.source_label}",
            f"        {inst.note_offset}, // note offset (semitones)",
            "        {",
        ]
        for n, label in enumerate(groups):
            hex_values = ", ".join(f"0x{v:02x}" for v in tone[n * 4 : n * 4 + 4])
            lines.append(f"            {hex_values}, // {label}")
        lines.append(f"            0x{tone[28]:02x}                    // 0xb0 FB_CONNECT")
        lines += ["        },", "    },"]
    return lines


def builtin_attenuations() -> list[float]:
    """Effective attenuation of the 128 built-in tones, with the TL trim from fm_tl_trim.inc."""
    gm = next(s for s in TONE_SETS if s.kind == KIND_PROGRAM_MAP)
    insts = select_program_map(parse_wopn(BANKS / gm.wopn, gm.upstream), gm)
    text = (TONE_DIR / "fm_tl_trim.inc").read_text(encoding="utf-8")
    body = re.sub(r"//[^\n]*", "", text.split("= {", 1)[1])
    trims = [int(v) for v in re.findall(r"-?\d+", body)]
    if len(trims) != 128:
        raise ValueError(f"fm_tl_trim.inc: expected 128 values, found {len(trims)}")
    return [attenuation(wopn_to_tone(inst), trim) for inst, trim in zip(insts, trims)]


# Same conditions as ToneBank::MatchLevel() (src/synth/tone/ToneBank.cpp)
MIN_LEVEL_SAMPLES = 64
SILENT = 127.0


def level_trim(insts: list[WopnInstrument]) -> int:
    """TL trim that cancels the median level difference of the 0:0 bank from the built-in tones."""
    builtin = builtin_attenuations()
    diffs = []
    for inst in insts:
        if inst.bank_msb != 0 or inst.bank_lsb != 0:
            continue
        loaded = attenuation(wopn_to_tone(inst), 0)
        if loaded < SILENT and builtin[inst.index] < SILENT:
            diffs.append(loaded - builtin[inst.index])
    if len(diffs) < MIN_LEVEL_SAMPLES:
        return 0
    return max(-127, min(127, round_half_away(-statistics.median(diffs))))


def format_banked(insts: list[WopnInstrument], spec: ToneSet) -> list[str]:
    trim = level_trim(insts) if spec.level_trim else 0
    lines: list[str] = []
    for inst in insts:
        regs = ", ".join(f"0x{v:02x}" for v in wopn_to_tone(inst))
        lines.append(
            f"    {{{inst.bank_msb}, {inst.bank_lsb}, {inst.index}, "
            f"{{{{{regs}}}, {trim}, {clamp_note_offset(inst.note_offset)}}}}},"
        )
    return lines


KINDS: dict[str, tuple[Callable, Callable]] = {
    KIND_PROGRAM_MAP: (select_program_map, format_program_map),
    KIND_BANKED: (select_banked, format_banked),
}


def summary(spec: ToneSet, insts: list[WopnInstrument]) -> str:
    if spec.kind == KIND_BANKED:
        banks = len({(i.bank_msb, i.bank_lsb) for i in insts})
        return f"{len(insts)} tones in {banks} banks"
    return f"{len(insts)} programs"


def generate(spec: ToneSet) -> None:
    path = BANKS / spec.wopn
    if not path.is_file():
        raise FileNotFoundError(path)
    select, fmt = KINDS[spec.kind]
    insts = select(parse_wopn(path, spec.upstream), spec)

    header = list(spec.header)
    if spec.kind == KIND_BANKED:
        header.insert(1, f"{summary(spec, insts)}, sorted by (msb, lsb, program).")
    lines = [f"// {text}".rstrip() for text in header]
    lines += [f"// {text}".rstrip() for text in LICENSES[spec.license]]
    lines.append(f"static constexpr {'FmToneSource' if spec.kind == KIND_PROGRAM_MAP else 'FmToneRomEntry'} {spec.array}[] = {{")
    lines += fmt(insts, spec)
    lines.append("};")
    spec.output.write_text("\n".join(lines) + "\n", encoding="utf-8")
    print(f"wrote {spec.output} ({summary(spec, insts)} from {spec.upstream})")


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__, formatter_class=argparse.RawTextHelpFormatter)
    names = [s.name for s in TONE_SETS]
    parser.add_argument("sets", nargs="*", choices=names, help="sets to generate (default: all)")
    parser.add_argument("--list", action="store_true", help="list the sets and exit")
    args = parser.parse_args()

    if args.list:
        for s in TONE_SETS:
            print(f"{s.name:6} {s.kind:12} {s.wopn:16} -> {s.output.relative_to(ROOT)}")
        return 0

    wanted = set(args.sets) or set(names)
    status = 0
    for spec in TONE_SETS:
        if spec.name not in wanted:
            continue
        try:
            generate(spec)
        except (FileNotFoundError, ValueError) as exc:
            print(exc, file=sys.stderr)
            status = 1
    return status


if __name__ == "__main__":
    raise SystemExit(main())
