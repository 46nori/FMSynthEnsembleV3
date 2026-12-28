#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
CSM データ（JSON）を SysEx に変換し、FMSynthEnsembleV3 のユーザーバンクに登録する。

使い方と JSON の形式は README.md、SysEx の仕様は doc/synth/spec_csm_sysex.md を参照。
"""

import argparse
import json
import os
import sys
import time
from dataclasses import dataclass

# SysEx（F0 と F7 を除く）
HEADER = [0x7D, 0x46, 0x4D]
CMD_BEGIN = 0x10
CMD_DATA = 0x11
CMD_ERASE = 0x12
CMD_QUERY = 0x13
CMD_STATUS = 0x14
FORMAT_VERSION = 1

BLOCK_SIZE = 240
TIMER_B_US = 288
TIMER_B_MAX = 256
CSM_BANK_MSB = 125  # src/config.h の CSM_BANK_MSB と合わせる

RESULT_ACCEPTED = 0
RESULT_REGISTERED = 1
RESULT_TEXT = {
    2: "対応していない version",
    3: "項目の値が範囲外",
    4: "登録済みのフレーズとキー範囲が一部重なる",
    5: "空きブロックが足りない",
    6: "登録数の上限を超える",
    7: "CSM_DATA のブロック番号か長さが合わない",
    8: "チェックサムが合わない",
    9: "消去したフレーズの回収が時間内に終わらない",
    10: "使用中。SD カードのファイルを読み込んでいるか、消去の途中である",
}

ERASE_SCOPES = {"all": 0, "bank": 1, "program": 2, "key": 3}

PORT_ENV = "FMSE_MIDI_PORT"
PORT_DEFAULT = "FMSynthEnsemble"
REPLY_TIMEOUT = 1.0  # 応答を待つ時間（秒）
DRAIN_QUIET = 0.1  # 以前の応答が途切れたとみなす時間（秒）
DRAIN_MAX = 1.0  # 以前の応答を捨てる時間の上限（秒）


class SendError(Exception):
    """利用者に表示して終了するエラー"""


# ----------------------------------------------------------------------------
# JSON
# ----------------------------------------------------------------------------


def is_int_in(value, low, high):
    return isinstance(value, int) and not isinstance(value, bool) and low <= value <= high


def load_phrase(text):
    """JSON を読み、値の範囲を調べて dict で返す"""
    if not text.strip():
        raise SendError("入力が空。JSON を出力するコマンドが失敗していないか確認する")
    try:
        data = json.loads(text)
    except json.JSONDecodeError as e:
        raise SendError(f"JSON を解釈できない: {e}") from e
    if not isinstance(data, dict) or data.get("format") != "fmse-csm":
        raise SendError('"format" が "fmse-csm" ではない')
    if data.get("version") != 1:
        raise SendError(f'対応していない "version": {data.get("version")}')

    csm_n = data.get("csm_n")
    if not is_int_in(csm_n, 1, 16):
        raise SendError(f"csm_n は 1–16 の整数: {csm_n}")
    period = data.get("frame_period_ms")
    if isinstance(period, float) and period.is_integer():
        period = int(period)
    if not is_int_in(period, 1, 127):
        raise SendError(f"frame_period_ms は 1–127 の整数: {period}")
    interpolate = data.get("interpolate")
    if not is_int_in(interpolate, 1, 127):
        raise SendError(f"interpolate は 1–127 の整数: {interpolate}")
    if period * 1000 > TIMER_B_MAX * TIMER_B_US * interpolate:
        raise SendError(f"フレーム周期 {period} ms は、補間の分割数 {interpolate} では長すぎる")

    frames = data.get("frames")
    if not isinstance(frames, list) or not 1 <= len(frames) <= 16383:
        raise SendError("frames は 1–16383 個の配列")
    for i, frame in enumerate(frames):
        if not isinstance(frame, dict):
            raise SendError(f"frames[{i}] がオブジェクトではない")
        if not is_int_in(frame.get("timer_a"), 0, 1023):
            raise SendError(f"frames[{i}].timer_a は 0–1023 の整数: {frame.get('timer_a')}")
        for name, high in (("tl", 127), ("freq", 16383)):
            values = frame.get(name)
            if not isinstance(values, list) or len(values) != csm_n:
                raise SendError(f"frames[{i}].{name} は {csm_n} 個の配列")
            for v in values:
                if not is_int_in(v, 0, high):
                    raise SendError(f"frames[{i}].{name} は 0–{high} の整数: {v}")
    return {"csm_n": csm_n, "period": period, "interpolate": interpolate, "frames": frames}


# ----------------------------------------------------------------------------
# SysEx
# ----------------------------------------------------------------------------


@dataclass
class Address:
    bank: int
    program: int
    key_lo: int
    key_hi: int


def u14(value):
    return [(value >> 7) & 0x7F, value & 0x7F]


def message(cmd, payload):
    """F0 と F7 を除いた SysEx のデータ"""
    body = [cmd, *payload]
    return HEADER + body + [-sum(body) & 0x7F]


def build_register(phrase, address, relative, base_key, stop_on_note_off):
    """CSM_BEGIN と CSM_DATA の並び"""
    csm_n = phrase["csm_n"]
    frames = phrase["frames"]
    messages = [
        message(
            CMD_BEGIN,
            [
                FORMAT_VERSION,
                address.bank,
                address.program,
                address.key_lo,
                address.key_hi,
                1 if relative else 0,
                base_key if relative else 0,
                1 if stop_on_note_off else 0,
                csm_n,
                phrase["interpolate"],
                phrase["period"],
                *u14(len(frames)),
            ],
        )
    ]
    per_block = BLOCK_SIZE // (2 + 3 * csm_n)
    for block, start in enumerate(range(0, len(frames), per_block)):
        payload = u14(block)
        for frame in frames[start : start + per_block]:
            payload += u14(frame["timer_a"])
            payload += frame["tl"]
            for freq in frame["freq"]:
                payload += u14(freq)
        messages.append(message(CMD_DATA, payload))
    return messages


@dataclass
class Status:
    result: int
    command: int
    next_block: int
    free_blocks: int
    total_blocks: int
    phrases: int
    max_phrases: int


def parse_status(data):
    """CSM_STATUS なら Status、それ以外は None"""
    data = list(data)
    if len(data) != 17 or data[:4] != HEADER + [CMD_STATUS] or sum(data[3:]) & 0x7F:
        return None
    values = [(data[i] << 7) | data[i + 1] for i in range(6, 16, 2)]
    return Status(data[4], data[5], *values)


# ----------------------------------------------------------------------------
# MIDI ポート
# ----------------------------------------------------------------------------


def import_mido():
    try:
        import mido
        import rtmidi  # noqa: F401  mido のバックエンド。port_names() でも使う
    except ImportError as e:
        raise SendError("mido と python-rtmidi が必要: pip install mido python-rtmidi") from e
    return mido


def port_names():
    """(出力, 入力) のポート名。mido の一覧は同じ名前を 1 つにまとめるので使わない"""
    import rtmidi

    return rtmidi.MidiOut().get_ports(), rtmidi.MidiIn().get_ports()


def find_ports(names, pattern):
    return [n for n in names if pattern.lower() in n.lower()]


def choose_output(names, pattern):
    matches = find_ports(names, pattern)
    if len(matches) == 1:
        return matches[0]
    reason = "複数ある" if matches else "見つからない"
    listing = "\n".join(f"  {n}" for n in (matches or names)) or "  （なし）"
    raise SendError(f"「{pattern}」を含む出力ポートが{reason}。--port で指定する。候補:\n{listing}")


def warn(text):
    print(f"警告: {text}", file=sys.stderr)


class Device:
    """本機との送受信"""

    def __init__(self, mido, pattern):
        self.mido = mido
        outputs, inputs = port_names()
        name = choose_output(outputs, pattern)
        self.output = mido.open_output(name)
        self.input = None
        matches = [n for n in inputs if n == name] or find_ports(inputs, pattern)
        if len(matches) == 1:
            try:
                self.input = mido.open_input(matches[0])
                self.drain()
            except (OSError, RuntimeError) as e:
                self.input = None
                warn(f"入力ポートを開けない: {e}")
        if self.input is None:
            warn("応答を受け取れないので、結果を確認せずに送る")
        print(f"ポート: {name}", file=sys.stderr)

    def drain(self):
        """本機の送信バッファに残っていた以前の応答を捨てる。ポートを開いた後に遅れて届く"""
        now = time.monotonic()
        limit = now + DRAIN_MAX
        quiet = now + DRAIN_QUIET
        while now < min(quiet, limit):
            if self.input.poll() is None:
                time.sleep(0.001)
            else:
                quiet = time.monotonic() + DRAIN_QUIET
            now = time.monotonic()

    def close(self):
        self.output.close()
        if self.input is not None:
            self.input.close()

    def send(self, data):
        self.output.send(self.mido.Message("sysex", data=data))

    def receive(self, commands, timeout):
        """commands への CSM_STATUS を待つ。届かなければ None"""
        if self.input is None:
            return None
        deadline = time.monotonic() + timeout
        while True:
            msg = self.input.poll()
            if msg is None:
                if time.monotonic() >= deadline:
                    return None
                time.sleep(0.001)
                continue
            status = parse_status(msg.data) if msg.type == "sysex" else None
            if status is not None and status.command in commands:
                return status

    def request(self, data, timeout=REPLY_TIMEOUT):
        """1 メッセージを送って応答を待つ。拒否されたら SendError"""
        self.send(data)
        status = self.receive({data[3]}, timeout)
        if status is None:
            if self.input is not None:
                warn("応答がない")
            return None
        check(status)
        return status


def check(status):
    if status.result not in (RESULT_ACCEPTED, RESULT_REGISTERED):
        text = RESULT_TEXT.get(status.result, f"不明な結果 {status.result}")
        raise SendError(f"本機が拒否した: {text}（{describe(status)}）")


def describe(status):
    return (
        f"空きブロック {status.free_blocks}/{status.total_blocks}、"
        f"登録数 {status.phrases}/{status.max_phrases}"
    )


def register(device, messages):
    device.request(messages[0])
    for data in messages[1:]:
        device.send(data)
        error = device.receive({CMD_DATA}, 0) if data is not messages[-1] else None
        if error is not None:
            check(error)
    status = device.receive({CMD_DATA}, REPLY_TIMEOUT + 0.01 * len(messages))
    if status is None:
        warn("登録完了の応答がない。登録できたかどうかは分からない")
        return
    check(status)
    print(f"登録した（{describe(status)}）")


def duration(phrase):
    """再生時間（秒）。本機は補間の 1 段を Timer B のカウント単位に切り上げる"""
    step = TIMER_B_US * phrase["interpolate"]
    counts = -(-phrase["period"] * 1000 // step)
    return len(phrase["frames"]) * counts * step / 1_000_000


def audition(device, bank_msb, address, note, seconds):
    """MIDI チャンネル 1 で鳴らす"""
    message_type = device.mido.Message
    send = device.output.send
    send(message_type("control_change", control=0, value=bank_msb))
    send(message_type("control_change", control=32, value=address.bank))
    send(message_type("program_change", program=address.program))
    send(message_type("note_on", note=note, velocity=100))
    try:
        time.sleep(seconds)
    finally:
        send(message_type("note_off", note=note))


# ----------------------------------------------------------------------------
# コマンドライン
# ----------------------------------------------------------------------------


def ranged_int(low, high):
    def parse(text):
        value = int(text)
        if not low <= value <= high:
            raise argparse.ArgumentTypeError(f"{low}–{high} の値: {text}")
        return value

    parse.__name__ = "int"
    return parse


def key_range(text):
    parts = text.split("-")
    try:
        keys = [int(p) for p in parts]
    except ValueError:
        keys = []
    if len(keys) not in (1, 2) or not 0 <= keys[0] <= keys[-1] <= 127:
        raise argparse.ArgumentTypeError(f"0–127 の LO または LO-HI: {text}")
    return keys[0], keys[-1]


def parse_args(argv):
    p = argparse.ArgumentParser(description="CSM データを FMSynthEnsembleV3 のユーザーバンクに登録する")
    p.add_argument("file", nargs="?", default="-", metavar="FILE", help="JSON ファイル（既定は標準入力）")
    p.add_argument("--bank", type=ranged_int(0, 127), metavar="LSB", help="バンク LSB（0–127、既定 1）")
    p.add_argument(
        "--bank-msb",
        type=ranged_int(1, 127),
        metavar="MSB",
        help=f"--audition で送るバンク MSB（1–127、既定 {CSM_BANK_MSB}）",
    )
    p.add_argument("--program", type=ranged_int(0, 127), metavar="N", help="Program Change の値（0–127、既定 0）")
    p.add_argument("--key", type=key_range, metavar="LO[-HI]", help="キー範囲（既定 0-127）")
    p.add_argument("--pitch", choices=["relative", "fixed"], default="relative", help="ピッチモード（既定 relative）")
    p.add_argument("--base-key", type=ranged_int(0, 127), default=60, metavar="N", help="相対の基準キー（既定 60）")
    p.add_argument("--note-off", choices=["play", "stop"], default="play", help="Note Off の動作（既定 play）")
    p.add_argument("--audition", type=ranged_int(0, 127), nargs="?", const=-1, metavar="NOTE", help="登録後に鳴らす")
    group = p.add_mutually_exclusive_group()
    group.add_argument("--query", action="store_true", help="空きブロック数と登録数を表示する")
    group.add_argument("--erase", choices=list(ERASE_SCOPES), help="フレーズを消去する")
    group.add_argument("-l", "--list", action="store_true", help="MIDI ポートの一覧を表示する")
    p.add_argument("-p", "--port", metavar="NAME", help="送り先のポート名（部分一致）")
    p.add_argument("-o", "--output", metavar="FILE", help="送信せずに .syx ファイルに書く")
    args = p.parse_args(argv)

    other = args.query or args.list or args.erase
    if other and (args.file != "-" or args.audition is not None):
        p.error("FILE と --audition は、登録のときだけ指定できる")
    if args.output and (args.query or args.list or args.audition is not None):
        p.error("--output は、登録か消去のときだけ指定できる（--audition とは併用できない）")
    if args.erase:
        # 消し間違いを防ぐため、消去では既定値を使わない
        needed = {"all": [], "bank": ["bank"], "program": ["bank", "program"], "key": ["bank", "program", "key"]}
        missing = [f"--{n}" for n in needed[args.erase] if getattr(args, n) is None]
        if missing:
            p.error(f"--erase {args.erase} には {'・'.join(missing)} が必要")
        unused = [f"--{n}" for n in ("bank", "program", "key") if n not in needed[args.erase] and getattr(args, n) is not None]
        if unused:
            p.error(f"--erase {args.erase} に {'・'.join(unused)} は指定できない")
        if args.erase == "key" and args.key[0] != args.key[1]:
            p.error("--erase key の --key には、キーを 1 つだけ指定する")
    if args.bank_msb is not None and args.audition is None:
        p.error("--bank-msb は --audition と一緒に指定する")
    args.bank_msb = CSM_BANK_MSB if args.bank_msb is None else args.bank_msb
    args.bank = 1 if args.bank is None else args.bank
    args.program = 0 if args.program is None else args.program
    args.key = (0, 127) if args.key is None else args.key
    if args.audition == -1:
        args.audition = args.key[0] if args.pitch == "fixed" else args.base_key
    if args.audition is not None and not args.key[0] <= args.audition <= args.key[1]:
        p.error(f"--audition のキー {args.audition} が、キー範囲 {args.key[0]}-{args.key[1]} に入っていない")
    return args


def read_input(path):
    try:
        if path == "-":
            return sys.stdin.read()
        with open(path, encoding="utf-8") as f:
            return f.read()
    except (OSError, UnicodeDecodeError) as e:
        raise SendError(f"入力を読めない: {e}") from e


def run(args):
    if args.list:
        import_mido()
        for title, names in zip(("出力", "入力"), port_names()):
            print(f"{title}:")
            for name in names:
                print(f"  {name}")
        return

    address = Address(args.bank, args.program, *args.key)
    phrase = None
    if args.query:
        messages = [message(CMD_QUERY, [])]
    elif args.erase:
        scope = ERASE_SCOPES[args.erase]
        target = [address.bank, address.program, address.key_lo]
        messages = [message(CMD_ERASE, [scope, *(v if i < scope else 0 for i, v in enumerate(target))])]
    else:
        phrase = load_phrase(read_input(args.file))
        messages = build_register(phrase, address, args.pitch == "relative", args.base_key, args.note_off == "stop")

    if args.output:
        try:
            with open(args.output, "wb") as f:
                for data in messages:
                    f.write(bytes([0xF0, *data, 0xF7]))
        except OSError as e:
            raise SendError(f"ファイルに書けない: {e}") from e
        return

    device = Device(import_mido(), args.port or os.environ.get(PORT_ENV) or PORT_DEFAULT)
    try:
        if phrase is None:
            status = device.request(messages[0])
            if status is not None:
                print(describe(status))
            elif args.query:
                raise SendError("本機から応答がない")
            return
        register(device, messages)
        if args.audition is not None:
            audition(device, args.bank_msb, address, args.audition, duration(phrase) + 0.2)
    finally:
        device.close()


def main(argv=None):
    args = parse_args(argv)
    try:
        run(args)
    except SendError as e:
        print(f"エラー: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
