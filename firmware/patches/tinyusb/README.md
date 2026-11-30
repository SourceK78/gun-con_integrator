# TinyUSB の Windows 互換パッチ

TinyUSB は Pico SDK 2.2.0 と同じ 0.18.0 のコミット `86ad6e56c1700e85f1c5678607a762cfe3aa2f47` に固定しています。初回のビルド前に、リポジトリのルートで `git submodule update --init --recursive` を実行してください。CMake がビルドディレクトリの `_deps/tinyusb/` にソースを用意し、以下のパッチを適用します。

- [`ncm-windows-divisor.patch`](ncm-windows-divisor.patch) は、`src/class/net/ncm_device.c` の `wNdbInDivisor` と `wNdbOutDivisor` を 1 から 4 に変更します。Windows 11 の KB5124008 適用後に Web コンフィグの USB ネットワークがコード 10 で起動できなくなる問題への対策です。[TinyUSB PR #3914](https://github.com/hathach/tinyusb/pull/3914)
- [`dhcp-windows-compat.patch`](dhcp-windows-compat.patch) は、`lib/networking/dhserver.c` で PAD と END を長さフィールドなしのオプションとして解析し、OFFER と ACK でクライアントの broadcast フラグを保持してサーバーアドレスを設定します。
