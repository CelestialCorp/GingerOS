#include "vfs.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    vfs_node_t* node;
    uint32_t offset;
    int flags;
    int used;
} vfs_file_t;

static vfs_node_t* root_node;
static vfs_file_t open_files[VFS_MAX_FILES];

static void release_node(vfs_node_t* node) {
    if (node != NULL && node != root_node && node->release != NULL) {
        node->release(node);
    }
}

static vfs_node_t* resolve_path(const char* path) {
    char component[VFS_NAME_MAX];
    vfs_node_t* current = root_node;
    int current_owned = 0;

    if (path == NULL || current == NULL) {
        return NULL;
    }

    while (*path == '/') {
        path++;
    }

    while (*path != '\0') {
        size_t length = 0;
        vfs_node_t* next;

        while (path[length] != '\0' && path[length] != '/') {
            if (length + 1U >= sizeof(component)) {
                release_node(current_owned ? current : NULL);
                return NULL;
            }
            component[length] = path[length];
            length++;
        }
        component[length] = '\0';
        path += length;
        while (*path == '/') {
            path++;
        }

        if (length == 0 || (length == 1 && component[0] == '.')) {
            continue;
        }
        if (current->finddir == NULL ||
            (current->flags & VFS_DIRECTORY) == 0) {
            release_node(current_owned ? current : NULL);
            return NULL;
        }

        next = current->finddir(current, component);
        release_node(current_owned ? current : NULL);
        if (next == NULL) {
            return NULL;
        }
        current = next;
        current_owned = 1;
    }

    return current;
}

int vfs_init(void) {
    root_node = NULL;
    for (size_t i = 0; i < VFS_MAX_FILES; i++) {
        open_files[i].node = NULL;
        open_files[i].offset = 0;
        open_files[i].flags = O_RDONLY;
        open_files[i].used = 0;
    }
    return 0;
}

int vfs_mount_root(vfs_node_t* root) {
    if (root == NULL || (root->flags & VFS_DIRECTORY) == 0) {
        return -1;
    }

    root_node = root;
    return 0;
}

int vfs_open(const char* path, int flags) {
    vfs_node_t* node;

    if (flags != O_RDONLY && flags != O_WRONLY && flags != O_RDWR) {
        return -1;
    }

    node = resolve_path(path);
    if (node == NULL) {
        return -1;
    }

    for (size_t i = 0; i < VFS_MAX_FILES; i++) {
        if (!open_files[i].used) {
            open_files[i].node = node;
            open_files[i].offset = 0;
            open_files[i].flags = flags;
            open_files[i].used = 1;
            return (int)i;
        }
    }

    release_node(node);
    return -1;
}

int32_t vfs_read(int fd, void* buffer, uint32_t length) {
    vfs_file_t* file;
    int32_t count;

    if (fd < 0 || fd >= (int)VFS_MAX_FILES || buffer == NULL ||
        length == 0 || !open_files[fd].used ||
        open_files[fd].flags == O_WRONLY) {
        return -1;
    }

    file = &open_files[fd];
    if (file->node->read == NULL) {
        return -1;
    }

    count = file->node->read(file->node, file->offset, length, buffer);
    if (count > 0) {
        file->offset += (uint32_t)count;
    }
    return count;
}

int32_t vfs_write(int fd, const void* buffer, uint32_t length) {
    vfs_file_t* file;
    int32_t count;

    if (fd < 0 || fd >= (int)VFS_MAX_FILES || buffer == NULL ||
        length == 0 || !open_files[fd].used ||
        open_files[fd].flags == O_RDONLY) {
        return -1;
    }

    file = &open_files[fd];
    if (file->node->write == NULL) {
        return -1;
    }

    count = file->node->write(file->node, file->offset, length, buffer);
    if (count > 0) {
        file->offset += (uint32_t)count;
    }
    return count;
}

int vfs_close(int fd) {
    if (fd < 0 || fd >= (int)VFS_MAX_FILES || !open_files[fd].used) {
        return -1;
    }

    release_node(open_files[fd].node);
    open_files[fd].node = NULL;
    open_files[fd].offset = 0;
    open_files[fd].flags = O_RDONLY;
    open_files[fd].used = 0;
    return 0;
}

int vfs_list(const char* path, vfs_list_callback_t callback, void* context) {
    vfs_node_t* directory = resolve_path(path);
    int owned;

    if (directory == NULL) {
        return -1;
    }
    if ((directory->flags & VFS_DIRECTORY) == 0 ||
        directory->readdir == NULL || callback == NULL) {
        release_node(directory);
        return -1;
    }

    owned = directory != root_node;
    for (uint32_t index = 0;; index++) {
        vfs_node_t* child = directory->readdir(directory, index);
        if (child == NULL) {
            break;
        }
        callback(child, context);
        release_node(child);
    }

    if (owned) {
        release_node(directory);
    }
    return 0;
}

int vfs_file_size(int fd, uint32_t* size) {
    if (fd < 0 || fd >= (int)VFS_MAX_FILES || size == NULL ||
        !open_files[fd].used) {
        return -1;
    }

    *size = open_files[fd].node->size;
    return 0;
}
