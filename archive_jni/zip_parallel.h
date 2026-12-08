#ifndef ELFHUB_ZIP_PARALLEL_H
#define ELFHUB_ZIP_PARALLEL_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

/* Return codes for zip_extract_parallel_fd */
#define ZIP_PAR_OK_MIN       0   /* >= 0: number of extracted files */
#define ZIP_PAR_ERR_FATAL   -1   /* I/O, ENOSPC, corrupt ZIP, zip-bomb, or cancelled */
#define ZIP_PAR_FALLBACK    -2   /* Not a fast-path ZIP (encrypted, non-ZIP, exotic codec, symlink, etc.) */

typedef struct {
	/* Optional callback to decode a batch of non-UTF-8 raw entry names into UTF-8.
	 * Called at most once per archive and ONLY if at least one entry has invalid UTF-8 bytes.
	 * out_utf8[i] must be allocated with malloc() by the callback (caller frees each), or NULL to skip.
	 * Return 0 on success, non-zero to abort (e.g. JNI exception). */
	int (*decode_non_utf8_batch)(
		void *user_ctx,
		const uint8_t *const *raw_names,
		const size_t *raw_lens,
		size_t count,
		char **out_utf8
	);

	/* Optional progress + cancellation callback, invoked strictly on the caller's thread
	 * (never from worker threads, so JNIEnv can be used directly without AttachCurrentThread).
	 * Return 0 to continue, non-zero to abort immediately. */
	int (*on_progress)(
		void *user_ctx,
		int64_t done_bytes,
		int64_t total_bytes,
		int32_t done_files,
		int32_t total_files
	);

	void *user_ctx;
} zip_par_callbacks_t;

typedef struct {
	int32_t files_extracted;
	int64_t bytes_written;
	int64_t total_uncompressed_bytes;
	int32_t total_files;
	int aborted_by_callback;
	int error_errno;
	char error_msg[512];
} zip_par_result_t;

/* Fast multi-threaded ZIP extractor operating on a seekable file descriptor.
 * - fd: open seekable file descriptor (caller retains ownership; offset is untouched via pread).
 * - dest_dir: canonical path to an existing destination directory.
 * - thread_count: worker thread count (<= 0 means auto-select based on CPU count, clamped [2, 8]).
 * - cbs: optional callbacks (all invoked on the calling thread).
 * - out_res: optional detailed result/error structure.
 *
 * Returns >= 0 (extracted file count) on success,
 *         ZIP_PAR_FALLBACK (-2) if caller should fall back to libarchive,
 *         ZIP_PAR_ERR_FATAL (-1) on fatal error or callback abort.
 */
int zip_extract_parallel_fd(
	int fd,
	const char *dest_dir,
	int thread_count,
	const zip_par_callbacks_t *cbs,
	zip_par_result_t *out_res
);

/* Fast multi-threaded recursive directory deleter using openat/unlinkat (O_NOFOLLOW).
 * Deletes all contents and the directory itself without following symlinks.
 * Returns 0 on success (or if path does not exist), -1 on failure. */
int delete_dir_parallel(const char *root_path, int thread_count);

#ifdef __cplusplus
}
#endif

#endif /* ELFHUB_ZIP_PARALLEL_H */
