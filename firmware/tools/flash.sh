#!/bin/sh
# 動作中のファームウェアに CDC で 'B' を送って BOOTSEL にし、uf2 を書き込む (Raspberry Pi のデスクトップ自動マウント前提)
#   firmware/tools/flash.sh [uf2]   既定は firmware/playstation/build/gcon_integrator_ps.uf2
set -e
ROOT=$(cd "$(dirname "$0")/.." && pwd)
UF2=${1:-$ROOT/playstation/build/gcon_integrator_ps.uf2}
# RP2040 は RPI-RP2、RP2350 は RP2350 という名前でマウントされる
find_mnt() {
    for d in /media/$USER/RPI-RP2 /media/$USER/RP2350; do
        if mountpoint -q "$d" && [ -w "$d" ]; then MNT=$d; return 0; fi
    done
    return 1
}
MNT=
# ttyACM の番号は変わることがあるので by-id で探す
TTY=$(ls /dev/serial/by-id/usb-Gun-Con_Integrator_* 2>/dev/null | head -1)
if ! find_mnt && [ -n "$TTY" ]; then
    python3 -c "import serial,time,sys; s=serial.Serial(sys.argv[1],115200); s.dtr=True; time.sleep(0.3); s.write(b'B'); time.sleep(0.3)" "$TTY" 2>/dev/null || true
fi
# ディレクトリができてもマウントが終わるまでは書けないので、書き込めるまで待つ
i=0
while ! find_mnt; do
    i=$((i+1)); [ $i -gt 40 ] && { echo "RPI-RP2 / RP2350 が見つかりません (BOOT を押しながら挿してください)"; exit 1; }
    sleep 0.5
done
if ! cp "$UF2" "$MNT/"; then
    echo "コピーに失敗しました"
    exit 1
fi
sync
echo "flashed $UF2"
i=0
while ! ls /dev/serial/by-id/usb-Gun-Con_Integrator_* >/dev/null 2>&1; do i=$((i+1)); [ $i -gt 40 ] && break; sleep 0.5; done
