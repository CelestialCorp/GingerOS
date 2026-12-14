#include "fat.h"

#include "ata.h"
#include "heap.h"

#include <stddef.h>
#include <stdint.h>

#define FAT_SECTOR_SIZE 512U
#define FAT16_EOC 0xFFF8U
#define FAT16_RESERVED 0xFFF0U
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
    uint32_t next_free_cluster;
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

static int fat_cluster_valid(const fat_fs_t* fs, uint32_t cluster) {
    return cluster >= 2U && cluster < fs->cluster_count + 2U;
}

static int fat_read_fat_value(fat_fs_t* fs, uint32_t cluster,
                              uint16_t* value_out) {
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t fat_offset = cluster * 2U;
    uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
    uint32_t byte_offset = fat_offset % FAT_SECTOR_SIZE;
    uint16_t value = 0;

    if (!fat_cluster_valid(fs, cluster) || value_out == NULL ||
        sector_offset >= fs->fat_sectors || fs->number_of_fats == 0) {
        return -1;
    }
    for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
        uint32_t lba = fs->fat_start +
                       copy * fs->fat_sectors + sector_offset;
        if (ata_read_sectors(lba, 1, sector) != 0) {
            return -1;
        }
        uint16_t copy_value = read_u16(&sector[byte_offset]);
        if (copy == 0) {
            value = copy_value;
        } else if (copy_value != value) {
            return -1;
        }
    }
    *value_out = value;
    return 0;
}

static uint32_t fat_clusters_for_size(uint32_t size, uint32_t cluster_size) {
    return size / cluster_size + (size % cluster_size != 0 ? 1U : 0U);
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
    uint16_t value;

    if (next_cluster == NULL ||
        fat_read_fat_value(fs, cluster, &value) != 0) {
        return -1;
    }
    if (value >= FAT16_EOC) {
        *next_cluster = value;
        return 0;
    }
    if (value == 0 || value == 1 || value == FAT16_BAD ||
        value >= FAT16_RESERVED ||
        value >= fs->cluster_count + 2U) {
        return -1;
    }
    *next_cluster = value;
    return 0;
}

static int fat_write_fat_value(fat_fs_t* fs, uint32_t cluster,
                               uint16_t value) {
    uint32_t fat_offset = cluster * 2U;
    uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
    uint32_t byte_offset = fat_offset % FAT_SECTOR_SIZE;
    size_t sectors_size;
    uint8_t* sectors;
    uint16_t old_value = 0;
    int write_failed = 0;

    if (!fat_cluster_valid(fs, cluster) ||
        sector_offset >= fs->fat_sectors || fs->number_of_fats == 0) {
        return -1;
    }
    sectors_size = (size_t)fs->number_of_fats * FAT_SECTOR_SIZE;
    sectors = (uint8_t*)kmalloc(sectors_size);
    if (sectors == NULL) {
        return -1;
    }
    for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
        uint8_t* copy_sector = &sectors[copy * FAT_SECTOR_SIZE];
        uint32_t lba = fs->fat_start +
                       copy * fs->fat_sectors + sector_offset;
        if (ata_read_sectors(lba, 1, copy_sector) != 0) {
            kfree(sectors);
            return -1;
        }
        uint16_t copy_value = read_u16(&copy_sector[byte_offset]);
        if (copy == 0) {
            old_value = copy_value;
        } else if (copy_value != old_value) {
            kfree(sectors);
            return -1;
        }
        write_u16(&copy_sector[byte_offset], value);
    }
    for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
        uint32_t lba = fs->fat_start +
                       copy * fs->fat_sectors + sector_offset;
        if (ata_write_sectors(lba, 1,
                              &sectors[copy * FAT_SECTOR_SIZE]) != 0) {
            write_failed = 1;
            break;
        }
    }
    if (write_failed) {
        for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
            write_u16(&sectors[copy * FAT_SECTOR_SIZE + byte_offset],
                      old_value);
        }
        for (uint32_t copy = 0; copy < fs->number_of_fats; copy++) {
            uint32_t lba = fs->fat_start +
                           copy * fs->fat_sectors + sector_offset;
            if (ata_write_sectors(lba, 1,
                                  &sectors[copy * FAT_SECTOR_SIZE]) != 0) {
                write_failed = 1;
            }
        }
        kfree(sectors);
        return -1;
    }
    kfree(sectors);
    if (value == 0 && cluster < fs->next_free_cluster) {
        fs->next_free_cluster = cluster;
    }
    return 0;
}

