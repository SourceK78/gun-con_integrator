# アダプタ基板

このフォルダのデータを使って、JLCPCBやPCBWayなどの基板製造サービスでアダプタ基板を発注できます。

| ファイル | 内容 |
|---|---|
| [gun-con_integrator_adapter.zip](gun-con_integrator_adapter.zip) | ガーバー・ドリルデータ |
| [bom.csv](bom.csv) | 部品表（BOM） |
| [positions.csv](positions.csv) | 部品配置データ |
| [gun-con_integrator_adapter_schematic.pdf](gun-con_integrator_adapter_schematic.pdf) | 回路図 |

## BOM

| **Reference** | **Part** | **Footprint** | **Qty** | **Link** |
|---|---|---|---|---|
| RZ1 | RP2040-Zero | RP2040-Zero | 1 | [LCSC C5350143](https://www.lcsc.com/product-detail/C5350143.html) |
| U1 | LM1881（ビデオ同期分離IC） | SO-8 | 1 | [LCSC C2649398](https://www.lcsc.com/product-detail/C2649398.html) |
| U2 | 74LVC3G17（シュミットトリガーバッファ） | MSOP-8 | 1 | [LCSC C18213](https://www.lcsc.com/product-detail/C18213.html) |
| U3 | 74LVC3G07（オープンドレインバッファ） | MSOP-8 | 1 | [LCSC C131914](https://www.lcsc.com/product-detail/C131914.html) |
| USB1 | USB Type-Aコネクタ（GUNCON3） | USB-A TH | 1 | [LCSC C720525](https://www.lcsc.com/product-detail/C720525.html) |
| AV1 | AV（RCA）コネクタ | TH | 1 | [LCSC C18080](https://www.lcsc.com/product-detail/C18080.html) |
| CN1 | PH 9ピンコネクタ（PS） | B9B-PH-K-S | 1 | [LCSC C594307](https://www.lcsc.com/product-detail/C594307.html) |
| CN2 | PH 9ピンコネクタ（SS） | B9B-PH-K-S | 1 | CN1と同一部品 |
| CN3 | PH 5ピンコネクタ（DC） | B5B-PH-K-S | 1 | [LCSC C157993](https://www.lcsc.com/product-detail/C157993.html) |
| SW1 | スライドスイッチ（MODE: HB/GC2/GC1） | SS13D07VG4 | 1 | [LCSC C2681578](https://www.lcsc.com/product-detail/C2681578.html) |
| J1 | ピンヘッダ 1x03 2.54mm（デバッグ用Serial） | TH | 1 | - |
| C1, C2, C3, C4, C5 | 0.1uF コンデンサ | 1206 | 5 | - |
| R1, R2 | 1kΩ 抵抗 | 1206 | 2 | - |
| R3, R4, R5 | 4.7kΩ 抵抗 | 1206 | 3 | - |
| R6 | 680kΩ 抵抗 | 1206 | 1 | - |
| R7 | 330Ω 抵抗 | 1206 | 1 | - |
| R8, R9 | 220Ω 抵抗 | 1206 | 2 | - |

<img src="../assets/adapter_pcb.png" />
