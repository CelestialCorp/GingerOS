#!/usr/bin/env python3
"""Create a small FAT16 image containing test files for the MyOS shell."""

import os
import struct
import sys


SECTOR_SIZE = 512
TOTAL_SECTORS = 32768
SECTORS_PER_CLUSTER = 2
RESERVED_SECTORS = 1
FAT_COUNT = 2
FAT_SECTORS = 64
ROOT_ENTRIES = 512
ROOT_SECTORS = ROOT_ENTRIES * 32 // SECTOR_SIZE
FAT_START = RESERVED_SECTORS
ROOT_START = FAT_START + FAT_COUNT * FAT_SECTORS
DATA_START = ROOT_START + ROOT_SECTORS
CLUSTER_SIZE = SECTOR_SIZE * SECTORS_PER_CLUSTER


def directory_entry(name, attributes, cluster=0, size=0):
    entry = bytearray(32)
    entry[:11] = name
    entry[11] = attributes
    struct.pack_into("<H", entry, 26, cluster)
    struct.pack_into("<I", entry, 28, size)
    return entry


def cluster_lba(cluster):
    return DATA_START + (cluster - 2) * SECTORS_PER_CLUSTER


def main():
    global TOTAL_SECTORS, SECTORS_PER_CLUSTER, FAT_SECTORS
    global ROOT_SECTORS, ROOT_START, DATA_START, CLUSTER_SIZE

    fs_test = len(sys.argv) == 3 and sys.argv[1] == "--fs-test"
    if len(sys.argv) != 2 and not fs_test:
        raise SystemExit(
            "usage: mkdisk.py [--fs-test] OUTPUT_IMAGE"
        )

    image_path = sys.argv[2] if fs_test else sys.argv[1]
    if fs_test:
        TOTAL_SECTORS = 4152
        SECTORS_PER_CLUSTER = 1
        FAT_SECTORS = 17
    ROOT_SECTORS = ROOT_ENTRIES * 32 // SECTOR_SIZE
    ROOT_START = RESERVED_SECTORS + FAT_COUNT * FAT_SECTORS
    DATA_START = ROOT_START + ROOT_SECTORS
    CLUSTER_SIZE = SECTOR_SIZE * SECTORS_PER_CLUSTER

    os.makedirs(os.path.dirname(image_path) or ".", exist_ok=True)
    image = bytearray(TOTAL_SECTORS * SECTOR_SIZE)
    boot = memoryview(image)[:SECTOR_SIZE]

    boot[0:3] = b"\xEB\x3C\x90"
    boot[3:11] = b"MYOSFAT "
    struct.pack_into("<HBHBHHBHHHII", boot, 11,
                     SECTOR_SIZE, SECTORS_PER_CLUSTER, RESERVED_SECTORS,
                     FAT_COUNT, ROOT_ENTRIES, TOTAL_SECTORS, 0xF8,
                     FAT_SECTORS, 63, 16, 0, 0)
    boot[36] = 0x80
    boot[38] = 0x29
    struct.pack_into("<I", boot, 39, 0x4D594F53)
    boot[43:54] = b"MYOS DISK  "
    boot[54:62] = b"FAT16   "
    boot[510:512] = b"\x55\xAA"

    fat = bytearray(FAT_SECTORS * SECTOR_SIZE)
    struct.pack_into("<HH", fat, 0, 0xFFF8, 0xFFFF)
    if fs_test:
        data_start = ROOT_START + ROOT_SECTORS
        cluster_count = (TOTAL_SECTORS - data_start) // SECTORS_PER_CLUSTER
        for cluster in range(2 + 32, cluster_count + 2):
            struct.pack_into("<H", fat, cluster * 2, 0xFFFF)
    else:
        struct.pack_into("<HHHH", fat, 4, 0xFFFF, 0xFFFF,
                         0xFFFF, 0xFFFF)
    for copy in range(FAT_COUNT):
        start = (FAT_START + copy * FAT_SECTORS) * SECTOR_SIZE
        image[start:start + len(fat)] = fat

    if fs_test:
        with open(image_path, "wb") as disk:
            disk.write(image)
        print(f"Created {image_path} ({len(image)} bytes, FAT16 test volume)")
        return

    hello = b"Hello from the MyOS FAT16 disk!\n"
    hello_entry = directory_entry(b"HELLO   TXT", 0x20, 2, len(hello))
    folder_entry = directory_entry(b"TESTDIR    ", 0x10, 3)
    root = ROOT_START * SECTOR_SIZE
    image[root:root + 32] = hello_entry
    image[root + 32:root + 64] = folder_entry

    persist = b"Persistent FAT16 test data.\n"
    persist_entry = directory_entry(b"PERSIST TXT", 0x20, 5, len(persist))
    image[root + 64:root + 96] = persist_entry

    hello_offset = cluster_lba(2) * SECTOR_SIZE
    image[hello_offset:hello_offset + len(hello)] = hello

    nested = b"Nested FAT16 file.\n"
    nested_entry = directory_entry(b"NESTED  TXT", 0x20, 4, len(nested))
    folder_offset = cluster_lba(3) * SECTOR_SIZE
    image[folder_offset:folder_offset + 32] = directory_entry(
        b".          ", 0x10, 3)
    image[folder_offset + 32:folder_offset + 64] = directory_entry(
        b"..         ", 0x10, 0)
    image[folder_offset + 64:folder_offset + 96] = nested_entry

    nested_offset = cluster_lba(4) * SECTOR_SIZE
    image[nested_offset:nested_offset + len(nested)] = nested

    persist_offset = cluster_lba(5) * SECTOR_SIZE
    image[persist_offset:persist_offset + len(persist)] = persist

    with open(image_path, "wb") as disk:
        disk.write(image)

    print(f"Created {image_path} ({len(image)} bytes, FAT16)")


if __name__ == "__main__":
    main()
