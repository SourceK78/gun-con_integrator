# 第三者コードの出典とライセンス

Gun-Con Integrator のライセンス本文は [LICENSE](LICENSE) を参照してください。移植・同梱したコード、およびリンクされる外部ライブラリの表記を以下に記載します。

## 移植・同梱したコード

| 出典 | 利用箇所 | ライセンスと表記 |
|---|---|---|
| [Beardypig の guncon3](https://github.com/beardypig/guncon3/blob/master/guncon3.c) | 鍵テーブルとパケット復号処理を [ファームウェア](firmware/common/guncon3_proto.c) に移植。 | 元のソースは GPL v2 またはそれ以降。[GPL v2 原文](LICENSE) |
| [gameotaku79/Guncon3Windows](https://github.com/gameotaku79/Guncon3Windows/blob/main/src/GunconUSB/GunconReader.cs)（[sonik-br/GunconUSB](https://github.com/sonik-br/GunconUSB) のフォーク） | ファームウェアの復号処理に、鍵テーブルのオフセットの扱いを反映。 | [上流の GPL v2 ライセンス](https://github.com/gameotaku79/Guncon3Windows/blob/main/LICENSE) |
| [OrangeFox86/DreamPicoPort（旧 DreamcastControllerUsbPico）](https://github.com/OrangeFox86/DreamPicoPort) | ドリームキャスト版の [Maple パケット送受信用 PIO](firmware/dreamcast/src/dc_maple.pio) を移植・改変。 | MIT。[移植元の著作権表示とライセンス](firmware/dreamcast/THIRD_PARTY_LICENSES.md) |
| [sekigon-gonnoc/Pico-PIO-USB](https://github.com/sekigon-gonnoc/Pico-PIO-USB/tree/fe9133fc513b82cc3dc62c67cb51f2339cf29ef7) | ガンコン3との USB ホスト通信。サブモジュールの基準は上流タグ 0.6.1（`fe9133fc513b82cc3dc62c67cb51f2339cf29ef7`）。プロジェクト固有のピン設定は各機種のファームウェア側で指定。 | MIT。[著作権表示とライセンス](firmware/common/lib/Pico-PIO-USB/LICENSE) |
| [hathach/TinyUSB](https://github.com/hathach/tinyusb/tree/86ad6e56c1700e85f1c5678607a762cfe3aa2f47) | USB ホスト・デバイス通信。Pico SDK 2.2.0 と同じ 0.18.0 をサブモジュールで取得し、ビルド用コピーに [NCM と DHCP のパッチ](firmware/patches/tinyusb/README.md) を適用。 | TinyUSB 本体は MIT。[著作権表示とライセンス](firmware/common/lib/tinyusb/LICENSE)。同梱ツリー内の各ファイルや追加コンポーネントの表記も適用。 |
| Sergey Fetisov の DHCP サーバー | [TinyUSB の DHCP サーバー](firmware/common/lib/tinyusb/lib/networking/dhserver.c) を改変し、Webコンフィグで使用。 | MIT。[著作権表示とライセンス](licenses/dhserver.txt) |
| [Raspberry Pi Pico SDK の CMake インポートスクリプト](https://github.com/raspberrypi/pico-sdk/blob/2.2.0/external/pico_sdk_import.cmake) | [pico_sdk_import.cmake](firmware/common/pico_sdk_import.cmake) に同梱。 | BSD-3-Clause。著作権表示と本文はファイル冒頭に記載。 |
| [Raspberry Pi の pico-examples](https://github.com/raspberrypi/pico-examples/blob/4c3a3dc0196dd426fddd709616d0da984e027bab/pio/ws2812/ws2812.pio) | RGB LED 駆動用の [PIOプログラム](firmware/common/ws2812.pio) と [初期化処理](firmware/common/ws2812.c) を移植・改変。 | BSD-3-Clause。[著作権表示とライセンス](licenses/pico-sdk.txt)（Pico SDK と同じ本文） |

## ファームウェアにリンクされる外部ライブラリ

| 出典 | 利用箇所 | ライセンスと表記 |
|---|---|---|
| [Raspberry Pi Pico SDK 2.2.0](https://github.com/raspberrypi/pico-sdk/tree/a1438dff1d38bd9c65dbd693f0e5db4b9ae91779) | RP2040・RP2350 の起動コード、ハードウェア制御など。 | BSD-3-Clause。[著作権表示とライセンス](licenses/pico-sdk.txt) |
| [lwIP 2.2.1](https://github.com/lwip-tcpip/lwip/tree/77dcd25a72509eb83f72b033d219b1d40cd8eb95) | Pico SDK のサブモジュールから利用する、Webコンフィグ用 TCP/IP スタック。 | BSD-3-Clause。[著作権表示とライセンス](licenses/lwip.txt)。ソースの各ファイルに個別の表記がある場合はそちらも適用。 |
| [Arm GNU Toolchain 15.2.Rel1](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads) | Newlib の標準Cライブラリ・数学関数などと GCC ランタイム。 | [Newlib・libgloss の著作権表示とライセンス](licenses/newlib-libgloss.txt) はツールチェーン付属の `license.txt` の該当箇所。GCC ランタイムには [GPL v3](licenses/gpl-3.0.txt) と [GCC Runtime Library Exception 3.1](licenses/gcc-runtime-exception.txt) が適用。 |

## UF2 配布時のソースと表記

UF2を公開する場合は、同じリリースページでビルドに対応する完全なソースとライセンス表記を入手できるようにします。対応ソースには上記の依存コードに加え、機種別の `CMakeLists.txt`、`firmware/common/cmake/` のスクリプト、埋め込むWeb画面など、ビルドに使ったファイルを含めます。Git サブモジュールを使う場合も、ソース配布用アーカイブには依存コードの実ファイルを含めます。[GPL v2 第3条](LICENSE)
