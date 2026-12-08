#define _GNU_SOURCE
#include "zip_parallel.h"

#include <ctype.h>
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <zlib.h>

#ifndef O_NOFOLLOW
#define O_NOFOLLOW 0
#endif
#ifndef O_CLOEXEC
#define O_CLOEXEC 0
#endif
#ifndef O_DIRECTORY
#define O_DIRECTORY 0
#endif

#define ZIP_MAX_ENTRY_SIZE       ((uint64_t)(8ULL * 1024ULL * 1024ULL * 1024ULL))
#define ZIP_MAX_TOTAL_SIZE       ((uint64_t)(16ULL * 1024ULL * 1024ULL * 1024ULL))
#define ZIP_MAX_CD_SIZE          ((uint64_t)(256ULL * 1024ULL * 1024ULL))
#define ZIP_MAX_ENTRIES          ((uint64_t)2000000ULL)
#define ZIP_MAX_CACHED_DIR_FDS   128
#define ZIP_IN_BUF_SIZE          (256U * 1024U)
#define ZIP_OUT_BUF_SIZE         (512U * 1024U)
#define ZIP_PROGRESS_POLL_MS     120

static inline uint16_t rd_le16(const uint8_t *p)
{
	return (uint16_t)p[0] | ((uint16_t)p[1] << 8);
}

static inline uint32_t rd_le32(const uint8_t *p)
{
	return (uint32_t)p[0]
		| ((uint32_t)p[1] << 8)
		| ((uint32_t)p[2] << 16)
		| ((uint32_t)p[3] << 24);
}

static inline uint64_t rd_le64(const uint8_t *p)
{
	return (uint64_t)rd_le32(p) | ((uint64_t)rd_le32(p + 4) << 32);
}

static int pread_full(int fd, uint8_t *buf, size_t len, uint64_t off, int *out_errno)
{
	size_t done = 0;
	while (done < len) {
		ssize_t n = pread(fd, buf + done, len - done, (off_t)(off + done));
		if (n < 0) {
			if (errno == EINTR) continue;
			if (out_errno) *out_errno = errno;
			return -1;
		}
		if (n == 0) {
			if (out_errno) *out_errno = EIO;
			return -1;
		}
		done += (size_t)n;
	}
	return 0;
}

static int write_all(int fd, const uint8_t *buf, size_t len, int *out_errno)
{
	size_t done = 0;
	while (done < len) {
		ssize_t n = write(fd, buf + done, len - done);
		if (n < 0) {
			if (errno == EINTR) continue;
			if (out_errno) *out_errno = errno;
			return -1;
		}
		if (n == 0) {
			if (out_errno) *out_errno = EIO;
			return -1;
		}
		done += (size_t)n;
	}
	return 0;
}

static int is_valid_utf8_no_nul(const uint8_t *p, size_t len)
{
	size_t i = 0;
	while (i < len) {
		uint8_t b0 = p[i];
		if (b0 < 0x80) {
			if (b0 == 0) return 0;
			i += 1;
		} else if (b0 >= 0xC2 && b0 <= 0xDF) {
			if (i + 1 >= len || (p[i + 1] & 0xC0) != 0x80) return 0;
			i += 2;
		} else if (b0 >= 0xE0 && b0 <= 0xEF) {
			if (i + 2 >= len) return 0;
			uint8_t b1 = p[i + 1], b2 = p[i + 2];
			if ((b2 & 0xC0) != 0x80) return 0;
			if (b0 == 0xE0) {
				if (b1 < 0xA0 || b1 > 0xBF) return 0;
			} else if (b0 == 0xED) {
				if (b1 < 0x80 || b1 > 0x9F) return 0;
			} else {
				if ((b1 & 0xC0) != 0x80) return 0;
			}
			i += 3;
		} else if (b0 >= 0xF0 && b0 <= 0xF4) {
			if (i + 3 >= len) return 0;
			uint8_t b1 = p[i + 1], b2 = p[i + 2], b3 = p[i + 3];
			if ((b2 & 0xC0) != 0x80 || (b3 & 0xC0) != 0x80) return 0;
			if (b0 == 0xF0) {
				if (b1 < 0x90 || b1 > 0xBF) return 0;
			} else if (b0 == 0xF4) {
				if (b1 < 0x80 || b1 > 0x8F) return 0;
			} else {
				if ((b1 & 0xC0) != 0x80) return 0;
			}
			i += 4;
		} else {
			return 0;
		}
	}
	return 1;
}

static uint64_t fnv1a_lower(const char *s, size_t len)
{
	uint64_t h = 14695981039346656037ULL;
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c >= 'A' && c <= 'Z') c = (unsigned char)(c + ('a' - 'A'));
		h ^= (uint64_t)c;
		h *= 1099511628211ULL;
	}
	return h;
}

static int ascii_eq_icase(const char *a, size_t alen, const char *b, size_t blen)
{
	if (alen != blen) return 0;
	for (size_t i = 0; i < alen; i++) {
		unsigned char ca = (unsigned char)a[i];
		unsigned char cb = (unsigned char)b[i];
		if (ca >= 'A' && ca <= 'Z') ca = (unsigned char)(ca + ('a' - 'A'));
		if (cb >= 'A' && cb <= 'Z') cb = (unsigned char)(cb + ('a' - 'A'));
		if (ca != cb) return 0;
	}
	return 1;
}

static int is_all_ascii_lower(const char *s, size_t len)
{
	for (size_t i = 0; i < len; i++) {
		unsigned char c = (unsigned char)s[i];
		if (c >= 'A' && c <= 'Z') return 0;
	}
	return 1;
}

/* ---- Directory & Case-Insensitive Path Table ---- */

typedef struct dir_node dir_node_t;

typedef struct {
	char *name;            /* Actual filename in this directory (owned) */
	size_t name_len;
	uint64_t hash;
	int is_dir;
	int32_t dir_idx;       /* Index into dir_table if is_dir, else -1 */
	int32_t last_entry;    /* Last ZIP entry index targeting this file, else -1 */
} dir_child_t;

struct dir_node {
	int dir_fd;            /* Cached O_DIRECTORY fd, or -1 if uncached (> ZIP_MAX_CACHED_DIR_FDS) */
	char *rel_path;        /* Relative path from dest_dir ("" for root, "a/b" for subdirs) */
	int indexed_from_disk;
	dir_child_t *slots;
	size_t cap;
	size_t count;
};

typedef struct {
	int root_fd;
	dir_node_t *dirs;
	size_t dir_count;
	size_t dir_cap;
	int cached_fds;
} dir_table_t;

static void dir_table_free(dir_table_t *dt)
{
	if (!dt) return;
	for (size_t i = 0; i < dt->dir_count; i++) {
		dir_node_t *n = &dt->dirs[i];
		if (n->dir_fd >= 0 && n->dir_fd != dt->root_fd) {
			close(n->dir_fd);
		}
		free(n->rel_path);
		if (n->slots) {
			for (size_t j = 0; j < n->cap; j++) {
				free(n->slots[j].name);
			}
			free(n->slots);
		}
	}
	free(dt->dirs);
	if (dt->root_fd >= 0) close(dt->root_fd);
	memset(dt, 0, sizeof(*dt));
	dt->root_fd = -1;
}

static int dir_node_grow(dir_node_t *n, size_t new_cap)
{
	dir_child_t *ns = (dir_child_t *)calloc(new_cap, sizeof(dir_child_t));
	if (!ns) return -1;
	size_t mask = new_cap - 1;
	for (size_t i = 0; i < n->cap; i++) {
		if (!n->slots[i].name) continue;
		size_t idx = (size_t)(n->slots[i].hash & mask);
		while (ns[idx].name) idx = (idx + 1) & mask;
		ns[idx] = n->slots[i];
	}
	free(n->slots);
	n->slots = ns;
	n->cap = new_cap;
	return 0;
}

static dir_child_t *dir_node_find(dir_node_t *n, const char *name, size_t len, uint64_t hash)
{
	if (!n->slots || n->cap == 0) return NULL;
	size_t mask = n->cap - 1;
	size_t idx = (size_t)(hash & mask);
	for (;;) {
		dir_child_t *s = &n->slots[idx];
		if (!s->name) return NULL;
		if (s->hash == hash && ascii_eq_icase(s->name, s->name_len, name, len)) {
			return s;
		}
		idx = (idx + 1) & mask;
	}
}

static dir_child_t *dir_node_insert(dir_node_t *n, const char *name, size_t len, uint64_t hash, int is_dir, int32_t dir_idx)
{
	if (n->cap == 0 || (n->count + 1) * 10 >= n->cap * 7) {
		size_t next_cap = n->cap == 0 ? 16 : n->cap * 2;
		if (dir_node_grow(n, next_cap) != 0) return NULL;
	}
	char *copy = (char *)malloc(len + 1);
	if (!copy) return NULL;
	memcpy(copy, name, len);
	copy[len] = '\0';

	size_t mask = n->cap - 1;
	size_t idx = (size_t)(hash & mask);
	while (n->slots[idx].name) idx = (idx + 1) & mask;
	n->slots[idx].name = copy;
	n->slots[idx].name_len = len;
	n->slots[idx].hash = hash;
	n->slots[idx].is_dir = is_dir;
	n->slots[idx].dir_idx = dir_idx;
	n->slots[idx].last_entry = -1;
	n->count++;
	return &n->slots[idx];
}

