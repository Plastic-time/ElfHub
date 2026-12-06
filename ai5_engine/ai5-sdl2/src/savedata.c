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

#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <errno.h>
#include <sys/stat.h>
#include <time.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/little_endian.h"

#include "ai5.h"
#include "game.h"
#include "memory.h"
#include "savedata.h"
#include "vm.h"

static void close_save(FILE *f)
{
	if (fclose(f))
		WARNING("fclose: %s", strerror(errno));
}

static char *normalize_save_name(const char *raw)
{
	if (!raw)
		return xstrdup("");
	size_t len = strlen(raw);
	char *norm = xmalloc(len + 1);
	for (size_t i = 0; i < len; i++)
		norm[i] = (raw[i] == '\\') ? '/' : raw[i];
	norm[len] = '\0';

	const char *p = norm;
	if (isalpha((unsigned char)p[0]) && p[1] == ':')
		p += 2;
	while (*p == '/')
		p++;
	while (p[0] == '.' && p[1] == '/')
		p += 2;
	char *out = xstrdup(p);
	free(norm);
	return out;
}

// XXX: Save files should be shipped with the game, but if not we create them.
static void create_save(const char *save_path)
{
	if (strchr(save_path, '/')) {
		char *dir = path_dirname(save_path);
		if (dir && dir[0] && strcmp(dir, ".") != 0) {
			if (mkdir_p(dir) < 0)
				WARNING("mkdir_p(\"%s\"): %s", dir, strerror(errno));
		}
		free(dir);
	}
	FILE *f = file_open_utf8(save_path, "wb");
	if (!f) {
		WARNING("fopen(\"%s\"): %s", save_path, strerror(errno));
		return;
	}
	uint8_t buf[MEMORY_MEM16_MAX_SIZE];
	size_t sz = min((size_t)game->mem16_size, sizeof(buf));
	memset(buf, 0, sz);
	if (sz > 0 && fwrite(buf, sz, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
	close_save(f);
}

static char *find_game_dir_save(const char *save_name)
{
	char *p = path_get_icase(save_name);
	if (p)
		return p;
	char *sub = path_join("save", save_name);
	p = path_get_icase(sub);
	free(sub);
	return p;
}

static FILE *open_save(const char *raw_save_name, const char *mode)
{
	char *save_name = normalize_save_name(raw_save_name);
	if (!save_name[0]) {
		free(save_name);
		return NULL;
	}
	char *path = NULL;
	if (config.save_dir && config.save_dir[0]) {
		if (mkdir_p(config.save_dir) < 0)
			WARNING("mkdir_p(\"%s\"): %s", config.save_dir, strerror(errno));
		char *joined = path_join(config.save_dir, save_name);
		path = path_get_icase(joined);
		if (!path) {
			if (strchr(joined, '/')) {
				char *dir = path_dirname(joined);
				if (dir && dir[0] && strcmp(dir, ".") != 0) {
					if (mkdir_p(dir) < 0)
						WARNING("mkdir_p(\"%s\"): %s", dir, strerror(errno));
				}
				free(dir);
			}
			/* Seed from game directory (or save/ subdir) if initial save file exists there */
			char *game_save = find_game_dir_save(save_name);
			if (game_save) {
				if (!file_copy(game_save, joined))
					create_save(joined);
				free(game_save);
			} else {
				create_save(joined);
			}
			path = joined;
		} else {
			free(joined);
		}
	} else {
		path = find_game_dir_save(save_name);
		if (!path) {
			create_save(save_name);
			path = strdup(save_name);
			WARNING("Save file \"%s\" doesn't exist", save_name);
		}
	}
	free(save_name);
	FILE *f = file_open_utf8(path, mode);
	free(path);
	return f;
}

bool savedata_get_mtime(const char *raw_save_name, struct tm *out_tm)
{
	char *save_name = normalize_save_name(raw_save_name);
	if (!save_name[0]) {
		free(save_name);
		return false;
	}
	char *path = NULL;
	if (config.save_dir && config.save_dir[0]) {
		char *joined = path_join(config.save_dir, save_name);
		path = path_get_icase(joined);
		free(joined);
	}
	if (!path)
		path = find_game_dir_save(save_name);
	free(save_name);
	if (!path)
		return false;

	struct stat st;
	bool ok = false;
	if (stat(path, &st) == 0 && st.st_size > 0) {
		/* Treat a save slot whose mes_name is empty as unused ("NO FILE") */
		FILE *f = file_open_utf8(path, "rb");
		if (f) {
			uint8_t first = 0;
			if (fread(&first, 1, 1, f) == 1 && first != 0) {
				struct tm *lt = localtime(&st.st_mtime);
				if (lt) {
					if (out_tm)
						*out_tm = *lt;
					ok = true;
				}
			}
			fclose(f);
		}
	}
	free(path);
	return ok;
}

bool savedata_read(const char *save_name, uint8_t *buf, uint32_t off, size_t size)
{
	if (!buf)
		return false;
	if (size == 0)
		return true;
	FILE *f = open_save(save_name, "rb");
	if (!f) {
		WARNING("Failed to open save file \"%s\": %s", save_name, strerror(errno));
		memset(buf + off, 0, size);
		return false;
	}
	if (off && fseek(f, off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		memset(buf + off, 0, size);
		close_save(f);
		return false;
	}
	size_t n = fread(buf + off, 1, size, f);
	if (n < size) {
		WARNING("fread(\"%s\"): short read (%zu / %zu)", save_name, n, size);
		memset(buf + off + n, 0, size - n);
		close_save(f);
		return false;
	}
	close_save(f);
	return true;
}

void savedata_write(const char *save_name, const uint8_t *buf, uint32_t off, size_t size)
{
	if (!buf || size == 0)
		return;
	// XXX: we open r+b (O_RDWR) because it's the only write mode that doesn't
	//      truncate or append
	FILE *f = open_save(save_name, "r+b");
	if (!f) {
		WARNING("Failed to open save file \"%s\": %s", save_name, strerror(errno));
		return;
	}
	if (off && fseek(f, off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		close_save(f);
		return;
	}
	if (fwrite(buf + off, size, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
	close_save(f);
}

void savedata_resume_load(const char *save_name)
{
	size_t sz = min((size_t)game->mem16_size, (size_t)MEMORY_MEM16_MAX_SIZE);
	uint8_t tmp[MEMORY_MEM16_MAX_SIZE];
	if (!savedata_read(save_name, tmp, 0, sz)) {
		WARNING("Resume load failed for \"%s\"", save_name);
		return;
	}
	size_t max_name = game_is_aiwin() ? 32 : 128;
	if (max_name > sz)
		max_name = sz;
	if (max_name == 0 || tmp[0] == '\0') {
		WARNING("Save file \"%s\" has empty MES name; ignoring resume load", save_name);
		return;
	}
	tmp[max_name - 1] = '\0';
	memcpy(memory_raw, tmp, sz);
	game->mem_restore();
	vm_load_mes(mem_mes_name());
	vm_flag_on(FLAG_RETURN);
}

void savedata_resume_save(const char *save_name)
{
	savedata_write(save_name, memory_raw, 0, game->mem16_size);
}

void savedata_load(const char *save_name, unsigned start)
{
	if (start >= game->mem16_size) {
		WARNING("savedata_load: start %u >= mem16_size %u", start, game->mem16_size);
		return;
	}
	// load except mes name
	savedata_read(save_name, memory_raw, start, game->mem16_size - start);
	game->mem_restore();
}

void savedata_save(const char *save_name, unsigned start)
{
	if (start >= game->mem16_size) {
		WARNING("savedata_save: start %u >= mem16_size %u", start, game->mem16_size);
		return;
	}
	// save except mes name
	savedata_write(save_name, memory_raw, start, game->mem16_size - start);
}

void savedata_load_var4(const char *save_name)
{
	if (!memory_ptr.var4)
		return;
	savedata_read(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
}

void savedata_load_var4_restore(const char *save_name)
{
	if (!memory_ptr.var4)
		return;
	savedata_read(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
	game->mem_restore();
}

void savedata_save_var4(const char *save_name)
{
	if (!memory_ptr.var4)
		return;
	savedata_write(save_name, memory_raw, memory_ptr.var4 - memory_raw, game->var4_size);
}

void savedata_save_union_var4(const char *save_name)
{
	if (!memory_ptr.var4 || game->var4_size > MEMORY_VAR4_MAX_SIZE)
		return;
	uint8_t buf[MEMORY_VAR4_MAX_SIZE];
	const size_t var4_off = memory_ptr.var4 - memory_raw;
	FILE *f = open_save(save_name, "r+b");
	if (!f) {
		WARNING("Failed to open save file \"%s\": %s", save_name, strerror(errno));
		return;
	}
	if (fseek(f, var4_off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		goto end;
	}
	size_t n = fread(buf, 1, game->var4_size, f);
	if (n < game->var4_size)
		memset(buf + n, 0, game->var4_size - n);

	uint8_t *var4 = memory_ptr.var4;
	for (unsigned i = 0; i < game->var4_size; i++) {
		buf[i] |= var4[i];
	}

	if (fseek(f, var4_off, SEEK_SET) < 0) {
		WARNING("fseek: %s", strerror(errno));
		goto end;
	}
	if (fwrite(buf, game->var4_size, 1, f) != 1)
		WARNING("fwrite: %s", strerror(errno));
end:
	close_save(f);
}

void savedata_load_var4_slice(const char *save_name, unsigned from, unsigned to)
{
	if (!memory_ptr.var4 || from > to || from >= game->var4_size)
		return;
	if (to >= game->var4_size)
		to = game->var4_size - 1;
	savedata_read(save_name, memory_raw, (memory_ptr.var4 - memory_raw) + from,
			(to + 1) - from);
}

void savedata_save_var4_slice(const char *save_name, unsigned from, unsigned to)
{
	if (!memory_ptr.var4 || from > to || from >= game->var4_size)
		return;
	if (to >= game->var4_size)
		to = game->var4_size - 1;
	savedata_write(save_name, memory_raw, (memory_ptr.var4 - memory_raw) + from,
			(to + 1) - from);
}

void savedata_copy(const char *src_save, const char *dst_save)
{
	size_t sz = min((size_t)game->mem16_size, (size_t)MEMORY_MEM16_MAX_SIZE);
	uint8_t buf[MEMORY_MEM16_MAX_SIZE];
	savedata_read(src_save, buf, 0, sz);
	savedata_write(dst_save, buf, 0, sz);
}

void savedata_set_mes_name(const char *save_name, const char *mes_name)
{
	if (!mes_name)
		return;
	savedata_write(save_name, (const uint8_t*)mes_name, 0, strlen(mes_name) + 1);
}

void savedata_load_variables(const char *save_name, const char *vars)
{
	if (!memory_ptr.var16 || !vars)
		return;
	unsigned var16_off = memory_ptr.var16 - memory_raw;
	if (var16_off + 26 * 2 > MEMORY_MEM16_MAX_SIZE) {
		WARNING("savedata_load_variables: var16 offset %u out of bounds", var16_off);
		return;
	}
	uint8_t save[MEMORY_MEM16_MAX_SIZE];
	if (!savedata_read(save_name, save, var16_off, 26 * 2))
		return;

	for (const char *str = vars; *str; str++) {
		if (*str < 'A' || *str > 'Z') {
			WARNING("Invalid variable name: %c", *str);
			return;
		}
		unsigned varno = *str - 'A';
		mem_set_var16(varno, le_get16(save, var16_off + varno * 2));
	}
}
