#!/bin/bash
# xl for thor (Git Bash on Windows): the same USB protocol as HakiOS's ./xl, without flock / Linux-only parts.
# Everything is RAM-only: fastboot boot, the loader's own fastboot; nothing is flashed.
#
#   xl-thor.sh enter [IMG]       Android/fastboot -> our loader in RAM (default: the newest RELEASE usb image)
#   xl-thor.sh ramdisk [FILE]    upload the big system image (default system.apfs) into the loader's RAM
#   xl-thor.sh run [SECS]        upload kernel + root.apfs + cmdline, run it, wait, fetch the log (logs/)
#   xl-thor.sh log | state | reboot | screenshot | stop   (stop: end a detached run, fetch its log)
# XL_DETACH=1 xl-thor.sh run SECS: start the run and return at once (the desktop stays up SECS seconds)
# Env: XL_CMDLINE (default "-v rd=md0"), XL_RAMDISK (default root.apfs; "none")
cd "$(dirname "$0")" || exit 1
SERIAL=${SERIAL:?set SERIAL to the phone's serial (adb devices)}
IMG=${2:-}
mkdir -p logs
# the loader's USB serial string is "xnuloader", ABL's is the phone's serial
fbs() { fastboot devices 2>/dev/null | grep -qi '^xnuloader' && echo xnuloader || echo "$SERIAL"; }
fb() { timeout "${FB_TIMEOUT:-15}" fastboot -s "$(fbs)" "$@" 2>&1; }
is_loader() { fastboot devices 2>/dev/null | grep -qi '^xnuloader' && fb getvar product | grep -q 'product: xnuloader'; }
state() {
	if is_loader; then echo loader
	elif fastboot devices 2>/dev/null | grep -q .; then echo fastboot
	elif adb -s "$SERIAL" get-state 2>/dev/null | grep -q device; then echo android
	else echo absent; fi
}
wait_for() { local i; for ((i = 0; i < $2; i += 2)); do [ "$(state)" = "$1" ] && return 0; sleep 2; done; return 1; }
enter() {
	case "$(state)" in
	loader) return 0 ;;
	android) adb -s "$SERIAL" reboot bootloader; wait_for fastboot 60 || { echo "xl-thor: no fastboot"; return 1; } ;;
	fastboot) ;;
	*) echo "xl-thor: phone absent"; return 1 ;;
	esac
	[ -n "$IMG" ] || IMG=$(ls -d ../build-artifacts/thor-silicium-usb-v*/xnu-thor-usb.img 2>/dev/null | sort -V | tail -1)
	echo "xl-thor: fastboot boot $IMG"
	FB_TIMEOUT=40 fb boot "$IMG" | grep -q OKAY || { echo "xl-thor: boot refused"; return 1; }
	wait_for loader 90 && { echo "xl-thor: loader is up"; fb getvar version | head -1; return 0; }
	echo "xl-thor: loader did not come up (state: $(state))"; return 1
}
fetch_log() { rm -f "$1"; FB_TIMEOUT=30 fb get_staged "$1" >/dev/null; [ -s "$1" ] && tr -d '\0' < "$1" > "$1.tmp" && mv "$1.tmp" "$1"; }
case "$1" in
enter) enter ;;
state) state ;;
reboot) fb reboot ;;
stop)
	fb oem stop | tail -1
	for i in $(seq 1 60); do r=$(fb getvar result | grep '^result:'); case "$r" in *running*|"") sleep 2 ;; *) break ;; esac; done
	log=logs/$(date +%H%M%S)-run.log; fb oem log >/dev/null; fetch_log "$log"; echo "$r  [$log]"
	;;
log) fb oem log >/dev/null && fetch_log logs/loader.log && cat logs/loader.log ;;
ramdisk)
	f=${2:-system.apfs}; [ -f "$f" ] || { echo "no $f"; exit 1; }
	t0=$(date +%s)
	fb oem ramdisk | grep -q OKAY || { echo "xl-thor: loader refused ramdisk (no memory window?)"; fb oem ramdisk; exit 1; }
	FB_TIMEOUT=3000 fb stage "$f" | tail -2
	echo "xl-thor: $(( $(stat -c %s "$f") / 1048576 )) MB in $(( $(date +%s) - t0 )) s"
	;;
run)
	secs=${2:-60}; rd=${XL_RAMDISK:-root.apfs}; args=${XL_CMDLINE--v rd=md0}
	items="kernel=hakios-kernel"; [ "$rd" != none ] && items="$items ramdisk=$rd"
	python mkpayload.py -o run-payload.bin $items --cmdline "loader_return_after=$secs epoch=$(date +%s) sb_delay=8 $args" >/dev/null || exit 1
	FB_TIMEOUT=60 fb stage run-payload.bin | grep -q OKAY || { echo "xl-thor: payload upload failed"; exit 1; }
	stamp=$(date +%H%M%S); log=logs/$stamp-run.log
	fb oem run >/dev/null
	if [ -n "${XL_DETACH:-}" ]; then
		echo "xl-thor: running for up to $secs s (detached; 'xl-thor.sh screenshot', 'xl-thor.sh stop')"; exit 0
	fi
	t_run=$(date +%s)
	deadline=$(( t_run + secs + 120 ))
	while :; do
		r=$(fb getvar result | grep '^result:')
		echo "+$(( $(date +%s) - t_run ))s ${r:-<no answer>} [$(fastboot devices 2>/dev/null | cut -f1 | tr '\n' ' ')]" >> "$log.poll"
		case "$r" in ""|*running*) ;; *) break ;; esac
		[ "$(date +%s)" -ge "$deadline" ] && { r=; break; }
		fb oem log | grep -q OKAY && fetch_log "$log.live"
		sleep 2
	done
	[ -z "$r" ] && { echo "xl-thor: no result (kernel hung?); partial log: $log.live"; exit 2; }
	fb oem log >/dev/null; fetch_log "$log"; echo "$r  [$log]"
	;;
screenshot)
	geom=$(fb getvar screen | sed -n 's/^screen: //p'); [ -n "$geom" ] || { echo "no screen"; exit 1; }
	fb oem screenshot >/dev/null; FB_TIMEOUT=120 fb get_staged logs/screen.raw >/dev/null
	python - logs/screen.raw logs/screen.png $geom <<'PY'
import struct, sys, zlib
raw, out, w, h, stride = sys.argv[1], sys.argv[2], *map(int, sys.argv[3:6])
d = open(raw, 'rb').read(); rows = bytearray()
for y in range(h):
    l = d[y*stride:y*stride+w*4]; rows.append(0); px = bytearray(w*3)
    px[0::3], px[1::3], px[2::3] = l[2::4], l[1::4], l[0::4]; rows += px
c = lambda k, b: struct.pack('>I', len(b)) + k + b + struct.pack('>I', zlib.crc32(k + b))
open(out, 'wb').write(b'\x89PNG\r\n\x1a\n' + c(b'IHDR', struct.pack('>IIBBBBB', w, h, 8, 2, 0, 0, 0)) + c(b'IDAT', zlib.compress(bytes(rows), 6)) + c(b'IEND', b''))
print(out)
PY
	;;
*) sed -n '2,12p' "$0" ;;
esac