/* Open a relative directory chain from root_fd strictly with O_NOFOLLOW | O_DIRECTORY. */
static int open_rel_dir_nofollow(int root_fd, const char *rel_path, int *out_errno)
{
	if (!rel_path || rel_path[0] == '\0') {
		int d = dup(root_fd);
		if (d < 0 && out_errno) *out_errno = errno;
		return d;
	}
	int cur = root_fd;
	int own_cur = 0;
	const char *p = rel_path;
	while (*p) {
		const char *slash = strchr(p, '/');
		size_t slen = slash ? (size_t)(slash - p) : strlen(p);
		if (slen == 0 || slen >= NAME_MAX + 1) {
			if (own_cur) close(cur);
			if (out_errno) *out_errno = EINVAL;
			return -1;
		}
		char seg[NAME_MAX + 1];
		memcpy(seg, p, slen);
		seg[slen] = '\0';
		int next = openat(cur, seg, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
		int e = errno;
		if (own_cur) close(cur);
		if (next < 0) {
			if (out_errno) *out_errno = e;
			return -1;
		}
		cur = next;
		own_cur = 1;
		if (!slash) break;
		p = slash + 1;
	}
	return cur;
}

static int dir_table_add_node(dir_table_t *dt, int dir_fd, const char *rel_path, int newly_created)
{
	if (dt->dir_count == dt->dir_cap) {
		size_t next_cap = dt->dir_cap == 0 ? 32 : dt->dir_cap * 2;
		dir_node_t *nd = (dir_node_t *)realloc(dt->dirs, next_cap * sizeof(dir_node_t));
		if (!nd) return -1;
		dt->dirs = nd;
		dt->dir_cap = next_cap;
	}
	char *rp = strdup(rel_path ? rel_path : "");
	if (!rp) return -1;
	int32_t idx = (int32_t)dt->dir_count++;
	dir_node_t *node = &dt->dirs[idx];
	memset(node, 0, sizeof(*node));
	node->dir_fd = dir_fd;
	node->rel_path = rp;
	node->indexed_from_disk = newly_created ? 1 : 0;
	return idx;
}

static int dir_node_index_disk(dir_table_t *dt, int32_t dir_idx)
{
	dir_node_t *node = &dt->dirs[dir_idx];
	if (node->indexed_from_disk) return 0;
	node->indexed_from_disk = 1;

	int scan_fd = (node->dir_fd >= 0) ? dup(node->dir_fd) : open_rel_dir_nofollow(dt->root_fd, node->rel_path, NULL);
	if (scan_fd < 0) return 0;

	DIR *d = fdopendir(scan_fd);
	if (!d) {
		close(scan_fd);
		return 0;
	}

	int base_fd = dirfd(d);
	struct dirent *ent;
	while ((ent = readdir(d)) != NULL) {
		const char *nm = ent->d_name;
		if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
		size_t nlen = strlen(nm);
		int is_dir = 0;
#ifdef DT_DIR
		if (ent->d_type == DT_DIR) {
			is_dir = 1;
		} else if (ent->d_type == DT_LNK) {
			/* Never treat pre-existing symlinks as safe directories; treat as file collision */
			is_dir = 0;
		} else if (ent->d_type == DT_UNKNOWN)
#endif
		{
			struct stat st;
			if (fstatat(base_fd, nm, &st, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(st.st_mode)) {
				is_dir = 1;
			}
		}

		uint64_t h = fnv1a_lower(nm, nlen);
		dir_child_t *prev = dir_node_find(node, nm, nlen, h);
		if (!prev) {
			if (!dir_node_insert(node, nm, nlen, h, is_dir, -1)) {
				closedir(d);
				return -1;
			}
		} else {
			/* Match CaseInsensitivePathResolver tie-breaking: dir > file, lowercase > mixed, lex smaller */
			int prefer = 0;
			if (!prev->is_dir && is_dir) prefer = 1;
			else if (prev->is_dir && !is_dir) prefer = 0;
			else {
				int cur_low = is_all_ascii_lower(nm, nlen);
				int prev_low = is_all_ascii_lower(prev->name, prev->name_len);
				if (cur_low && !prev_low) prefer = 1;
				else if (!cur_low && prev_low) prefer = 0;
				else if (strcmp(nm, prev->name) < 0) prefer = 1;
			}
			if (prefer) {
				char *copy = (char *)malloc(nlen + 1);
				if (!copy) {
					closedir(d);
					return -1;
				}
				memcpy(copy, nm, nlen + 1);
				free(prev->name);
				prev->name = copy;
				prev->name_len = nlen;
				prev->is_dir = is_dir;
				prev->dir_idx = -1;
			}
		}
	}
	closedir(d);
	return 0;
}

/* ---- Central Directory Entry ---- */

typedef struct {
	uint64_t lhoff;
	uint64_t csize;
	uint64_t usize;
	uint32_t crc32;
	uint16_t method;
	uint16_t flags;
	uint16_t name_len;
	const uint8_t *raw_name; /* points into cd_buf during parsing */
	char *utf8_path;         /* owned decoded path */
	int32_t dir_idx;         /* resolved parent dir_idx in dir_table */
	char *leaf_name;         /* resolved final filename (owned) */
	int skip;                /* 1 if directory, unsafe, or superseded by a later duplicate */
} zip_entry_t;

typedef struct {
	int zip_fd;
	uint64_t file_size;
	dir_table_t *dt;
	zip_entry_t *entries;
	size_t *active_indices;
	size_t active_count;

	_Atomic size_t next_pos;
	_Atomic int abort_flag;
	_Atomic int64_t done_bytes;
	_Atomic int32_t done_files;
	_Atomic int32_t workers_remaining;

	pthread_mutex_t mu;
	pthread_cond_t done_cv;
	int has_error;
	int error_errno;
	char error_msg[512];
} par_ctx_t;

static void record_worker_error(par_ctx_t *ctx, int err_no, const char *msg)
{
	pthread_mutex_lock(&ctx->mu);
	if (!ctx->has_error) {
		ctx->has_error = 1;
		ctx->error_errno = err_no;
		snprintf(ctx->error_msg, sizeof(ctx->error_msg), "%s", msg ? msg : "ZIP extraction error");
	}
	atomic_store_explicit(&ctx->abort_flag, 1, memory_order_release);
	pthread_cond_broadcast(&ctx->done_cv);
	pthread_mutex_unlock(&ctx->mu);
}

static int open_entry_output(par_ctx_t *ctx, const zip_entry_t *e, int *out_dir_fd_to_close, int *out_errno)
{
	*out_dir_fd_to_close = -1;
	const dir_node_t *dnode = &ctx->dt->dirs[e->dir_idx];
	int dfd = dnode->dir_fd;
	if (dfd < 0) {
		dfd = open_rel_dir_nofollow(ctx->dt->root_fd, dnode->rel_path, out_errno);
		if (dfd < 0) return -1;
		*out_dir_fd_to_close = dfd;
	}
	int fd = openat(dfd, e->leaf_name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
	if (fd < 0 && errno == EACCES) {
		/* Pre-existing read-only file: unlink and retry once. */
		if (unlinkat(dfd, e->leaf_name, 0) == 0) {
			fd = openat(dfd, e->leaf_name, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC | O_NOFOLLOW, 0644);
		}
	}
	if (fd < 0) {
		int err = errno;
		if (*out_dir_fd_to_close >= 0) {
			close(*out_dir_fd_to_close);
			*out_dir_fd_to_close = -1;
		}
		if (out_errno) *out_errno = err;
		return -1;
	}
	return fd;
}

static void unlink_entry_output(par_ctx_t *ctx, const zip_entry_t *e, int temp_dfd)
{
	const dir_node_t *dnode = &ctx->dt->dirs[e->dir_idx];
	int dfd = (dnode->dir_fd >= 0) ? dnode->dir_fd : temp_dfd;
	if (dfd >= 0) {
		unlinkat(dfd, e->leaf_name, 0);
	}
}

static int extract_one_entry(
	par_ctx_t *ctx,
	const zip_entry_t *e,
	z_stream *zs,
	uint8_t *in_buf,
	uint8_t *out_buf)
{
	int io_err = 0;

	/* Fast single-pread path for entries whose local header + compressed payload fit in in_buf. */
	uint64_t data_abs_off = 0;
	const uint8_t *inline_payload = NULL;
	uint64_t est_hdr = 30ULL + (uint64_t)e->name_len + 256ULL;
	int try_inline = (e->csize <= ZIP_IN_BUF_SIZE - 30ULL) && (est_hdr + e->csize <= ZIP_IN_BUF_SIZE);

	if (try_inline) {
		uint64_t avail = ctx->file_size - e->lhoff;
		size_t to_read = (size_t)((est_hdr + e->csize < avail) ? (est_hdr + e->csize) : avail);
		if (to_read < 30) {
			record_worker_error(ctx, EIO, "Corrupt ZIP: truncated local file header");
			return -1;
		}
		if (pread_full(ctx->zip_fd, in_buf, to_read, e->lhoff, &io_err) != 0) {
			char msg[256];
			snprintf(msg, sizeof(msg), "ZIP read error: %s", strerror(io_err));
			record_worker_error(ctx, io_err, msg);
			return -1;
		}
		if (rd_le32(in_buf) != 0x04034B50U) {
			record_worker_error(ctx, EIO, "Corrupt ZIP: invalid local file header signature");
			return -1;
		}
		uint16_t lh_nlen = rd_le16(in_buf + 26);
		uint16_t lh_elen = rd_le16(in_buf + 28);
		uint64_t rel_data = 30ULL + (uint64_t)lh_nlen + (uint64_t)lh_elen;
		data_abs_off = e->lhoff + rel_data;
		if (data_abs_off > ctx->file_size || e->csize > ctx->file_size - data_abs_off) {
			record_worker_error(ctx, EIO, "Corrupt ZIP: entry data exceeds archive bounds");
			return -1;
		}
		if (rel_data + e->csize <= (uint64_t)to_read) {
			inline_payload = in_buf + rel_data;
		}
	} else {
		uint8_t lh[30];
		if (pread_full(ctx->zip_fd, lh, 30, e->lhoff, &io_err) != 0) {
			char msg[256];
			snprintf(msg, sizeof(msg), "ZIP read error: %s", strerror(io_err));
			record_worker_error(ctx, io_err, msg);
			return -1;
		}
		if (rd_le32(lh) != 0x04034B50U) {
			record_worker_error(ctx, EIO, "Corrupt ZIP: invalid local file header signature");
			return -1;
		}
		uint16_t lh_nlen = rd_le16(lh + 26);
		uint16_t lh_elen = rd_le16(lh + 28);
		data_abs_off = e->lhoff + 30ULL + (uint64_t)lh_nlen + (uint64_t)lh_elen;
		if (data_abs_off > ctx->file_size || e->csize > ctx->file_size - data_abs_off) {
			record_worker_error(ctx, EIO, "Corrupt ZIP: entry data exceeds archive bounds");
			return -1;
		}
	}

	int temp_dfd = -1;
	int out_fd = open_entry_output(ctx, e, &temp_dfd, &io_err);
	if (out_fd < 0) {
		char msg[512];
		if (io_err == ENOSPC || io_err == EDQUOT) {
			snprintf(msg, sizeof(msg), "ENOSPC: No space left on device");
		} else {
			snprintf(msg, sizeof(msg), "Cannot create output file: %s", strerror(io_err));
		}
		record_worker_error(ctx, io_err, msg);
		return -1;
	}

	/* Empty file fast path */
	if (e->usize == 0 && e->csize == 0 && e->method == 0) {
		if (close(out_fd) != 0) {
			io_err = errno;
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			record_worker_error(ctx, io_err, (io_err == ENOSPC || io_err == EDQUOT)
				? "ENOSPC: No space left on device" : strerror(io_err));
			return -1;
		}
		if (temp_dfd >= 0) close(temp_dfd);
		atomic_fetch_add_explicit(&ctx->done_files, 1, memory_order_relaxed);
		return 0;
	}

	/* Single-shot buffer path for files <= ZIP_OUT_BUF_SIZE (512 KB) whose compressed payload is inline. */
	if (inline_payload != NULL && e->usize <= ZIP_OUT_BUF_SIZE) {
		const uint8_t *final_buf = NULL;
		if (e->method == 0) {
			if (e->csize != e->usize) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "Corrupt ZIP: stored size mismatch");
				return -1;
			}
			final_buf = inline_payload;
		} else {
			if (inflateReset(zs) != Z_OK) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "zlib inflateReset failed");
				return -1;
			}
			zs->next_in = (Bytef *)inline_payload;
			zs->avail_in = (uInt)e->csize;
			zs->next_out = (Bytef *)out_buf;
			/* Provide +1 byte guard room (out_buf is ZIP_OUT_BUF_SIZE + 16) to catch over-sized streams */
			zs->avail_out = (uInt)(e->usize + 1U);
			int zr = inflate(zs, Z_FINISH);
			if (zr != Z_STREAM_END || (uint64_t)zs->total_out != e->usize) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "Corrupt ZIP: deflate stream error or size mismatch");
				return -1;
			}
			final_buf = out_buf;
		}

		uLong crc = crc32(0L, Z_NULL, 0);
		if (e->usize > 0) {
			crc = crc32(crc, (const Bytef *)final_buf, (uInt)e->usize);
		}
		if ((uint32_t)crc != e->crc32) {
			close(out_fd);
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			record_worker_error(ctx, EIO, "Corrupt ZIP: CRC-32 mismatch");
			return -1;
		}

		if (e->usize > 0 && write_all(out_fd, final_buf, (size_t)e->usize, &io_err) != 0) {
			close(out_fd);
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			char msg[256];
			if (io_err == ENOSPC || io_err == EDQUOT) {
				snprintf(msg, sizeof(msg), "ENOSPC: No space left on device");
			} else {
				snprintf(msg, sizeof(msg), "Write failed: %s", strerror(io_err));
			}
			record_worker_error(ctx, io_err, msg);
			return -1;
		}
		if (close(out_fd) != 0) {
			io_err = errno;
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			record_worker_error(ctx, io_err, (io_err == ENOSPC || io_err == EDQUOT)
				? "ENOSPC: No space left on device" : strerror(io_err));
			return -1;
		}
		if (temp_dfd >= 0) close(temp_dfd);
		atomic_fetch_add_explicit(&ctx->done_bytes, (int64_t)e->usize, memory_order_relaxed);
		atomic_fetch_add_explicit(&ctx->done_files, 1, memory_order_relaxed);
		return 0;
	}

	/* Streaming path for large files or large local extra headers */
	uLong crc = crc32(0L, Z_NULL, 0);
	uint64_t rem_in = e->csize;
	uint64_t cur_in_off = data_abs_off;
	uint64_t total_out = 0;

	if (e->method == 0) {
		if (e->csize != e->usize) {
			close(out_fd);
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			record_worker_error(ctx, EIO, "Corrupt ZIP: stored size mismatch");
			return -1;
		}
		while (rem_in > 0) {
			if (atomic_load_explicit(&ctx->abort_flag, memory_order_relaxed)) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				return -1;
			}
			size_t chunk = (rem_in > ZIP_IN_BUF_SIZE) ? ZIP_IN_BUF_SIZE : (size_t)rem_in;
			if (pread_full(ctx->zip_fd, in_buf, chunk, cur_in_off, &io_err) != 0) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				char msg[256];
				snprintf(msg, sizeof(msg), "ZIP read error: %s", strerror(io_err));
				record_worker_error(ctx, io_err, msg);
				return -1;
			}
			crc = crc32(crc, (const Bytef *)in_buf, (uInt)chunk);
			if (write_all(out_fd, in_buf, chunk, &io_err) != 0) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				char msg[256];
				if (io_err == ENOSPC || io_err == EDQUOT) {
					snprintf(msg, sizeof(msg), "ENOSPC: No space left on device");
				} else {
					snprintf(msg, sizeof(msg), "Write failed: %s", strerror(io_err));
				}
				record_worker_error(ctx, io_err, msg);
				return -1;
			}
			cur_in_off += chunk;
			rem_in -= chunk;
			total_out += chunk;
			atomic_fetch_add_explicit(&ctx->done_bytes, (int64_t)chunk, memory_order_relaxed);
		}
	} else {
		if (inflateReset(zs) != Z_OK) {
			close(out_fd);
			unlink_entry_output(ctx, e, temp_dfd);
			if (temp_dfd >= 0) close(temp_dfd);
			record_worker_error(ctx, EIO, "zlib inflateReset failed");
			return -1;
		}
		int stream_done = 0;
		zs->next_in = (Bytef *)in_buf;
		zs->avail_in = 0;
		while (!stream_done) {
			if (atomic_load_explicit(&ctx->abort_flag, memory_order_relaxed)) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				return -1;
			}
			if (zs->avail_in == 0 && rem_in > 0) {
				size_t chunk = (rem_in > ZIP_IN_BUF_SIZE) ? ZIP_IN_BUF_SIZE : (size_t)rem_in;
				if (pread_full(ctx->zip_fd, in_buf, chunk, cur_in_off, &io_err) != 0) {
					close(out_fd);
					unlink_entry_output(ctx, e, temp_dfd);
					if (temp_dfd >= 0) close(temp_dfd);
					char msg[256];
					snprintf(msg, sizeof(msg), "ZIP read error: %s", strerror(io_err));
					record_worker_error(ctx, io_err, msg);
					return -1;
				}
				cur_in_off += chunk;
				rem_in -= chunk;
				zs->next_in = (Bytef *)in_buf;
				zs->avail_in = (uInt)chunk;
			}
			zs->next_out = (Bytef *)out_buf;
			zs->avail_out = ZIP_OUT_BUF_SIZE;
			int zr = inflate(zs, Z_NO_FLUSH);
			if (zr == Z_BUF_ERROR && rem_in == 0 && zs->avail_in == 0) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "Corrupt ZIP: unexpected EOF in deflate stream");
				return -1;
			}
			if (zr != Z_OK && zr != Z_STREAM_END) {
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "Corrupt ZIP: deflate decompression error");
				return -1;
			}
			size_t produced = ZIP_OUT_BUF_SIZE - (size_t)zs->avail_out;
			if (produced > 0) {
				if (produced > e->usize - total_out) {
					close(out_fd);
					unlink_entry_output(ctx, e, temp_dfd);
					if (temp_dfd >= 0) close(temp_dfd);
					record_worker_error(ctx, EFBIG, "Corrupt ZIP: entry expanded beyond declared size");
					return -1;
				}
				crc = crc32(crc, (const Bytef *)out_buf, (uInt)produced);
				if (write_all(out_fd, out_buf, produced, &io_err) != 0) {
					close(out_fd);
					unlink_entry_output(ctx, e, temp_dfd);
					if (temp_dfd >= 0) close(temp_dfd);
					char msg[256];
					if (io_err == ENOSPC || io_err == EDQUOT) {
						snprintf(msg, sizeof(msg), "ENOSPC: No space left on device");
					} else {
						snprintf(msg, sizeof(msg), "Write failed: %s", strerror(io_err));
					}
					record_worker_error(ctx, io_err, msg);
					return -1;
				}
				total_out += produced;
				atomic_fetch_add_explicit(&ctx->done_bytes, (int64_t)produced, memory_order_relaxed);
			} else if (zr == Z_OK && rem_in == 0 && zs->avail_in == 0) {
				/* Guard against stalled stream with zero output and zero remaining input */
				close(out_fd);
				unlink_entry_output(ctx, e, temp_dfd);
				if (temp_dfd >= 0) close(temp_dfd);
				record_worker_error(ctx, EIO, "Corrupt ZIP: unexpected EOF in deflate stream");
				return -1;
			}
			if (zr == Z_STREAM_END) {
				stream_done = 1;
			}
		}
	}

	if (total_out != e->usize || (uint32_t)crc != e->crc32) {
		close(out_fd);
		unlink_entry_output(ctx, e, temp_dfd);
		if (temp_dfd >= 0) close(temp_dfd);
		record_worker_error(ctx, EIO, total_out != e->usize
			? "Corrupt ZIP: decompressed size mismatch"
			: "Corrupt ZIP: CRC-32 mismatch");
		return -1;
	}

	if (close(out_fd) != 0) {
		io_err = errno;
		unlink_entry_output(ctx, e, temp_dfd);
		if (temp_dfd >= 0) close(temp_dfd);
		record_worker_error(ctx, io_err, (io_err == ENOSPC || io_err == EDQUOT)
			? "ENOSPC: No space left on device" : strerror(io_err));
		return -1;
	}
	if (temp_dfd >= 0) close(temp_dfd);
	atomic_fetch_add_explicit(&ctx->done_files, 1, memory_order_relaxed);
	return 0;
}

