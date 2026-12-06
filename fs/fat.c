#include "fat.h"

#include "ata.h"
#include "heap.h"

#include <stddef.h>
#include <stdint.h>

#define FAT_SECTOR_SIZE 512U
#define FAT16_EOC 0xFFF8U
#define FAT16_BAD 0xFFF7U
#define FAT16_MIN_CLUSTERS 4085U
#define FAT16_MAX_CLUSTERS 65525U

typedef struct {
    uint8_t sectors_per_cluster;
    uint8_t number_of_fats;
    uint16_t reserved_sectors;
    uint16_t root_entries;
    uint16_t fat_sectors;
    uint32_t total_sectors;
    uint32_t root_dir_sectors;
    uint32_t fat_start;
    uint32_t root_start;
    uint32_t data_start;
    uint32_t cluster_count;
} fat_fs_t;

typedef struct {
    fat_fs_t* fs;
    uint32_t first_cluster;
    int is_root;
    uint32_t parent_cluster;
    int parent_is_root;
} fat_node_info_t;

static fat_fs_t fat_fs;

static uint16_t read_u16(const uint8_t* data) {
    return (uint16_t)data[0] | ((uint16_t)data[1] << 8);
}

static uint32_t read_u32(const uint8_t* data) {
    return (uint32_t)data[0] |
           ((uint32_t)data[1] << 8) |
           ((uint32_t)data[2] << 16) |
           ((uint32_t)data[3] << 24);
}

static void write_u16(uint8_t* data, uint16_t value) {
    data[0] = (uint8_t)(value & 0xFFU);
    data[1] = (uint8_t)(value >> 8);
}

static void write_u32(uint8_t* data, uint32_t value) {
    data[0] = (uint8_t)(value & 0xFFU);
    data[1] = (uint8_t)((value >> 8) & 0xFFU);
    data[2] = (uint8_t)((value >> 16) & 0xFFU);
    data[3] = (uint8_t)((value >> 24) & 0xFFU);
}

static void copy_text(char* destination, const char* source) {
    size_t i = 0;
    while (i + 1U < VFS_NAME_MAX && source[i] != '\0') {
        destination[i] = source[i];
        i++;
    }
    destination[i] = '\0';
}

static int name_to_83(const char* name, uint8_t output[11]) {
    size_t base = 0;
    size_t extension = 0;
    int dot = 0;

    for (size_t i = 0; i < 11; i++) {
        output[i] = ' ';
    }
    if (name == NULL || name[0] == '\0') {
        return -1;
    }
    for (size_t i = 0; name[i] != '\0'; i++) {
        char ch = name[i];
        size_t index;
        if (ch == '.') {
            if (dot) {
                return -1;
            }
            dot = 1;
            continue;
        }
        if (ch == '/' || ch == '\\' || ch == ' ') {
            return -1;
        }
        if (ch >= 'a' && ch <= 'z') {
            ch = (char)(ch - 'a' + 'A');
        }
        if (dot) {
            if (++extension > 3) {
                return -1;
            }
            index = 8U + extension - 1U;
        } else {
            if (++base > 8) {
                return -1;
            }
            index = base - 1U;
        }
        output[index] = (uint8_t)ch;
    }
    return base == 0 ? -1 : 0;
}

static void format_83_name(const uint8_t raw[11], char output[VFS_NAME_MAX]) {
    size_t out = 0;
    for (size_t i = 0; i < 8 && raw[i] != ' '; i++) {
        output[out++] = (char)raw[i];
    }
    if (raw[8] != ' ') {
        output[out++] = '.';
        for (size_t i = 8; i < 11 && raw[i] != ' '; i++) {
            output[out++] = (char)raw[i];
        }
    }
    output[out] = '\0';
}

static int names_match_83(const uint8_t entry_name[11],
                          const uint8_t expected[11]) {
    for (size_t i = 0; i < 11; i++) {
        if (entry_name[i] != expected[i]) {
            return 0;
        }
    }
    return 1;
}