static int fat_allocate_cluster(fat_fs_t* fs, uint32_t* cluster) {
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t limit = fs->cluster_count + 2U;
    uint32_t start = fs->next_free_cluster;

    if (cluster == NULL) {
        return -1;
    }
    if (start < 2U || start >= limit) {
        start = 2U;
    }

    for (uint32_t pass = 0; pass < 2U; pass++) {
        uint32_t range_start = pass == 0 ? start : 2U;
        uint32_t range_end = pass == 0 ? limit : start;
        uint32_t candidate = range_start;

        while (candidate < range_end) {
            uint32_t fat_offset = candidate * 2U;
            uint32_t sector_offset = fat_offset / FAT_SECTOR_SIZE;
            uint32_t first_entry = (fat_offset % FAT_SECTOR_SIZE) / 2U;

            if (sector_offset >= fs->fat_sectors ||
                ata_read_sectors(fs->fat_start + sector_offset, 1,
                                 sector) != 0) {
                return -1;
            }
            for (uint32_t entry = first_entry;
                 entry < FAT_SECTOR_SIZE / 2U; entry++) {
                uint32_t found = sector_offset * (FAT_SECTOR_SIZE / 2U) +
                                 entry;
                if (found >= range_end) {
                    break;
                }
                if (found >= range_start &&
                    read_u16(&sector[entry * 2U]) == 0) {
                    if (fat_write_fat_value(fs, found, FAT16_EOC) != 0) {
                        return -1;
                    }
                    *cluster = found;
                    fs->next_free_cluster = found + 1U;
                    if (fs->next_free_cluster >= limit) {
                        fs->next_free_cluster = 2U;
                    }
                    return 0;
                }
            }
            candidate = (sector_offset + 1U) *
                        (FAT_SECTOR_SIZE / 2U);
        }
    }
    return -1;
}

static int fat_chain_length(fat_fs_t* fs, uint32_t first,
                            uint32_t* length_out, uint32_t* tail_out) {
    uint32_t cluster = first;

    if (length_out == NULL || tail_out == NULL ||
        !fat_cluster_valid(fs, first)) {
        return -1;
    }
    for (uint32_t count = 1; count <= fs->cluster_count; count++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            *length_out = count;
            *tail_out = cluster;
            return 0;
        }
        cluster = next;
    }
    return -1;
}