static void *worker_main(void *arg)
{
	par_ctx_t *ctx = (par_ctx_t *)arg;
	uint8_t *in_buf = (uint8_t *)malloc(ZIP_IN_BUF_SIZE);
	uint8_t *out_buf = (uint8_t *)malloc(ZIP_OUT_BUF_SIZE + 16U);
	z_stream zs;
	memset(&zs, 0, sizeof(zs));
	int z_inited = 0;

	if (!in_buf || !out_buf || inflateInit2(&zs, -MAX_WBITS) != Z_OK) {
		record_worker_error(ctx, ENOMEM, "Out of memory initializing ZIP worker");
		goto done;
	}
	z_inited = 1;

	for (;;) {
		if (atomic_load_explicit(&ctx->abort_flag, memory_order_acquire)) break;
		size_t pos = atomic_fetch_add_explicit(&ctx->next_pos, 1, memory_order_relaxed);
		if (pos >= ctx->active_count) break;
		const zip_entry_t *e = &ctx->entries[ctx->active_indices[pos]];
		if (extract_one_entry(ctx, e, &zs, in_buf, out_buf) != 0) {
			break;
		}
	}

done:
	if (z_inited) inflateEnd(&zs);
	free(in_buf);
	free(out_buf);

	if (atomic_fetch_sub_explicit(&ctx->workers_remaining, 1, memory_order_acq_rel) == 1) {
		pthread_mutex_lock(&ctx->mu);
		pthread_cond_broadcast(&ctx->done_cv);
		pthread_mutex_unlock(&ctx->mu);
	}
	return NULL;
}

