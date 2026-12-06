#include "fat.h"

#include "ata.h"
#include "heap.h"

#include <stddef.h>
#include <stdint.h>

#define FAT_SECTOR_SIZE 512U
#define FAT16_EOC       0xFFF8U
#define FAT16_BAD       0xFFF7U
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

static int names_match_83(const uint8_t* entry_name,
                          const uint8_t expected_name[11]) {
    for (size_t i = 0; i < 11; i++) {
        if (entry_name[i] != expected_name[i]) {
            return 0;
        }
    }
    return 1;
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
    size_t base_length = 0;
    size_t extension_length = 0;
    int in_extension = 0;

    for (size_t i = 0; i < 11; i++) {
        output[i] = ' ';
    }

    if (name == NULL || name[0] == '\0') {
        return -1;
    }

    for (size_t i = 0; name[i] != '\0'; i++) {
        char character = name[i];
        size_t index;

        if (character == '.') {
            if (in_extension) {
                return -1;
            }
            in_extension = 1;
            continue;
        }
        if (character == '/' || character == '\\' || character == ' ') {
            return -1;
        }
        if (character >= 'a' && character <= 'z') {
            character = (char)(character - 'a' + 'A');
        }

        if (in_extension) {
            if (++extension_length > 3) {
                return -1;
            }
            index = 8U + extension_length - 1U;
        } else {
            if (++base_length > 8) {
                return -1;
            }
            index = base_length - 1U;
        }
        output[index] = (uint8_t)character;
    }

    return base_length == 0 ? -1 : 0;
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
        value >= 0xFFF0U || value >= fs->cluster_count + 2U) {
        return -1;
    }

    *next_cluster = value;
    return 0;
}