static int fat_next_cluster(fat_fs_t* fs, uint32_t cluster,
                            uint32_t* next_cluster) {
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t fat_offset = cluster * 2U;
    uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
    uint32_t byte_offset = fat_offset % FAT_SECTOR_SIZE;

    if (cluster >= fs->cluster_count + 2U ||
        sector_offset >= fs->fat_sectors ||
        ata_read_sectors(fs->fat_start + sector_offset, 1, sector) != 0) {
        return -1;
    }
    uint16_t value = read_u16(&sector[byte_offset]);
    if (value >= FAT16_EOC) {
        *next_cluster = value;
        return 0;
    }
    if (value == 0 || value == 1 || value == FAT16_BAD ||
        value >= fs->cluster_count + 2U) {
        return -1;
    }
    *next_cluster = value;
    return 0;
}

static int fat_write_fat_value(fat_fs_t* fs, uint32_t cluster,
                               uint16_t value) {
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t fat_offset = cluster * 2U;
    uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
    uint32_t byte_offset = fat_offset % FAT_SECTOR_SIZE;

    if (cluster >= fs->cluster_count + 2U ||
        sector_offset >= fs->fat_sectors ||
        ata_read_sectors(fs->fat_start + sector_offset, 1, sector) != 0) {
        return -1;
    }
    write_u16(&sector[byte_offset], value);
    for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
        if (ata_write_sectors(fs->fat_start +
                              copy * fs->fat_sectors + sector_offset,
                              1, sector) != 0) {
            return -1;
        }
    }
    return 0;
}

static int fat_allocate_cluster(fat_fs_t* fs, uint32_t* cluster) {
    uint8_t sector[FAT_SECTOR_SIZE];
    for (uint32_t candidate = 2;
         candidate < fs->cluster_count + 2U; candidate++) {
        uint32_t fat_offset = candidate * 2U;
        uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
        uint32_t byte_offset = fat_offset % FAT_SECTOR_SIZE;
        if (sector_offset >= fs->fat_sectors ||
            ata_read_sectors(fs->fat_start + sector_offset, 1, sector) != 0) {
            return -1;
        }
        if (read_u16(&sector[byte_offset]) == 0) {
            if (fat_write_fat_value(fs, candidate, FAT16_EOC) != 0) {
                return -1;
            }
            *cluster = candidate;
            return 0;
        }
    }
    return -1;
}

static int fat_free_chain(fat_fs_t* fs, uint32_t cluster) {
    for (uint32_t count = 0;
         cluster >= 2 && cluster < fs->cluster_count + 2U &&
         count < fs->cluster_count; count++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (fat_write_fat_value(fs, cluster, 0) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            break;
        }
        cluster = next;
    }
    return 0;
}

static int entry_is_valid(const uint8_t* entry) {
    if (entry[0] == 0 || entry[0] == 0xE5 ||
        entry[11] == 0x0F || (entry[11] & 0x08U) != 0) {
        return 0;
    }
    if (entry[0] == '.' &&
        (entry[1] == ' ' || entry[1] == '.')) {
        return 0;
    }
    return 1;
}

static int fat_scan_directory(fat_node_info_t* info, const char* name,
                              uint32_t wanted_index, uint8_t found[32]) {
    fat_fs_t* fs = info->fs;
    uint8_t sector[FAT_SECTOR_SIZE];
    uint8_t target[11];
    uint32_t valid_index = 0;

    if (name != NULL && name_to_83(name, target) != 0) {
        return 0;
    }
    if (info->is_root) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            if (ata_read_sectors(fs->root_start + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (sector[offset] == 0) {
                    return 0;
                }
                if (!entry_is_valid(&sector[offset])) {
                    continue;
                }
                if ((name != NULL &&
                     names_match_83(&sector[offset], target)) ||
                    (name == NULL && valid_index == wanted_index)) {
                    for (uint32_t i = 0; i < 32; i++) {
                        found[i] = sector[offset + i];
                    }
                    return 1;
                }
                valid_index++;
            }
        }
        return 0;
    }

    uint32_t cluster = info->first_cluster;
    for (uint32_t traversed = 0; traversed < fs->cluster_count;
         traversed++) {
        if (cluster < 2 || cluster >= fs->cluster_count + 2U) {
            return -1;
        }
        uint32_t cluster_lba =
            fs->data_start + (cluster - 2U) * fs->sectors_per_cluster;
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            if (ata_read_sectors(cluster_lba + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (sector[offset] == 0) {
                    return 0;
                }
                if (!entry_is_valid(&sector[offset])) {
                    continue;
                }
                if ((name != NULL &&
                     names_match_83(&sector[offset], target)) ||
                    (name == NULL && valid_index == wanted_index)) {
                    for (uint32_t i = 0; i < 32; i++) {
                        found[i] = sector[offset + i];
                    }
                    return 1;
                }
                valid_index++;
            }
        }
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            return 0;
        }
        cluster = next;
    }
    return -1;
}