typedef struct {
	int32_t dir_idx;
	uint64_t lhoff;
	size_t entry_idx;
} active_sort_item_t;

static int cmp_active_by_dir_lhoff(const void *a, const void *b)
{
	const active_sort_item_t *ia = (const active_sort_item_t *)a;
	const active_sort_item_t *ib = (const active_sort_item_t *)b;
	if (ia->dir_idx < ib->dir_idx) return -1;
	if (ia->dir_idx > ib->dir_idx) return 1;
	if (ia->lhoff < ib->lhoff) return -1;
	if (ia->lhoff > ib->lhoff) return 1;
	return (ia->entry_idx < ib->entry_idx) ? -1 : (ia->entry_idx > ib->entry_idx ? 1 : 0);
}

/* Resolve a sanitized UTF-8 relative path into (parent dir_idx, leaf_name),
 * creating parent directories as needed with strict O_NOFOLLOW.
 * Returns:
 *   1 = valid file resolved
 *   0 = skipped (empty/directory/collision with existing directory/unsafe segment)
 *  -1 = fatal I/O / ENOSPC / ENOMEM error
 */
static int resolve_entry_path(
	dir_table_t *dt,
	const char *utf8_path,
	int32_t entry_idx,
	zip_entry_t *entries,
	int32_t *out_dir_idx,
	char **out_leaf,
	int *out_errno,
	char *err_msg,
	size_t err_msg_cap)
{
	if (!utf8_path || !*utf8_path) return 0;

	/* Normalize separators and split into validated segments. */
	size_t plen = strlen(utf8_path);
	/* Reject trailing slash/backslash (directory entry) */
	if (utf8_path[plen - 1] == '/' || utf8_path[plen - 1] == '\\') return 0;

	char *buf = (char *)malloc(plen + 1);
	if (!buf) {
		*out_errno = ENOMEM;
		snprintf(err_msg, err_msg_cap, "Out of memory");
		return -1;
	}
	memcpy(buf, utf8_path, plen + 1);

	/* Collect segments in-place */
	const char *segs[128];
	size_t seg_lens[128];
	size_t seg_count = 0;

	char *p = buf;
	while (*p == '/' || *p == '\\') p++;
	while (*p) {
		char *start = p;
		while (*p && *p != '/' && *p != '\\') p++;
		size_t slen = (size_t)(p - start);
		if (*p) *p++ = '\0';
		if (slen == 0 || (slen == 1 && start[0] == '.')) continue;
		if (slen == 2 && start[0] == '.' && start[1] == '.') {
			free(buf);
			return 0; /* Zip-slip segment rejected cleanly */
		}
		if (slen > NAME_MAX) {
			free(buf);
			return 0;
		}
		if (seg_count >= 128) {
			free(buf);
			return 0;
		}
		segs[seg_count] = start;
		seg_lens[seg_count] = slen;
		seg_count++;
	}

	if (seg_count == 0) {
		free(buf);
		return 0;
	}

	int32_t cur_dir = 0;
	for (size_t i = 0; i + 1 < seg_count; i++) {
		if (dir_node_index_disk(dt, cur_dir) != 0) {
			free(buf);
			*out_errno = ENOMEM;
			snprintf(err_msg, err_msg_cap, "Out of memory indexing directory");
			return -1;
		}
		const char *seg = segs[i];
		size_t slen = seg_lens[i];
		uint64_t h = fnv1a_lower(seg, slen);
		dir_child_t *match = dir_node_find(&dt->dirs[cur_dir], seg, slen, h);

		if (match != NULL) {
			if (!match->is_dir) {
				/* Path component collides with a regular file or symlink -> skip */
				free(buf);
				return 0;
			}
			if (match->dir_idx < 0) {
				/* Existing directory on disk, not yet added to dir_table */
				int parent_fd = dt->dirs[cur_dir].dir_fd;
				int temp_parent = -1;
				if (parent_fd < 0) {
					parent_fd = open_rel_dir_nofollow(dt->root_fd, dt->dirs[cur_dir].rel_path, out_errno);
					if (parent_fd < 0) {
						free(buf);
						snprintf(err_msg, err_msg_cap, "Cannot open directory: %s", strerror(*out_errno));
						return -1;
					}
					temp_parent = parent_fd;
				}
				int child_fd = openat(parent_fd, match->name, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
				int open_err = errno;
				if (temp_parent >= 0) close(temp_parent);
				if (child_fd < 0) {
					if (open_err == ELOOP || open_err == ENOTDIR) {
						/* Pre-existing symlink or non-directory -> refuse safely */
						free(buf);
						return 0;
					}
					free(buf);
					*out_errno = open_err;
					snprintf(err_msg, err_msg_cap, "Cannot open directory: %s", strerror(open_err));
					return -1;
				}
				const char *parent_rel = dt->dirs[cur_dir].rel_path;
				size_t prlen = strlen(parent_rel);
				char *child_rel = (char *)malloc(prlen + 1 + match->name_len + 1);
				if (!child_rel) {
					close(child_fd);
					free(buf);
					*out_errno = ENOMEM;
					snprintf(err_msg, err_msg_cap, "Out of memory");
					return -1;
				}
				if (prlen > 0) {
					memcpy(child_rel, parent_rel, prlen);
					child_rel[prlen] = '/';
					memcpy(child_rel + prlen + 1, match->name, match->name_len + 1);
				} else {
					memcpy(child_rel, match->name, match->name_len + 1);
				}
				int keep_fd = -1;
				if (dt->cached_fds < ZIP_MAX_CACHED_DIR_FDS) {
					keep_fd = child_fd;
					dt->cached_fds++;
				} else {
					close(child_fd);
				}
				int32_t new_idx = dir_table_add_node(dt, keep_fd, child_rel, 0);
				free(child_rel);
				if (new_idx < 0) {
					if (keep_fd >= 0) close(keep_fd);
					free(buf);
					*out_errno = ENOMEM;
					snprintf(err_msg, err_msg_cap, "Out of memory");
					return -1;
				}
				/* Re-lookup match pointer because dt->dirs may have been reallocated! */
				match = dir_node_find(&dt->dirs[cur_dir], seg, slen, h);
				match->dir_idx = new_idx;
			}
			cur_dir = match->dir_idx;
		} else {
			/* Brand new directory to create */
			int parent_fd = dt->dirs[cur_dir].dir_fd;
			int temp_parent = -1;
			if (parent_fd < 0) {
				parent_fd = open_rel_dir_nofollow(dt->root_fd, dt->dirs[cur_dir].rel_path, out_errno);
				if (parent_fd < 0) {
					free(buf);
					snprintf(err_msg, err_msg_cap, "Cannot open parent directory: %s", strerror(*out_errno));
					return -1;
				}
				temp_parent = parent_fd;
			}
			int mk_rc = mkdirat(parent_fd, seg, 0755);
			int mk_err = errno;
			if (mk_rc != 0 && mk_err != EEXIST) {
				if (temp_parent >= 0) close(temp_parent);
				free(buf);
				*out_errno = mk_err;
				if (mk_err == ENOSPC || mk_err == EDQUOT) {
					snprintf(err_msg, err_msg_cap, "ENOSPC: No space left on device");
				} else {
					snprintf(err_msg, err_msg_cap, "Cannot create directory: %s", strerror(mk_err));
				}
				return -1;
			}
			int child_fd = openat(parent_fd, seg, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
			int open_err = errno;
			if (temp_parent >= 0) close(temp_parent);
			if (child_fd < 0) {
				if (open_err == ELOOP || open_err == ENOTDIR) {
					free(buf);
					return 0;
				}
				free(buf);
				*out_errno = open_err;
				snprintf(err_msg, err_msg_cap, "Cannot open created directory: %s", strerror(open_err));
				return -1;
			}
			const char *parent_rel = dt->dirs[cur_dir].rel_path;
			size_t prlen = strlen(parent_rel);
			char *child_rel = (char *)malloc(prlen + 1 + slen + 1);
			if (!child_rel) {
				close(child_fd);
				free(buf);
				*out_errno = ENOMEM;
				snprintf(err_msg, err_msg_cap, "Out of memory");
				return -1;
			}
			if (prlen > 0) {
				memcpy(child_rel, parent_rel, prlen);
				child_rel[prlen] = '/';
				memcpy(child_rel + prlen + 1, seg, slen + 1);
			} else {
				memcpy(child_rel, seg, slen + 1);
			}
			int keep_fd = -1;
			if (dt->cached_fds < ZIP_MAX_CACHED_DIR_FDS) {
				keep_fd = child_fd;
				dt->cached_fds++;
			} else {
				close(child_fd);
			}
			int32_t new_idx = dir_table_add_node(dt, keep_fd, child_rel, mk_rc == 0 ? 1 : 0);
			free(child_rel);
			if (new_idx < 0) {
				if (keep_fd >= 0) close(keep_fd);
				free(buf);
				*out_errno = ENOMEM;
				snprintf(err_msg, err_msg_cap, "Out of memory");
				return -1;
			}
			if (!dir_node_insert(&dt->dirs[cur_dir], seg, slen, h, 1, new_idx)) {
				free(buf);
				*out_errno = ENOMEM;
				snprintf(err_msg, err_msg_cap, "Out of memory");
				return -1;
			}
			cur_dir = new_idx;
		}
	}

	/* Now resolve leaf filename inside cur_dir */
	if (dir_node_index_disk(dt, cur_dir) != 0) {
		free(buf);
		*out_errno = ENOMEM;
		snprintf(err_msg, err_msg_cap, "Out of memory indexing directory");
		return -1;
	}
	const char *leaf = segs[seg_count - 1];
	size_t llen = seg_lens[seg_count - 1];
	uint64_t lh = fnv1a_lower(leaf, llen);
	dir_child_t *existing = dir_node_find(&dt->dirs[cur_dir], leaf, llen, lh);

	const char *final_leaf = leaf;
	if (existing != NULL) {
		if (existing->is_dir) {
			/* File collides with directory -> skip cleanly */
			free(buf);
			return 0;
		}
		if (existing->last_entry >= 0) {
			/* Supersede earlier duplicate entry in the same ZIP so workers never race! */
			entries[existing->last_entry].skip = 1;
		}
		existing->last_entry = entry_idx;
		final_leaf = existing->name;
	} else {
		dir_child_t *added = dir_node_insert(&dt->dirs[cur_dir], leaf, llen, lh, 0, -1);
		if (!added) {
			free(buf);
			*out_errno = ENOMEM;
			snprintf(err_msg, err_msg_cap, "Out of memory");
			return -1;
		}
		added->last_entry = entry_idx;
		final_leaf = added->name;
	}

	char *leaf_copy = strdup(final_leaf);
	free(buf);
	if (!leaf_copy) {
		*out_errno = ENOMEM;
		snprintf(err_msg, err_msg_cap, "Out of memory");
		return -1;
	}
	*out_dir_idx = cur_dir;
	*out_leaf = leaf_copy;
	return 1;
}

int zip_extract_parallel_fd(
	int fd,
	const char *dest_dir,
	int thread_count,
	const zip_par_callbacks_t *cbs,
	zip_par_result_t *out_res)
{
	zip_par_result_t local_res;
	memset(&local_res, 0, sizeof(local_res));

	if (fd < 0 || !dest_dir || !*dest_dir) {
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Invalid arguments");
		if (out_res) *out_res = local_res;
		return ZIP_PAR_ERR_FATAL;
	}

	struct stat st;
	if (fstat(fd, &st) != 0 || !S_ISREG(st.st_mode) || st.st_size < 22) {
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}
	uint64_t file_size = (uint64_t)st.st_size;

	/* Quick check for ZIP magic / EOCD at tail */
	size_t tail_len = (file_size > 65557ULL) ? 65557U : (size_t)file_size;
	uint8_t *tail = (uint8_t *)malloc(tail_len);
	if (!tail) {
		local_res.error_errno = ENOMEM;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
		if (out_res) *out_res = local_res;
		return ZIP_PAR_ERR_FATAL;
	}

	int io_err = 0;
	if (pread_full(fd, tail, tail_len, file_size - (uint64_t)tail_len, &io_err) != 0) {
		free(tail);
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}

	ssize_t eocd_pos = -1;
	for (ssize_t i = (ssize_t)tail_len - 22; i >= 0; i--) {
		if (tail[i] == 0x50 && tail[i + 1] == 0x4B && tail[i + 2] == 0x05 && tail[i + 3] == 0x06) {
			uint16_t clen = rd_le16(tail + i + 20);
			if ((size_t)i + 22U + (size_t)clen == tail_len) {
				eocd_pos = i;
				break;
			}
		}
	}
	if (eocd_pos < 0) {
		free(tail);
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}

	uint16_t disk_no = rd_le16(tail + eocd_pos + 4);
	uint16_t cd_disk = rd_le16(tail + eocd_pos + 6);
	uint64_t entries_disk = rd_le16(tail + eocd_pos + 8);
	uint64_t entries_total = rd_le16(tail + eocd_pos + 10);
	uint64_t cd_size = rd_le32(tail + eocd_pos + 12);
	uint64_t cd_offset = rd_le32(tail + eocd_pos + 16);
	uint64_t eocd_abs_off = (file_size - (uint64_t)tail_len) + (uint64_t)eocd_pos;

	/* Check for ZIP64 End of Central Directory Locator (20 bytes before EOCD) */
	if (disk_no == 0xFFFFU || cd_disk == 0xFFFFU ||
		entries_disk == 0xFFFFU || entries_total == 0xFFFFU ||
		cd_size == 0xFFFFFFFFU || cd_offset == 0xFFFFFFFFU) {
		if (eocd_abs_off < 20ULL) {
			free(tail);
			if (out_res) *out_res = local_res;
			return ZIP_PAR_FALLBACK;
		}
		uint8_t loc[20];
		if (pread_full(fd, loc, 20, eocd_abs_off - 20ULL, &io_err) != 0 ||
			rd_le32(loc) != 0x07064B50U) {
			free(tail);
			if (out_res) *out_res = local_res;
			return ZIP_PAR_FALLBACK;
		}
		uint32_t loc_disk = rd_le32(loc + 4);
		uint64_t z64_off = rd_le64(loc + 8);
		uint32_t total_disks = rd_le32(loc + 16);
		if (loc_disk != 0 || total_disks > 1 || z64_off > file_size || 56ULL > file_size - z64_off) {
			free(tail);
			if (out_res) *out_res = local_res;
			return ZIP_PAR_FALLBACK;
		}
		uint8_t z64[56];
		if (pread_full(fd, z64, 56, z64_off, &io_err) != 0 ||
			rd_le32(z64) != 0x06064B50U) {
			free(tail);
			if (out_res) *out_res = local_res;
			return ZIP_PAR_FALLBACK;
		}
		uint32_t z64_disk = rd_le32(z64 + 16);
		uint32_t z64_cd_disk = rd_le32(z64 + 20);
		if (z64_disk != 0 || z64_cd_disk != 0) {
			free(tail);
			if (out_res) *out_res = local_res;
			return ZIP_PAR_FALLBACK;
		}
		entries_disk = rd_le64(z64 + 24);
		entries_total = rd_le64(z64 + 32);
		cd_size = rd_le64(z64 + 40);
		cd_offset = rd_le64(z64 + 48);
	} else if (disk_no != 0 || cd_disk != 0) {
		free(tail);
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}
	free(tail);

	if (entries_disk != entries_total) {
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}
	if (entries_total == 0) {
		if (out_res) *out_res = local_res;
		return (cd_size == 0) ? 0 : ZIP_PAR_FALLBACK;
	}
	if (entries_total > ZIP_MAX_ENTRIES || cd_size == 0 || cd_size > ZIP_MAX_CD_SIZE ||
		cd_offset > file_size || cd_size > file_size - cd_offset) {
		if (out_res) *out_res = local_res;
		return ZIP_PAR_FALLBACK;
	}

	uint8_t *cd_buf = (uint8_t *)malloc((size_t)cd_size);
	if (!cd_buf) {
		local_res.error_errno = ENOMEM;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory reading ZIP directory");
		if (out_res) *out_res = local_res;
		return ZIP_PAR_ERR_FATAL;
	}
	if (pread_full(fd, cd_buf, (size_t)cd_size, cd_offset, &io_err) != 0) {
		free(cd_buf);
		local_res.error_errno = io_err;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Failed reading ZIP central directory: %s", strerror(io_err));
		if (out_res) *out_res = local_res;
		return ZIP_PAR_ERR_FATAL;
	}

	zip_entry_t *entries = (zip_entry_t *)calloc((size_t)entries_total, sizeof(zip_entry_t));
	if (!entries) {
		free(cd_buf);
		local_res.error_errno = ENOMEM;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory allocating ZIP entries");
		if (out_res) *out_res = local_res;
		return ZIP_PAR_ERR_FATAL;
	}

	/* Track entries needing non-UTF-8 CJK decoding */
	size_t *non_utf8_indices = NULL;
	const uint8_t **non_utf8_ptrs = NULL;
	size_t *non_utf8_lens = NULL;
	size_t non_utf8_count = 0;
	size_t non_utf8_cap = 0;

	int rc = ZIP_PAR_ERR_FATAL;
	dir_table_t dt;
	memset(&dt, 0, sizeof(dt));
	dt.root_fd = -1;
	size_t *active_indices = NULL;

	size_t parsed_count = 0;
	size_t pos = 0;
	while (pos < (size_t)cd_size && parsed_count < (size_t)entries_total) {
		if (pos + 46U > (size_t)cd_size || rd_le32(cd_buf + pos) != 0x02014B50U) {
			rc = ZIP_PAR_FALLBACK;
			goto cleanup;
		}
		uint16_t ver_made = rd_le16(cd_buf + pos + 4);
		uint16_t flags = rd_le16(cd_buf + pos + 8);
		uint16_t method = rd_le16(cd_buf + pos + 10);
		uint32_t crc = rd_le32(cd_buf + pos + 16);
		uint64_t csize = rd_le32(cd_buf + pos + 20);
		uint64_t usize = rd_le32(cd_buf + pos + 24);
		uint16_t nlen = rd_le16(cd_buf + pos + 28);
		uint16_t elen = rd_le16(cd_buf + pos + 30);
		uint16_t clen = rd_le16(cd_buf + pos + 32);
		uint32_t eattr = rd_le32(cd_buf + pos + 38);
		uint64_t lhoff = rd_le32(cd_buf + pos + 42);

		size_t rec_len = 46U + (size_t)nlen + (size_t)elen + (size_t)clen;
		if (pos + rec_len > (size_t)cd_size) {
			rc = ZIP_PAR_FALLBACK;
			goto cleanup;
		}

		/* Encrypted entries -> fallback so libarchive reports ENCRYPTED cleanly */
		if ((flags & 0x0001U) || (flags & 0x0040U)) {
			rc = ZIP_PAR_FALLBACK;
			goto cleanup;
		}

		/* Parse ZIP64 extra field if needed */
		if (csize == 0xFFFFFFFFU || usize == 0xFFFFFFFFU || lhoff == 0xFFFFFFFFU) {
			const uint8_t *ex = cd_buf + pos + 46U + (size_t)nlen;
			size_t ex_pos = 0;
			int found_z64 = 0;
			while (ex_pos + 4U <= (size_t)elen) {
				uint16_t tag = rd_le16(ex + ex_pos);
				uint16_t sz = rd_le16(ex + ex_pos + 2);
				ex_pos += 4U;
				if (ex_pos + (size_t)sz > (size_t)elen) break;
				if (tag == 0x0001U) {
					size_t zpos = 0;
					if (usize == 0xFFFFFFFFU) {
						if (zpos + 8U > sz) { rc = ZIP_PAR_FALLBACK; goto cleanup; }
						usize = rd_le64(ex + ex_pos + zpos);
						zpos += 8U;
					}
					if (csize == 0xFFFFFFFFU) {
						if (zpos + 8U > sz) { rc = ZIP_PAR_FALLBACK; goto cleanup; }
						csize = rd_le64(ex + ex_pos + zpos);
						zpos += 8U;
					}
					if (lhoff == 0xFFFFFFFFU) {
						if (zpos + 8U > sz) { rc = ZIP_PAR_FALLBACK; goto cleanup; }
						lhoff = rd_le64(ex + ex_pos + zpos);
						zpos += 8U;
					}
					found_z64 = 1;
					break;
				}
				ex_pos += sz;
			}
			if (!found_z64) {
				rc = ZIP_PAR_FALLBACK;
				goto cleanup;
			}
		}

		/* Unix / macOS symlink or special file -> fallback to libarchive */
		uint8_t host_os = (uint8_t)(ver_made >> 8);
		uint32_t unix_mode = (eattr >> 16) & 0xF000U;
		if ((host_os == 3 || host_os == 19) && unix_mode != 0 && unix_mode != 0x8000U && unix_mode != 0x4000U) {
			rc = ZIP_PAR_FALLBACK;
			goto cleanup;
		}

		int is_dir_entry = 0;
		if (nlen == 0) {
			is_dir_entry = 1;
		} else if ((host_os == 3 || host_os == 19) && unix_mode == 0x4000U) {
			is_dir_entry = 1;
		} else if ((eattr & 0x10U) && usize == 0 && csize == 0) {
			is_dir_entry = 1;
		}

		const uint8_t *raw_name = cd_buf + pos + 46U;
		if (!is_dir_entry && raw_name[nlen - 1] == '/') {
			is_dir_entry = 1;
		}

		zip_entry_t *e = &entries[parsed_count];
		e->lhoff = lhoff;
		e->csize = csize;
		e->usize = usize;
		e->crc32 = crc;
		e->method = method;
		e->flags = flags;
		e->name_len = nlen;
		e->raw_name = raw_name;
		e->dir_idx = -1;
		e->skip = is_dir_entry ? 1 : 0;

		if (!is_dir_entry) {
			/* Only STORED (0) and DEFLATE (8) on fast path; anything else falls back */
			if (method != 0 && method != 8) {
				rc = ZIP_PAR_FALLBACK;
				goto cleanup;
			}
			if (usize > ZIP_MAX_ENTRY_SIZE) {
				snprintf(local_res.error_msg, sizeof(local_res.error_msg),
					"Archive entry size exceeds maximum supported limit (8 GiB)");
				rc = ZIP_PAR_ERR_FATAL;
				goto cleanup;
			}
			if (lhoff > file_size || 30ULL > file_size - lhoff || csize > file_size - lhoff - 30ULL) {
				rc = ZIP_PAR_FALLBACK;
				goto cleanup;
			}

			int utf8_ok = is_valid_utf8_no_nul(raw_name, nlen);
			if (utf8_ok) {
				if (raw_name[nlen - 1] == '\\') {
					e->skip = 1;
				} else {
					e->utf8_path = (char *)malloc((size_t)nlen + 1U);
					if (!e->utf8_path) {
						local_res.error_errno = ENOMEM;
						snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
						rc = ZIP_PAR_ERR_FATAL;
						goto cleanup;
					}
					memcpy(e->utf8_path, raw_name, nlen);
					e->utf8_path[nlen] = '\0';
				}
			} else {
				/* Queue for single-batch CJK decoding via callback */
				if (!cbs || !cbs->decode_non_utf8_batch) {
					rc = ZIP_PAR_FALLBACK;
					goto cleanup;
				}
				if (non_utf8_count == non_utf8_cap) {
					size_t ncap = non_utf8_cap == 0 ? 64 : non_utf8_cap * 2;
					size_t *ni = (size_t *)realloc(non_utf8_indices, ncap * sizeof(size_t));
					const uint8_t **np = (const uint8_t **)realloc(non_utf8_ptrs, ncap * sizeof(uint8_t *));
					size_t *nl = (size_t *)realloc(non_utf8_lens, ncap * sizeof(size_t));
					if (!ni || !np || !nl) {
						free(ni ? ni : non_utf8_indices);
						free(np ? np : non_utf8_ptrs);
						free(nl ? nl : non_utf8_lens);
						non_utf8_indices = NULL;
						non_utf8_ptrs = NULL;
						non_utf8_lens = NULL;
						local_res.error_errno = ENOMEM;
						snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
						rc = ZIP_PAR_ERR_FATAL;
						goto cleanup;
					}
					non_utf8_indices = ni;
					non_utf8_ptrs = np;
					non_utf8_lens = nl;
					non_utf8_cap = ncap;
				}
				non_utf8_indices[non_utf8_count] = parsed_count;
				non_utf8_ptrs[non_utf8_count] = raw_name;
				non_utf8_lens[non_utf8_count] = nlen;
				non_utf8_count++;
			}
		}

		parsed_count++;
		pos += rec_len;
	}

	if (parsed_count != (size_t)entries_total || pos != (size_t)cd_size) {
		rc = ZIP_PAR_FALLBACK;
		goto cleanup;
	}

	/* Batch-decode any non-UTF-8 CJK entry names in a single callback call */
	if (non_utf8_count > 0) {
		char **decoded = (char **)calloc(non_utf8_count, sizeof(char *));
		if (!decoded) {
			local_res.error_errno = ENOMEM;
			snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
			rc = ZIP_PAR_ERR_FATAL;
			goto cleanup;
		}
		int drc = cbs->decode_non_utf8_batch(cbs->user_ctx, non_utf8_ptrs, non_utf8_lens, non_utf8_count, decoded);
		if (drc != 0) {
			for (size_t i = 0; i < non_utf8_count; i++) free(decoded[i]);
			free(decoded);
			local_res.aborted_by_callback = 1;
			rc = ZIP_PAR_ERR_FATAL;
			goto cleanup;
		}
		for (size_t i = 0; i < non_utf8_count; i++) {
			zip_entry_t *e = &entries[non_utf8_indices[i]];
			if (decoded[i] && decoded[i][0] != '\0') {
				e->utf8_path = decoded[i];
			} else {
				free(decoded[i]);
				e->skip = 1;
			}
		}
		free(decoded);
	}

	/* Done with cd_buf now that all paths are owned strings */
	free(cd_buf);
	cd_buf = NULL;
	free(non_utf8_indices); non_utf8_indices = NULL;
	free(non_utf8_ptrs);    non_utf8_ptrs = NULL;
	free(non_utf8_lens);    non_utf8_lens = NULL;

	/* Open destination root directory and build pre-created directory table & deduplicated entry list */
	dt.root_fd = open(dest_dir, O_RDONLY | O_DIRECTORY | O_CLOEXEC);
	if (dt.root_fd < 0) {
		local_res.error_errno = errno;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg),
			"Cannot open destination directory: %s", strerror(errno));
		rc = ZIP_PAR_ERR_FATAL;
		goto cleanup;
	}
	if (dir_table_add_node(&dt, dt.root_fd, "", 0) < 0) {
		local_res.error_errno = ENOMEM;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
		rc = ZIP_PAR_ERR_FATAL;
		goto cleanup;
	}

	for (size_t i = 0; i < parsed_count; i++) {
		zip_entry_t *e = &entries[i];
		if (e->skip || !e->utf8_path) {
			e->skip = 1;
			continue;
		}
		int rerr = 0;
		int rrc = resolve_entry_path(
			&dt, e->utf8_path, (int32_t)i, entries,
			&e->dir_idx, &e->leaf_name, &rerr,
			local_res.error_msg, sizeof(local_res.error_msg)
		);
		if (rrc < 0) {
			local_res.error_errno = rerr;
			rc = ZIP_PAR_ERR_FATAL;
			goto cleanup;
		}
		if (rrc == 0) {
			e->skip = 1;
		}
	}

	/* Build active entry index array and compute total uncompressed bytes */
	active_indices = (size_t *)malloc(parsed_count * sizeof(size_t));
	if (!active_indices) {
		local_res.error_errno = ENOMEM;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "Out of memory");
		rc = ZIP_PAR_ERR_FATAL;
		goto cleanup;
	}
	size_t active_count = 0;
	uint64_t total_uncomp = 0;
	for (size_t i = 0; i < parsed_count; i++) {
		if (entries[i].skip) continue;
		if (entries[i].usize > ZIP_MAX_TOTAL_SIZE - total_uncomp) {
			snprintf(local_res.error_msg, sizeof(local_res.error_msg),
				"Archive total extracted size exceeds maximum supported limit (16 GiB)");
			rc = ZIP_PAR_ERR_FATAL;
			goto cleanup;
		}
		total_uncomp += entries[i].usize;
		active_indices[active_count++] = i;
	}

	local_res.total_uncompressed_bytes = (int64_t)total_uncomp;
	local_res.total_files = (int32_t)active_count;

	if (active_count == 0) {
		rc = 0;
		goto cleanup;
	}

	/* Initial progress & preflight space/cancellation check BEFORE starting workers */
	if (cbs && cbs->on_progress) {
		if (cbs->on_progress(cbs->user_ctx, 0, (int64_t)total_uncomp, 0, (int32_t)active_count) != 0) {
			local_res.aborted_by_callback = 1;
			rc = ZIP_PAR_ERR_FATAL;
			goto cleanup;
		}
	}

	/* Order active entries by (dir_idx, lhoff), then round-robin interleave across directories
	 * so concurrent worker threads hit distinct directory inodes (reducing VFS/FUSE i_rwsem
	 * lock contention) while preserving sequential file reads within each directory bucket. */
	active_sort_item_t *sort_items = (active_sort_item_t *)malloc(active_count * sizeof(active_sort_item_t));
	if (sort_items) {
		for (size_t i = 0; i < active_count; i++) {
			size_t ei = active_indices[i];
			sort_items[i].dir_idx = entries[ei].dir_idx;
			sort_items[i].lhoff = entries[ei].lhoff;
			sort_items[i].entry_idx = ei;
		}
		qsort(sort_items, active_count, sizeof(active_sort_item_t), cmp_active_by_dir_lhoff);

		/* Find contiguous runs per directory */
		size_t run_count = 0;
		for (size_t i = 0; i < active_count; ) {
			size_t j = i + 1;
			while (j < active_count && sort_items[j].dir_idx == sort_items[i].dir_idx) j++;
			run_count++;
			i = j;
		}
		if (run_count > 1 && run_count <= 512) {
			size_t *run_cur = (size_t *)malloc(run_count * sizeof(size_t));
			size_t *run_end = (size_t *)malloc(run_count * sizeof(size_t));
			if (run_cur && run_end) {
				size_t r = 0;
				for (size_t i = 0; i < active_count; ) {
					size_t j = i + 1;
					while (j < active_count && sort_items[j].dir_idx == sort_items[i].dir_idx) j++;
					run_cur[r] = i;
					run_end[r] = j;
					r++;
					i = j;
				}
				size_t out_pos = 0;
				size_t active_runs = run_count;
				while (active_runs > 0) {
					size_t next_active = 0;
					for (size_t k = 0; k < active_runs; k++) {
						active_indices[out_pos++] = sort_items[run_cur[k]++].entry_idx;
						if (run_cur[k] < run_end[k]) {
							run_cur[next_active] = run_cur[k];
							run_end[next_active] = run_end[k];
							next_active++;
						}
					}
					active_runs = next_active;
				}
			} else {
				for (size_t i = 0; i < active_count; i++) active_indices[i] = sort_items[i].entry_idx;
			}
			free(run_cur);
			free(run_end);
		} else {
			for (size_t i = 0; i < active_count; i++) active_indices[i] = sort_items[i].entry_idx;
		}
		free(sort_items);
	}

	/* Choose optimal worker thread count (cap at 6 to balance FUSE/UFS parallelism vs dir lock contention) */
	int n_workers = thread_count;
	if (n_workers <= 0) {
		long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
		if (ncpu < 2) ncpu = 2;
		if (ncpu > 6) ncpu = 6;
		n_workers = (int)ncpu;
	}
	if (n_workers > 8) n_workers = 8;
	if ((size_t)n_workers > active_count) n_workers = (int)active_count;
	if (active_count <= 2 && total_uncomp < 512ULL * 1024ULL) n_workers = 1;
	if (n_workers < 1) n_workers = 1;

	par_ctx_t pctx;
	memset(&pctx, 0, sizeof(pctx));
	pctx.zip_fd = fd;
	pctx.file_size = file_size;
	pctx.dt = &dt;
	pctx.entries = entries;
	pctx.active_indices = active_indices;
	pctx.active_count = active_count;
	atomic_init(&pctx.next_pos, 0);
	atomic_init(&pctx.abort_flag, 0);
	atomic_init(&pctx.done_bytes, 0);
	atomic_init(&pctx.done_files, 0);
	atomic_init(&pctx.workers_remaining, n_workers);

	pthread_mutex_init(&pctx.mu, NULL);
	pthread_condattr_t cattr;
	pthread_condattr_init(&cattr);
