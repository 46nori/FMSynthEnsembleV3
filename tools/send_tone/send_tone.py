#!/usr/bin/env python3
# -*- coding: utf-8 -*-
"""
WOPN ファイルを SysEx で FMSynthEnsembleV3 に送り、音色セットとして読み込ませる。

使い方は README.md、SysEx の仕様は spec_tone_sysex.md を参照。
"""

import argparse
import os
import sys
import time
from dataclasses import dataclass

# MIDI ポートの扱いとメッセージの共通形式は send_csm と同じ
sys.path.insert(0, os.path.join(os.path.dirname(os.path.abspath(__file__)), "..", "send_csm"))
import send_csm  # noqa: E402
from send_csm import HEADER, SendError, message, warn  # noqa: E402

CMD_BEGIN = 0x20
CMD_DATA = 0x21
CMD_ERASE = 0x22
CMD_QUERY = 0x23
CMD_STATUS = 0x24
FORMAT_VERSION = 1

BLOCK_BYTES = 210
MAX_SIZE = (1 << 21) - 1
WOPN_MAGIC = b"WOPN2-"

RESULT_ACCEPTED = 0
RESULT_LOADED = 1
RESULT_TEXT = {
    2: "対応していない version",
    3: "項目の値が範囲外",
    7: "TONE_DATA のブロック番号か長さが合わない",
    8: "チェックサムが合わない",
    10: "使用中。SD カードの音色を読み込んでいるか、音源エンジンが応答しない",
    11: "WOPN の形式に対応していないか、途中で終わっている",
}
SOURCE_TEXT = {0: "内蔵", 1: "SD カード", 2: "SysEx"}
STATUS_LENGTH = 22  # F0 と F7 を除く


@dataclass
class Status:
    result: int
    command: int
    next_block: int
    source: int
    tones: int
    max_tones: int
    banks: int
    max_banks: int
    skipped_banks: int
    skipped_tones: int


def pack7(data):
    """7 バイトごとに、最上位ビットを集めたバイトを先頭に付けて 8 バイトにする"""
    out = []
    for i in range(0, len(data), 7):
        group = data[i : i + 7]
        out.append(sum((b >> 7) << n for n, b in enumerate(group)))
        out.extend(b & 0x7F for b in group)
    return out


def u14(value):
    return [(value >> 7) & 0x7F, value & 0x7F]


def build_transfer(data):
    """TONE_BEGIN と TONE_DATA の並びを作る"""
    if not data.startswith(WOPN_MAGIC):
        raise SendError("WOPN version 2 のファイルではない")
    size = len(data)
    if size > MAX_SIZE:
        raise SendError(f"ファイルが大きすぎる（{MAX_SIZE} バイトまで）")
    messages = [message(CMD_BEGIN, [FORMAT_VERSION, (size >> 14) & 0x7F, (size >> 7) & 0x7F, size & 0x7F])]
    for block, start in enumerate(range(0, size, BLOCK_BYTES)):
        messages.append(message(CMD_DATA, u14(block) + pack7(data[start : start + BLOCK_BYTES])))
    return messages


def parse_status(data):
    """TONE_STATUS でなければ None"""
    data = list(data)
    if len(data) != STATUS_LENGTH or data[:4] != HEADER + [CMD_STATUS] or sum(data[3:]) & 0x7F:
        return None

    def value(i):
        return (data[i] << 7) | data[i + 1]

    return Status(data[4], data[5], value(6), data[8], *(value(i) for i in range(9, 21, 2)))


def describe(status):
    text = (
        f"音色セット {SOURCE_TEXT.get(status.source, status.source)}、"
        f"音色数 {status.tones}/{status.max_tones}、バンク数 {status.banks}/{status.max_banks}"
    )
    if status.skipped_banks or status.skipped_tones:
        text += f"、読み飛ばし {status.skipped_banks} バンク {status.skipped_tones} 音色"
    return text