static vfs_node_t* fat_make_node(fat_fs_t* fs, const uint8_t entry[32],
                                 fat_node_info_t* parent);
static int32_t fat_read(vfs_node_t* node, uint32_t offset,
                        uint32_t length, uint8_t* buffer);
static int32_t fat_write(vfs_node_t* node, uint32_t offset,
                         uint32_t length, const uint8_t* buffer);
static vfs_node_t* fat_readdir(vfs_node_t* node, uint32_t index);
static vfs_node_t* fat_finddir(vfs_node_t* node, const char* name);
static int fat_create(vfs_node_t* node, const char* name);
static int fat_mkdir(vfs_node_t* node, const char* name);
static int fat_unlink(vfs_node_t* node, const char* name);
static void fat_release(vfs_node_t* node);
static int fat_find_entry_location(fat_node_info_t* info, const char* name,
                                   uint32_t* lba_out,
                                   uint32_t* offset_out,
                                   uint8_t entry_out[32]);

static vfs_node_t* fat_make_node(fat_fs_t* fs, const uint8_t entry[32],
                                 fat_node_info_t* parent) {
    vfs_node_t* node = kzalloc(sizeof(*node));
    fat_node_info_t* info = kzalloc(sizeof(*info));
    if (node == NULL || info == NULL) {
        kfree(node);
        kfree(info);
        return NULL;
    }
    format_83_name(entry, node->name);
    node->flags = (entry[11] & 0x10U) != 0 ? VFS_DIRECTORY : VFS_FILE;
    node->inode = ((uint32_t)read_u16(&entry[20]) << 16) |
                  read_u16(&entry[26]);
    node->size = read_u32(&entry[28]);
    info->fs = fs;
    info->first_cluster = node->inode;
    info->is_root = 0;
    info->parent_cluster = parent != NULL ? parent->first_cluster : 0U;
    info->parent_is_root = parent != NULL ? parent->is_root : 1;
    node->fs_private = info;
    node->read = node->flags == VFS_FILE ? fat_read : NULL;
    node->write = node->flags == VFS_FILE ? fat_write : NULL;
    node->readdir = node->flags == VFS_DIRECTORY ? fat_readdir : NULL;
    node->finddir = node->flags == VFS_DIRECTORY ? fat_finddir : NULL;
    node->create = node->flags == VFS_DIRECTORY ? fat_create : NULL;
    node->mkdir = node->flags == VFS_DIRECTORY ? fat_mkdir : NULL;
    node->unlink = node->flags == VFS_DIRECTORY ? fat_unlink : NULL;
    node->release = fat_release;
    return node;
}

static uint32_t fat_cluster_lba(fat_fs_t* fs, uint32_t cluster) {
    return fs->data_start +
           (cluster - 2U) * fs->sectors_per_cluster;
}

