#include "vfs.h"
#include "kstring.h"

/* MehtaFS v1 on-disk layout (512-byte sectors):
 *   LBA 0             : vfs_superblock_t (512 B)
 *   LBA 1 + i * 3     : node slot i (3 sectors = 1536 B, i in 0..VFS_MAX_NODES-1)
 * Total sectors used  : 1 + 48 * 3 = 145 sectors (~72.5 KiB)
 */
#define MFS_MAGIC             0x4D465331u /* "MFS1" */
#define MFS_VERSION           1u
#define MFS_SECTOR_SIZE       512u
#define MFS_NODE_SECTORS      3u
#define MFS_NODE_BYTES        (MFS_NODE_SECTORS * MFS_SECTOR_SIZE)
#define MFS_MIN_SECTORS       (1u + VFS_MAX_NODES * MFS_NODE_SECTORS)

typedef struct vfs_node {
    char       path[VFS_PATH_MAX];
    vfs_type_t type;
    size_t     size;
    char       data[VFS_DATA_MAX];
} vfs_node_t;

typedef struct vfs_superblock {
    uint32_t magic;
    uint32_t version;
    uint32_t node_count;
    uint32_t generation;
    uint32_t sb_crc;
    uint32_t node_crc[VFS_MAX_NODES];
    uint8_t  reserved[MFS_SECTOR_SIZE - (5u + VFS_MAX_NODES) * sizeof(uint32_t)];
} vfs_superblock_t;

_Static_assert(sizeof(vfs_superblock_t) == MFS_SECTOR_SIZE, "vfs_superblock_t must be 512 bytes");

static vfs_node_t              g_nodes[VFS_MAX_NODES];
static const vfs_block_ops_t  *g_blk = NULL;
static bool                    g_persistent = false;
static vfs_superblock_t        g_sb;
static uint8_t                 g_node_sec[MFS_NODE_BYTES];
static vfs_superblock_t        g_sb_next;
static vfs_clock_fn            g_clock = NULL;
static bool                    g_dirty = false;
static bool                    g_io_error = false;
static uint32_t                g_last_sync_ms = 0;

_Static_assert(MFS_MIN_SECTORS == VFS_DISK_SECTORS, "MehtaFS sector count mismatch");

void vfs_set_clock(vfs_clock_fn now_ms) {
    g_clock = now_ms;
}

static uint32_t fnv1a_32(const void *data, size_t len) {
    const uint8_t *p = (const uint8_t *)data;
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < len; i++) {
        h ^= (uint32_t)p[i];
        h *= 16777619u;
    }
    return h;
}

static uint32_t sb_compute_crc(const vfs_superblock_t *sb) {
    const uint8_t *p = (const uint8_t *)sb;
    size_t crc_off = __builtin_offsetof(vfs_superblock_t, sb_crc);
    uint32_t h = 2166136261u;
    for (size_t i = 0; i < sizeof(*sb); i++) {
        uint8_t b = (i >= crc_off && i < crc_off + sizeof(sb->sb_crc)) ? 0u : p[i];
        h ^= (uint32_t)b;
        h *= 16777619u;
    }
    return h;
}

static void put_u32_le(uint8_t *dst, uint32_t v) {
    dst[0] = (uint8_t)(v & 0xFFu);
    dst[1] = (uint8_t)((v >> 8) & 0xFFu);
    dst[2] = (uint8_t)((v >> 16) & 0xFFu);
    dst[3] = (uint8_t)((v >> 24) & 0xFFu);
}

static uint32_t get_u32_le(const uint8_t *src) {
    return (uint32_t)src[0]
         | ((uint32_t)src[1] << 8)
         | ((uint32_t)src[2] << 16)
         | ((uint32_t)src[3] << 24);
}

static uint32_t encode_node_sector(const vfs_node_t *n) {
    kmemset(g_node_sec, 0, sizeof(g_node_sec));
    kmemcpy(g_node_sec, n->path, VFS_PATH_MAX);
    g_node_sec[VFS_PATH_MAX - 1] = '\0';
    put_u32_le(g_node_sec + 64, (uint32_t)n->type);
    put_u32_le(g_node_sec + 68, (uint32_t)n->size);
    if (n->size > 0 && n->size < VFS_DATA_MAX) {
        kmemcpy(g_node_sec + 72, n->data, n->size);
    }
    return fnv1a_32(g_node_sec, sizeof(g_node_sec));
}

