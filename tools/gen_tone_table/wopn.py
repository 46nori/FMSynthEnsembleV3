"""WOPN (version 1 and 2) reader and conversion to OPN register bytes."""

from __future__ import annotations

import math
import re
import struct
from dataclasses import dataclass, field
from pathlib import Path

INST_SIZE_V1 = 65
INST_SIZE_V2 = 69


@dataclass
class WopnOperator:
    dtfm_30: int = 0
    level_40: int = 0
    rsatk_50: int = 0
    amdecay1_60: int = 0
    decay2_70: int = 0
    susrel_80: int = 0
    ssgeg_90: int = 0


@dataclass
class WopnInstrument:
    rel_path: str
    index: int
    name: str
    bank_name: str
    bank_msb: int
    bank_lsb: int
    bank_index: int
    is_percussion: bool
    chip_type: int
    blank: bool = False
    note_offset: int = 0
    fbalg: int = 0
    lfosens: int = 0
    ops: list[WopnOperator] = field(default_factory=lambda: [WopnOperator() for _ in range(4)])

    @property
    def source_label(self) -> str:
        label = f"{self.rel_path} program {self.index}"
        if self.name.strip():
            label += f" ({self.name.strip()})"
        return label


def clean_inst_name(raw: str) -> str:
    text = raw.replace("\x00", " ").strip()
    if "*" in text:
        text = text.rsplit("*", 1)[-1].strip()
    text = re.sub(r"[^\x20-\x7e]+", " ", text)
    text = re.sub(r"\s+", " ", text).strip()
    return text


def parse_wopn(path: Path, rel_path: str) -> list[WopnInstrument]:
    data = path.read_bytes()
    pos = 0

    if data[:11] == b"WOPN2-BANK\x00":
        version = 1
        pos = 11
    elif data[:11] == b"WOPN2-B2NK\x00":
        pos = 11
        version = struct.unpack_from("<H", data, pos)[0]
        pos += 2
    else:
        raise ValueError(f"{rel_path}: bad WOPN magic")

    head = data[pos : pos + 5]
    pos += 5
    mel_count = struct.unpack(">H", head[:2])[0]
    perc_count = struct.unpack(">H", head[2:4])[0]
    chip_type = (head[4] >> 4) & 1 if version >= 2 else 0
    inst_size = INST_SIZE_V2 if version > 1 else INST_SIZE_V1

    bank_headers: list[tuple[bool, int, str, int, int]] = []
    if version >= 2:
        for is_perc, count in ((False, mel_count), (True, perc_count)):
            for bank_index in range(count):
                bank_name = data[pos : pos + 32].decode("latin1", errors="replace").rstrip("\x00")
                lsb = data[pos + 32]
                msb = data[pos + 33]
                pos += 34
                bank_headers.append((is_perc, bank_index, bank_name, msb, lsb))

    instruments: list[WopnInstrument] = []
    header_idx = 0
    for is_perc, count in ((False, mel_count), (True, perc_count)):
        for _ in range(count):
            is_percussion, bank_index, bank_name, bank_msb, bank_lsb = bank_headers[header_idx]
            header_idx += 1
            for index in range(128):
                chunk = data[pos : pos + inst_size]
                pos += inst_size
                inst = WopnInstrument(
                    rel_path=rel_path,
                    index=index,
                    name=clean_inst_name(chunk[:32].decode("latin1", errors="replace")),
                    bank_name=clean_inst_name(bank_name),
                    bank_msb=bank_msb,
                    bank_lsb=bank_lsb,
                    bank_index=bank_index,
                    is_percussion=is_percussion,
                    chip_type=chip_type,
                    # Both key-on and key-off durations are 0: the slot is empty
                    blank=not any(chunk[65:69]),
                    note_offset=struct.unpack_from(">h", chunk, 32)[0],
                    fbalg=chunk[35],
                    lfosens=chunk[36],
                )
                for op_idx in range(4):
                    off = 37 + op_idx * 7
                    inst.ops[op_idx] = WopnOperator(
                        dtfm_30=chunk[off + 0],
                        level_40=chunk[off + 1],
                        rsatk_50=chunk[off + 2],
                        amdecay1_60=chunk[off + 3],
                        decay2_70=chunk[off + 4],
                        susrel_80=chunk[off + 5],
                        ssgeg_90=chunk[off + 6],
                    )
                instruments.append(inst)
    return instruments


def wopn_to_tone(inst: WopnInstrument) -> list[int]:
    # WOPN operators are native OPN register bytes (M1, C1, M2, C2 order).
    dt_multi = [op.dtfm_30 for op in inst.ops]
    tl = [op.level_40 for op in inst.ops]
    ks_ar = [op.rsatk_50 for op in inst.ops]
    dr = [op.amdecay1_60 for op in inst.ops]
    sr = [op.decay2_70 for op in inst.ops]
    sl_rr = [op.susrel_80 for op in inst.ops]
    ssg = [op.ssgeg_90 for op in inst.ops]
    tone = dt_multi + tl + ks_ar + dr + sr + sl_rr + ssg + [inst.fbalg]
    if len(tone) != 29:
        raise ValueError(f"unexpected tone length {len(tone)} for {inst.source_label}")
    return tone


def clamp_note_offset(value: int) -> int:
    # FmTone::note_offset is int8_t
    return max(-128, min(127, value))


# Carrier operators per algorithm. Bit n is the TL at regs[4 + n] (same table as FmToneAttenuation())
_CARRIERS = (0x8, 0x8, 0x8, 0x8, 0xC, 0xE, 0xE, 0xF)
_DB_PER_STEP = 0.75


def attenuation(regs: list[int], tl_trim: int) -> float:
    """Effective attenuation in TL steps. Same formula as FmToneAttenuation() in FmTone.cpp."""
    carriers = _CARRIERS[regs[28] & 7]
    power = 0.0
    for i in range(4):
        if carriers & (1 << i):
            tl = max(0, min(0x7F, (regs[4 + i] & 0x7F) + tl_trim))
            power += 10.0 ** (-_DB_PER_STEP * tl / 10.0)
    return -10.0 * math.log10(power) / _DB_PER_STEP


def round_half_away(value: float) -> int:
    """Same rounding as std::lround()."""
    return int(math.floor(abs(value) + 0.5)) * (1 if value >= 0 else -1)
