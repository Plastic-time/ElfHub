/* Copyright (C) 2023 Nunuhara Cabbage <nunuhara@haniwa.technology>
 *
 * This program is free software; you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation; either version 2 of the License, or
 * (at your option) any later version.
 *
 * This program is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with this program; if not, see <http://gnu.org/licenses/>.
 */

#ifndef AI5_SAVEDATA_H
#define AI5_SAVEDATA_H

#include <stdbool.h>
#include <stdint.h>
#include <stddef.h>
#include <time.h>

/*
 * Read bytes from a save file into a buffer.
 * `off` is both a read offset into the file, and a write offset into the buffer.
 * Returns true if the full read succeeded; on failure zeroes the requested range.
 */
bool savedata_read(const char *save_name, uint8_t *buf, uint32_t off, size_t size);

/*
 * Write bytes from a buffer into a save file.
 * `off` is both a read offset into the buffer, and a write offset into the file.
 */
void savedata_write(const char *save_name, const uint8_t *buf, uint32_t off, size_t size);

/*
 * Replace the whole save file with `size` bytes from `buf`, dropping anything
 * that was past them.
 */
void savedata_replace(const char *save_name, const uint8_t *buf, size_t size);

/* Size of the save file in bytes, or -1 when there is none. */
long savedata_size(const char *save_name);

bool savedata_exists(const char *save_name);
bool savedata_resume_load(const char *save_name);
void savedata_resume_save(const char *save_name);
void savedata_load(const char *save_name, unsigned start);
void savedata_save(const char *save_name, unsigned start);
void savedata_load_var4(const char *save_name);
void savedata_load_var4_restore(const char *save_name);
void savedata_save_var4(const char *save_name);
void savedata_save_union_var4(const char *save_name);
void savedata_load_var4_slice(const char *save_name, unsigned from, unsigned to);
void savedata_save_var4_slice(const char *save_name, unsigned from, unsigned to);
void savedata_copy(const char *src_save, const char *dst_save);
void savedata_set_mes_name(const char *save_name, const char *mes_name);
void savedata_load_variables(const char *save_name, const char *vars);
bool savedata_get_mtime(const char *save_name, struct tm *out_tm);

#endif // AI5_SAVEDATA_H
