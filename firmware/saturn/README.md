# セガサターン版

ガンコン3をバーチャガンとして使うためのファームウェアです。

## ビルドと書き込み

リポジトリのルートから実行します。  
-DPICO_SDK_PATH は、実際のパスに変更してください。

```sh
cmake -S firmware/saturn -B firmware/saturn/build -DPICO_SDK_PATH="$HOME/pico/pico-sdk"
cmake --build firmware/saturn/build -j4
```

`firmware/saturn/build/gcon_integrator_saturn.uf2`を書き込みます。

## 配線

| 信号 | RP2040-Zero | 備考 |
|---|---:|---|
| ガンコン3 USB D+ / D- | GP2 / GP3 | USB-Aメス D+ / D- |
| Saturn TH | GP4 | バッファ経由でSaturn端子4 |
| Saturn Start (TR) | GP5 | バッファ経由でSaturn端子5 |
| Saturn Trigger (TL) | GP6 | バッファ経由でSaturn端子6 |
| LM1881 composite sync | GP10 | 3.3Vにレベル変換した出力 |
| LM1881 vertical sync | GP11 | 3.3Vにレベル変換した出力 |
| LM1881 odd/even | GP12 | 3.3Vにレベル変換した出力 |

3.3 Vで動作するSN74LVC3G07の入力へGPIOをつなぎ、そのオープンドレイン出力をSaturn側へつなぎます。
GNDをRP2040とSaturn端子9で共通にします。Saturnの5 VはRP2040のVBUS/5 Vへ接続しません。

バーチャガン ID `0xA` のため、Saturn端子2 (D1) と端子3 (D0) はそれぞれ
1kΩ程度でGNDへ接続し、端子7 (D3) と端子8 (D2) は未接続にします。

## 使い方

### ボタンの割り当て

| ガンコン3の操作 | バーチャガン |
|---|---|
| トリガー | トリガー |
| C1 または C2 | Start |

キャリブレーション中はSaturnへのトリガー/Start/ラッチ出力を止めます。
設定形式は既存ファームウェアと共通なので、保存済みのガンコン3射影変換を再利用できます。

### LED 表示

RP2040-Zeroの内蔵RGB LED（GP16）に、ガンコン3とキャリブレーションの状態を表示します。

| 状態 | LED表示 |
|---|---|
| ガンコン3未接続 | 赤でゆっくり点滅 |
| 照準が有効 | 緑で点灯 |
| 画面外・トラッキング喪失 | 黄橙で点灯 |
| ガンコン単体キャリブレーション中 | 青で速く点滅。点を取得すると一瞬白 |
| キャリブレーション完了 | 緑で3回点滅 |
| キャリブレーション失敗 | 赤で3回点滅 |
| Webコンフィグでブラウザー接続待ち | 水色で点灯 |
| トリガーを引いたとき | 一瞬白 |

## 使用上の注意

- セガサターンのコンポジット映像出力をアダプタのコンポジット映像入力端子に接続してください。
- NTSCとPALは自動で判定します。
