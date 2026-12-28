# 設計判断の記録（ADR）

設計を決めたときの背景・選択肢・理由を残す。設計書（`design_*.md` / `spec_*.md`）は「現在どうなっているか」を書き、なぜそうしたかの経緯はここに書く。

## 一覧

| ADR | 内容 | 状態 |
|---|---|---|
| [0001](0001-single-midi-event-fifo.md) | 演奏イベントの Core 間転送を単一 FIFO にする | 採用 |
| [0002](0002-gm2-modulation-depth-range-unsupported.md) | GM2 RPN 0,0,5（Modulation Depth Range）をサポートしない | 採用 |
| [0003](0003-freertos-kernel-as-submodule.md) | FreeRTOS-Kernel を submodule で持ち、コミットを lock で固定する | 採用 |
| [0004](0004-exclude-sdio-driver.md) | no-OS-FatFS の SDIO ドライバをビルドから外す | 採用 |
| [0005](0005-opna-timer-count.md) | YM2608 のタイマの 1 カウントを 144 φM とする | 採用 |
| [0006](0006-voice-dat-decimation-4.md) | VOICE.dat を、音声を 1/4 に間引いた CSM 分析で生成する | 廃止（0018 で `VOICE.dat` を削除） |
| [0007](0007-csm-interpolation-steps-from-analysis.md) | CSM の補間の分割数を分析時に決め、VOICE.dat に持たせる | 採用 |
| [0008](0008-voice-dat-frame-period-10ms.md) | VOICE.dat をフレーム周期 10ms、ピッチ軌跡の補正ありで生成する | 廃止（0018 で `VOICE.dat` を削除） |
| [0009](0009-csm-user-bank-block-pool.md) | CSM のユーザーデータを固定長ブロックに置き、登録表でバンクに割り当てる | 採用 |
| [0010](0010-csm-bank-msb.md) | CSM の Bank Select MSB を 125 にする | 採用 |
| [0011](0011-fm-tone-bank.md) | FM 音色を SD カードの WOPN ファイルから読み込み、バンクとして選ぶ | 採用 |
| [0012](0012-tone-sysex-wopn-stream.md) | SysEx では WOPN ファイルの内容を送り、音色セットとして読み込む | 採用 |
| [0013](0013-bundled-wopn-banks.md) | ROM に載せる FM 音色の元の WOPN を、ライセンスの確認できた 2 つに限ってリポジトリに同梱する | 採用 |
| [0014](0014-rom-tone-set-by-profile-reset.md) | ROM の音色セットを ToneBank が引き、GM / XG / GS のリセットで切り替える | 採用 |
| [0015](0015-ssg-percussion.md) | リズム音源で鳴らせない GM パーカッションを、全モジュールの SSG とソフトウェアのエンベロープで鳴らす | 採用 |
| [0016](0016-stream-reset-in-midi-queue.md) | MIDI の流れに含まれる Reset を、演奏イベントと同じ FIFO で運ぶ | 採用 |
| [0017](0017-smf-file-handle-per-track.md) | SMF のトラックごとに独立したファイルハンドルを持つ | 採用 |
| [0018](0018-csm-data-from-sd-card.md) | CSM のデータを内蔵せず、SysEx と、同じバイト列を並べた SD カードのファイルから読み込む | 採用 |
| [0019](0019-csm-pitch-align-at-playback.md) | CSM の声の高さを、発音するときに CC でそろえる | 採用 |

## 書き方

- ファイル名は `NNNN-<kebab-case の要約>.md`。番号は通し番号で、再利用しない
- 見出しは次の 5 つにそろえる

```markdown
# ADR NNNN: <決定内容を一文で>

- 状態: 採用 / 廃止 / ADR NNNN で置き換え
- 日付: YYYY-MM-DD（関連する PR・Issue）

## 1. 背景
## 2. 決定
## 3. 根拠
## 4. 影響
## 5. 関連
```

- 採用した ADR の本文は書き換えない。判断を変えるときは新しい ADR を書き、古い方の状態を「ADR NNNN で置き換え」にする
- 計測値など判断の根拠になった数値は残してよい。デバッグの生ログは入れない
- 設計書からは、判断の要点を一文で書き、詳細は ADR へリンクする
