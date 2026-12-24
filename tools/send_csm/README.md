# CSM Sender (send_csm.py)

CSM データ（JSON）を SysEx に変換し、USB MIDI で FMSynthEnsembleV3 のユーザーバンクに登録するツール。

SysEx の仕様は [spec_csm_sysex.md](../../doc/synth/spec_csm_sysex.md)、バンクとピッチモードの意味は [design_csm_user_bank.md](../../doc/synth/design_csm_user_bank.md) を参照。

## 導入

Python 3.10 以上と、次のライブラリを使う。

```bash
pip install mido python-rtmidi
```

## 使い方

```bash
# LSB 1・Program 0 の全キーに登録する（相対、基準キー 60）
python3 send_csm.py --bank 1 --program 0 ohayo.json

# 登録してすぐに鳴らす。JSON は標準入力からも渡せる
cat ohayo.json | python3 send_csm.py --bank 1 --program 0 --audition

# キーごとに別の音声を置く
python3 send_csm.py --bank 1 --program 1 --key 60 --pitch fixed a.json
python3 send_csm.py --bank 1 --program 1 --key 62 --pitch fixed i.json

# 空き容量の表示、全消去
python3 send_csm.py --query
python3 send_csm.py --erase all
```

### 登録

| 引数 | 既定 | 内容 |
|---|---|---|
| `[FILE]` | 標準入力 | JSON ファイル。`-` でも標準入力になる |
| `--bank LSB` | 1 | バンク LSB（1–127） |
| `--bank-msb MSB` | 125 | `--audition` で送るバンク MSB（1–127）。`CSM_BANK_MSB` を変えてビルドしたときに合わせる。登録データには含まれないので、`--audition` と一緒にだけ指定できる |
| `--program N` | 0 | Program Change の値（0–127） |
| `--key LO[-HI]` | `0-127` | キー範囲。1 つだけ書くとそのキーだけになる |
| `--pitch {relative,fixed}` | `relative` | ピッチモード |
| `--base-key N` | 60 | 相対のときの基準キー |
| `--note-off {play,stop}` | `play` | Note Off の動作。`play` は最後まで鳴らし、`stop` は止める |
| `--audition [NOTE]` | – | 登録後に、MIDI チャンネル 1 の Note On で鳴らす。省略時のキーは、相対なら基準キー、固定ならキー範囲の下限。鳴らした後も、チャンネル 1 はこのバンクと Program のままになる |

### その他の操作

| 引数 | 内容 |
|---|---|
| `--query` | 空きブロック数と登録数を表示する |
| `--erase all` | すべて消去する |
| `--erase bank` / `program` / `key` | `--bank`・`--program`・`--key` で指定したフレーズを消去する。消し間違いを防ぐため既定値は使わず、省略するとエラーにする。消去の範囲に関係しない指定があるとき（`--erase all --bank 5` など）もエラーにする。`key` の `--key` にはキーを 1 つだけ書く |
| `-l`, `--list` | MIDI ポートの一覧を表示する |
| `-p`, `--port NAME` | 送り先のポート名（大文字と小文字を区別しない部分一致） |
| `-o`, `--output FILE` | 送信せずに `.syx` ファイルに書く。登録と消去で使える |

### 送り先の決め方

次の順に調べ、最初に指定されていたものを使う。

1. `--port`
2. 環境変数 `FMSE_MIDI_PORT`
3. 名前に `FMSynthEnsemble` を含むポート

該当するポートが 1 つに決まらない場合は、候補を表示して終了する。推測では送らない。

### 応答とエラー

- 送信前に JSON の値の範囲を調べ、違反があれば何も送らずに終了する
- 本機が登録を拒否した場合は、理由を表示して 0 以外の終了コードで終わる
- `.syx` ファイルは、つなげて 1 つのファイルにしてもよい。登録先はメッセージに含まれる
- 入力ポートを開けないか、応答が返らない場合は、警告を表示して送信を続ける

## JSON 形式

1 ファイルにフレーズ 1 本を書く。登録先のバンクやキーは含めず、引数で指定する。

```json
{
  "format": "fmse-csm",
  "version": 1,
  "source": "ohayo.wav",
  "csm_n": 4,
  "frame_period_ms": 10,
  "interpolate": 1,
  "frames": [
    {"timer_a": 463, "tl": [10, 20, 30, 40], "freq": [500, 1200, 2400, 3500]},
    {"timer_a": 0, "tl": [127, 127, 127, 127], "freq": [480, 1180, 2390, 3510]}
  ]
}
```

| 項目 | 内容 |
|---|---|
| `format`, `version` | 形式の識別。`"fmse-csm"` と `1` |
| `source` | 元データの記録。省略でき、送信しない |
| `csm_n` | CSM 次数（1–16） |
| `frame_period_ms` | フレーム周期（ms、1–127 の整数）。`10.0` のような整数値の小数も受け付ける。端数があると再生の速さがずれるので、丸めずにエラーにする |
| `interpolate` | 1 フレームの補間の分割数。1 は補間なし |
| `frames[].timer_a` | Timer A の設定値（0–1023）。0 は無音フレーム |
| `frames[].tl` | Total Level（0–127）。`csm_n` 個 |
| `frames[].freq` | 周波数（Hz、0–16383）。`csm_n` 個を低い順に並べる |

`timer_a`・`tl`・`freq` の意味は `VOICE.dat` の `Pitch`・`TL`・`Freq` と同じである。ただし、最終フレームの `Pitch` に立てる最上位ビット（`0x8000`）は付けない。
