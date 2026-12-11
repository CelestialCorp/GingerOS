#ifndef VFS_H
#define VFS_H

#include <stdint.h>

#define VFS_NAME_MAX 128U
#define VFS_MAX_FILES 32U

#define VFS_FILE      0x01U
#define VFS_DIRECTORY 0x02U

#define O_RDONLY 0
#define O_WRONLY 1
#define O_RDWR   2
#define O_ACCMODE 0x03
#define O_TRUNC   0x04

typedef struct vfs_node vfs_node_t;

typedef int32_t (*vfs_read_fn)(vfs_node_t* node, uint32_t offset,
                               uint32_t length, uint8_t* buffer);
typedef int32_t (*vfs_write_fn)(vfs_node_t* node, uint32_t offset,
                                uint32_t length, const uint8_t* buffer);
typedef int (*vfs_readdir_fn)(vfs_node_t* node, uint32_t index,
                              vfs_node_t** child_out);
typedef vfs_node_t* (*vfs_finddir_fn)(vfs_node_t* node, const char* name);
typedef int (*vfs_create_fn)(vfs_node_t* node, const char* name);
typedef int (*vfs_mkdir_fn)(vfs_node_t* node, const char* name);
typedef int (*vfs_unlink_fn)(vfs_node_t* node, const char* name);
typedef int (*vfs_truncate_fn)(vfs_node_t* node, uint32_t size);
typedef void (*vfs_release_fn)(vfs_node_t* node);
typedef void (*vfs_list_callback_t)(const vfs_node_t* node, void* context);

struct vfs_node {
    char name[VFS_NAME_MAX];
    uint32_t size;
    uint32_t flags;
    uint32_t inode;
    vfs_read_fn read;
    vfs_write_fn write;
    vfs_readdir_fn readdir;
    vfs_finddir_fn finddir;
    vfs_create_fn create;
    vfs_mkdir_fn mkdir;
    vfs_unlink_fn unlink;
    vfs_truncate_fn truncate;
    vfs_release_fn release;
    void* fs_private;
};

int vfs_init(void);
int vfs_mount_root(vfs_node_t* root);
int vfs_open(const char* path, int flags);
int32_t vfs_read(int fd, void* buffer, uint32_t length);
int32_t vfs_write(int fd, const void* buffer, uint32_t length);
int vfs_close(int fd);
int vfs_seek(int fd, uint32_t offset);
int vfs_list(const char* path, vfs_list_callback_t callback, void* context);
int vfs_file_size(int fd, uint32_t* size);
int vfs_create(const char* path);
int vfs_mkdir(const char* path);
int vfs_unlink(const char* path);

#endif
