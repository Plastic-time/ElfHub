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
#include <string.h>
#include <strings.h>

#include "nulib.h"
#include "nulib/file.h"
#include "nulib/queue.h"
#include "ai5/arc.h"
#include "ai5/cg.h"

#include "ai5.h"
#include "asset.h"
#include "game.h"

static struct archive *arc[NR_ASSET_TYPES] = {0};

char *asset_mes_name = NULL;
char *asset_cg_name = NULL;
char *asset_bgm_name = NULL;
char *asset_effect_name = NULL;
char *asset_voice_name = NULL;
char *asset_voice2_name = NULL;
char *asset_voicesub_name = NULL;
char *asset_data_name = NULL;

bool asset_effect_is_bgm = true;

static void cg_cache_init(void);
static void cg_cache_fini(void);

static char *resolve_archive_path(const char *raw_name)
{
	if (!raw_name)
		return NULL;
	while (*raw_name && isspace((unsigned char)*raw_name))
		raw_name++;
	size_t len = strlen(raw_name);
	while (len > 0 && isspace((unsigned char)raw_name[len - 1]))
		len--;
	if (len >= 2 && ((raw_name[0] == '"' && raw_name[len - 1] == '"')
			|| (raw_name[0] == '\'' && raw_name[len - 1] == '\''))) {
		raw_name++;
		len -= 2;
	}
	if (!len)
		return NULL;

	char *norm = xmalloc(len + 1);
	for (size_t i = 0; i < len; i++)
		norm[i] = (raw_name[i] == '\\') ? '/' : raw_name[i];
	norm[len] = '\0';

	const char *p = norm;
	while (p[0] == '.' && p[1] == '/')
		p += 2;

	// 1. Try normalized relative path directly
	char *path = path_get_icase(p);

	// 2. If Windows drive prefix (e.g. "C:/elf/SYUUSAKU/MES.DAT"), strip drive and leading '/'
	if (!path && isalpha((unsigned char)p[0]) && p[1] == ':') {
		const char *after_drv = p + 2;
		while (*after_drv == '/')
			after_drv++;
		if (*after_drv)
			path = path_get_icase(after_drv);
	}

	// 3. Fallback to basename in current game directory (handles Windows absolute/CD paths)
	if (!path) {
		const char *slash = strrchr(p, '/');
		if (slash && slash[1])
			path = path_get_icase(slash + 1);
	}

	free(norm);
	return path;
}

static struct archive *open_arc(const char *name, unsigned flags)
{
	char *path = resolve_archive_path(name);
	if (!path)
		return NULL;
	struct archive *arc = archive_open(path, flags);
	free(path);
	return arc;
}

