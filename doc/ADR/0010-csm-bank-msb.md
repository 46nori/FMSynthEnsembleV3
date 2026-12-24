# ADR 0010: CSM の Bank Select MSB を 125 にする

- 状態: 採用
- 日付: 2026-12-21

## 1. 背景

CSM モードは Bank Select MSB = 3 で選んでいた。MSB = 3 は Roland GS のバリエーション番号の範囲にあり、libOPNMIDI 同梱の `gs-by-papiezak-and-sneakernets.wopn` も 3:0 に音色を定義している。

GS 向けの演奏データが CC#0 = 3 と CC#32 を送ると CSM モードに切り替わり、楽器の代わりに内蔵の音素片が鳴るか（LSB 0）、無音になる（LSB 1–127）。

## 2. 決定

CSM の Bank Select MSB を 125 にする。値は `src/config.h` の `CSM_BANK_MSB` で定義する。MSB = 3 は他の非 GM バンクと同じに扱う。

## 3. 根拠

次の MSB は規格や他社の音源が使っているので避ける。

| MSB | 使う規格・機種 |
|---|---|
| 0 | GM、XG |
| 1–63 | GS のバリエーション、XG の拡張音源 |
| 64 | XG SFX |
| 80–99 付近 | Roland の後年の音源 |
| 120、121 | GM2 |
| 126、127 | XG のドラムと SFX、GS の CM-64 / MT-32 マップ |

125 はこのいずれにも当たらない。SysEx の非商用 ID（`7D`）と同じ値なので覚えやすい。各社の全機種の資料は確認していないので、定数を変えられるようにしておく。

旧来の MSB = 3 も CSM として受け付ける案は採らなかった。衝突が残る。

## 4. 影響

- MSB = 3 で CSM を鳴らす演奏データと送信手順は、125 に書き換える必要がある
- 送信ツール `tools/send_csm` の値もファームウェアに合わせる

## 5. 関連

- [design_csm_user_bank.md](../synth/design_csm_user_bank.md)
- [ADR 0009](0009-csm-user-bank-block-pool.md)