def check(status):
    if status.result not in (RESULT_ACCEPTED, RESULT_LOADED):
        text = RESULT_TEXT.get(status.result, f"不明な結果 {status.result}")
        raise SendError(f"本機が拒否した: {text}（{describe(status)}）")


class Device(send_csm.Device):
    def receive(self, commands, timeout):
        """commands への TONE_STATUS を待つ。届かなければ None"""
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

    def request(self, data, timeout=send_csm.REPLY_TIMEOUT):
        """1 メッセージを送って応答を待つ。拒否されたら SendError"""
        self.send(data)
        status = self.receive({data[3]}, timeout)
        if status is None:
            if self.input is not None:
                warn("応答がない")
            return None
        check(status)
        return status


def transfer(device, messages):
    start = time.monotonic()
    device.request(messages[0])
    for data in messages[1:]:
        device.send(data)
        if data is not messages[-1]:
            error = device.receive({CMD_DATA}, 0)
            if error is not None:
                check(error)
    status = device.receive({CMD_DATA}, send_csm.REPLY_TIMEOUT + 0.01 * len(messages))
    if status is None:
        warn("読み込み完了の応答がない。読み込めたかどうかは分からない")
        return
    check(status)
    print(f"読み込んだ（{describe(status)}、{time.monotonic() - start:.1f} 秒）")


def parse_args(argv):
    p = argparse.ArgumentParser(description="WOPN ファイルを FMSynthEnsembleV3 に送って音色セットにする")
    p.add_argument("file", nargs="?", metavar="FILE", help="WOPN version 2 ファイル")
    group = p.add_mutually_exclusive_group()
    group.add_argument("--query", action="store_true", help="使用中の音色セットを表示する")
    group.add_argument("--erase", action="store_true", help="内蔵の音色に戻す")
    group.add_argument("-l", "--list", action="store_true", help="MIDI ポートの一覧を表示する")
    p.add_argument("-p", "--port", metavar="NAME", help="送り先のポート名（部分一致）")
    p.add_argument("-o", "--output", metavar="FILE", help="送信せずに .syx ファイルに書く")
    args = p.parse_args(argv)

    other = args.query or args.erase or args.list
    if other and args.file:
        p.error("FILE は、読み込みのときだけ指定できる")
    if not other and not args.file:
        p.error("FILE を指定する")
    if args.output and (args.query or args.list):
        p.error("--output は、読み込みか消去のときだけ指定できる")
    return args


def run(args):
    if args.list:
        send_csm.import_mido()
        for title, names in zip(("出力", "入力"), send_csm.port_names()):
            print(f"{title}:")
            for name in names:
                print(f"  {name}")
        return

    if args.query:
        messages = [message(CMD_QUERY, [])]
    elif args.erase:
        messages = [message(CMD_ERASE, [])]
    else:
        try:
            with open(args.file, "rb") as f:
                data = f.read()
        except OSError as e:
            raise SendError(f"入力を読めない: {e}") from e
        messages = build_transfer(data)

    if args.output:
        try:
            with open(args.output, "wb") as f:
                for data in messages:
                    f.write(bytes([0xF0, *data, 0xF7]))
        except OSError as e:
            raise SendError(f"ファイルに書けない: {e}") from e
        return

    port = args.port or os.environ.get(send_csm.PORT_ENV) or send_csm.PORT_DEFAULT
    device = Device(send_csm.import_mido(), port)
    try:
        if args.query or args.erase:
            status = device.request(messages[0])
            if status is not None:
                print(describe(status))
            elif args.query:
                raise SendError("本機から応答がない")
            return
        transfer(device, messages)
    finally:
        device.close()


def main(argv=None):
    try:
        run(parse_args(sys.argv[1:] if argv is None else argv))
    except SendError as e:
        print(f"エラー: {e}", file=sys.stderr)
        return 1
    except KeyboardInterrupt:
        return 130
    return 0


if __name__ == "__main__":
    sys.exit(main())
