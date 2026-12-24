# Tone Sender (send_tone.py)

WOPN ファイルを SysEx で FMSynthEnsembleV3 に送り、音色セットとして読み込ませるツール。SD カードは要らない。

SysEx の仕様は [spec_tone_sysex.md](../../doc/synth/spec_tone_sysex.md)、読み込んだ音色の扱いは [design_tone_bank.md](../../doc/synth/design_tone_bank.md) を参照。

## 導入

Python 3.10 以上と、次のライブラリを使う。MIDI ポートの扱いは [send_csm](../send_csm/README.md) のコードを使う。

```bash
pip install mido python-rtmidi
```

## 使い方

```bash
python3 send_tone.py xg.wopn   # 読み込む
python3 send_tone.py --query   # 使用中の音色セットを表示する
python3 send_tone.py --erase   # 内蔵の音色に戻す
```

| 引数 | 内容 |
|---|---|
| `FILE` | WOPN version 2 ファイル |
| `--query` | 使用中の音色セット、音色数、バンク数を表示する |
| `--erase` | 内蔵の音色に戻す |
| `-l`, `--list` | MIDI ポートの一覧を表示する |
| `-p`, `--port NAME` | 送り先のポート名（大文字と小文字を区別しない部分一致）。決め方は send_csm と同じ |
| `-o`, `--output FILE` | 送信せずに `.syx` ファイルに書く |

読み込んだ音色は、電源を切るか、本体で別の音色セットを選ぶと消える。