static int32_t fat_read(vfs_node_t* node, uint32_t offset,
                        uint32_t length, uint8_t* buffer) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster_size =
        (uint32_t)fs->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t cluster = info->first_cluster;
    uint32_t remaining;
    uint32_t copied = 0;
    uint8_t sector[FAT_SECTOR_SIZE];

    if (node->flags != VFS_FILE || buffer == NULL || length == 0) {
        return -1;
    }
    if (offset >= node->size) {
        return 0;
    }
    remaining = node->size - offset;
    if (remaining > length) {
        remaining = length;
    }
    for (uint32_t i = 0; i < offset / cluster_size && cluster >= 2;
         i++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0 ||
            next >= FAT16_EOC) {
            return -1;
        }
        cluster = next;
    }

    uint32_t cluster_offset = offset % cluster_size;
    while (remaining != 0) {
        if (cluster < 2 || cluster >= fs->cluster_count + 2U) {
            break;
        }
        uint32_t sector_index = cluster_offset / FAT_SECTOR_SIZE;
        uint32_t byte_offset = cluster_offset % FAT_SECTOR_SIZE;
        uint32_t amount = FAT_SECTOR_SIZE - byte_offset;
        if (amount > remaining) {
            amount = remaining;
        }
        if (ata_read_sectors(fat_cluster_lba(fs, cluster) + sector_index,
                             1, sector) != 0) {
            break;
        }
        for (uint32_t i = 0; i < amount; i++) {
            buffer[copied++] = sector[byte_offset + i];
        }
        remaining -= amount;
        cluster_offset += amount;
        if (remaining != 0 && cluster_offset == cluster_size) {
            uint32_t next;
            if (fat_next_cluster(fs, cluster, &next) != 0 ||
                next >= FAT16_EOC) {
                break;
            }
            cluster = next;
            cluster_offset = 0;
        }
    }
    return copied == 0 && remaining != 0 ? -1 : (int32_t)copied;
}

static int fat_append_cluster(fat_fs_t* fs, uint32_t tail,
                              uint32_t* cluster_out) {
    uint32_t cluster;
    if (fat_allocate_cluster(fs, &cluster) != 0) {
        return -1;
    }
    if (tail != 0 &&
        fat_write_fat_value(fs, tail, (uint16_t)cluster) != 0) {
        return -1;
    }
    *cluster_out = cluster;
    return 0;
}

static int fat_ensure_chain(vfs_node_t* node, uint32_t needed_clusters) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster = info->first_cluster;

    if (needed_clusters == 0) {
        return 0;
    }
    if (cluster == 0) {
        if (fat_append_cluster(fs, 0, &cluster) != 0) {
            return -1;
        }
        info->first_cluster = cluster;
        node->inode = cluster;
    }

    for (uint32_t index = 1; index < needed_clusters; index++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            if (fat_append_cluster(fs, cluster, &next) != 0) {
                return -1;
            }
        }
        cluster = next;
    }

    uint32_t next;
    if (fat_next_cluster(fs, cluster, &next) != 0) {
        return -1;
    }
    if (next < FAT16_EOC) {
        if (fat_free_chain(fs, next) != 0 ||
            fat_write_fat_value(fs, cluster, FAT16_EOC) != 0) {
            return -1;
        }
    }
    return 0;
}

static int32_t fat_write(vfs_node_t* node, uint32_t offset,
                         uint32_t length, const uint8_t* buffer) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster_size =
        (uint32_t)fs->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint64_t end = (uint64_t)offset + length;
    uint32_t needed;
    uint32_t cluster;
    uint32_t cluster_offset;
    uint32_t remaining;
    uint32_t written = 0;

    if (node->flags != VFS_FILE || buffer == NULL ||
        length == 0 || end > 0xFFFFFFFFULL) {
        return -1;
    }
    needed = ((uint32_t)end + cluster_size - 1U) / cluster_size;
    if (fat_ensure_chain(node, needed) != 0) {
        return -1;
    }

    cluster = info->first_cluster;
    for (uint32_t i = 0; i < offset / cluster_size; i++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0 ||
            next >= FAT16_EOC) {
            return -1;
        }
        cluster = next;
    }

    cluster_offset = offset % cluster_size;
    remaining = length;
    while (remaining != 0) {
        uint32_t sector_index = cluster_offset / FAT_SECTOR_SIZE;
        uint32_t byte_offset = cluster_offset % FAT_SECTOR_SIZE;
        uint32_t amount = FAT_SECTOR_SIZE - byte_offset;
        uint8_t sector[FAT_SECTOR_SIZE];
        if (amount > remaining) {
            amount = remaining;
        }
        if (ata_read_sectors(fat_cluster_lba(fs, cluster) + sector_index,
                             1, sector) != 0) {
            break;
        }
        for (uint32_t i = 0; i < amount; i++) {
            sector[byte_offset + i] = buffer[written + i];
        }
        if (ata_write_sectors(fat_cluster_lba(fs, cluster) + sector_index,
                              1, sector) != 0) {
            break;
        }
        written += amount;
        remaining -= amount;
        cluster_offset += amount;
        if (remaining != 0 && cluster_offset == cluster_size) {
            uint32_t next;
            if (fat_next_cluster(fs, cluster, &next) != 0 ||
                next >= FAT16_EOC) {
                break;
            }
            cluster = next;
            cluster_offset = 0;
        }
    }

    if (offset + written > node->size) {
        node->size = offset + written;
    }
    fat_node_info_t parent;
    parent.fs = fs;
    parent.first_cluster = info->parent_cluster;
    parent.is_root = info->parent_is_root;
    uint32_t lba;
    uint32_t entry_offset;
    uint8_t entry[32];
    uint8_t sector[FAT_SECTOR_SIZE];
    if (fat_find_entry_location(&parent, node->name,
                                &lba, &entry_offset, entry) == 1 &&
        ata_read_sectors(lba, 1, sector) == 0) {
        write_u32(&entry[28], node->size);
        write_u16(&entry[26], (uint16_t)info->first_cluster);
        for (uint32_t i = 0; i < 32; i++) {
            sector[entry_offset + i] = entry[i];
        }
        (void)ata_write_sectors(lba, 1, sector);
    }
    return written == 0 ? -1 : (int32_t)written;
}