static bool decode_node_sector(vfs_node_t *n, uint32_t expected_crc) {
    if (fnv1a_32(g_node_sec, sizeof(g_node_sec)) != expected_crc) {
        return false;
    }
    uint32_t type = get_u32_le(g_node_sec + 64);
    uint32_t size = get_u32_le(g_node_sec + 68);
    if (type != VFS_NONE && type != VFS_FILE && type != VFS_DIR) {
        return false;
    }
    if (size >= VFS_DATA_MAX) {
        return false;
    }
    if (g_node_sec[VFS_PATH_MAX - 1] != '\0') {
        return false;
    }
    kmemset(n, 0, sizeof(*n));
    kmemcpy(n->path, g_node_sec, VFS_PATH_MAX);
    n->type = (vfs_type_t)type;
    n->size = (size_t)size;
    if (size > 0) {
        kmemcpy(n->data, g_node_sec + 72, size);
        n->data[size] = '\0';
    }
    return true;
}

static bool write_full_snapshot(uint32_t generation) {
    if (!g_blk || !g_blk->write_sectors) return false;

    kmemset(&g_sb_next, 0, sizeof(g_sb_next));
    g_sb_next.magic      = MFS_MAGIC;
    g_sb_next.version    = MFS_VERSION;
    g_sb_next.node_count = VFS_MAX_NODES;
    g_sb_next.generation = generation;

    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        g_sb_next.node_crc[i] = encode_node_sector(&g_nodes[i]);
        uint32_t lba = 1u + (uint32_t)i * MFS_NODE_SECTORS;
        if (!g_blk->write_sectors(lba, MFS_NODE_SECTORS, g_node_sec)) {
            return false;
        }
    }

    g_sb_next.sb_crc = sb_compute_crc(&g_sb_next);
    if (!g_blk->write_sectors(0, 1, &g_sb_next)) {
        return false;
    }
    kmemcpy(&g_sb, &g_sb_next, sizeof(g_sb));
    return true;
}

static bool vfs_flush_all(void) {
    return write_full_snapshot(1u);
}

static void mark_io_error(void) {
    g_dirty = true;
    g_io_error = true;
}

static void mark_sync_success(uint32_t timestamp_ms, bool timed) {
    g_dirty = false;
    g_io_error = false;
    if (timed) g_last_sync_ms = timestamp_ms;
}

static bool vfs_sync_slot(size_t idx) {
    if (!g_persistent || !g_blk || idx >= VFS_MAX_NODES) return true;

    /* After a partial failure, rewrite everything so all nodes match the
     * checksums committed in the superblock. */
    if (g_dirty) {
        if (!write_full_snapshot(g_sb.generation + 1u)) {
            mark_io_error();
            return false;
        }
    } else {
        uint32_t crc = encode_node_sector(&g_nodes[idx]);
        uint32_t lba = 1u + (uint32_t)idx * MFS_NODE_SECTORS;
        if (!g_blk->write_sectors(lba, MFS_NODE_SECTORS, g_node_sec)) {
            mark_io_error();
            return false;
        }

        kmemcpy(&g_sb_next, &g_sb, sizeof(g_sb));
        g_sb_next.node_crc[idx] = crc;
        g_sb_next.generation++;
        g_sb_next.sb_crc = sb_compute_crc(&g_sb_next);
        if (!g_blk->write_sectors(0, 1, &g_sb_next)) {
            mark_io_error();
            return false;
        }
        kmemcpy(&g_sb, &g_sb_next, sizeof(g_sb));
    }
    mark_sync_success(g_clock ? g_clock() : 0u, g_clock != NULL);
    return true;
}

vfs_err_t vfs_sync(uint32_t now_ms, vfs_sync_result_t *out) {
    vfs_sync_result_t res = { false, 0u, 0u, 0u };
    if (out) *out = res;

    uint32_t generation;
    if (g_persistent) {
        generation = g_sb.generation + 1u;
    } else if (g_io_error && g_blk) {
        /* Retry a disk whose initial format failed. */
        generation = 1u;
    } else {
        return VFS_OK;
    }

    if (!write_full_snapshot(generation)) {
        mark_io_error();
        return VFS_ERR_IO;
    }
    g_persistent = true;
    if (g_clock) now_ms = g_clock();
    mark_sync_success(now_ms, true);
    res.flushed = true;
    res.generation = g_sb.generation;
    res.sectors_written = VFS_DISK_SECTORS;
    res.sync_ms = now_ms;
    if (out) *out = res;
    return VFS_OK;
}

