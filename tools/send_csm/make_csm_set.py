#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CSV の対応表に従って CSM データ（JSON）をまとめ、SD カードの csm フォルダに置く .syx を作る。

対応表の書式と使い方は README.md、.syx の形式は doc/synth/spec_csm_sysex.md を参照。
"""

import argparse
import csv
import io
import math
import os
import statistics
import sys
from dataclasses import dataclass

import send_csm as sc

COLUMNS = ["file", "bank", "program", "key", "pitch", "base_key"]
PITCH_MODES = ["fixed", "relative"]

# src/config.h の CSM_USER_BLOCK_COUNT と CSM_USER_PHRASE_MAX に合わせる
CAPACITY = {"rp2350": (512, 256), "rp2040": (256, 128)}

TIMER_A_US = 18
PERIOD_MAX = 1023  # ピッチ周期（1024 - timer_a）の上限。timer_a の 0 は無音を表す


# ----------------------------------------------------------------------------
# ピッチ
# ----------------------------------------------------------------------------


def note_of(period):
    """ピッチ周期（Timer A のカウント数）の高さを Note 番号で返す（小数）"""
    return 69 + 12 * math.log2(1_000_000 / (period * TIMER_A_US) / 440)


def period_of(note):
    return 1_000_000 / (440 * 2 ** ((note - 69) / 12)) / TIMER_A_US


def median_note(phrase):
    """有声フレームのピッチの中央値。有声フレームがなければ None"""
    periods = [1024 - f["timer_a"] for f in phrase["frames"] if f["timer_a"]]
    return note_of(statistics.median(periods)) if periods else None


def map_periods(phrase, convert):
    """有声フレームの周期を変える。本機と同じ範囲に収め、収まらなかったフレームの数を返す"""
    clamped = 0
    for frame in phrase["frames"]:
        if frame["timer_a"]:
            period = round(convert(1024 - frame["timer_a"]))
            limited = min(max(period, 1), PERIOD_MAX)
            clamped += limited != period
            frame["timer_a"] = 1024 - limited
    return clamped


def adjust_pitch(row, fixed_pitch, flatten):
    """基準キーを決め、必要ならデータのピッチを変える。範囲に収まらなかったフレームの数を返す"""
    median = median_note(row.phrase)
    if median is None:
        if row.relative and row.base_key is None:
            raise sc.SendError("有声フレームがなく、基準キーを決められない。base_key に書く")
        return 0
    nearest = min(max(round(median), 0), 127)
    if row.relative:
        if row.base_key is None:
            row.base_key = nearest
        target = row.base_key
    else:
        target = nearest if fixed_pitch is None else fixed_pitch

    if flatten:
        return map_periods(row.phrase, lambda _: period_of(target))
    if not row.relative and fixed_pitch is not None:
        ratio = 2 ** ((median - target) / 12)
        return map_periods(row.phrase, lambda period: period * ratio)
    return 0


# ----------------------------------------------------------------------------
# 対応表
# ----------------------------------------------------------------------------


@dataclass
class Row:
    line: int
    file: str
    address: sc.Address
    relative: bool
    base_key: int | None
    phrase: dict

    @property
    def blocks(self):
        per_block = sc.BLOCK_SIZE // (2 + 3 * self.phrase["csm_n"])
        return -(-len(self.phrase["frames"]) // per_block)


def parse_number(name, text):
    try:
        value = int(text)
    except ValueError:
        value = -1
    if not 0 <= value <= 127:
        raise sc.SendError(f"{name} は 0–127 の整数: {text or '（空）'}")
    return value


def parse_row(line, values, folder):
    if not values["file"]:
        raise sc.SendError("file が空")
    try:
        keys = sc.key_range(values["key"])
    except argparse.ArgumentTypeError as e:
        raise sc.SendError(f"key は {e}") from e
    address = sc.Address(parse_number("bank", values["bank"]), parse_number("program", values["program"]), *keys)
    if values["pitch"] not in PITCH_MODES:
        raise sc.SendError(f"pitch は fixed か relative: {values['pitch'] or '（空）'}")
    relative = values["pitch"] == "relative"
    if not relative and values["base_key"]:
        raise sc.SendError("pitch が fixed の行に base_key は指定できない")
    base_key = parse_number("base_key", values["base_key"]) if values["base_key"] else None
    try:
        phrase = sc.load_phrase(sc.read_input(os.path.join(folder or ".", values["file"])))
    except sc.SendError as e:
        raise sc.SendError(f"{values['file']}: {e}") from e
    return Row(line, values["file"], address, relative, base_key, phrase)


def read_records(path):
    """(行番号, 列名と値の dict) を順に返す。空行は飛ばす"""
    try:
        with open(path, encoding="utf-8-sig", newline="") as f:
            text = f.read()
    except UnicodeDecodeError as e:
        raise sc.SendError(f"{path} が UTF-8 ではない。表計算ソフトでは「CSV UTF-8」で保存する") from e
    except OSError as e:
        raise sc.SendError(f"対応表を読めない: {e}") from e

    reader = csv.reader(io.StringIO(text), strict=True)
    header = None
    try:
        for cells in reader:
            cells = [c.strip() for c in cells]
            if not any(cells):
                continue
            if header is None:
                header = cells
                if sorted(header) != sorted(COLUMNS):
                    raise sc.SendError(f"1 行目には列名 {','.join(COLUMNS)} を書く（順序は自由）: {','.join(header)}")
                continue
            if len(cells) != len(header):
                raise sc.SendError(f"{reader.line_num} 行目: 列の数が {len(header)} ではない: {len(cells)}")
            yield reader.line_num, dict(zip(header, cells))
    except csv.Error as e:
        raise sc.SendError(f"{reader.line_num} 行目: CSV を解釈できない: {e}") from e


def find_overlaps(rows):
    """本機が拒否するか置き換える行の組。キー範囲が完全に同じ場合も含める"""
    for i, a in enumerate(rows):
        for b in rows[i + 1 :]:
            x, y = a.address, b.address
            if (x.bank, x.program) == (y.bank, y.program) and x.key_lo <= y.key_hi and y.key_lo <= x.key_hi:
                yield a, b


def load_table(path, args):
    """対応表を読む。誤りはまとめて示す"""
    folder = os.path.dirname(path)
    rows = []
    errors = []
    for line, values in read_records(path):
        try:
            row = parse_row(line, values, folder)
            clamped = adjust_pitch(row, args.fixed_pitch, args.flatten)
        except sc.SendError as e:
            errors.append(f"{line} 行目: {e}")
            continue
        if clamped:
            sc.warn(f"{line} 行目: {clamped} フレームのピッチが Timer A の範囲を超えるので、範囲の端に収める")
        rows.append(row)
    for a, b in find_overlaps(rows):
        errors.append(f"{b.line} 行目: LSB・Program が同じ {a.line} 行目とキー範囲が重なる")
    if errors:
        raise sc.SendError("\n  ".join(["対応表に誤りがある", *errors]))
    if not rows:
        raise sc.SendError("対応表にフレーズがない")

    max_blocks, max_phrases = CAPACITY[args.target]
    blocks = sum(row.blocks for row in rows)
    if blocks > max_blocks or len(rows) > max_phrases:
        raise sc.SendError(
            f"{args.target} の容量を超える。必要: {blocks} ブロック・{len(rows)} 本、"
            f"上限: {max_blocks} ブロック・{max_phrases} 本"
        )
    return rows


# ----------------------------------------------------------------------------
# 出力
# ----------------------------------------------------------------------------


def print_rows(rows, target):
    for row in rows:
        a = row.address
        keys = str(a.key_lo) if a.key_lo == a.key_hi else f"{a.key_lo}-{a.key_hi}"
        median = median_note(row.phrase)
        height = "無音" if median is None else f"高さ {median:.1f}"
        mode = f"相対（基準キー {row.base_key}）" if row.relative else "固定"
        print(
            f"LSB {a.bank}  Program {a.program}  Note {keys}  {mode}  {height}  "
            f"{sc.duration(row.phrase):.2f} 秒  {row.blocks} ブロック  {row.file}"
        )
    max_blocks, max_phrases = CAPACITY[target]
    print(
        f"合計 {len(rows)}/{max_phrases} 本、{sum(row.blocks for row in rows)}/{max_blocks} ブロック（{target}）"
    )


def write_syx(path, rows, stop_on_note_off):
    data = bytearray()
    for row in rows:
        for m in sc.build_register(row.phrase, row.address, row.relative, row.base_key, stop_on_note_off):
            data += bytes([0xF0, *m, 0xF7])
    try:
        with open(path, "wb") as f:
            f.write(data)
    except OSError as e:
        raise sc.SendError(f"ファイルに書けない: {e}") from e


def parse_args(argv):
    note = sc.ranged_int(0, 127)
    p = argparse.ArgumentParser(description="対応表（CSV）から、SD カードの csm フォルダに置く .syx を作る")
    p.add_argument("table", metavar="TABLE.csv", help="対応表")
    p.add_argument("-o", "--output", metavar="FILE", help="出力する .syx。省略すると、検査と一覧の表示だけをする")
    p.add_argument("--fixed-pitch", type=note, metavar="NOTE", help="fixed の行を、抑揚を残したままこの高さに移す")
    p.add_argument("--flatten", action="store_true", help="抑揚をなくし、すべての有声フレームを同じ高さにする")
    p.add_argument("--note-off", choices=["play", "stop"], default="play", help="Note Off の動作（既定 play）")
    p.add_argument("--target", choices=list(CAPACITY), default="rp2350", help="容量を調べる本機の種類（既定 rp2350）")
    args = p.parse_args(argv)
    if args.output and not args.output.lower().endswith(".syx"):
        p.error("--output の拡張子は .syx にする。本機はほかの拡張子のファイルを読まない")
    return args


def main(argv=None):
    args = parse_args(argv)
    try:
        rows = load_table(args.table, args)
        if args.output:
            write_syx(args.output, rows, args.note_off == "stop")
        print_rows(rows, args.target)
    except sc.SendError as e:
        print(f"エラー: {e}", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main())