static int directory_entry_valid(const uint8_t* entry) {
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
    uint8_t target_name[11];
    uint32_t valid_index = 0;
    uint32_t root_slot_index = 0;

    if (name != NULL && name_to_83(name, target_name) != 0) {
        return 0;
    }

    if (info->is_root) {
        for (uint32_t s = 0; s < fs->root_dir_sectors; s++) {
            if (ata_read_sectors(fs->root_start + s, 1, sector) != 0) {
                return -1;
            }

            for (size_t offset = 0; offset < FAT_SECTOR_SIZE; offset += 32) {
                const uint8_t* entry = &sector[offset];
                if (root_slot_index++ >= fs->root_entries) {
                    return 0;
                }
                if (entry[0] == 0) {
                    return 0;
                }
                if (!directory_entry_valid(entry)) {
                    continue;
                }

                if (name != NULL
                        ? names_match_83(entry, target_name)
                        : valid_index == wanted_index) {
                    for (size_t i = 0; i < 32; i++) {
                        found[i] = entry[i];
                    }
                    return 1;
                }
                valid_index++;
            }
        }
        return 0;
    }

    uint32_t cluster = info->first_cluster;
    for (uint32_t traversed = 0; traversed < fs->cluster_count; traversed++) {
        if (cluster < 2 || cluster >= fs->cluster_count + 2U) {
            return -1;
        }

        uint32_t cluster_lba =
            fs->data_start + (cluster - 2U) * fs->sectors_per_cluster;
        for (uint32_t s = 0; s < fs->sectors_per_cluster; s++) {
            if (ata_read_sectors(cluster_lba + s, 1, sector) != 0) {
                return -1;
            }

            for (size_t offset = 0; offset < FAT_SECTOR_SIZE; offset += 32) {
                const uint8_t* entry = &sector[offset];
                if (entry[0] == 0) {
                    return 0;
                }
                if (!directory_entry_valid(entry)) {
                    continue;
                }

                if (name != NULL
                        ? names_match_83(entry, target_name)
                        : valid_index == wanted_index) {
                    for (size_t i = 0; i < 32; i++) {
                        found[i] = entry[i];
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

static vfs_node_t* fat_node_from_entry(fat_fs_t* fs,
                                       const uint8_t entry[32]) {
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
    node->fs_private = info;
    return node;
}

static int32_t fat_read(vfs_node_t* node, uint32_t offset,
                        uint32_t length, uint8_t* buffer);
static vfs_node_t* fat_readdir(vfs_node_t* node, uint32_t index);
static vfs_node_t* fat_finddir(vfs_node_t* node, const char* name);
static void fat_release_node(vfs_node_t* node);

static vfs_node_t* fat_make_node(fat_fs_t* fs, const uint8_t entry[32]) {
    vfs_node_t* node = fat_node_from_entry(fs, entry);
    if (node == NULL) {
        return NULL;
    }

    node->read = node->flags == VFS_FILE ? fat_read : NULL;
    node->readdir = node->flags == VFS_DIRECTORY ? fat_readdir : NULL;
    node->finddir = node->flags == VFS_DIRECTORY ? fat_finddir : NULL;
    node->release = fat_release_node;
    return node;
}

static uint32_t fat_node_cluster(const vfs_node_t* node) {
    const fat_node_info_t* info =
        (const fat_node_info_t*)node->fs_private;
    return info->first_cluster;
}

static int32_t fat_read(vfs_node_t* node, uint32_t offset,
                        uint32_t length, uint8_t* buffer) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    fat_fs_t* fs = info->fs;
    uint32_t cluster_size =
        (uint32_t)fs->sectors_per_cluster * FAT_SECTOR_SIZE;
    uint32_t cluster = fat_node_cluster(node);
    uint32_t cluster_skip;
    uint32_t cluster_offset;
    uint32_t remaining;
    uint32_t copied = 0;
    uint8_t sector[FAT_SECTOR_SIZE];

    if (node->flags != VFS_FILE || buffer == NULL) {
        return -1;
    }
    if (offset >= node->size || length == 0) {
        return 0;
    }
    remaining = node->size - offset;
    if (length < remaining) {
        remaining = length;
    }
    if (cluster < 2 || cluster_size == 0) {
        return -1;
    }

    cluster_skip = offset / cluster_size;
    cluster_offset = offset % cluster_size;
    for (uint32_t i = 0; i < cluster_skip; i++) {
        uint32_t next;
        if (fat_next_cluster(fs, cluster, &next) != 0 ||
            next >= FAT16_EOC) {
            return -1;
        }
        cluster = next;
    }

    while (remaining != 0) {
        uint32_t cluster_lba;
        uint32_t sector_index = cluster_offset / FAT_SECTOR_SIZE;
        uint32_t byte_offset = cluster_offset % FAT_SECTOR_SIZE;
        uint32_t amount = FAT_SECTOR_SIZE - byte_offset;

        if (cluster < 2 || cluster >= fs->cluster_count + 2U ||
            sector_index >= fs->sectors_per_cluster) {
            return copied != 0 ? (int32_t)copied : -1;
        }

        cluster_lba =
            fs->data_start + (cluster - 2U) * fs->sectors_per_cluster;
        if (ata_read_sectors(cluster_lba + sector_index, 1, sector) != 0) {
            return copied != 0 ? (int32_t)copied : -1;
        }

        if (amount > remaining) {
            amount = remaining;
        }
        for (uint32_t i = 0; i < amount; i++) {
            buffer[copied + i] = sector[byte_offset + i];
        }
        copied += amount;
        remaining -= amount;
        cluster_offset += amount;

        if (remaining != 0 && cluster_offset == cluster_size) {
            uint32_t next;
            if (fat_next_cluster(fs, cluster, &next) != 0 ||
                next >= FAT16_EOC) {
                return (int32_t)copied;
            }
            cluster = next;
            cluster_offset = 0;
        }
    }

    return (int32_t)copied;
}

static vfs_node_t* fat_readdir(vfs_node_t* node, uint32_t index) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    uint8_t entry[32];
    int result;

    if ((node->flags & VFS_DIRECTORY) == 0) {
        return NULL;
    }
    result = fat_scan_directory(info, NULL, index, entry);
    if (result != 1) {
        return NULL;
    }
    return fat_make_node(info->fs, entry);
}

static vfs_node_t* fat_finddir(vfs_node_t* node, const char* name) {
    fat_node_info_t* info = (fat_node_info_t*)node->fs_private;
    uint8_t entry[32];
    int result;

    if ((node->flags & VFS_DIRECTORY) == 0 || name == NULL) {
        return NULL;
    }
    result = fat_scan_directory(info, name, 0, entry);
    if (result != 1) {
        return NULL;
    }
    return fat_make_node(info->fs, entry);
}

static void fat_release_node(vfs_node_t* node) {
    if (node == NULL) {
        return;
    }
    kfree(node->fs_private);
    kfree(node);
}

vfs_node_t* fat_mount(void) {
    uint8_t boot_sector[FAT_SECTOR_SIZE];
    uint16_t bytes_per_sector;
    uint16_t total_sectors_16;
    uint32_t total_sectors_32;
    uint64_t first_data_sector;
    uint64_t fat_capacity;
    vfs_node_t* root;
    fat_node_info_t* root_info;

    if (ata_read_sectors(0, 1, boot_sector) != 0 ||
        boot_sector[510] != 0x55 || boot_sector[511] != 0xAA) {
        return NULL;
    }

    bytes_per_sector = read_u16(&boot_sector[11]);
    fat_fs.sectors_per_cluster = boot_sector[13];
    fat_fs.reserved_sectors = read_u16(&boot_sector[14]);
    fat_fs.number_of_fats = boot_sector[16];
    fat_fs.root_entries = read_u16(&boot_sector[17]);
    total_sectors_16 = read_u16(&boot_sector[19]);
    fat_fs.fat_sectors = read_u16(&boot_sector[22]);
    total_sectors_32 = read_u32(&boot_sector[32]);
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
        ((uint32_t)fat_fs.root_entries * 32U + FAT_SECTOR_SIZE - 1U) /
        FAT_SECTOR_SIZE;
    fat_fs.root_start =
        fat_fs.fat_start + fat_fs.number_of_fats * fat_fs.fat_sectors;
    first_data_sector = (uint64_t)fat_fs.root_start +
                        fat_fs.root_dir_sectors;
    if (first_data_sector >= fat_fs.total_sectors) {
        return NULL;
    }
    fat_fs.data_start = (uint32_t)first_data_sector;
    fat_fs.cluster_count =
        (fat_fs.total_sectors - fat_fs.data_start) /
        fat_fs.sectors_per_cluster;
    fat_capacity = (uint64_t)fat_fs.fat_sectors * FAT_SECTOR_SIZE / 2U;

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
    root->release = NULL;
    root_info->fs = &fat_fs;
    root_info->first_cluster = 0;
    root_info->is_root = 1;
    root->fs_private = root_info;

    return root;
}