#if defined(CLOCK_MONOTONIC) && (!defined(__ANDROID__) || __ANDROID_API__ >= 21)
	int use_monotonic = (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0);
#else
	int use_monotonic = 0;
#endif
	pthread_cond_init(&pctx.done_cv, &cattr);
	pthread_condattr_destroy(&cattr);

	pthread_t threads[8];
	int spawned = 0;
	for (int t = 0; t < n_workers; t++) {
		if (pthread_create(&threads[t], NULL, worker_main, &pctx) == 0) {
			spawned++;
		} else {
			break;
		}
	}
	if (spawned < n_workers) {
		int diff = n_workers - spawned;
		if (atomic_fetch_sub_explicit(&pctx.workers_remaining, diff, memory_order_acq_rel) == diff) {
			pthread_mutex_lock(&pctx.mu);
			pthread_cond_broadcast(&pctx.done_cv);
			pthread_mutex_unlock(&pctx.mu);
		}
	}
	if (spawned == 0) {
		/* Fallback: run single-threaded inline if pthread_create failed */
		atomic_store(&pctx.workers_remaining, 1);
		worker_main(&pctx);
	} else {
		/* Coordinator loop: poll progress & cancellation on the calling thread every ~120ms */
		int64_t last_rep_bytes = -1;
		int32_t last_rep_files = -1;
		for (;;) {
			if (atomic_load_explicit(&pctx.workers_remaining, memory_order_acquire) <= 0) {
				break;
			}
			pthread_mutex_lock(&pctx.mu);
			if (atomic_load_explicit(&pctx.workers_remaining, memory_order_acquire) > 0 && !pctx.has_error) {
				struct timespec ts;
				clock_gettime(use_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME, &ts);
				ts.tv_nsec += (long)ZIP_PROGRESS_POLL_MS * 1000000L;
				if (ts.tv_nsec >= 1000000000L) {
					ts.tv_sec += 1;
					ts.tv_nsec -= 1000000000L;
				}
				pthread_cond_timedwait(&pctx.done_cv, &pctx.mu, &ts);
			}
			int has_err = pctx.has_error;
			pthread_mutex_unlock(&pctx.mu);

			if (has_err) break;

			int64_t db = atomic_load_explicit(&pctx.done_bytes, memory_order_relaxed);
			int32_t df = atomic_load_explicit(&pctx.done_files, memory_order_relaxed);
			if (cbs && cbs->on_progress && (db != last_rep_bytes || df != last_rep_files ||
				atomic_load_explicit(&pctx.workers_remaining, memory_order_acquire) > 0)) {
				last_rep_bytes = db;
				last_rep_files = df;
				if (cbs->on_progress(cbs->user_ctx, db, (int64_t)total_uncomp, df, (int32_t)active_count) != 0) {
					local_res.aborted_by_callback = 1;
					atomic_store_explicit(&pctx.abort_flag, 1, memory_order_release);
					break;
				}
			}
		}

		for (int t = 0; t < spawned; t++) {
			pthread_join(threads[t], NULL);
		}
	}

	int64_t final_bytes = atomic_load_explicit(&pctx.done_bytes, memory_order_acquire);
	int32_t final_files = atomic_load_explicit(&pctx.done_files, memory_order_acquire);
	local_res.bytes_written = final_bytes;
	local_res.files_extracted = final_files;

	if (local_res.aborted_by_callback) {
		rc = ZIP_PAR_ERR_FATAL;
	} else if (pctx.has_error) {
		local_res.error_errno = pctx.error_errno;
		snprintf(local_res.error_msg, sizeof(local_res.error_msg), "%s", pctx.error_msg);
		rc = ZIP_PAR_ERR_FATAL;
	} else {
		if (cbs && cbs->on_progress) {
			if (cbs->on_progress(cbs->user_ctx, final_bytes, (int64_t)total_uncomp, final_files, (int32_t)active_count) != 0) {
				local_res.aborted_by_callback = 1;
				rc = ZIP_PAR_ERR_FATAL;
			} else {
				rc = final_files;
			}
		} else {
			rc = final_files;
		}
	}

	pthread_cond_destroy(&pctx.done_cv);
	pthread_mutex_destroy(&pctx.mu);

