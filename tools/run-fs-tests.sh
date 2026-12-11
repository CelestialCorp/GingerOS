#!/bin/sh
set -eu

qemu=${1:-qemu-system-i386}
kernel=${2:-build/kernel.elf}
disk=${3:-build/fs-test-disk.img}
log=${4:-build/test-fs-results.log}

run_phase() {
    phase=$1
    argument=$2
    phase_log="${log}.${phase}.log"
    status=0

    timeout 90s "$qemu" -m 128M -kernel "$kernel" -append "$argument" \
        -drive "file=$disk,format=raw,if=ide,index=0,media=disk" \
        -display none -serial stdio -no-reboot -no-shutdown \
        -device isa-debug-exit,iobase=0xf4,iosize=0x04 \
        >"$phase_log" 2>&1 || status=$?

    tr -d '\r' <"$phase_log" >"${phase_log}.cleaned"
    mv "${phase_log}.cleaned" "$phase_log"
    {
        printf '[FS TEST %s]\n' "$phase"
        cat "$phase_log"
    } >>"$log"

    if [ "$status" -ne 33 ]; then
        echo "QEMU $phase phase failed or returned status $status; log: $phase_log" >&2
        cat "$phase_log"
        exit 1
    fi
    if grep -Eiq '\[(FAT16|VFS|TEST)\].*FAIL|\[PANIC\]|PANIC:|\[ERROR\]|\[ERR\]|error:' "$phase_log"; then
        echo "Failure marker found in $phase phase; log: $phase_log" >&2
        cat "$phase_log"
        exit 1
    fi
    if ! grep -Fq "[TEST] ALL PASS" "$phase_log"; then
        echo "Missing [TEST] ALL PASS in $phase phase; log: $phase_log" >&2
        cat "$phase_log"
        exit 1
    fi
}

: >"$log"
run_phase write fat16-write-test
if ! grep -Fq "[FAT16] Write phase completed" "${log}.write.log"; then
    echo "Missing FAT16 write-phase marker; log: ${log}.write.log" >&2
    cat "${log}.write.log"
    exit 1
fi
for marker in \
    "[FAT16] Volume full handled without corruption" \
    "[FAT16] Cluster reclamation verified"
do
    if ! grep -Fq "$marker" "${log}.write.log"; then
        echo "Missing required marker: $marker; log: ${log}.write.log" >&2
        cat "${log}.write.log"
        exit 1
    fi
done

run_phase verify fat16-verify-test
for marker in \
    "[FAT16] Reboot verification started" \
    "[FAT16] Small file persistence OK" \
    "[FAT16] Multi-cluster persistence OK" \
    "[VFS] Nested directory persistence OK" \
    "[FAT16] Persistence tests passed"
do
    if ! grep -Fq "$marker" "${log}.verify.log"; then
        echo "Missing required marker: $marker; log: ${log}.verify.log" >&2
        cat "${log}.verify.log"
        exit 1
    fi
done

if ! python3 - "$disk" >>"$log" <<'PY'
import struct
import sys

with open(sys.argv[1], "rb") as image_file:
    image = image_file.read()
reserved_sectors = struct.unpack_from("<H", image, 14)[0]
fat_count = image[16]
fat_sectors = struct.unpack_from("<H", image, 22)[0]
fat_size = fat_sectors * 512
first_fat = image[reserved_sectors * 512:
                  reserved_sectors * 512 + fat_size]
second_fat_start = (reserved_sectors + fat_sectors) * 512
second_fat = image[second_fat_start:second_fat_start + fat_size]
if fat_count != 2 or first_fat != second_fat:
    raise SystemExit("FAT mirrors differ")
print("[FAT16] FAT copies synchronized")
PY
then
    echo "FAT copies are not synchronized after persistence test; log: $log" >&2
    exit 1
fi

echo "=== QEMU FAT16 persistence tests passed (two boots, same image) ==="
cat "$log"
