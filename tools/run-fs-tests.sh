#!/bin/sh
set -eu

qemu=${1:-qemu-system-i386}
kernel=${2:-build/kernel.elf}
disk=${3:-build/fs-test-disk.img}
log=${4:-build/test-fs-results.log}
image_snapshot="${log}.image-before-malformed"

cleanup() {
    if [ -f "$image_snapshot" ]; then
        cp "$image_snapshot" "$disk"
        rm -f "$image_snapshot"
    fi
}
trap cleanup 0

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
        printf '[FS TEST %s] QEMU exit status=%s\n' "$phase" "$status"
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

check_image() {
    mode=$1
    python3 - "$disk" "$image_snapshot" "$mode" >>"$log" <<'PY'
import struct
import sys

disk_path, snapshot_path, mode = sys.argv[1:]
with open(disk_path, "rb") as image_file:
    image = bytearray(image_file.read())

sector_size = struct.unpack_from("<H", image, 11)[0]
sectors_per_cluster = image[13]
reserved_sectors = struct.unpack_from("<H", image, 14)[0]
fat_count = image[16]
root_entries = struct.unpack_from("<H", image, 17)[0]
fat_sectors = struct.unpack_from("<H", image, 22)[0]
if (sector_size != 512 or sectors_per_cluster == 0 or
        fat_count != 2 or fat_sectors == 0):
    raise SystemExit("unexpected FAT16 test volume layout")

fat_size = fat_sectors * sector_size
fat_start = reserved_sectors * sector_size
root_start_sector = reserved_sectors + fat_count * fat_sectors
root_sectors = (root_entries * 32 + sector_size - 1) // sector_size
data_start_sector = root_start_sector + root_sectors


def fat_copy(copy):
    start = fat_start + copy * fat_size
    return bytes(image[start:start + fat_size])


def fat_value(cluster, copy=0):
    start = fat_start + copy * fat_size + cluster * 2
    return struct.unpack_from("<H", image, start)[0]


def set_fat_value(cluster, value):
    for copy in range(fat_count):
        start = fat_start + copy * fat_size + cluster * 2
        struct.pack_into("<H", image, start, value)


def cluster_lba(cluster):
    return data_start_sector + (cluster - 2) * sectors_per_cluster


def directory_entries(first_cluster=0, root=False):
    if root:
        sectors = range(root_start_sector, root_start_sector + root_sectors)
        clusters = None
    else:
        clusters = []
        current = first_cluster
        for _ in range((len(image) // sector_size) + 1):
            if current < 2:
                raise SystemExit("invalid directory cluster")
            clusters.append(current)
            following = fat_value(current)
            if following >= 0xFFF8:
                break
            if following == 0 or following == 1 or following >= 0xFFF0:
                raise SystemExit("malformed directory FAT chain")
            current = following
        else:
            raise SystemExit("cyclic directory FAT chain")
        sectors = (
            lba
            for cluster in clusters
            for lba in range(cluster_lba(cluster),
                             cluster_lba(cluster) + sectors_per_cluster)
        )

    for lba in sectors:
        base = lba * sector_size
        for offset in range(0, sector_size, 32):
            absolute = base + offset
            entry = bytes(image[absolute:absolute + 32])
            if entry[0] == 0:
                return
            yield absolute, entry


def find_entry(name, first_cluster=0, root=False, include_deleted=False):
    encoded_name = name.encode("ascii")
    for absolute, entry in directory_entries(first_cluster, root):
        if entry[0] == 0xE5:
            if include_deleted and entry[1:11] == encoded_name[1:11]:
                return absolute, entry
            continue
        if entry[11] == 0x0F or (entry[11] & 0x08):
            continue
        if entry[:11] == encoded_name:
            return absolute, entry
    return None


def entry_cluster(entry):
    return struct.unpack_from("<H", entry, 26)[0]


def entry_size(entry):
    return struct.unpack_from("<I", entry, 28)[0]


def read_chain(first_cluster, expected_size=None):
    clusters = []
    current = first_cluster
    for _ in range((len(image) // sector_size) + 1):
        if current < 2:
            raise SystemExit("invalid file cluster")
        clusters.append(current)
        following = fat_value(current)
        if following >= 0xFFF8:
            if expected_size is not None:
                needed = (expected_size +
                          sector_size * sectors_per_cluster - 1) // (
                              sector_size * sectors_per_cluster)
                if len(clusters) < needed:
                    raise SystemExit("file chain shorter than its size")
            return clusters
        if following == 0 or following == 1 or following >= 0xFFF0:
            raise SystemExit("invalid file FAT link")
        current = following
    raise SystemExit("cyclic file FAT chain")


def read_file(entry):
    size = entry_size(entry)
    if size == 0:
        return b""
    chain = read_chain(entry_cluster(entry), size)
    data = bytearray()
    for cluster in chain:
        start = cluster_lba(cluster) * sector_size
        data.extend(image[start:start +
                          sector_size * sectors_per_cluster])
    return bytes(data[:size])


folder = find_entry("FSTEST     ", root=True)
if folder is None or entry_cluster(folder[1]) < 2:
    raise SystemExit("FSTEST directory entry is missing")
folder_cluster = entry_cluster(folder[1])

if mode == "prepare-malformed":
    victim = find_entry("VICTIM  BIN", folder_cluster)
    keeper = find_entry("KEEPER  BIN", folder_cluster)
    if victim is None or keeper is None:
        raise SystemExit("malformed-chain test files are missing")
    victim_cluster = entry_cluster(victim[1])
    keeper_cluster = entry_cluster(keeper[1])
    if (victim_cluster < 2 or keeper_cluster < 2 or
            victim_cluster == keeper_cluster or
            entry_size(victim[1]) != sector_size or
            entry_size(keeper[1]) != sector_size or
            fat_value(victim_cluster) < 0xFFF8 or
            fat_value(keeper_cluster) < 0xFFF8):
        raise SystemExit("malformed-chain test files have unexpected chains")
    if fat_copy(0) != fat_copy(1):
        raise SystemExit("FAT mirrors differ before malformed-chain test")
    with open(snapshot_path, "wb") as snapshot:
        snapshot.write(image)
    set_fat_value(victim_cluster, keeper_cluster)
    with open(disk_path, "wb") as image_file:
        image_file.write(image)
    print("[FAT16] Injected a cross-linked victim chain for unlink test")

elif mode == "verify-restore-malformed":
    with open(snapshot_path, "rb") as snapshot:
        baseline_image = snapshot.read()
    if len(baseline_image) != len(image):
        raise SystemExit("invalid pre-test disk snapshot")
    baseline = baseline_image[fat_start:fat_start + fat_size]
    if fat_copy(0) != fat_copy(1):
        raise SystemExit("FAT mirrors diverged during malformed unlink test")
    victim = find_entry("VICTIM  BIN", folder_cluster)
    keeper = find_entry("KEEPER  BIN", folder_cluster)
    if victim is None or keeper is None:
        raise SystemExit("unlink changed a file directory entry")
    victim_cluster = entry_cluster(victim[1])
    keeper_cluster = entry_cluster(keeper[1])
    expected_fat = bytearray(baseline)
    original_value = struct.unpack_from("<H", baseline,
                                        victim_cluster * 2)[0]
    struct.pack_into("<H", expected_fat, victim_cluster * 2, keeper_cluster)
    if fat_copy(0) != bytes(expected_fat):
        raise SystemExit("unlink modified FAT entries despite the shared chain")
    if (entry_cluster(victim[1]) != victim_cluster or
            entry_cluster(keeper[1]) != keeper_cluster or
            read_file(keeper[1]) != bytes((i * 29 + 7) & 0xFF
                                          for i in range(sector_size))):
        raise SystemExit("keeper metadata or content changed after unlink")
    set_fat_value(victim_cluster, original_value)
    if fat_copy(0) != fat_copy(1):
        raise SystemExit("FAT mirrors differ after restoring malformed test")
    with open(disk_path, "wb") as image_file:
        image_file.write(image)
    print("[FAT16] Malformed unlink left FAT and directory entries unchanged")

elif mode == "verify-final":
    if fat_copy(0) != fat_copy(1):
        raise SystemExit("FAT mirrors differ after filesystem tests")
    for name, size in (
            ("RECOVER BIN", sector_size),
            ("VICTIM  BIN", sector_size),
            ("KEEPER  BIN", sector_size),
            ("FDTRUNC TXT", len(b"descriptor exhaustion preserves data"))):
        found = find_entry(name, folder_cluster)
        if found is None or entry_size(found[1]) != size:
            raise SystemExit(f"{name} directory entry has wrong size")
        if len(read_chain(entry_cluster(found[1]), size)) != 1:
            raise SystemExit(f"{name} FAT chain has an unexpected length")
    recovered = find_entry("RECOVER BIN", folder_cluster)[1]
    victim = find_entry("VICTIM  BIN", folder_cluster)[1]
    keeper = find_entry("KEEPER  BIN", folder_cluster)[1]
    if read_file(recovered) != bytes((i * 13 + 7) & 0xFF
                                     for i in range(sector_size)):
        raise SystemExit("reused-cluster file content mismatch")
    if read_file(victim) != bytes((i * 17 + 3) & 0xFF
                                  for i in range(sector_size)):
        raise SystemExit("victim file content mismatch")
    if read_file(keeper) != bytes((i * 29 + 7) & 0xFF
                                  for i in range(sector_size)):
        raise SystemExit("keeper file content mismatch")
    fdtrunc = find_entry("FDTRUNC TXT", folder_cluster)[1]
    if read_file(fdtrunc) != b"descriptor exhaustion preserves data":
        raise SystemExit("O_TRUNC descriptor exhaustion changed file content")
    if find_entry("GONE    BIN", folder_cluster) is not None:
        raise SystemExit("unlinked file still has a live directory entry")
    deleted = find_entry("GONE    BIN", folder_cluster,
                         include_deleted=True)
    if (deleted is None or deleted[1][0] != 0xE5 or
            entry_size(deleted[1]) != sector_size):
        raise SystemExit("unlinked directory entry is not marked deleted")
    gone_cluster = entry_cluster(deleted[1])
    if gone_cluster < 2 or fat_value(gone_cluster) != 0:
        raise SystemExit("unlinked file cluster was not returned to FAT")
    print("[FAT16] Final directory, sizes, contents and cluster states verified")
    print("[FAT16] FAT copies synchronized")

else:
    raise SystemExit(f"unknown image-check mode: {mode}")
PY
}

: >"$log"
run_phase write fat16-write-test
for marker in \
    "[FAT16] Write phase completed" \
    "[FAT16] Volume full handled without corruption" \
    "[FAT16] Cluster reclamation verified" \
    "[VFS] O_TRUNC descriptor exhaustion preserved contents"
do
    if ! grep -Fq "$marker" "${log}.write.log"; then
        echo "Missing required marker: $marker; log: ${log}.write.log" >&2
        cat "${log}.write.log"
        exit 1
    fi
done

check_image prepare-malformed
run_phase unlink fat16-unlink-test
if ! grep -Fq "[FAT16] Malformed shared chain unlink rejected safely" "${log}.unlink.log"; then
    echo "Missing malformed-unlink marker; log: ${log}.unlink.log" >&2
    cat "${log}.unlink.log"
    exit 1
fi
check_image verify-restore-malformed
rm -f "$image_snapshot"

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

check_image verify-final
echo "=== QEMU FAT16/VFS tests passed (three boots, same image) ==="
cat "$log"
