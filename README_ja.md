# MZ95-v1.0 · AI 音声アシスタント ファームウェア（zuowei v2 基板）

> [78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32) の商用派生ファームウェアです。MZ95-v1.0 は **zuowei v2 基板** 製品：ESP32-S3 + Wi-Fi/4G デュアル + VB6824 オフライン音声 DSP + 1.6 インチ 160×160 円形 LCD。**VPG 表情アニメーション / 起動アニメーション**、BluFi プロビジョニング、待機時の自動電源オフに対応。MIT ライセンス。

（[中文](README.md) | [English](README_en.md) | 日本語）

> 📖 最も詳細なドキュメントは中国語の [README.md](README.md) です（ピン配置・アーキテクチャ・ビルド/リリース・アニメーション制作手順）。本ページは簡易な日本語要約です。

## 主な仕様

| 項目 | 仕様 |
|---|---|
| MCU | ESP32-S3（16MB Flash / 8MB PSRAM OCT @80MHz） |
| 表示 | GC9D01N **160×160** SPI 円形 LCD（ドライバ：`firmware/zuowei_v2/mz95-v1.0/esp_lcd_gc9d01n.c`） |
| 音声 | VB6824 オフライン DSP（ウェイクワード + AEC）、UART2、OPUS 16K/20ms |
| 通信 | Wi-Fi（BluFi 設定） + ML307 4G Cat.1（UART1）、`DualNetworkBoard` |
| 入力 | **1 線 3 キー** タッチ（3bit シリアルフレーム） + BOOT ボタン |
| 振動 | 振動モータ（GPIO14） |
| 電源 | DC/USB 挿入検出 + `MCU_SLEEP` による電源断、待機 5 分で自動電源オフ（バッテリ駆動時のみ） |

## 主な機能

- **表情と起動アニメーション** — アニメーションは独自 **VPG** 形式（ヘッダ `magic 0xAABBCCDD / size / itemNum / fps:8|height:12|width:12`、以降はフレームごとの JPEG）。再生は同じく独自実装の `lv_vpg` ウィジェット（`components/app_pages/src/lv_vpg.c`）で、**GIF ではありません**。`boot.vpg` は `boot_vpg.c` としてアプリに組み込まれ、起動時に `lv_layer_top()` 上で 1 回だけ再生 → 自動的に削除されて表情ページが現れます（`pm_board_display.hpp:365`）。
- **表情セット** — コンパイル時に選択（`main/Kconfig.projbuild` の `EMOJI_SET_*`）：`set160_zw2`、`set160_zw2_l/_r`、`set160_lxh`、`set160_emo2`（**現在使用中**）、`set240`。
- **ページ** — `components/page_manager` + `components/app_pages`。登録済みページは `ChatGif` / `ChatGifSec` / `WifiConfig` の 3 つのみ。
- **ネットワーク設定** — BluFi（NimBLE）と AP モード（**全画面 QR コード** `CONFIG_WIFI_CONFIG_SHOW_QRCODE=y`、SSID プレフィックス `zuowei`）。
- **ボタン** — クリック：会話切替 / アラーム停止、起動後 10 秒以内に 4 回：Wi-Fi ⇄ 4G 切替、3 回：Wi-Fi リセット。
- **タッチプロトコル** — 1 本の線で 3bit フレームを伝送。各ビットは HIGH 幅で表現（**bit1 = 3ms High + 1ms Low、bit0 = 1ms High + 3ms Low**、閾値 2ms）。key0 → 200ms 振動、key1/key2 は本基板では未使用。
- **自動電源オフ** — `main/boards/common/auto_shutdown_timer.{cc,h}`。idle / AP 設定 / アクティベート待ちの状態のみ計時、300 秒で `MCU_SLEEP` を Low（3 秒で切れなければ deep sleep にフォールバック）、バッテリ駆動時のみ有効。
- **その他** — 天気（心知天気 API）、アラーム、**MCP** によるデバイス制御、OTA（`https://xrobo.qiniuapi.com/v1/ota/`）。

## 基板コードの配置（重要）

本リポジトリは `CONFIG_BOARD_TYPE_*` を使いません。基板ディレクトリは外部にあります：

- `sdkconfig`：`CONFIG_BOARD_PATH="../../firmware/zuowei_v2/mz95-v1.0"`、`CONFIG_CUSTOM_BOARD_TYPE="mz95-v1.0"`
- `main/CMakeLists.txt:82` が `main/boards/../../firmware/zuowei_v2/mz95-v1.0` に解決
- そのディレクトリには **`CMakeLists.txt` が無い**ため `GLOB` で `*.c/*.cc` を収集（`main/CMakeLists.txt:92`）。基板用ソースを追加しても CMake の変更は不要です。

## ビルドと書き込み

ESP-IDF **v5.4 以上**（CI イメージ `espressif/idf:release-v5.4`、v5.5.2 でも確認済み）。

```powershell
cd D:\mz95-v1.0
idf.py @firmware/zuowei_v2/mz95-v1.0/build.cfg build   # 基板デフォルト + ターゲット + フォント
idf.py -p COM124 flash monitor
```

**`sdkconfig` は意図的に git 管理下にあります** — 基板パス、パーティションテーブル、LVGL、BluFi などの設定が含まれるため、クローン直後でも同一のファームウェアがビルドできます。`git rm --cached sdkconfig` はしないでください。

パーティションテーブル `partitions/v2/16m_modify.csv`：`ota_0` 7MB @0x20000、`ota_1` 7MB @0x720000、`assets1` littlefs 0x1E0000 @0xE20000（`/assets1` にマウント）。

## アセット生成（GIF → VPG → C 配列）

```powershell
python gif_to_vpg.py input.gif out.vpg                      # GIF → VPG
python gif_to_vpg.py boot.vpg firmware/zuowei_v2/mz95-v1.0/boot_vpg.c boot_vpg   # VPG → C 配列
```

表情を追加する場合は、生成した `.c` を選択中の `components/app_pages/assets/images/vpg/set*/` に置き、**さらに** `components/app_pages/src/page_chat_gif.c` の `s_emotion_map[]` に 1 行追加してください（ファイルを置くだけでは使われません）。

## リリース用パッケージング

```powershell
python create_merge_bin.py -v 1.9.1     # bootloader + パーティションテーブル + アプリ → build/release_v*_*/
```

## 既知の制限

- NERTC（`components/nertc_sdk`、`nertc_wake_up`）は同梱されていますが本基板では無効で、CMake は `mz73-s3-sm` でのみ許可します。
- BLE/HTTP によるオンライン表情差し替えは未接続です（`app_init_ble_vpg()` に呼び出し元がありません）。
- `VBAT_DET_GPIO` と I2C ピンは予約のみで未使用（バッテリ残量表示はありません）。
- `.github/workflows/build.yml` は上流のマルチ基板マトリクスのままで、外部基板ディレクトリ方式には未対応です。

## 謝辞 / ライセンス

[78/xiaozhi-esp32](https://github.com/78/xiaozhi-esp32)（作者 [虾哥](https://github.com/78) とコントリビュータ）をベースにしています。**MIT License** で公開 — [LICENSE](LICENSE) を参照。