static vfs_superblock_t g_sb_load;

static bool vfs_try_load_disk(void) {
    if (!g_blk) return false;

    vfs_superblock_t *sbp = &g_sb_load;
    if (!g_blk->read_sectors(0, 1, sbp)) {
        return false;
    }
    if (sbp->magic != MFS_MAGIC || sbp->version != MFS_VERSION || sbp->node_count != VFS_MAX_NODES) {
        return false;
    }
    if (sbp->sb_crc != sb_compute_crc(sbp)) {
        return false;
    }

    bool has_root = false;
    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        uint32_t lba = 1u + (uint32_t)i * MFS_NODE_SECTORS;
        if (!g_blk->read_sectors(lba, MFS_NODE_SECTORS, g_node_sec)) {
            return false;
        }
        if (!decode_node_sector(&g_nodes[i], sbp->node_crc[i])) {
            return false;
        }
        if (g_nodes[i].type == VFS_DIR && kstrcmp(g_nodes[i].path, "/") == 0) {
            has_root = true;
        }
    }
    if (!has_root) {
        return false;
    }

    kmemcpy(&g_sb, sbp, sizeof(g_sb));
    return true;
}

static bool vfs_validate_path(const char *path, char *norm_out) {
    if (!path || path[0] != '/') return false;
    size_t len = kstrlen(path);
    if (len == 0 || len >= VFS_PATH_MAX) return false;

    /* Strip trailing slash unless root "/" */
    while (len > 1 && path[len - 1] == '/') {
        len--;
    }

    /* Validate segments: reject "//", ".", "..", control chars */
    size_t i = 0;
    while (i < len) {
        char c = path[i];
        if (c < 32 || c > 126) return false;
        if (c == '/' && i + 1 < len && path[i + 1] == '/') return false;
        i++;
    }

    /* Check each segment for "." or ".." traversal */
    size_t seg_start = 1;
    while (seg_start < len) {
        size_t seg_end = seg_start;
        while (seg_end < len && path[seg_end] != '/') seg_end++;
        size_t seg_len = seg_end - seg_start;
        if (seg_len == 0) return false;
        if ((seg_len == 1 && path[seg_start] == '.') ||
            (seg_len == 2 && path[seg_start] == '.' && path[seg_start + 1] == '.')) {
            return false;
        }
        seg_start = seg_end + 1;
    }

    kmemcpy(norm_out, path, len);
    norm_out[len] = '\0';
    return true;
}

static void vfs_parent_path(const char *path, char *parent_out) {
    size_t len = kstrlen(path);
    if (len <= 1) {
        kstrcpy(parent_out, "/");
        return;
    }
    size_t slash = len - 1;
    while (slash > 0 && path[slash] != '/') slash--;
    if (slash == 0) {
        kstrcpy(parent_out, "/");
    } else {
        kmemcpy(parent_out, path, slash);
        parent_out[slash] = '\0';
    }
}

static vfs_node_t *vfs_find(const char *norm_path) {
    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        if (g_nodes[i].type != VFS_NONE && kstrcmp(g_nodes[i].path, norm_path) == 0) {
            return &g_nodes[i];
        }
    }
    return NULL;
}

static vfs_node_t *vfs_alloc_node(void) {
    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        if (g_nodes[i].type == VFS_NONE) return &g_nodes[i];
    }
    return NULL;
}

static void vfs_seed_defaults(void) {
    kmemset(g_nodes, 0, sizeof(g_nodes));

    /* Root directory */
    g_nodes[0].type = VFS_DIR;
    kstrcpy(g_nodes[0].path, "/");

    vfs_mkdir("/etc");
    vfs_mkdir("/home");
    vfs_mkdir("/tmp");

    const char *motd = "Welcome to Mehta OS v0.2.0!\nType 'help' for commands or 'abi status' for the Front-End ABI.\n";
    vfs_write("/etc/motd", motd, kstrlen(motd));

    const char *ver = "Mehta OS 0.2.0 (x86-32 Multiboot Kernel)\n";
    vfs_write("/etc/version", ver, kstrlen(ver));
}