static int fat_free_chain(fat_fs_t* fs, uint32_t cluster) {
    uint32_t chain_length = 0;
    uint32_t tail = 0;

    if (cluster == 0) {
        return 0;
    }
    if (fat_chain_length(fs, cluster, &chain_length, &tail) != 0) {
        return -1;
    }

    uint32_t current = cluster;
    for (uint32_t count = 0; count < chain_length; count++) {
        uint32_t next;
        if (fat_next_cluster(fs, current, &next) != 0 ||
            fat_write_fat_value(fs, current, 0) != 0) {
            return -1;
        }
        if (next >= FAT16_EOC) {
            break;
        }
        current = next;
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

    if (!info->is_root) {
        uint32_t chain_length;
        uint32_t tail;
        if (fat_chain_length(fs, info->first_cluster,
                             &chain_length, &tail) != 0) {
            return -1;
        }
    }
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
static int fat_readdir(vfs_node_t* node, uint32_t index,
                       vfs_node_t** child_out);
static vfs_node_t* fat_finddir(vfs_node_t* node, const char* name);
static int fat_create(vfs_node_t* node, const char* name);
static int fat_mkdir(vfs_node_t* node, const char* name);
static int fat_unlink(vfs_node_t* node, const char* name);
static int fat_truncate(vfs_node_t* node, uint32_t size);
static void fat_release(vfs_node_t* node);
static int fat_find_entry_location(fat_node_info_t* info, const char* name,
                                   uint32_t* lba_out,
                                   uint32_t* offset_out,
                                   uint8_t entry_out[32]);
static int fat_update_entry(fat_node_info_t* info, const char* name,
                            uint32_t cluster, uint32_t size);

static vfs_node_t* fat_make_node(fat_fs_t* fs, const uint8_t entry[32],
                                 fat_node_info_t* parent) {
    vfs_node_t* node = kzalloc(sizeof(*node));
    fat_node_info_t* info = kzalloc(sizeof(*info));
    uint32_t first_cluster = read_u16(&entry[26]);
    uint32_t size = read_u32(&entry[28]);
    uint32_t flags = (entry[11] & 0x10U) != 0
                         ? VFS_DIRECTORY
                         : VFS_FILE;
    uint32_t chain_length = 0;
    uint32_t tail = 0;

    if (node == NULL || info == NULL) {
        kfree(node);
        kfree(info);
        return NULL;
    }
    if ((first_cluster == 0 &&
         (flags == VFS_DIRECTORY || size != 0)) ||
        (first_cluster != 0 &&
         (fat_chain_length(fs, first_cluster, &chain_length, &tail) != 0 ||
          (flags == VFS_FILE &&
           chain_length < fat_clusters_for_size(
                              size, (uint32_t)fs->sectors_per_cluster *
                                        FAT_SECTOR_SIZE))))) {
        kfree(node);
        kfree(info);
        return NULL;
    }
    format_83_name(entry, node->name);
    node->flags = flags;
    node->inode = first_cluster;
    node->size = size;
    info->fs = fs;
    info->first_cluster = node->inode;
    info->is_root = 0;
    info->parent_cluster = parent != NULL ? parent->first_cluster : 0U;
    info->parent_is_root = parent != NULL ? parent->is_root : 1;
    node->fs_private = info;
    node->read = node->flags == VFS_FILE ? fat_read : NULL;
    node->write = node->flags == VFS_FILE ? fat_write : NULL;
    node->truncate = node->flags == VFS_FILE ? fat_truncate : NULL;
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

    if (cluster_out == NULL) {
        return -1;
    }
    if (fat_allocate_cluster(fs, &cluster) != 0) {
        return -1;
    }
    if (tail != 0 &&
        fat_write_fat_value(fs, tail, (uint16_t)cluster) != 0) {
        uint32_t next;
        if (fat_next_cluster(fs, tail, &next) == 0 &&
            next != cluster) {
            (void)fat_free_chain(fs, cluster);
        }
        return -1;
    }
    *cluster_out = cluster;
    return 0;
}

static int fat_ensure_chain(vfs_node_t* node, uint32_t needed_clusters) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t original_first = info->first_cluster;
    uint32_t first = original_first;
    uint32_t cluster = first;
    uint32_t chain_length = 0;
    uint32_t original_tail = 0;
    uint32_t current_tail = 0;
    uint32_t new_first = 0;

    if (needed_clusters == 0) {
        return 0;
    }
    if (cluster == 0) {
        chain_length = 0;
    } else {
        if (fat_chain_length(fs, cluster, &chain_length, &original_tail) != 0) {
            return -1;
        }
    }
    current_tail = original_tail;

    while (chain_length < needed_clusters) {
        uint32_t appended;
        if (fat_append_cluster(fs, current_tail, &appended) != 0) {
            if (new_first != 0) {
                int detached = original_tail == 0;
                if (original_tail != 0 &&
                    fat_write_fat_value(fs, original_tail, FAT16_EOC) == 0) {
                    detached = 1;
                }
                if (detached) {
                    (void)fat_free_chain(fs, new_first);
                }
            }
            return -1;
        }
        if (new_first == 0) {
            new_first = appended;
        }
        if (first == 0) {
            first = appended;
        }
        current_tail = appended;
        chain_length++;
    }

    info->first_cluster = first;
    node->inode = first;
    return 0;
}

static int fat_trim_chain(vfs_node_t* node, uint32_t needed_clusters) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t first = info->first_cluster;
    uint32_t chain_length;
    uint32_t tail;

    if (first == 0) {
        return needed_clusters == 0 ? 0 : -1;
    }
    if (fat_chain_length(fs, first, &chain_length, &tail) != 0) {
        return -1;
    }
    if (needed_clusters >= chain_length) {
        return 0;
    }
    if (needed_clusters == 0) {
        info->first_cluster = 0;
        node->inode = 0;
        return fat_free_chain(fs, first);
    }

    uint32_t keep = first;
    for (uint32_t count = 1; count < needed_clusters; count++) {
        uint32_t next;
        if (fat_next_cluster(fs, keep, &next) != 0 ||
            next >= FAT16_EOC) {
            return -1;
        }
        keep = next;
    }
    uint32_t detached;
    if (fat_next_cluster(fs, keep, &detached) != 0 ||
        detached >= FAT16_EOC ||
        fat_write_fat_value(fs, keep, FAT16_EOC) != 0) {
        return -1;
    }
    return fat_free_chain(fs, detached);
}