cleanup:
	free(active_indices);
	dir_table_free(&dt);
	free(non_utf8_indices);
	free(non_utf8_ptrs);
	free(non_utf8_lens);
	free(cd_buf);
	if (entries) {
		for (size_t i = 0; i < parsed_count; i++) {
			free(entries[i].utf8_path);
			free(entries[i].leaf_name);
		}
		free(entries);
	}
	if (out_res) *out_res = local_res;
	return rc;
}

/* ---- Fast Multi-Threaded Recursive Directory Deleter ---- */

typedef struct {
	int dir_fd;            /* >= 0 if cached, else -1 */
	char *path;            /* full path (owned) */
	int parent_idx;
	char *name_in_parent;  /* leaf name in parent (owned) */
} del_dir_t;

typedef struct {
	int32_t dir_idx;
	char *leaf_name;
} del_file_t;

typedef struct {
	del_dir_t *dirs;
	del_file_t *files;
	size_t file_count;
	_Atomic size_t next_pos;
	_Atomic int had_error;
} del_ctx_t;

static void *del_worker_main(void *arg)
{
	del_ctx_t *ctx = (del_ctx_t *)arg;
	for (;;) {
		size_t pos = atomic_fetch_add_explicit(&ctx->next_pos, 1, memory_order_relaxed);
		if (pos >= ctx->file_count) break;
		const del_file_t *f = &ctx->files[pos];
		const del_dir_t *d = &ctx->dirs[f->dir_idx];
		int rc;
		if (d->dir_fd >= 0) {
			rc = unlinkat(d->dir_fd, f->leaf_name, 0);
		} else {
			size_t plen = strlen(d->path);
			size_t llen = strlen(f->leaf_name);
			char *full = (char *)malloc(plen + 1 + llen + 1);
			if (!full) {
				atomic_store_explicit(&ctx->had_error, 1, memory_order_relaxed);
				continue;
			}
			memcpy(full, d->path, plen);
			full[plen] = '/';
			memcpy(full + plen + 1, f->leaf_name, llen + 1);
			rc = unlink(full);
			free(full);
		}
		if (rc != 0 && errno != ENOENT) {
			atomic_store_explicit(&ctx->had_error, 1, memory_order_relaxed);
		}
	}
	return NULL;
}

