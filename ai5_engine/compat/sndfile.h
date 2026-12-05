/* Minimal drop-in libsndfile shim backed by WAV + libvorbisfile + dr_mp3. */
#ifndef AI5_COMPAT_SNDFILE_H
#define AI5_COMPAT_SNDFILE_H

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

typedef int64_t sf_count_t;
typedef struct SNDFILE_tag SNDFILE;

enum {
	SFM_READ  = 0x10,
	SFM_WRITE = 0x20,
	SFM_RDWR  = 0x30,
};

enum {
	SF_FALSE = 0,
	SF_TRUE  = 1,
};

enum {
	SF_ERR_NO_ERROR             = 0,
	SF_ERR_UNRECOGNISED_FORMAT  = 1,
	SF_ERR_SYSTEM               = 2,
	SF_ERR_MALFORMED_FILE       = 3,
	SF_ERR_UNSUPPORTED_ENCODING = 4,
};

enum {
	SFC_GET_INSTRUMENT = 0x10D0,
};

typedef struct {
	sf_count_t frames;
	int samplerate;
	int channels;
	int format;
	int sections;
	int seekable;
} SF_INFO;

typedef struct {
	int gain;
	char basenote, detune;
	char velocity_lo, velocity_hi;
	char key_lo, key_hi;
	int loop_count;
	struct {
		int mode;
		uint32_t start;
		uint32_t end;
		uint32_t count;
	} loops[16];
} SF_INSTRUMENT;

typedef sf_count_t (*sf_vio_get_filelen)(void *user_data);
typedef sf_count_t (*sf_vio_seek)(sf_count_t offset, int whence, void *user_data);
typedef sf_count_t (*sf_vio_read)(void *ptr, sf_count_t count, void *user_data);
typedef sf_count_t (*sf_vio_write)(const void *ptr, sf_count_t count, void *user_data);
typedef sf_count_t (*sf_vio_tell)(void *user_data);

typedef struct {
	sf_vio_get_filelen get_filelen;
	sf_vio_seek        seek;
	sf_vio_read        read;
	sf_vio_write       write;
	sf_vio_tell        tell;
} SF_VIRTUAL_IO;

SNDFILE *sf_open_virtual(SF_VIRTUAL_IO *sfvirtual, int mode, SF_INFO *sfinfo, void *user_data);
int sf_error(SNDFILE *sndfile);
const char *sf_strerror(SNDFILE *sndfile);
sf_count_t sf_seek(SNDFILE *sndfile, sf_count_t frames, int whence);
sf_count_t sf_readf_float(SNDFILE *sndfile, float *ptr, sf_count_t frames);
int sf_command(SNDFILE *sndfile, int command, void *data, int datasize);
int sf_close(SNDFILE *sndfile);

#ifdef __cplusplus
}
#endif

#endif /* AI5_COMPAT_SNDFILE_H */