static int fat_zero_range(vfs_node_t* node, uint32_t offset,
                          uint32_t length) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster_size =
        (uint32_t)fs->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t cluster = info->first_cluster;
    uint32_t cluster_offset;
    uint8_t sector[FAT_SECTOR_SIZE];

    if (length == 0) {
        return 0;
    }
    if (cluster == 0) {
        return -1;
    }
    for (uint32_t i = 0; i < offset / cluster_size; i++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0 ||
            next >= FAT16_EOC) {
            return -1;
        }
        cluster = next;
    }
    cluster_offset = offset % cluster_size;
    while (length != 0) {
        uint32_t sector_index = cluster_offset / FAT_SECTOR_SIZE;
        uint32_t byte_offset = cluster_offset % FAT_SECTOR_SIZE;
        uint32_t amount = FAT_SECTOR_SIZE - byte_offset;
        if (amount > length) {
            amount = length;
        }
        if (ata_read_sectors(fat_cluster_lba(fs, cluster) + sector_index,
                             1, sector) != 0) {
            return -1;
        }
        for (uint32_t i = 0; i < amount; i++) {
            sector[byte_offset + i] = 0;
        }
        if (ata_write_sectors(fat_cluster_lba(fs, cluster) + sector_index,
                              1, sector) != 0) {
            return -1;
        }
        cluster_offset += amount;
        length -= amount;
        if (length != 0 && cluster_offset == cluster_size) {
            uint32_t next;
            if (fat_next_cluster(fs, cluster, &next) != 0 ||
                next >= FAT16_EOC) {
                return -1;
            }
            cluster = next;
            cluster_offset = 0;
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
    uint32_t old_size = node->size;
    uint32_t old_cluster = info->first_cluster;

    if (node->flags != VFS_FILE || buffer == NULL ||
        length == 0 || end > 0xFFFFFFFFULL) {
        return -1;
    }
    needed = fat_clusters_for_size((uint32_t)end, cluster_size);
    if (fat_ensure_chain(node, needed) != 0) {
        return -1;
    }

    if (offset > old_size &&
        fat_zero_range(node, old_size, offset - old_size) != 0) {
        uint32_t keep = fat_clusters_for_size(old_size, cluster_size);
        (void)fat_trim_chain(node, keep);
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

    uint32_t new_size = old_size;
    if (written != 0 && offset + written > new_size) {
        new_size = offset + written;
    }
    uint32_t keep = fat_clusters_for_size(new_size, cluster_size);
    if (fat_trim_chain(node, keep) != 0) {
        return -1;
    }
    if (written == 0 && old_cluster == 0) {
        info->first_cluster = 0;
        node->inode = 0;
    }
    if (written != 0) {
        node->size = new_size;
        if (fat_update_entry(info, node->name, info->first_cluster,
                             node->size) != 0) {
            node->size = old_size;
            if (old_cluster == 0) {
                (void)fat_trim_chain(node, 0);
                info->first_cluster = 0;
                node->inode = 0;
            }
            return -1;
        }
    }
    return written == 0 ? -1 : (int32_t)written;
}

static int fat_truncate(vfs_node_t* node, uint32_t size) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster_size =
        (uint32_t)fs->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t old_size = node->size;
    uint32_t old_cluster = info->first_cluster;
    uint32_t needed = fat_clusters_for_size(size, cluster_size);

    if (node->flags != VFS_FILE) {
        return -1;
    }
    if (size > old_size) {
        if (fat_ensure_chain(node, needed) != 0 ||
            fat_zero_range(node, old_size, size - old_size) != 0) {
            uint32_t old_needed =
                fat_clusters_for_size(old_size, cluster_size);
            (void)fat_trim_chain(node, old_needed);
            return -1;
        }
    }

    node->size = size;
    if (fat_update_entry(info, node->name,
                         size == 0 ? 0 : info->first_cluster, size) != 0) {
        node->size = old_size;
        if (size > old_size) {
            uint32_t old_needed =
                fat_clusters_for_size(old_size, cluster_size);
            (void)fat_trim_chain(node, old_needed);
            info->first_cluster = old_cluster;
            node->inode = old_cluster;
        }
        return -1;
    }
    if (fat_trim_chain(node, needed) != 0) {
        return -1;
    }
    return 0;
}

static int fat_readdir(vfs_node_t* node, uint32_t index,
                       vfs_node_t** child_out) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    uint8_t entry[32];
    int result = fat_scan_directory(info, NULL, index, entry);
    if (child_out == NULL) {
        return -1;
    }
    *child_out = NULL;
    if (result < 0) {
        return -1;
    }
    if (result == 0) {
        return 0;
    }
    *child_out = fat_make_node(info->fs, entry, info);
    return *child_out == NULL ? -1 : 1;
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
                if (sector[offset] == 0) {
                    return 0;
                }
                if (entry_is_valid(&sector[offset]) &&
                    names_match_83(&sector[offset], target)) {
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

    uint32_t chain_length;
    uint32_t tail;
    if (fat_chain_length(fs, info->first_cluster,
                         &chain_length, &tail) != 0) {
        return -1;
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
                if (sector[offset] == 0) {
                    return 0;
                }
                if (entry_is_valid(&sector[offset]) &&
                    names_match_83(&sector[offset], target)) {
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

static int fat_update_entry(fat_node_info_t* info, const char* name,
                            uint32_t cluster, uint32_t size) {
    fat_node_info_t parent;
    uint32_t lba;
    uint32_t offset;
    uint8_t entry[32];
    uint8_t sector[FAT_SECTOR_SIZE];

    parent.fs = info->fs;
    parent.first_cluster = info->parent_cluster;
    parent.is_root = info->parent_is_root;
    parent.parent_cluster = 0;
    parent.parent_is_root = 1;
    if (cluster > 0xFFFFU ||
        fat_find_entry_location(&parent, name, &lba, &offset, entry) != 1 ||
        ata_read_sectors(lba, 1, sector) != 0) {
        return -1;
    }
    write_u16(&entry[26], (uint16_t)cluster);
    write_u16(&entry[20], 0);
    write_u32(&entry[28], size);
    for (uint32_t i = 0; i < 32; i++) {
        sector[offset + i] = entry[i];
    }
    return ata_write_sectors(lba, 1, sector);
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

    uint32_t chain_length;
    uint32_t tail;
    if (fat_chain_length(fs, info->first_cluster,
                         &chain_length, &tail) != 0) {
        return -1;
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
                    if (fat_write_fat_value(fs, cluster, FAT16_EOC) == 0) {
                        (void)fat_free_chain(fs, appended);
                    }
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
    int existing;

    if (name_to_83(name, name83) != 0) {
        return -1;
    }
    existing = fat_scan_directory(info, name, 0, entry);
    if (existing != 0 ||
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
    uint8_t existing_entry[32];

    if (name_to_83(name, existing_entry) != 0 ||
        fat_scan_directory(info, name, 0, existing_entry) != 0) {
        return -1;
    }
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
            (void)fat_free_chain(fs, cluster);
            return -1;
        }
    }
    if (fat_write_slot(info, name, 0x10, cluster, 0) != 0) {
        (void)fat_free_chain(fs, cluster);
        return -1;
    }
    return 0;
}

static int fat_collect_chain(fat_fs_t* fs, uint32_t first_cluster,
                             uint32_t** clusters_out,
                             uint32_t* length_out,
                             uint16_t* end_marker_out) {
    uint32_t length;
    uint32_t tail;
    uint32_t* clusters;
    uint32_t current;

    if (clusters_out == NULL || length_out == NULL ||
        end_marker_out == NULL) {
        return -1;
    }
    *clusters_out = NULL;
    *length_out = 0;
    *end_marker_out = 0;
    if (first_cluster == 0) {
        return 0;
    }
    if (fat_chain_length(fs, first_cluster, &length, &tail) != 0) {
        return -1;
    }
    clusters = (uint32_t*)kmalloc((size_t)length * sizeof(*clusters));
    if (clusters == NULL) {
        return -1;
    }

    current = first_cluster;
    for (uint32_t i = 0; i < length; i++) {
        uint32_t next;
        if (!fat_cluster_valid(fs, current) ||
            fat_next_cluster(fs, current, &next) != 0) {
            kfree(clusters);
            return -1;
        }
        clusters[i] = current;
        if (i + 1U == length) {
            if (next < FAT16_EOC) {
                kfree(clusters);
                return -1;
            }
            *end_marker_out = (uint16_t)next;
        } else {
            if (next >= FAT16_EOC) {
                kfree(clusters);
                return -1;
            }
            current = next;
        }
    }
    *clusters_out = clusters;
    *length_out = length;
    return 0;
}

static int fat_chain_overlaps(fat_fs_t* fs, uint32_t first_cluster,
                              uint32_t length,
                              const uint8_t* target_clusters) {
    uint32_t cluster = first_cluster;

    for (uint32_t i = 0; i < length; i++) {
        uint32_t next;
        if (!fat_cluster_valid(fs, cluster) ||
            target_clusters[cluster - 2U] != 0 ||
            fat_next_cluster(fs, cluster, &next) != 0) {
            return -1;
        }
        cluster = next;
    }
    return 0;
}

static int fat_check_directory_owners(
    fat_fs_t* fs, fat_node_info_t* directory,
    const uint8_t* target_clusters, uint8_t* seen_directories,
    uint32_t* pending_directories, uint32_t* pending_count,
    const fat_node_info_t* skip_parent, uint32_t skip_lba,
    uint32_t skip_offset) {
    uint8_t sector[FAT_SECTOR_SIZE];
    uint32_t cluster = directory->first_cluster;
    uint32_t chain_length = 0;
    uint32_t tail = 0;

    if (!directory->is_root) {
        if (fat_chain_length(fs, cluster, &chain_length, &tail) != 0) {
            return -1;
        }
        for (uint32_t i = 0; i < chain_length; i++) {
            if (!fat_cluster_valid(fs, cluster) ||
                target_clusters[cluster - 2U] != 0 ||
                seen_directories[cluster - 2U] != 0) {
                return -1;
            }
            seen_directories[cluster - 2U] = 1;
            if (i + 1U < chain_length) {
                uint32_t next;
                if (fat_next_cluster(fs, cluster, &next) != 0 ||
                    next >= FAT16_EOC) {
                    return -1;
                }
                cluster = next;
            }
        }
        cluster = directory->first_cluster;
    }

    for (uint32_t cluster_index = 0;
         directory->is_root || cluster_index < chain_length;
         cluster_index++) {
        uint32_t cluster_lba;
        uint32_t sectors;

        if (directory->is_root) {
            if (cluster_index >= fs->root_dir_sectors) {
                break;
            }
            cluster_lba = fs->root_start + cluster_index;
            sectors = 1;
        } else {
            cluster_lba = fat_cluster_lba(fs, cluster);
            sectors = fs->sectors_per_cluster;
        }

        for (uint32_t s = 0; s < sectors; s++) {
            uint32_t lba = cluster_lba + s;
            if (ata_read_sectors(lba, 1, sector) != 0) {
                return -1;
            }
            for (uint32_t offset = 0; offset < FAT_SECTOR_SIZE;
                 offset += 32U) {
                uint8_t* entry = &sector[offset];
                uint32_t first;

                if (entry[0] == 0) {
                    return 0;
                }
                if (!entry_is_valid(entry) ||
                    (directory->is_root == skip_parent->is_root &&
                     directory->first_cluster ==
                         skip_parent->first_cluster &&
                     lba == skip_lba && offset == skip_offset)) {
                    continue;
                }
                first = read_u16(&entry[26]);
                if ((entry[11] & 0x10U) != 0) {
                    if (!fat_cluster_valid(fs, first) ||
                        *pending_count >= fs->cluster_count) {
                        return -1;
                    }
                    pending_directories[(*pending_count)++] = first;
                } else if (first == 0) {
                    if (read_u32(&entry[28]) != 0) {
                        return -1;
                    }
                } else {
                    uint32_t file_length;
                    uint32_t file_tail;
                    if (fat_chain_length(fs, first, &file_length,
                                         &file_tail) != 0 ||
                        file_length < fat_clusters_for_size(
                            read_u32(&entry[28]),
                            (uint32_t)fs->sectors_per_cluster *
                                FAT_SECTOR_SIZE) ||
                        fat_chain_overlaps(fs, first, file_length,
                                           target_clusters) != 0) {
                        return -1;
                    }
                }
            }
        }

        if (!directory->is_root && cluster_index + 1U < chain_length) {
            uint32_t next;
            if (fat_next_cluster(fs, cluster, &next) != 0 ||
                next >= FAT16_EOC) {
                return -1;
            }
            cluster = next;
        }
    }
    return 0;
}

static int fat_chain_has_no_other_owners(
    fat_fs_t* fs, const uint32_t* chain, uint32_t chain_length,
    const fat_node_info_t* skip_parent, uint32_t skip_lba,
    uint32_t skip_offset) {
    uint8_t* target_clusters = NULL;
    uint8_t* seen_directories = NULL;
    uint32_t* pending_directories = NULL;
    uint32_t pending_count = 0;
    uint32_t pending_index = 0;
    fat_node_info_t directory;
    int result = -1;

    if (chain_length == 0) {
        return 0;
    }
    target_clusters = (uint8_t*)kzalloc(fs->cluster_count);
    seen_directories = (uint8_t*)kzalloc(fs->cluster_count);
    pending_directories = (uint32_t*)kmalloc(
        (size_t)fs->cluster_count * sizeof(*pending_directories));
    if (target_clusters == NULL || seen_directories == NULL ||
        pending_directories == NULL) {
        goto cleanup;
    }
    for (uint32_t i = 0; i < chain_length; i++) {
        target_clusters[chain[i] - 2U] = 1;
    }

    directory.fs = fs;
    directory.first_cluster = 0;
    directory.is_root = 1;
    directory.parent_cluster = 0;
    directory.parent_is_root = 1;
    if (fat_check_directory_owners(
            fs, &directory, target_clusters, seen_directories,
            pending_directories, &pending_count, skip_parent, skip_lba,
            skip_offset) != 0) {
        goto cleanup;
    }
    while (pending_index < pending_count) {
        directory.first_cluster = pending_directories[pending_index++];
        directory.is_root = 0;
        if (fat_check_directory_owners(
                fs, &directory, target_clusters, seen_directories,
                pending_directories, &pending_count, skip_parent,
                skip_lba, skip_offset) != 0) {
            goto cleanup;
        }
    }
    result = 0;

cleanup:
    kfree(pending_directories);
    kfree(seen_directories);
    kfree(target_clusters);
    return result;
}

static int fat_restore_chain(fat_fs_t* fs, const uint32_t* chain,
                             uint32_t chain_length, uint16_t end_marker,
                             uint32_t restore_count) {
    int result = 0;

    if (restore_count > chain_length) {
        restore_count = chain_length;
    }
    for (uint32_t i = 0; i < restore_count; i++) {
        uint16_t next = i + 1U < chain_length
                            ? (uint16_t)chain[i + 1U]
                            : end_marker;
        if (fat_write_fat_value(fs, chain[i], next) != 0) {
            result = -1;
        }
    }
    return result;
}

static int fat_unlink(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t lba;
    uint32_t offset;
    uint32_t cluster;
    uint32_t chain_length;
    uint32_t* chain = NULL;
    uint16_t end_marker;
    uint8_t entry[32];
    uint8_t sector[FAT_SECTOR_SIZE];
    uint8_t original_sector[FAT_SECTOR_SIZE];
    int result = -1;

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
        int scan_result =
            fat_scan_directory(&child, NULL, 0, child_entry);
        if (scan_result != 0) {
            return -1;
        }
    }

    cluster = read_u16(&entry[26]);
    if (fat_collect_chain(fs, cluster, &chain, &chain_length,
                          &end_marker) != 0) {
        kfree(chain);
        return -1;
    }
    if (((entry[11] & 0x10U) != 0 && chain_length == 0) ||
        ((entry[11] & 0x10U) == 0 &&
         (chain_length < fat_clusters_for_size(
                             read_u32(&entry[28]),
                             (uint32_t)fs->sectors_per_cluster *
                                 FAT_SECTOR_SIZE) ||
          (cluster == 0 && read_u32(&entry[28]) != 0))) ||
        fat_chain_has_no_other_owners(fs, chain, chain_length, info, lba,
                                      offset) != 0) {
        kfree(chain);
        return -1;
    }
    if (ata_read_sectors(lba, 1, sector) != 0) {
        kfree(chain);
        return -1;
    }
    /*
     * Keep a complete sector snapshot: ATA writes operate on all 512 bytes,
     * so saving only the directory entry would make rollback overwrite the
     * other entries in this sector with uninitialized data.
     */
    for (uint32_t i = 0; i < FAT_SECTOR_SIZE; i++) {
        original_sector[i] = sector[i];
    }
    for (uint32_t i = 0; i < 32U; i++) {
        if (sector[offset + i] != entry[i]) {
            kfree(chain);
            return -1;
        }
    }
    for (uint32_t i = 0; i < chain_length; i++) {
        if (fat_write_fat_value(fs, chain[i], 0) != 0) {
            (void)fat_restore_chain(fs, chain, chain_length, end_marker,
                                    i + 1U);
            kfree(chain);
            return -1;
        }
    }
    sector[offset] = 0xE5;
    if (ata_write_sectors(lba, 1, sector) != 0) {
        (void)ata_write_sectors(lba, 1, original_sector);
        (void)fat_restore_chain(fs, chain, chain_length, end_marker,
                                chain_length);
        kfree(chain);
        return -1;
    }
    result = 0;
    kfree(chain);
    return result;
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
    fat_fs.next_free_cluster = 2;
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