static vfs_node_t* fat_readdir(vfs_node_t* node, uint32_t index) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    uint8_t entry[32];
    int result = fat_scan_directory(info, NULL, index, entry);
    if (result != 1) {
        return NULL;
    }
    return fat_make_node(info->fs, entry, info);
}

static vfs_node_t* fat_finddir(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    uint8_t entry[32];
    int result = fat_scan_directory(info, name, 0, entry);
    if (result != 1) {
        return NULL;
    }
    return fat_make_node(info->fs, entry, info);
}

static int fat_find_entry_location(fat_node_info_t* info, const char* name,
                                   uint32_t* lba_out, uint32_t* offset_out,
                                   uint8_t entry_out[32]) {
    fat_fs_t* fs = info->fs;
    uint8_t target[11];
    uint8_t sector[FAT_SECTOR_SIZE];
    if (name_to_83(name, target) != 0) {
        return -1;
    }

    if (info->is_root) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            if (ata_read_sectors(fs->root_start + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (names_match_83(&sector[offset], target)) {
                    *lba_out = fs->root_start + s;
                    *offset_out = offset;
                    if (entry_out != NULL) {
                        for (uint32_t i = 0; i < 32; i++) {
                            entry_out[i] = sector[offset + i];
                        }
                    }
                    return 1;
                }
            }
        }
        return 0;
    }

    uint32_t cluster = info->first_cluster;
    for (uint32_t traversed = 0; traversed < fs->cluster_count;
         traversed++) {
        if (cluster < 2 || cluster >= fs->cluster_count + 2U) {
            return -1;
        }
        uint32_t cluster_lba = fat_cluster_lba(fs, cluster);
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            if (ata_read_sectors(cluster_lba + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (names_match_83(&sector[offset], target)) {
                    *lba_out = cluster_lba + s;
                    *offset_out = offset;
                    if (entry_out != NULL) {
                        for (uint32_t i = 0; i < 32; i++) {
                            entry_out[i] = sector[offset + i];
                        }
                    }
                    return 1;
                }
            }
        }
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            return 0;
        }
        cluster = next;
    }
    return -1;
}

