# ファームウェアのビルドと書き込み方法

## 1. VSCode による方法（推奨）

VS CodeにRaspberry Pi Pico 拡張をインストールすることで、ビルド環境が自動でセットアップされる。この拡張は **macOS / Windows / Linux** で利用できる。

### 1.1 準備（初回のみ）

1. [VS Code](https://code.visualstudio.com/) をインストールする
2. VS Code に Raspberry Pi 公式拡張 **Raspberry Pi Pico**（ID: `raspberry-pi.raspberry-pi-pico`）をインストールし、VS Code を再起動する
3. リポジトリを取得し、サブモジュールを展開する

   ```bash
   git clone <このリポジトリ>
   cd FMSynthEnsembleV3
   git submodule update --init --recursive
   ```

   Windows では Git for Windows 付属の Git Bash、macOS / Linux では各 OS 標準のターミナルで実行する。

   `git clone` の代わりに ZIP をダウンロードして使う場合は [1.4 ZIP アーカイブから始める場合](#14-zip-アーカイブから始める場合) を参照。

4. VS Code でこのフォルダを開き、サイドバーの Raspberry Pi Pico ビュー（Quick Access）から `Configure CMake` を実行する

### 1.2 ビルド

| OS | ビルド | コマンドパレット |
|---|---|---|
| macOS | `Cmd+Shift+B` | `Cmd+Shift+P` |
| Windows / Linux | `Ctrl+Shift+B` | `Ctrl+Shift+P` |

`Compile Project` を実行する。Quick Access の `Compile` でもよい。  
成功すると `build/FMSynthEnsembleV3.uf2` が生成される。

### 1.3 書き込み

1. Raspberry Pi Pico の `BOOTSEL` ボタンを押しながら USB ケーブルで PC に接続する（マスストレージ `RPI-RP2` として認識される）
2. `build/FMSynthEnsembleV3.uf2` を `RPI-RP2` へコピーする

   | OS | コピー先の例 |
   |---|---|
   | macOS | Finder の `RPI-RP2` ボリューム、または `/Volumes/RPI-RP2/` |
   | Windows | エクスプローラーの `RPI-RP2` ドライブ（例: `D:\`） |
   | Linux | ファイルマネージャのマウント先（例: `/media/<user>/RPI-RP2` や `/run/media/<user>/RPI-RP2`） |

3. コピー完了後に自動で再起動し、新しいファームウェアが起動する

PC からは USB MIDI デバイスとして見える。ボードのデフォルトは **Raspberry Pi Pico 2 (RP2350A)**。Pico (RP2040) は [3. RaspberryPi Picoのボード切替方法](#3-raspberrypi-picoのボード切替方法)。

### 1.4 ZIP アーカイブから始める場合

GitHub の「Download ZIP」やリリースのソースアーカイブにはサブモジュールの中身が含まれず、展開しただけではビルドできない。展開したフォルダで次を実行してサブモジュールを取得する。git とネットワーク接続が必要。

```bash
cd <展開したフォルダ>
git init
bash scripts/restore-submodules.sh
```

`restore-submodules.sh` は `extern/submodules.lock` に記録されたコミットでサブモジュールを取得する。Windows では Git Bash で実行する。

このあとは [1.1 準備（初回のみ）](#11-準備初回のみ) の手順 4 へ進む。CLI の場合は [2.2 ビルド（通常）](#22-ビルド通常) へ進む。

この方法で用意したフォルダは元のリポジトリの履歴を持たない。変更を送り返す場合は `git clone` を使う。

## 2. コマンドライン(CLI)による方法

pico-sdk 2.3.1、ARM GCC 15.2、CMake 3.30+（`cmake --preset` / `CMakePresets.json` schema version 9 に必要）、Ninja があれば VS Code なしでもビルドできる。

| OS | 補足 |
|---|---|
| macOS | Homebrew 等でツールチェーンを入れるか、Pico 拡張が配置した SDK / ツールチェーンを `PICO_SDK_PATH` 等で参照する |
| Linux | ディストリビューションのパッケージ、または [pico C SDK](https://www.raspberrypi.com/documentation/pico-sdk/) に従って導入する |
| Windows | **WSL2** または **MSYS2 / Git Bash** で以下のコマンドを実行するのが一般的。ネイティブ Windows シェルだけでは ARM GCC の導入が煩雑なため、CLI ビルドは WSL2 を推奨 |

### 2.1 準備（初回のみ）

```bash
git submodule update --init --recursive
```

FreeRTOS-Kernel は pico-sdk にも Pico 拡張にも含まれないため、サブモジュール `extern/FreeRTOS-Kernel` として持っている。RP2350 用ポートはその中のサブモジュール（Community-Supported-Ports）にあるので `--recursive` が必要。

ZIP から始めた場合は、このコマンドの代わりに [1.4 ZIP アーカイブから始める場合](#14-zip-アーカイブから始める場合) の手順を使う。

pico-sdk はサブモジュールではない。`PICO_SDK_PATH` で場所を指定する（Pico 拡張が置いた SDK なら `~/.pico-sdk/sdk/2.3.1`）。

別の場所にある FreeRTOS-Kernel を使う場合は、環境変数または `-D` で `FREERTOS_KERNEL_PATH` を指定する。V11.2.0 より前のリリースは RP2350 用ポートを含まない。

### 2.2 ビルド（通常）

```bash
cmake --preset default   # 初回、または CMakeLists / プリセット / ボード切替のあと
ninja -C build           # ソース変更のたび
```

リンクのたびに、静的な変数を置いた後の RAM の残りを `Free RAM after static data` として表示する。ルート `CMakeLists.txt` の `fmse_check_free_ram()` に書いた下限を下回ると、ビルドが失敗して UF2 を作らない。残りの RAM は、起動後に C++ のヒープとして使う。起動後の残量は、デバッガの `stats` の `C++ heap` で見られる。

`cmake --preset default` は `build/compile_commands.json` も生成する。clangd はリポジトリ直下の `.clangd` 経由でこれを読み、pico-sdk と ARM GCC の include パスを解決する。

### 2.3 書き込み

[1.3 書き込み](#13-書き込み)と同じ。`build/FMSynthEnsembleV3.uf2` を BOOTSEL 中の Pico へコピーする。

## 3. RaspberryPi Picoのボード切替方法

デフォルトは `pico2`（RP2350）だが、`pico`（RP2040）にも切り替えられる。

VS Code の場合はコマンドパレット（macOS: `Cmd+Shift+P` / Windows・Linux: `Ctrl+Shift+P`）で `Raspberry Pi Pico: Switch Board` を実行して `pico2` / `pico` を選び、Configure と Build をやり直す。

手動の場合は `CMakeLists.txt` の次の行を変更してから再構成・再ビルドする。

```cmake
set(PICO_BOARD pico2 CACHE STRING "Board type")   # RP2350: pico2 / RP2040: pico
```

## 4. ビルドオプション

ハードウェアや外部ライブラリに関わる機能は CMake のオプションで切り替える。既定値はルート `CMakeLists.txt` の `fmse_build_option()` だけで決まり、VS Code の `Configure CMake` でも `cmake --preset default` でも同じ値になる。

| オプション | デフォルト | 説明 |
|---|:---:|---|
| `BUILD_MIDI_PANEL` | `ON` | MIDI パネルコントローラを有効にする |
| `BUILD_SD_CARD` | `ON` | SD カードモジュールを有効にする |
| `BUILD_I2C_DISPLAY` | `ON` | I2C 接続のキャラクタ LCD と LcdMenu を有効にする。メニューの操作にパネルのジョイスティックを使うので、`BUILD_MIDI_PANEL=ON` と組み合わせる |
| `USB_MIDI_IRQ_DRIVEN` | `ON` | TinyUSB を FreeRTOS 統合モード（割り込み駆動）で動作させる。`OFF` で Pico 標準のポーリングモード |

CSM の有効化（`ENABLE_CSM`）や MIDI の詳細計測（`ENABLE_MIDI_TIMING_STATS`）などの一部の機能は、CMake ではなくソースの `src/config.h` で切り替える。変えるときは `config.h` を編集して再ビルドする。CMake と `config.h` のどちらに置くかの基準と、スイッチの一覧は [architecture.md](architecture/architecture.md#7-build-time-switch) を参照。

既定と違う構成でビルドするときは `-D` で上書きする。オプションを変えたら Configure し直す。

```bash
cmake --preset default -DBUILD_SD_CARD=OFF
ninja -C build
```

## 5. デバッガ

[Raspberry Pi Debug Probe](https://www.raspberrypi.com/products/debug-probe/) を接続すると、SWD 経由の書き込みとシリアルコンソールが使える。

### 5.1 ELF の書き込み（OpenOCD / picotool）

- コマンドパレット（macOS: `Cmd+Shift+P` / Windows・Linux: `Ctrl+Shift+P`）で `Raspberry Pi Pico: Flash Pico Project (SWD)` を実行する
- またはターミナルで `picotool load build/FMSynthEnsembleV3.elf -fx` を実行する（macOS / Linux / WSL2）

| ファイル | 用途 |
|---------|------|
| `build/FMSynthEnsembleV3.uf2` | BOOTSEL モードでのドラッグ＆ドロップ書き込み |
| `build/FMSynthEnsembleV3.elf` | OpenOCD / picotool でのデバッグ書き込み |

### 5.2 シリアルコンソール接続

ボーレートは 115200 baud。

| Raspberry Pi Pico | Debug Probe |
|-------------------|------------|
| Pin1 (UART0 TX) | 黄 (RX) |
| Pin2 (UART0 RX) | 橙 (TX) |
| Pin3 (GND) | 黒 (GND) |

## 6. CI / CD

`main`ブランチ への push / pull request で [`.github/workflows/build.yml`](../.github/workflows/build.yml) が走る。
pico-sdk はサブモジュールではないため CI が別途 checkout する（バージョンは `build.yml` の `PICO_SDK_REF`）。FreeRTOS-Kernel はサブモジュールなのでリポジトリと一緒に取得される。
`PICO_BOARD=pico2` と `PICO_BOARD=pico` をデフォルトの CMake オプションでビルドし、それぞれ Artifact として保存する。
続けて、コミット済みの SBOM（`sbom/`）とライセンス表記（`THIRD_PARTY_NOTICES.md`）がビルド結果と一致するかを検査する。依存を更新したときは `scripts/sbom/update.sh` で再生成してコミットする（[sbom.md](process/sbom.md)）。
