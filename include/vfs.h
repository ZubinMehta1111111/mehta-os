#ifndef MEHTA_VFS_H
#define MEHTA_VFS_H

#include "types.h"

#define VFS_MAX_NODES   48
#define VFS_PATH_MAX    64
#define VFS_DATA_MAX    1024

typedef enum vfs_type {
    VFS_NONE = 0,
    VFS_FILE = 1,
    VFS_DIR  = 2
} vfs_type_t;

typedef enum vfs_err {
    VFS_OK           =  0,
    VFS_ERR_INVALID  = -1,
    VFS_ERR_NOTFOUND = -2,
    VFS_ERR_EXISTS   = -3,
    VFS_ERR_ISDIR    = -4,
    VFS_ERR_NOTDIR   = -5,
    VFS_ERR_FULL     = -6,
    VFS_ERR_NOTEMPTY = -7,
    VFS_ERR_TOOBIG   = -8,
    VFS_ERR_IO       = -9
} vfs_err_t;

typedef struct vfs_stat {
    char       path[VFS_PATH_MAX];
    vfs_type_t type;
    size_t     size;
} vfs_stat_t;

typedef struct vfs_stats {
    const char *backend;
    bool        persistent;
    bool        writable;
    size_t      nodes_used;
    size_t      nodes_max;
    size_t      bytes_used;
    size_t      max_file_bytes;
    const char *fs;
    uint32_t    generation;
    bool        dirty;
    uint32_t    last_sync_ms;
    uint32_t    sectors_total;
    const char *last_error;
} vfs_stats_t;

#define VFS_DISK_SECTORS 145u

typedef uint32_t (*vfs_clock_fn)(void);

typedef struct vfs_sync_result {
    bool     flushed;
    uint32_t generation;
    uint32_t sectors_written;
    uint32_t sync_ms;
} vfs_sync_result_t;

typedef struct vfs_block_ops {
    const char *name;
    uint32_t  (*sector_count)(void);
    bool      (*read_sectors)(uint32_t lba, uint8_t count, void *buf);
    bool      (*write_sectors)(uint32_t lba, uint8_t count, const void *buf);
} vfs_block_ops_t;

void        vfs_attach_block_device(const vfs_block_ops_t *ops);
/* Optional uptime clock used to timestamp successful write-through mutations.
 * The callback survives vfs_init(); NULL disables automatic timestamps. */
void        vfs_set_clock(vfs_clock_fn now_ms);
/* Write all 48 node slots and then the superblock. Each ATA write flushes the
 * drive cache. On success, records the clock callback's completion time, or
 * now_ms if no clock callback is registered. out may be NULL.
 * With no disk, returns VFS_OK without writing. On I/O failure returns
 * VFS_ERR_IO and retains the disk so a later full sync can retry. */
vfs_err_t   vfs_sync(uint32_t now_ms, vfs_sync_result_t *out);
void        vfs_init(void);
bool        vfs_is_persistent(void);
const char *vfs_backend_name(void);
vfs_err_t   vfs_mkdir(const char *path);
vfs_err_t   vfs_write(const char *path, const char *data, size_t len);
vfs_err_t   vfs_read(const char *path, char *out, size_t out_cap, size_t *out_len);
vfs_err_t   vfs_rm(const char *path);
vfs_err_t   vfs_stat(const char *path, vfs_stat_t *out);
int         vfs_ls(const char *dir_path, vfs_stat_t *out, size_t max_items);
size_t      vfs_node_count(void);
void        vfs_get_stats(vfs_stats_t *out);
const char *vfs_strerror(vfs_err_t err);

#endif