static int fat_find_free_slot(fat_node_info_t* info,
                              uint32_t* lba_out,
                              uint32_t* offset_out) {
    fat_fs_t* fs = info->fs;
    uint8_t sector[FAT_SECTOR_SIZE];

    if (info->is_root) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            if (ata_read_sectors(fs->root_start + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (sector[offset] == 0 || sector[offset] == 0xE5) {
                    *lba_out = fs->root_start + s;
                    *offset_out = offset;
                    return 1;
                }
            }
        }
        return 0;
    }

    uint32_t cluster = info->first_cluster;
    for (uint32_t traversed = 0; traversed < fs->cluster_count;
         traversed++) {
        if (cluster < 2 || cluster >= fs->cluster_count + 2U) {
            return -1;
        }
        uint32_t cluster_lba = fat_cluster_lba(fs, cluster);
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            if (ata_read_sectors(cluster_lba + s, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32) {
                if (sector[offset] == 0 || sector[offset] == 0xE5) {
                    *lba_out = cluster_lba + s;
                    *offset_out = offset;
                    return 1;
                }
            }
        }
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            uint32_t appended;
            if (fat_append_cluster(fs, cluster, &appended) != 0) {
                return -1;
            }
            uint32_t new_lba = fat_cluster_lba(fs, appended);
            for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
                for (uint32_t i = 0; i < FAT_SECTOR_SIZE; i++) {
                    sector[i] = 0;
                }
                if (ata_write_sectors(new_lba + s, 1, sector) != 0) {
                    return -1;
                }
            }
            *lba_out = new_lba;
            *offset_out = 0;
            return 1;
        }
        cluster = next;
    }
    return -1;
}

static int fat_write_slot(fat_node_info_t* info, const char* name,
                          uint8_t attributes, uint32_t cluster,
                          uint32_t size) {
    uint8_t name83[11];
    uint8_t entry[32];
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t lba;
    uint32_t offset;

    if (name_to_83(name, name83) != 0 ||
        fat_scan_directory(info, name, 0, entry) == 1 ||
        fat_find_free_slot(info, &lba, &offset) != 1 ||
        ata_read_sectors(lba, 1, sector) != 0) {
        return -1;
    }
    for (uint32_t i = 0; i < 32; i++) {
        entry[i] = 0;
    }
    for (uint32_t i = 0; i < 11; i++) {
        entry[i] = name83[i];
    }
    entry[11] = (uint8_t)attributes;
    write_u16(&entry[26], (uint16_t)cluster);
    write_u32(&entry[28], size);
    for (uint32_t i = 0; i < 32; i++) {
        sector[offset + i] = entry[i];
    }
    return ata_write_sectors(lba, 1, sector);
}

static int fat_create(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    return fat_write_slot(info, name, 0x20, 0, 0);
}

static int fat_mkdir(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster;
    uint8_t sector[FAT_SECTOR_SIZE];

    if (fat_allocate_cluster(fs, &cluster) != 0) {
        return -1;
    }
    uint32_t cluster_lba = fat_cluster_lba(fs, cluster);
    for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
        for (uint32_t i = 0; i < FAT_SECTOR_SIZE; i++) {
            sector[i] = 0;
        }
        if (s == 0) {
            sector[0] = '.';
            for (uint32_t i = 1; i < 11; i++) {
                sector[i] = ' ';
            }
            sector[11] = 0x10;
            write_u16(&sector[26], (uint16_t)cluster);
            sector[32] = '.';
            sector[33] = '.';
            for (uint32_t i = 34; i < 43; i++) {
                sector[i] = ' ';
            }
            sector[43] = 0x10;
            write_u16(&sector[58],
                      (uint16_t)(info->is_root ? 0 : info->first_cluster));
        }
        if (ata_write_sectors(cluster_lba + s, 1, sector) != 0) {
            return -1;
        }
    }
    return fat_write_slot(info, name, 0x10, cluster, 0);
}

static int fat_unlink(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t lba;
    uint32_t offset;
    uint8_t entry[32];
    uint8_t sector[FAT_SECTOR_SIZE];

    if (fat_find_entry_location(info, name, &lba, &offset, entry) != 1) {
        return -1;
    }
    if ((entry[11] & 0x10U) != 0) {
        fat_node_info_t child;
        uint8_t child_entry[32];
        child.fs = fs;
        child.first_cluster = read_u16(&entry[26]);
        child.is_root = 0;
        child.parent_cluster = info->first_cluster;
        child.parent_is_root = info->is_root;
        if (fat_scan_directory(&child, NULL, 0, child_entry) == 1) {
            return -1;
        }
    }
    uint32_t cluster = read_u16(&entry[26]);
    if (cluster != 0 && fat_free_chain(fs, cluster) != 0) {
        return -1;
    }
    if (ata_read_sectors(lba, 1, sector) != 0) {
        return -1;
    }
    sector[offset] = 0xE5;
    return ata_write_sectors(lba, 1, sector);
}