int delete_dir_parallel(const char *root_path, int thread_count)
{
	if (!root_path || !*root_path) return -1;

	struct stat root_st;
	if (lstat(root_path, &root_st) != 0) {
		return (errno == ENOENT) ? 0 : -1;
	}
	if (!S_ISDIR(root_st.st_mode)) {
		return (unlink(root_path) == 0 || errno == ENOENT) ? 0 : -1;
	}

	del_dir_t *dirs = NULL;
	size_t dir_count = 0, dir_cap = 0;
	del_file_t *files = NULL;
	size_t file_count = 0, file_cap = 0;
	int cached_fds = 0;
	int failed = 0;

	/* Seed root directory */
	dir_cap = 32;
	dirs = (del_dir_t *)calloc(dir_cap, sizeof(del_dir_t));
	if (!dirs) return -1;
	dirs[0].path = strdup(root_path);
	dirs[0].dir_fd = open(root_path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
	dirs[0].parent_idx = -1;
	dirs[0].name_in_parent = NULL;
	if (!dirs[0].path || dirs[0].dir_fd < 0) {
		if (dirs[0].dir_fd >= 0) close(dirs[0].dir_fd);
		free(dirs[0].path);
		free(dirs);
		return -1;
	}
	cached_fds = 1;
	dir_count = 1;

	/* BFS scan to collect all subdirectories and regular/symlink files without following symlinks */
	for (size_t di = 0; di < dir_count; di++) {
		int scan_fd = (dirs[di].dir_fd >= 0)
			? dup(dirs[di].dir_fd)
			: open(dirs[di].path, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
		if (scan_fd < 0) {
			if (errno != ENOENT) failed = 1;
			continue;
		}
		DIR *d = fdopendir(scan_fd);
		if (!d) {
			close(scan_fd);
			failed = 1;
			continue;
		}
		int dfd = dirfd(d);
		struct dirent *ent;
		while ((ent = readdir(d)) != NULL) {
			const char *nm = ent->d_name;
			if (nm[0] == '.' && (nm[1] == '\0' || (nm[1] == '.' && nm[2] == '\0'))) continue;
			int is_dir = 0;
#ifdef DT_DIR
			if (ent->d_type == DT_DIR) {
				is_dir = 1;
			} else if (ent->d_type == DT_UNKNOWN)
#endif
			{
				struct stat cst;
				if (fstatat(dfd, nm, &cst, AT_SYMLINK_NOFOLLOW) == 0 && S_ISDIR(cst.st_mode)) {
					is_dir = 1;
				}
			}
			if (is_dir) {
				if (dir_count == dir_cap) {
					size_t ncap = dir_cap * 2;
					del_dir_t *nd = (del_dir_t *)realloc(dirs, ncap * sizeof(del_dir_t));
					if (!nd) { failed = 1; break; }
					dirs = nd;
					dir_cap = ncap;
				}
				size_t plen = strlen(dirs[di].path);
				size_t nlen = strlen(nm);
				char *cpath = (char *)malloc(plen + 1 + nlen + 1);
				char *cname = strdup(nm);
				if (!cpath || !cname) {
					free(cpath);
					free(cname);
					failed = 1;
					break;
				}
				memcpy(cpath, dirs[di].path, plen);
				cpath[plen] = '/';
				memcpy(cpath + plen + 1, nm, nlen + 1);

				int cfd = -1;
				if (cached_fds < ZIP_MAX_CACHED_DIR_FDS) {
					cfd = openat(dfd, nm, O_RDONLY | O_DIRECTORY | O_CLOEXEC | O_NOFOLLOW);
					if (cfd >= 0) cached_fds++;
				}
				dirs[dir_count].dir_fd = cfd;
				dirs[dir_count].path = cpath;
				dirs[dir_count].parent_idx = (int)di;
				dirs[dir_count].name_in_parent = cname;
				dir_count++;
			} else {
				if (file_count == file_cap) {
					size_t ncap = (file_cap == 0) ? 256 : file_cap * 2;
					del_file_t *nf = (del_file_t *)realloc(files, ncap * sizeof(del_file_t));
					if (!nf) { failed = 1; break; }
					files = nf;
					file_cap = ncap;
				}
				char *lname = strdup(nm);
				if (!lname) { failed = 1; break; }
				files[file_count].dir_idx = (int32_t)di;
				files[file_count].leaf_name = lname;
				file_count++;
			}
		}
		closedir(d);
		if (failed) break;
	}

	/* Unlink all files in parallel across worker threads */
	if (file_count > 0) {
		int n_workers = thread_count;
		if (n_workers <= 0) {
			long ncpu = sysconf(_SC_NPROCESSORS_ONLN);
			if (ncpu < 2) ncpu = 2;
			if (ncpu > 6) ncpu = 6;
			n_workers = (int)ncpu;
		}
		if (n_workers > 8) n_workers = 8;
		if ((size_t)n_workers > file_count) n_workers = (int)file_count;
		if (file_count < 32) n_workers = 1;

		del_ctx_t dctx;
		dctx.dirs = dirs;
		dctx.files = files;
		dctx.file_count = file_count;
		atomic_init(&dctx.next_pos, 0);
		atomic_init(&dctx.had_error, 0);

		if (n_workers == 1) {
			del_worker_main(&dctx);
		} else {
			pthread_t threads[8];
			int spawned = 0;
			for (int t = 0; t < n_workers; t++) {
				if (pthread_create(&threads[t], NULL, del_worker_main, &dctx) == 0) {
					spawned++;
				} else {
					break;
				}
			}
			if (spawned == 0) {
				del_worker_main(&dctx);
			} else {
				for (int t = 0; t < spawned; t++) {
					pthread_join(threads[t], NULL);
				}
			}
		}
		if (atomic_load(&dctx.had_error)) failed = 1;
	}

	/* Close cached directory fds and rmdir bottom-up (BFS reverse order guarantees children before parents) */
	for (size_t i = dir_count; i > 0; i--) {
		size_t idx = i - 1;
		if (dirs[idx].dir_fd >= 0) {
			close(dirs[idx].dir_fd);
			dirs[idx].dir_fd = -1;
		}
		if (idx > 0) {
			int p = dirs[idx].parent_idx;
			int rrc;
			if (p >= 0 && dirs[p].dir_fd >= 0) {
				rrc = unlinkat(dirs[p].dir_fd, dirs[idx].name_in_parent, AT_REMOVEDIR);
			} else {
				rrc = rmdir(dirs[idx].path);
			}
			if (rrc != 0 && errno != ENOENT) failed = 1;
		} else {
			if (rmdir(dirs[0].path) != 0 && errno != ENOENT) failed = 1;
		}
	}

	for (size_t i = 0; i < file_count; i++) free(files[i].leaf_name);
	free(files);
	for (size_t i = 0; i < dir_count; i++) {
		if (dirs[i].dir_fd >= 0) close(dirs[i].dir_fd);
		free(dirs[i].path);
		free(dirs[i].name_in_parent);
	}
	free(dirs);
	return failed ? -1 : 0;
}