void asset_init(void)
{
	unsigned typ_flags = ARCHIVE_RAW;
	unsigned mes_flags = ARCHIVE_CACHE;
	unsigned data_flags = ARCHIVE_CACHE;
	if (!config.mes.mes_type)
		mes_flags |= ARCHIVE_RAW;
	if (!config.data.data_type)
		data_flags |= ARCHIVE_RAW;

#define ARC_OPEN(asset_t, conf_t, flags, warn) \
	if (config.file.conf_t.arc) { \
		if (!config.file.conf_t.name || !config.file.conf_t.name[0]) { \
			WARNING("Archive configured without name for %s", #conf_t); \
		} else if (!(arc[asset_t] = open_arc(config.file.conf_t.name, flags))) { \
			warn("Failed to open archive \"%s\"", config.file.conf_t.name); \
		} \
	}
	ARC_OPEN(ASSET_BG,       bg,       typ_flags,  WARNING);
	ARC_OPEN(ASSET_MES,      mes,      mes_flags,  WARNING);
	if (config.file.mes.arc && !arc[ASSET_MES]) {
		static const char *const mes_fallbacks[] = {
			"MES_CHS.ARC", "MES_CN.ARC", "MES.ARC", "MES.DAT", "SCRIPT.ARC"
		};
		for (unsigned i = 0; i < ARRAY_SIZE(mes_fallbacks); i++) {
			if (config.file.mes.name && !strcasecmp(config.file.mes.name, mes_fallbacks[i]))
				continue;
			arc[ASSET_MES] = open_arc(mes_fallbacks[i], mes_flags);
			if (arc[ASSET_MES]) {
				NOTICE("Fell back to MES archive \"%s\"", mes_fallbacks[i]);
				break;
			}
		}
	}
	ARC_OPEN(ASSET_BGM,      bgm,      typ_flags,  WARNING);
	ARC_OPEN(ASSET_VOICE,    voice,    typ_flags,  WARNING);
	ARC_OPEN(ASSET_VOICE2,   voice2,   typ_flags,  WARNING);
	ARC_OPEN(ASSET_VOICE3,   voice3,   typ_flags,  WARNING);
	ARC_OPEN(ASSET_VOICE4,   voice4,   typ_flags,  WARNING);
	ARC_OPEN(ASSET_VOICESUB, voicesub, typ_flags,  WARNING);
	ARC_OPEN(ASSET_EFFECT,   effect,   typ_flags,  WARNING);
	ARC_OPEN(ASSET_DATA,     data,     data_flags, WARNING);
	ARC_OPEN(ASSET_PRIV,     priv,     typ_flags,  WARNING);
	ARC_OPEN(ASSET_MOVIE,    movie,    typ_flags,  WARNING);
	ARC_OPEN(ASSET_SYSSE,    sysse,    typ_flags,  WARNING);
#undef ARC_OPEN

	cg_cache_init();
}

void asset_fini(void)
{
	cg_cache_fini();
	for (unsigned i = 0; i < ARRAY_SIZE(arc); i++) {
		if (arc[i]) {
			archive_close(arc[i]);
			arc[i] = NULL;
		}
	}
	free(asset_mes_name);      asset_mes_name = NULL;
	free(asset_cg_name);       asset_cg_name = NULL;
	free(asset_bgm_name);      asset_bgm_name = NULL;
	free(asset_effect_name);   asset_effect_name = NULL;
	free(asset_voice_name);    asset_voice_name = NULL;
	free(asset_voice2_name);   asset_voice2_name = NULL;
	free(asset_voicesub_name); asset_voicesub_name = NULL;
	free(asset_data_name);     asset_data_name = NULL;
	asset_effect_is_bgm = true;
}

static bool set_archive(const char *name, unsigned flags, enum asset_type t,
		struct config_arcfile *cfg)
{
	if (cfg->arc && cfg->name && !strcasecmp(cfg->name, name))
		return true;

	struct archive *ar = open_arc(name, flags);
	if (!ar) {
		NOTICE("failed to open %s", name);
		return false;
	}
	if (arc[t])
		archive_close(arc[t]);
	arc[t] = ar;
	cfg->arc = true;
	if (cfg->name)
		string_free(cfg->name);
	cfg->name = string_new(name);
	return true;
}

bool asset_set_voice_archive(const char *name)
{
	return set_archive(name, ARCHIVE_RAW, ASSET_VOICE, &config.file.voice);
}

bool asset_set_voice2_archive(const char *name)
{
	return set_archive(name, ARCHIVE_RAW, ASSET_VOICE2, &config.file.voice2);
}

bool asset_set_voice3_archive(const char *name)
{
	return set_archive(name, ARCHIVE_RAW, ASSET_VOICE3, &config.file.voice3);
}

bool asset_set_voice4_archive(const char *name)
{
	return set_archive(name, ARCHIVE_RAW, ASSET_VOICE4, &config.file.voice4);
}

struct archive_data *asset_fs_load(const char *_name)
{
	if (!_name || !_name[0])
		return NULL;
	// get case-insensitive path (normalizing '\\', Windows drive prefixes, etc.)
	char *path = resolve_archive_path(_name);
	// XXX: hack for YU-NO Eng TL: load .ogg file if .wav not found
	const char *ext = file_extension(_name);
	if (!path && ext && !strcasecmp(ext, "wav")) {
		char *alt = xstrdup(_name);
		char *wext = (char*)file_extension(alt);
		if (wext && strlen(wext) == 3) {
			wext[0] = 'o';
			wext[1] = 'g';
			wext[2] = 'g';
			path = resolve_archive_path(alt);
		}
		free(alt);
	}
	if (!path)
		return NULL;

	// read data
	size_t size;
	uint8_t *data = file_read(path, &size);
	if (!data) {
		free(path);
		return NULL;
	}

	// create fake archive_data
	struct archive_data *file = xcalloc(1, sizeof(struct archive_data));
	file->size = size;
	file->name = string_new(path);
	file->data = data;
	file->ref = 1;
	file->allocated = true;
	free(path);
	return file;
}

bool asset_mes_exists(const char *name)
{
	if (!name || !name[0])
		return false;
	if (arc[ASSET_MES] && archive_get_index(arc[ASSET_MES], name) >= 0)
		return true;
	char *path = resolve_archive_path(name);
	if (path) {
		free(path);
		return true;
	}
	return false;
}

struct archive_data *asset_mes_load(const char *name)
{
	struct archive_data *file = arc[ASSET_MES] ? archive_get(arc[ASSET_MES], name) : NULL;
	if (!file)
		file = asset_fs_load(name);
	if (!file)
		return NULL;
	free(asset_mes_name);
	asset_mes_name = xstrdup(name);
	return file;
}

struct cached_cg {
	TAILQ_ENTRY(cached_cg) entry;
	uint64_t key;
	char *name;
	struct cg *cg;
};

#define CG_CACHE_SIZE 16
static struct cached_cg cg_cache_entry[CG_CACHE_SIZE] = {0};
static TAILQ_HEAD(cg_cache_head, cached_cg) cg_cache;
static TAILQ_HEAD(cg_freelist_head, cached_cg) cg_free_list;
static bool cg_cache_initialized = false;

static void cg_cache_init(void)
{
	if (cg_cache_initialized)
		cg_cache_fini();
	TAILQ_INIT(&cg_cache);
	TAILQ_INIT(&cg_free_list);
	for (int i = 0; i < CG_CACHE_SIZE; i++) {
		cg_cache_entry[i].key = 0;
		cg_cache_entry[i].name = NULL;
		cg_cache_entry[i].cg = NULL;
		TAILQ_INSERT_TAIL(&cg_free_list, &cg_cache_entry[i], entry);
	}
	cg_cache_initialized = true;
}

static void cg_cache_fini(void)
{
	if (!cg_cache_initialized)
		return;
	for (int i = 0; i < CG_CACHE_SIZE; i++) {
		free(cg_cache_entry[i].name);
		cg_cache_entry[i].name = NULL;
		if (cg_cache_entry[i].cg) {
			cg_free(cg_cache_entry[i].cg);
			cg_cache_entry[i].cg = NULL;
		}
		cg_cache_entry[i].key = 0;
	}
	TAILQ_INIT(&cg_cache);
	TAILQ_INIT(&cg_free_list);
	cg_cache_initialized = false;
}

struct archive_data *asset_load(enum asset_type t, const char *name)
{
	if (arc[t]) {
		struct archive_data *file = archive_get(arc[t], name);
		if (file)
			return file;
	}
	return asset_fs_load(name);
}

struct archive_data *_asset_cg_load(const char *name)
{
	struct archive_data *file = arc[ASSET_BG] ? archive_get(arc[ASSET_BG], name) : NULL;
	if (!file)
		file = asset_fs_load(name);
	if (!file && game && game->id == GAME_DOUKYUUSEI_2008 && name && !file_extension(name)) {
		char mmo_name[256];
		snprintf(mmo_name, sizeof(mmo_name), "%s.mmo", name);
		if (arc[ASSET_BG])
			file = archive_get(arc[ASSET_BG], mmo_name);
		if (!file)
			file = asset_fs_load(mmo_name);
	}
	if (!file)
		return NULL;
	free(asset_cg_name);
	asset_cg_name = xstrdup(name);
	return file;
}

static uint64_t cg_name_hash(const char *s)
{
	uint64_t h = 0;
	if (!s)
		return 0;
	for (; *s; ++s) {
		unsigned char c = (unsigned char)toupper((unsigned char)*s);
		h = (h << 5) - h + c;
	}
	return h;
}

static struct cg *cg_cache_get(const char *name, uint64_t key)
{
	for (int i = 0; i < CG_CACHE_SIZE; i++) {
		if (!cg_cache_entry[i].name)
			continue;
		if (cg_cache_entry[i].key == key && !strcasecmp(cg_cache_entry[i].name, name)) {
			// move to front of cache
			TAILQ_REMOVE(&cg_cache, &cg_cache_entry[i], entry);
			TAILQ_INSERT_HEAD(&cg_cache, &cg_cache_entry[i], entry);
			return cg_cache_entry[i].cg;
		}
	}
	return NULL;
}

struct cg *asset_cg_decode(struct archive_data *file)
{
	if (!file || !file->name)
		return NULL;

	// check for cached CG
	uint64_t key = cg_name_hash(file->name);
	struct cg *cg = cg_cache_get(file->name, key);
	if (cg) {
		cg->ref++;
		return cg;
	}

	// decode CG
	cg = cg_load_arcdata(file);
	if (!cg)
		return NULL;

	// evict least recently used CG from cache
	struct cached_cg *cached;
	if (TAILQ_EMPTY(&cg_free_list)) {
		cached = TAILQ_LAST(&cg_cache, cg_cache_head);
		TAILQ_REMOVE(&cg_cache, cached, entry);
		cached->key = 0;
		free(cached->name);
		cached->name = NULL;
		cg_free(cached->cg);
		cached->cg = NULL;
	} else {
		cached = TAILQ_FIRST(&cg_free_list);
		TAILQ_REMOVE(&cg_free_list, cached, entry);
	}

	// add CG to cache
	cg->ref++;
	cached->key = key;
	cached->name = xstrdup(file->name);
	cached->cg = cg;
	TAILQ_INSERT_HEAD(&cg_cache, cached, entry);

	return cg;
}

struct cg *asset_cg_load(const char *name)
{
	struct archive_data *data = _asset_cg_load(name);
	if (!data)
		return NULL;
	struct cg *cg = asset_cg_decode(data);
	archive_data_release(data);
	return cg;
}

static struct archive_data *archive_get_audio(struct archive *ar, const char *name)
{
	if (!ar || !name)
		return NULL;
	struct archive_data *file = archive_get(ar, name);
	if (file)
		return file;
	const char *ext = file_extension(name);
	if (!ext)
		return NULL;
	const char *alt = NULL;
	if (!strcasecmp(ext, "wav"))
		alt = "ogg";
	else if (!strcasecmp(ext, "ogg"))
		alt = "wav";
	if (!alt)
		return NULL;
	char *alt_name = xstrdup(name);
	char *alt_ext = (char*)file_extension(alt_name);
	if (alt_ext && strlen(alt_ext) == 3) {
		memcpy(alt_ext, alt, 3);
		file = archive_get(ar, alt_name);
	}
	free(alt_name);
	return file;
}

struct archive_data *asset_bgm_load(const char *name)
{
	if (!arc[ASSET_BGM])
		return asset_fs_load(name);
	struct archive_data *file = archive_get_audio(arc[ASSET_BGM], name);
	if (!file)
		return asset_fs_load(name);
	free(asset_bgm_name);
	asset_bgm_name = xstrdup(name);
	return file;
}

struct archive_data *asset_effect_load(const char *name)
{
	if (asset_effect_is_bgm)
		return asset_bgm_load(name);
	if (!arc[ASSET_EFFECT])
		return asset_fs_load(name);
	struct archive_data *file = archive_get_audio(arc[ASSET_EFFECT], name);
	if (!file)
		return asset_fs_load(name);
	free(asset_effect_name);
	asset_effect_name = xstrdup(name);
	return file;
}

struct archive_data *asset_voice_load(const char *name)
{
	struct archive_data *file;
	if (arc[ASSET_VOICE] && (file = archive_get_audio(arc[ASSET_VOICE], name)))
		goto found;
	if (arc[ASSET_VOICE2] && (file = archive_get_audio(arc[ASSET_VOICE2], name)))
		goto found;
	if (arc[ASSET_VOICE3] && (file = archive_get_audio(arc[ASSET_VOICE3], name)))
		goto found;
	if (arc[ASSET_VOICE4] && (file = archive_get_audio(arc[ASSET_VOICE4], name)))
		goto found;
	return asset_fs_load(name);
found:
	free(asset_voice_name);
	asset_voice_name = xstrdup(name);
	return file;
}

struct archive_data *asset_voicesub_load(const char *name)
{
	if (!arc[ASSET_VOICESUB])
		return asset_fs_load(name);
	struct archive_data *file = archive_get_audio(arc[ASSET_VOICESUB], name);
	if (!file)
		return asset_fs_load(name);
	free(asset_voicesub_name);
	asset_voicesub_name = xstrdup(name);
	return file;
}

struct archive_data *asset_data_load(const char *name)
{
	struct archive_data *file = arc[ASSET_DATA] ? archive_get(arc[ASSET_DATA], name) : NULL;
	if (!file)
		file = asset_fs_load(name);
	if (!file)
		return NULL;
	free(asset_data_name);
	asset_data_name = xstrdup(name);
	return file;
}