void vfs_attach_block_device(const vfs_block_ops_t *ops) {
    g_blk = ops;
    if (!ops) {
        g_persistent = false;
        g_dirty = false;
        g_io_error = false;
        g_last_sync_ms = 0;
    }
}

bool vfs_is_persistent(void) {
    return g_persistent;
}

const char *vfs_backend_name(void) {
    if (g_persistent && g_blk && g_blk->name) {
        return g_blk->name;
    }
    return "ramfs";
}

void vfs_init(void) {
    g_persistent = false;
    g_dirty = false;
    g_io_error = false;
    g_last_sync_ms = 0;
    kmemset(g_nodes, 0, sizeof(g_nodes));

    if (g_blk && g_blk->read_sectors && g_blk->write_sectors &&
        g_blk->sector_count && g_blk->sector_count() >= MFS_MIN_SECTORS) {
        if (vfs_try_load_disk()) {
            g_persistent = true;
            return;
        }
        /* Unformatted or corrupt disk: seed defaults in RAM, then format disk */
        vfs_seed_defaults();
        if (vfs_flush_all()) {
            g_persistent = true;
        } else {
            mark_io_error();
        }
        return;
    }

    vfs_seed_defaults();
}

vfs_err_t vfs_mkdir(const char *path) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(path, norm)) return VFS_ERR_INVALID;
    if (vfs_find(norm)) return VFS_ERR_EXISTS;

    char parent[VFS_PATH_MAX];
    vfs_parent_path(norm, parent);
    vfs_node_t *pnode = vfs_find(parent);
    if (!pnode) return VFS_ERR_NOTFOUND;
    if (pnode->type != VFS_DIR) return VFS_ERR_NOTDIR;

    vfs_node_t *n = vfs_alloc_node();
    if (!n) return VFS_ERR_FULL;

    kstrcpy(n->path, norm);
    n->type = VFS_DIR;
    n->size = 0;
    vfs_sync_slot((size_t)(n - g_nodes));
    return VFS_OK;
}

vfs_err_t vfs_write(const char *path, const char *data, size_t len) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(path, norm)) return VFS_ERR_INVALID;
    if (kstrcmp(norm, "/") == 0) return VFS_ERR_ISDIR;
    if (len >= VFS_DATA_MAX) return VFS_ERR_TOOBIG;
    if (len > 0 && !data) return VFS_ERR_INVALID;

    vfs_node_t *existing = vfs_find(norm);
    if (existing) {
        if (existing->type == VFS_DIR) return VFS_ERR_ISDIR;
        if (len > 0) kmemcpy(existing->data, data, len);
        existing->data[len] = '\0';
        existing->size = len;
        vfs_sync_slot((size_t)(existing - g_nodes));
        return VFS_OK;
    }

    char parent[VFS_PATH_MAX];
    vfs_parent_path(norm, parent);
    vfs_node_t *pnode = vfs_find(parent);
    if (!pnode) return VFS_ERR_NOTFOUND;
    if (pnode->type != VFS_DIR) return VFS_ERR_NOTDIR;

    vfs_node_t *n = vfs_alloc_node();
    if (!n) return VFS_ERR_FULL;

    kstrcpy(n->path, norm);
    n->type = VFS_FILE;
    if (len > 0) kmemcpy(n->data, data, len);
    n->data[len] = '\0';
    n->size = len;
    vfs_sync_slot((size_t)(n - g_nodes));
    return VFS_OK;
}

vfs_err_t vfs_read(const char *path, char *out, size_t out_cap, size_t *out_len) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(path, norm) || !out || out_cap == 0) return VFS_ERR_INVALID;

    vfs_node_t *n = vfs_find(norm);
    if (!n) return VFS_ERR_NOTFOUND;
    if (n->type == VFS_DIR) return VFS_ERR_ISDIR;

    size_t copy = n->size;
    if (copy >= out_cap) copy = out_cap - 1;
    if (copy > 0) kmemcpy(out, n->data, copy);
    out[copy] = '\0';
    if (out_len) *out_len = copy;
    return VFS_OK;
}

