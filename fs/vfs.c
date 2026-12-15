#include "vfs.h"

#include <stddef.h>
#include <stdint.h>

typedef struct {
    vfs_node_t* node;
    uint32_t offset;
    int flags;
    int used;
    int reserved;
} vfs_file_t;

static vfs_node_t* root_node;
static vfs_file_t open_files[VFS_MAX_FILES];

static void release_node(vfs_node_t* node) {
    if (node != NULL && node != root_node && node->release != NULL) {
        node->release(node);
    }
}

static void release_file_slot(vfs_file_t* file) {
    file->node = NULL;
    file->offset = 0;
    file->flags = O_RDONLY;
    file->used = 0;
    file->reserved = 0;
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
        open_files[i].reserved = 0;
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
    vfs_file_t* file = NULL;
    int access_mode = flags & O_ACCMODE;

    if ((flags & ~(O_ACCMODE | O_TRUNC)) != 0 ||
        access_mode == O_ACCMODE ||
        ((flags & O_TRUNC) != 0 && access_mode == O_RDONLY)) {
        return -1;
    }

    for (size_t i = 0; i < VFS_MAX_FILES; i++) {
        if (!open_files[i].used && !open_files[i].reserved) {
            file = &open_files[i];
            file->reserved = 1;
            break;
        }
    }
    if (file == NULL) {
        return -1;
    }

    node = resolve_path(path);
    if (node == NULL) {
        release_file_slot(file);
        return -1;
    }
    if ((flags & O_TRUNC) != 0 &&
        (node->truncate == NULL || node->truncate(node, 0) != 0)) {
        release_node(node);
        release_file_slot(file);
        return -1;
    }

    file->node = node;
    file->offset = 0;
    file->flags = access_mode;
    file->used = 1;
    file->reserved = 0;
    return (int)(file - open_files);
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
    if (file->offset > UINT32_MAX - length || file->node->read == NULL) {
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
    if (file->offset > UINT32_MAX - length || file->node->write == NULL) {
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
    release_file_slot(&open_files[fd]);
    return 0;
}

int vfs_seek(int fd, uint32_t offset) {
    if (fd < 0 || fd >= (int)VFS_MAX_FILES || !open_files[fd].used) {
        return -1;
    }
    open_files[fd].offset = offset;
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
        vfs_node_t* child = NULL;
        int result = directory->readdir(directory, index, &child);
        if (result < 0) {
            if (owned) {
                release_node(directory);
            }
            return -1;
        }
        if (result == 0) {
            break;
        }
        if (child == NULL) {
            if (owned) {
                release_node(directory);
            }
            return -1;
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

static vfs_node_t* resolve_parent(const char* path, char name[VFS_NAME_MAX]) {
    const char* slash;
    char parent_path[VFS_NAME_MAX];
    size_t name_offset;
    size_t parent_length;

    if (path == NULL || path[0] == '\0') {
        return NULL;
    }

    slash = path;
    for (const char* cursor = path; *cursor != '\0'; cursor++) {
        if (*cursor == '/') {
            slash = cursor;
        }
    }

    if (slash == path) {
        parent_length = 1;
        parent_path[0] = '/';
        parent_path[1] = '\0';
        name_offset = (*slash == '/') ? 1U : 0U;
    } else {
        parent_length = (size_t)(slash - path);
        if (parent_length + 1U >= sizeof(parent_path)) {
            return NULL;
        }
        for (size_t i = 0; i < parent_length; i++) {
            parent_path[i] = path[i];
        }
        parent_path[parent_length] = '\0';
        name_offset = parent_length + 1U;
    }

    slash = &path[name_offset];
    if (*slash == '\0') {
        return NULL;
    }
    {
        size_t length = 0;
        while (slash[length] != '\0') {
            if (length + 1U >= VFS_NAME_MAX) {
                return NULL;
            }
            length++;
        }
        for (size_t i = 0; i < length; i++) {
            name[i] = slash[i];
        }
        name[length] = '\0';
    }

    return resolve_path(parent_path);
}

int vfs_create(const char* path) {
    char name[VFS_NAME_MAX];
    vfs_node_t* parent = resolve_parent(path, name);
    int result;

    if (parent == NULL || parent->create == NULL ||
        (parent->flags & VFS_DIRECTORY) == 0) {
        if (parent != NULL) {
            release_node(parent);
        }
        return -1;
    }
    result = parent->create(parent, name);
    release_node(parent);
    return result;
}

int vfs_mkdir(const char* path) {
    char name[VFS_NAME_MAX];
    vfs_node_t* parent = resolve_parent(path, name);
    int result;

    if (parent == NULL || parent->mkdir == NULL ||
        (parent->flags & VFS_DIRECTORY) == 0) {
        if (parent != NULL) {
            release_node(parent);
        }
        return -1;
    }
    result = parent->mkdir(parent, name);
    release_node(parent);
    return result;
}

int vfs_unlink(const char* path) {
    char name[VFS_NAME_MAX];
    vfs_node_t* parent = resolve_parent(path, name);
    int result;

    if (parent == NULL || parent->unlink == NULL ||
        (parent->flags & VFS_DIRECTORY) == 0) {
        if (parent != NULL) {
            release_node(parent);
        }
        return -1;
    }
    result = parent->unlink(parent, name);
    release_node(parent);
    return result;
}
