# 同梱の WOPN バンク

`generate_tone_table.py` と ROM 音色セットの元データとして、libOPNMIDI の `fm_banks/` から次のファイルをそのままコピーして置く。内容は変更しない。取り込み方針は [ADR 0013](../../../doc/ADR/0013-bundled-wopn-banks.md)。

| ファイル | 作者 | ライセンス | 同梱の説明 |
|---|---|---|---|
| `fmmidi.wopn` | yuno（fmmidi のハードコード音色から作成） | BSD-3-Clause | `fmmidi-readme.txt` |
| `xg.wopn` | Vitaliy Novichkov "Wohlstand" | MIT | `xg-readme.txt`（libOPNMIDI の `fm_banks/readme.txt`） |

`gm.wopn` は `xg.wopn` と同一なので置かない。

## 出所

- リポジトリ: https://github.com/Wohlstand/libOPNMIDI
- コピー元のコミット: `c8a4206b21dbeaa128c9c9a4f2c079393b5674c0`（`fm_banks/` の両ファイルの最終変更は 2025-09-22）

## ライセンス

`fmmidi.wopn` の BSD-3-Clause 全文は [THIRD_PARTY_NOTICES.md](../../../THIRD_PARTY_NOTICES.md) にある。`xg.wopn` の MIT は作者が `xg-readme.txt` で明記している。