static void fat_release(vfs_node_t* node) {
    if (node == NULL) {
        return;
    }
    kfree(node->fs_private);
    kfree(node);
}

vfs_node_t* fat_mount(void) {
    uint8_t boot[FAT_SECTOR_SIZE];
    uint16_t bytes_per_sector;
    uint16_t total_sectors_16;
    uint32_t total_sectors_32;
    uint64_t first_data_sector;
    uint64_t fat_capacity;
    vfs_node_t* root;
    fat_node_info_t* root_info;

    if (ata_read_sectors(0, 1, boot) != 0 ||
        boot[510] != 0x55 || boot[511] != 0xAA) {
        return NULL;
    }
    bytes_per_sector = read_u16(&boot[11]);
    fat_fs.sectors_per_cluster = boot[13];
    fat_fs.reserved_sectors = read_u16(&boot[14]);
    fat_fs.number_of_fats = boot[16];
    fat_fs.root_entries = read_u16(&boot[17]);
    total_sectors_16 = read_u16(&boot[19]);
    fat_fs.fat_sectors = read_u16(&boot[22]);
    total_sectors_32 = read_u32(&boot[32]);
    fat_fs.total_sectors = total_sectors_16 != 0
                               ? total_sectors_16
                               : total_sectors_32;

    if (bytes_per_sector != FAT_SECTOR_SIZE ||
        fat_fs.sectors_per_cluster == 0 ||
        (fat_fs.sectors_per_cluster &
         (fat_fs.sectors_per_cluster - 1U)) != 0 ||
        fat_fs.reserved_sectors == 0 || fat_fs.number_of_fats == 0 ||
        fat_fs.root_entries == 0 || fat_fs.fat_sectors == 0 ||
        fat_fs.total_sectors == 0 ||
        fat_fs.total_sectors > ata_sector_count()) {
        return NULL;
    }
    fat_fs.fat_start = fat_fs.reserved_sectors;
    fat_fs.root_dir_sectors =
        ((uint32_t)fat_fs.root_entries * 32U +
         FAT_SECTOR_SIZE - 1U) / FAT_SECTOR_SIZE;
    fat_fs.root_start =
        fat_fs.fat_start +
        (uint32_t)fat_fs.number_of_fats * fat_fs.fat_sectors;
    first_data_sector = (uint64_t)fat_fs.root_start +
                        fat_fs.root_dir_sectors;
    if (first_data_sector >= fat_fs.total_sectors) {
        return NULL;
    }
    fat_fs.data_start = (uint32_t)first_data_sector;
    fat_fs.cluster_count =
        (fat_fs.total_sectors - fat_fs.data_start) /
        fat_fs.sectors_per_cluster;
    fat_capacity = (uint64_t)fat_fs.fat_sectors *
                   FAT_SECTOR_SIZE / 2U;
    if (fat_fs.cluster_count < FAT16_MIN_CLUSTERS ||
        fat_fs.cluster_count >= FAT16_MAX_CLUSTERS ||
        fat_capacity < (uint64_t)fat_fs.cluster_count + 2U) {
        return NULL;
    }

    root = kzalloc(sizeof(*root));
    root_info = kzalloc(sizeof(*root_info));
    if (root == NULL || root_info == NULL) {
        kfree(root);
        kfree(root_info);
        return NULL;
    }
    copy_text(root->name, "/");
    root->flags = VFS_DIRECTORY;
    root->readdir = fat_readdir;
    root->finddir = fat_finddir;
    root->create = fat_create;
    root->mkdir = fat_mkdir;
    root->unlink = fat_unlink;
    root->release = NULL;
    root_info->fs = &fat_fs;
    root_info->first_cluster = 0;
    root_info->is_root = 1;
    root_info->parent_cluster = 0;
    root_info->parent_is_root = 1;
    root->fs_private = root_info;
    return root;
}
