# FM Tone Set Generator

[banks/](banks/README.md) に同梱した WOPN（[Wohlstand/libOPNMIDI](https://github.com/Wohlstand/libOPNMIDI) の `fm_banks/` から取り込んだもの）を、ROM に載せる音色セット `src/drivers/fm/tone/tone_set_<名前>.inc` に変換する。同じデータから、音色の一覧 [doc/synth/spec_tone_rom_sets.md](../../doc/synth/spec_tone_rom_sets.md) も書き出す。1 音色は、ノートオフセットと 29 バイトの OPN レジスタ値である。取り込みの方針は [ADR 0013](../../doc/ADR/0013-bundled-wopn-banks.md)。

## 構成

```text
tools/gen_tone_table/            ← ここで作業・実行
  generate_tone_table.py         セットの一覧（TONE_SETS）、選び方、書き出し
  wopn.py                        WOPN の読み込みと OPN レジスタ値への変換
  licenses.py                    出力の先頭に付けるライセンス全文
  gm_names.py                    GM の音色名（tone_set_gm.inc のコメント用）
  banks/                         入力（WOPN と出所の README）
../../src/drivers/fm/tone/
  tone_set_gm.inc                出力（内蔵の GM 128 音色）
  tone_set_xg.inc                出力（XG）
../../doc/synth/
  spec_tone_rom_sets.md          出力（全セットの音色の一覧）
```

## 使い方

```sh
cd tools/gen_tone_table

python3 generate_tone_table.py              # すべてのセットと音色の一覧
python3 generate_tone_table.py xg           # 指定したセットだけ（音色の一覧は常に書き出す）
python3 generate_tone_table.py --list       # セットの一覧
python3 generate_tone_table.py --check      # 書き出さずに比べ、古い出力があれば終了コード 1
```

WOPN を差し替えたり生成の規則を変えたりしたら、生成し直して出力も一緒にコミットする。CI（`.github/workflows/test.yml`）が `--check` で、出力が WOPN と合っているかを確かめる。

## 音色セット

| 名前 | 入力 | 方式 | ライセンス |
|---|---|---|---|
| `gm` | `fmmidi.wopn` | `program_map` | BSD 3-Clause（fmmidi） |
| `xg` | `xg.wopn` | `banked` | MIT（Wohlstand） |

### program_map（`gm`）

1. 入力は **標準バンク**（MSB=0, LSB=0）だけを使う
2. プログラム番号 **N** の FM パラメータ → 出力の **N 行目**
3. 128 個すべて、番号どおりにそのまま写す。足りなければ生成を止める

`fmmidi.wopn` は fmmidi 由来の GM セットを OPNA（YM2608）向けに並べたデータ（libOPNMIDI の `utils/fmmidi_prog/` で生成される）。

**`gm.wopn` を使わない理由:** `gm.wopn` の中身は `xg.wopn` と同一で XG 向けの部分セット。GM 128 音色を番号順に並べたものは `fmmidi.wopn` のみ。

### banked（`xg`）

メロディバンクだけを、firmware の `WopnReader` と同じ規則で変換する。打楽器バンクは含めない。

1. 発音時間（key on / key off）が両方 0 の音色は空とみなし、出力しない
2. 同じ MSB・LSB のバンクが複数あれば、先のものだけを使う
3. 1 音色 = MSB、LSB、Program と `FmTone`（29 バイトの OPN 値、TL 補正、ノートオフセット（int8 に収める））。音色名は出力しない
4. (MSB, LSB, Program) の昇順に並べる。二分探索で引ける
5. TL 補正は、0:0 バンクの音色と内蔵の GM の音色の実効の減衰量の差の中央値を打ち消す値を、全音色に入れる。式と条件は `ToneBank::MatchLevel()` と同じで、一致は `test_fm_tone_rom_set.cpp` が確かめる。内蔵の GM の補正（`fm_tl_trim.inc`）を読むので、先に GM を直したときは再生成する

## 音色セットを足す

1. WOPN と readme を `banks/` に置き、`banks/README.md` に作者・ライセンス・出所を書く。ライセンスの確認は [ADR 0013](../../doc/ADR/0013-bundled-wopn-banks.md) の基準による
2. ライセンス全文を `licenses.py` の `LICENSES` に足す
3. `generate_tone_table.py` の `TONE_SETS` に `ToneSet` を足す。`header` は出力の先頭に付くコメントで、出所とライセンスの案内を書く
4. 生成して、出力を読む側（`.inc` を include するソース）を実装する
5. ファームウェアに入るので、`scripts/sbom/catalog.py` にも登録し、`scripts/sbom/update.sh` で SBOM と `THIRD_PARTY_NOTICES.md` を更新する

## レジスタ値の並び

1 音色 = ノートオフセット（半音）と、29 バイトの OPN レジスタ値。レジスタ値の並びは次のとおり。

| オフセット | レジスタ | 内容 |
|-----------|---------|------|
| 0–3 | 0x30 | DT/MULTI |
| 4–7 | 0x40 | TL |
| 8–11 | 0x50 | KS/AR |
| 12–15 | 0x60 | DR（AMS ビット含む） |
| 16–19 | 0x70 | SR |
| 20–23 | 0x80 | SL/RR |
| 24–27 | 0x90 | SSG-EG |
| 28 | 0xb0 | FB/Algorithm |

## ライセンス

生成される各 `.inc` の先頭には、音色データの出所とライセンス全文がコメントとして付与される。以下は `tone_set_gm.inc` の例。

| 段階 | ソース | ライセンス |
|------|--------|-----------|
| 原始データ | [supercatexpert/fmmidi `program.h`](https://github.com/supercatexpert/fmmidi/blob/master/program.h) | [BSD 3-Clause](https://github.com/supercatexpert/fmmidi/blob/master/license.txt) (Copyright 2003–2006 yuno) |
| WOPN バンク | [libOPNMIDI `fm_banks/fmmidi.wopn`](https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/fmmidi.wopn) | 同上（[`fmmidi-readme.txt`](https://github.com/Wohlstand/libOPNMIDI/blob/master/fm_banks/fmmidi-readme.txt) 参照） |
| 本出力 | `tone_set_gm.inc` | 同上（変換のみ、ライセンス条件を満たすため著作権表示・免責条項を保持） |

## 参考

- [libOPNMIDI / fm_banks](https://github.com/Wohlstand/libOPNMIDI/tree/master/fm_banks)
- [WOPN specification](https://github.com/Wohlstand/libOPNMIDI/blob/master/docs/wopn%20specification.txt)
- [General MIDI - Wikipedia](https://ja.wikipedia.org/wiki/General_MIDI)