vfs_err_t vfs_rm(const char *path) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(path, norm)) return VFS_ERR_INVALID;
    if (kstrcmp(norm, "/") == 0) return VFS_ERR_INVALID;

    vfs_node_t *n = vfs_find(norm);
    if (!n) return VFS_ERR_NOTFOUND;

    if (n->type == VFS_DIR) {
        size_t plen = kstrlen(norm);
        for (size_t i = 0; i < VFS_MAX_NODES; i++) {
            if (g_nodes[i].type != VFS_NONE && &g_nodes[i] != n) {
                if (kstrncmp(g_nodes[i].path, norm, plen) == 0 &&
                    g_nodes[i].path[plen] == '/') {
                    return VFS_ERR_NOTEMPTY;
                }
            }
        }
    }

    size_t idx = (size_t)(n - g_nodes);
    kmemset(n, 0, sizeof(*n));
    vfs_sync_slot(idx);
    return VFS_OK;
}

vfs_err_t vfs_stat(const char *path, vfs_stat_t *out) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(path, norm) || !out) return VFS_ERR_INVALID;

    vfs_node_t *n = vfs_find(norm);
    if (!n) return VFS_ERR_NOTFOUND;

    kstrcpy(out->path, n->path);
    out->type = n->type;
    out->size = n->size;
    return VFS_OK;
}

int vfs_ls(const char *dir_path, vfs_stat_t *out, size_t max_items) {
    char norm[VFS_PATH_MAX];
    if (!vfs_validate_path(dir_path, norm)) return (int)VFS_ERR_INVALID;

    vfs_node_t *dir = vfs_find(norm);
    if (!dir) return (int)VFS_ERR_NOTFOUND;
    if (dir->type != VFS_DIR) return (int)VFS_ERR_NOTDIR;

    size_t count = 0;
    for (size_t i = 0; i < VFS_MAX_NODES && count < max_items; i++) {
        if (g_nodes[i].type == VFS_NONE) continue;
        if (kstrcmp(g_nodes[i].path, "/") == 0) continue;

        char parent[VFS_PATH_MAX];
        vfs_parent_path(g_nodes[i].path, parent);
        if (kstrcmp(parent, norm) == 0) {
            if (out) {
                kstrcpy(out[count].path, g_nodes[i].path);
                out[count].type = g_nodes[i].type;
                out[count].size = g_nodes[i].size;
            }
            count++;
        }
    }
    return (int)count;
}

size_t vfs_node_count(void) {
    size_t count = 0;
    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        if (g_nodes[i].type != VFS_NONE) count++;
    }
    return count;
}

void vfs_get_stats(vfs_stats_t *out) {
    if (!out) return;
    out->backend = vfs_backend_name();
    out->persistent = g_persistent;
    out->writable = true;
    out->nodes_used = 0;
    out->nodes_max = VFS_MAX_NODES;
    out->bytes_used = 0;
    out->max_file_bytes = VFS_DATA_MAX - 1;
    bool disk = g_persistent && g_blk;
    out->fs = disk ? "mehtafs-v1" : "ramfs";
    out->generation = disk ? g_sb.generation : 0u;
    out->dirty = g_dirty;
    out->last_sync_ms = disk ? g_last_sync_ms : 0u;
    out->sectors_total = disk ? VFS_DISK_SECTORS : 0u;
    out->last_error = g_io_error ? "EIO" : "";
    for (size_t i = 0; i < VFS_MAX_NODES; i++) {
        if (g_nodes[i].type != VFS_NONE) {
            out->nodes_used++;
            if (g_nodes[i].type == VFS_FILE) {
                out->bytes_used += g_nodes[i].size;
            }
        }
    }
}

const char *vfs_strerror(vfs_err_t err) {
    switch (err) {
        case VFS_OK:           return "OK";
        case VFS_ERR_INVALID:  return "EINVAL";
        case VFS_ERR_NOTFOUND: return "ENOENT";
        case VFS_ERR_EXISTS:   return "EEXIST";
        case VFS_ERR_ISDIR:    return "EISDIR";
        case VFS_ERR_NOTDIR:   return "ENOTDIR";
        case VFS_ERR_FULL:     return "ENOSPC";
        case VFS_ERR_NOTEMPTY: return "ENOTEMPTY";
        case VFS_ERR_TOOBIG:   return "EFBIG";
        case VFS_ERR_IO:       return "EIO";
        default:               return "EIO";
    }
}
