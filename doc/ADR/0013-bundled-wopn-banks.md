# ADR 0013: ROM に載せる FM 音色の元の WOPN を、ライセンスの確認できた 2 つに限ってリポジトリに同梱する

- 状態: 採用
- 日付: 2026-12-23

## 1. 背景

FM 音色の読み込み元は SD カードの WOPN ファイルと SysEx で（[ADR 0011](0011-fm-tone-bank.md)、[ADR 0012](0012-tone-sysex-wopn-stream.md)）、どちらもホストかカードに音色が要る。GM、XG などの音色を ROM に持てば、SysEx の GM System On、XG System On、GS Reset で、読み込みなしに切り替えられる。

ROM のデータは、`fmmidi.wopn` を `tools/gen_tone_table` で変換した `tone_set_gm.inc`（旧 `tone_table.inc`）と同じように、WOPN から生成する。そのとき、元の WOPN の入手元と、再配布のライセンスを決める必要がある。

## 2. 決定

| 項目 | 決定 |
|---|---|
| 同梱する WOPN | `fmmidi.wopn`（BSD-3-Clause）と `xg.wopn`（MIT）の 2 つ |
| 置き場所 | `tools/gen_tone_table/banks/`。libOPNMIDI から内容を変えずにコピーし、出所のコミットを README に書く |
| submodule | 使わない。libOPNMIDI は `.gitignore` のまま、手元の clone も要らない |
| 載せない WOPN | ライセンスの記載がない `Tomsoft`、`gems-fmlib-gmize`、`Nineko`、`gm-old` |
| GS 用の WOPN | `gs-by-papiezak-and-sneakernets.wopn`（DMXOPN2、MIT。元の DMXOPL も MIT）は、この ADR では同梱しない。載せるときは別の判断にする |
| 生成物 | ROM のデータは名前を含めず、レジスタ値とノートオフセットだけにする。各ファイルの先頭に出所と許諾文を付ける |
| 変換ツール | 自前の `tools/gen_tone_table` を使い、音色セットごとの設定を `TONE_SETS` に足せる形にする。libOPNMIDI の `utils/`（GPL）は使わない |

## 3. 根拠

### 3.1 ライセンスの確認

`fmmidi.wopn` は BSD-3-Clause（`fmmidi-readme.txt`）、`xg.wopn` は作者が MIT と明記している（`fm_banks/readme.txt`）。どちらも著作権表示と許諾文を同梱すれば再配布できる。残りの 4 つは readme に由来の説明しかなく、元は Sega の音色や市販ソフトの音色なので、再配布の根拠がない。

GS 用の DMXOPN2 は MIT だが、元の DMXOPL が GENMIDI を参考にしたとあり、音色の由来を確かめきれていない。

### 3.2 submodule にしない

libOPNMIDI は約 3.5MB で、ビルドには使わない。submodule にすると、`build.yml` の `submodules: recursive` で CI が取得し、`extern/check_submodules.cmake` も未取得の submodule を許さない。必要な 2 ファイルは合計約 200KB なので、コピーして置くほうが単純である。再生成する人も、clone の手順が要らない。

### 3.3 名前を含めない

WOPN の音色名には、曲名やゲーム名を含むものがある。ROM には使わないので、レジスタ値だけを持つ。

### 3.4 商標

「XG」はヤマハ、「GS」はローランドの商標である。これらの音色は両社のデータではない。文書では、Program 構成が対応しているという事実だけを書き、公式のデータだと誤解させる書き方をしない。

## 4. 影響

- リポジトリが WOPN ファイルを再配布する。MIT と BSD-3-Clause の表記は、`tools/gen_tone_table/banks/README.md` と `THIRD_PARTY_NOTICES.md` に置き、リリースにも同梱する
- 音色データの権利は、上流の作者の表記を信頼する範囲で確認している。`xg.wopn` は VGM などから取り込んだ音色を含むと readme にある
- 上流の WOPN が更新されても、このリポジトリは取り込み済みのコミットのままである

## 5. 関連

- [ADR 0011](0011-fm-tone-bank.md)、[ADR 0012](0012-tone-sysex-wopn-stream.md)
- [tools/gen_tone_table/README.md](../../tools/gen_tone_table/README.md)
