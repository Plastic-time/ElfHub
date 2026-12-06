#include "ai6_audio.h"
#include <SDL.h>
#include <vorbis/vorbisfile.h>
#include <stdatomic.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MIX_RATE 44100
#define AI6_AUDIO_MIX_CHUNK    8192u
#define AI6_AUDIO_MIN_RATE     4000
#define AI6_AUDIO_MAX_RATE     192000
#define AI6_AUDIO_MAX_CHANNELS 8
#define AI6_AUDIO_MAX_FRAMES   (44100u * 60u * 15u) /* 15 min cap */
#define AI6_AUDIO_MAX_PCM_BYTES (128u * 1024u * 1024u)

typedef struct {
    int16_t    *pcm;       /* interleaved stereo 44100 Hz */
    size_t      frames;    /* stereo frame count */
    size_t      pos;
    int         loop;
    _Atomic int playing;
    float       fade_vol;
    float       fade_step; /* per mixed frame */
} AudioChannel;

struct Ai6Audio {
    int headless;
    SDL_AudioDeviceID dev;
    Ai6Archive *music_arc;
    Ai6Archive *effect_arc;
    Ai6Archive *voice_arc;
    Ai6ZipOverlay *zip_overlay;
    AudioChannel bgm;
    AudioChannel se[AI6_SE_CHANNELS];
    AudioChannel voice;
    float bgm_vol;
    float se_vol;
    float voice_vol;
    int bgm_on;
    int se_on;
    int voice_on;
    float mix_buf[AI6_AUDIO_MIX_CHUNK * 2u];
};

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int resample_to_stereo_44100(const int16_t *src, size_t src_frames, int channels, int rate,
                                    int16_t **out_pcm, size_t *out_frames) {
    if (!src || src_frames == 0 || src_frames > AI6_AUDIO_MAX_FRAMES ||
        channels < 1 || channels > AI6_AUDIO_MAX_CHANNELS ||
        rate < AI6_AUDIO_MIN_RATE || rate > AI6_AUDIO_MAX_RATE) {
        return -1;
    }
    uint64_t dst_u64 = (rate == MIX_RATE)
        ? (uint64_t)src_frames
        : (((uint64_t)src_frames * (uint64_t)MIX_RATE + (uint64_t)(rate / 2)) / (uint64_t)rate);
    if (dst_u64 == 0 || dst_u64 > (uint64_t)AI6_AUDIO_MAX_FRAMES) return -1;
    size_t dst_frames = (size_t)dst_u64;

    int16_t *dst = (int16_t *)malloc(dst_frames * 2u * sizeof(int16_t));
    if (!dst) return -1;

    if (rate == MIX_RATE && channels == 2) {
        memcpy(dst, src, dst_frames * 2u * sizeof(int16_t));
    } else {
        double ratio = (double)rate / (double)MIX_RATE;
        for (size_t i = 0; i < dst_frames; i++) {
            double sp = (double)i * ratio;
            size_t idx = (size_t)sp;
            if (idx >= src_frames) idx = src_frames - 1u;
            int16_t l, r;
            if (channels == 1) {
                l = r = src[idx];
            } else {
                l = src[idx * (size_t)channels];
                r = src[idx * (size_t)channels + 1u];
            }
            dst[i * 2u]      = l;
            dst[i * 2u + 1u] = r;
        }
    }
    *out_pcm = dst;
    *out_frames = dst_frames;
    return 0;
}

static int decode_wav(const uint8_t *data, size_t size, int16_t **out_pcm, size_t *out_frames) {
    if (!data || size < 44 || memcmp(data, "RIFF", 4) != 0 || memcmp(data + 8, "WAVE", 4) != 0) return -1;
    int fmt = 0, ch = 0, rate = 0, bps = 0;
    const uint8_t *pcm_data = NULL;
    size_t pcm_bytes = 0;
    size_t p = 12;
    while (p <= size && size - p >= 8u) {
        uint32_t csz = le32(data + p + 4);
        size_t avail = size - (p + 8u);
        size_t chunk_len = ((size_t)csz > avail) ? avail : (size_t)csz;
        if (memcmp(data + p, "fmt ", 4) == 0 && chunk_len >= 16u) {
            fmt  = (int)le16(data + p + 8);
            ch   = (int)le16(data + p + 10);
            rate = (int)le32(data + p + 12);
            bps  = (int)le16(data + p + 22);
        } else if (memcmp(data + p, "data", 4) == 0) {
            pcm_data = data + p + 8;
            pcm_bytes = chunk_len;
        }
        size_t step = 8u + chunk_len + (chunk_len & 1u);
        if (step > size - p) break;
        p += step;
    }
    if (fmt != 1 || !pcm_data || pcm_bytes == 0 || pcm_bytes > AI6_AUDIO_MAX_PCM_BYTES ||
        ch < 1 || ch > AI6_AUDIO_MAX_CHANNELS ||
        rate < AI6_AUDIO_MIN_RATE || rate > AI6_AUDIO_MAX_RATE) {
        return -1;
    }
    if (bps == 16) {
        size_t frames = pcm_bytes / (size_t)(ch * 2);
        if (frames == 0 || frames > AI6_AUDIO_MAX_FRAMES) return -1;
        if (((uintptr_t)pcm_data & 1u) != 0) {
            size_t copy_bytes = frames * (size_t)ch * 2u;
            int16_t *aligned = (int16_t *)malloc(copy_bytes);
            if (!aligned) return -1;
            memcpy(aligned, pcm_data, copy_bytes);
            int rc = resample_to_stereo_44100(aligned, frames, ch, rate, out_pcm, out_frames);
            free(aligned);
            return rc;
        }
        return resample_to_stereo_44100((const int16_t *)pcm_data, frames, ch, rate, out_pcm, out_frames);
    } else if (bps == 8) {
        size_t frames = pcm_bytes / (size_t)ch;
        if (frames == 0 || frames > AI6_AUDIO_MAX_FRAMES) return -1;
        size_t samples = frames * (size_t)ch;
        int16_t *tmp = (int16_t *)malloc(samples * sizeof(int16_t));
        if (!tmp) return -1;
        for (size_t i = 0; i < samples; i++) tmp[i] = (int16_t)(((int)pcm_data[i] - 128) << 8);
        int rc = resample_to_stereo_44100(tmp, frames, ch, rate, out_pcm, out_frames);
        free(tmp);
        return rc;
    }
    return -1;
}

typedef struct { const uint8_t *buf; size_t size; size_t pos; } MemOgg;

static size_t ogg_read(void *ptr, size_t sz, size_t nm, void *ds) {
    MemOgg *m = (MemOgg *)ds;
    if (sz == 0 || nm == 0 || m->pos >= m->size) return 0;
    size_t want = sz * nm;
    size_t avail = m->size - m->pos;
    if (want > avail) want = avail;
    memcpy(ptr, m->buf + m->pos, want);
    m->pos += want;
    return want / sz;
}
static int ogg_seek(void *ds, ogg_int64_t off, int whence) {
    MemOgg *m = (MemOgg *)ds;
    int64_t base = (whence == SEEK_SET) ? 0 : (whence == SEEK_CUR) ? (int64_t)m->pos : (int64_t)m->size;
    int64_t np = base + off;
    if (np < 0 || (uint64_t)np > (uint64_t)m->size) return -1;
    m->pos = (size_t)np;
    return 0;
}
static long ogg_tell(void *ds) { return (long)((MemOgg *)ds)->pos; }

static int decode_ogg(const uint8_t *data, size_t size, int16_t **out_pcm, size_t *out_frames) {
    if (!data || size < 16) return -1;
    MemOgg mem = { data, size, 0 };
    ov_callbacks cbs = { ogg_read, ogg_seek, NULL, ogg_tell };
    OggVorbis_File vf;
    if (ov_open_callbacks(&mem, &vf, NULL, 0, cbs) != 0) return -1;
    vorbis_info *vi = ov_info(&vf, -1);
    if (!vi || vi->channels < 1 || vi->channels > AI6_AUDIO_MAX_CHANNELS ||
        vi->rate < AI6_AUDIO_MIN_RATE || vi->rate > AI6_AUDIO_MAX_RATE) {
        ov_clear(&vf);
        return -1;
    }
    int ch = vi->channels;
    int rate = (int)vi->rate;
    size_t max_samples = (size_t)AI6_AUDIO_MAX_FRAMES * (size_t)ch;

    ogg_int64_t total = ov_pcm_total(&vf, -1);
    size_t cap = 65536u;
    if (total > 0 && (uint64_t)total <= (uint64_t)AI6_AUDIO_MAX_FRAMES) {
        cap = (size_t)total * (size_t)ch;
        if (cap < 4096u) cap = 4096u;
    }
    int16_t *pcm = (int16_t *)malloc(cap * sizeof(int16_t));
    if (!pcm) { ov_clear(&vf); return -1; }

    size_t got_samples = 0;
    int section = 0;
    int holes = 0;
    char tmp[8192];
    for (;;) {
        long n = ov_read(&vf, tmp, sizeof(tmp), 0, 2, 1, &section);
        if (n == OV_HOLE) {
            if (++holes > 64) break;
            continue;
        }
        if (n <= 0) break;
        size_t s = (size_t)n / 2u;
        if (s > max_samples - got_samples) {
            s = max_samples - got_samples;
        }
        if (s == 0) break;
        if (got_samples + s > cap) {
            size_t new_cap = (got_samples + s) * 2u;
            if (new_cap < got_samples + s || new_cap > max_samples) new_cap = max_samples;
            int16_t *np = (int16_t *)realloc(pcm, new_cap * sizeof(int16_t));
            if (!np) { free(pcm); ov_clear(&vf); return -1; }
            pcm = np;
            cap = new_cap;
        }
        memcpy(pcm + got_samples, tmp, s * 2u);
        got_samples += s;
        if (got_samples >= max_samples) break;
    }
    ov_clear(&vf);
    if (got_samples < (size_t)ch) { free(pcm); return -1; }
    int rc = resample_to_stereo_44100(pcm, got_samples / (size_t)ch, ch, rate, out_pcm, out_frames);
    free(pcm);
    return rc;
}

static void mix_channel(AudioChannel *ch, float gain, float *accum, size_t frames) {
    if (!atomic_load(&ch->playing) || !ch->pcm || ch->frames == 0) return;
    for (size_t i = 0; i < frames; i++) {
        if (ch->fade_step != 0.0f) {
            ch->fade_vol += ch->fade_step;
            if (ch->fade_vol <= 0.0f) {
                ch->fade_vol = 0.0f;
                ch->fade_step = 0.0f;
                atomic_store(&ch->playing, 0);
                break;
            }
        }
        if (ch->pos >= ch->frames) {
            if (ch->loop) ch->pos = 0;
            else { atomic_store(&ch->playing, 0); break; }
        }
        float g = gain * ch->fade_vol;
        accum[i * 2u]      += (float)ch->pcm[ch->pos * 2u]      * g;
        accum[i * 2u + 1u] += (float)ch->pcm[ch->pos * 2u + 1u] * g;
        ch->pos++;
    }
}

static void audio_callback(void *userdata, Uint8 *stream, int len) {
    Ai6Audio *a = (Ai6Audio *)userdata;
    if (!a || !stream || len <= 0) return;
    int16_t *out = (int16_t *)stream;
    size_t total_frames = (size_t)len / 4u;
    size_t done = 0;

    while (done < total_frames) {
        size_t chunk = total_frames - done;
        if (chunk > AI6_AUDIO_MIX_CHUNK) chunk = AI6_AUDIO_MIX_CHUNK;
        float *accum = a->mix_buf;
        memset(accum, 0, chunk * 2u * sizeof(float));

        if (a->bgm_on) mix_channel(&a->bgm, a->bgm_vol, accum, chunk);
        if (a->se_on) {
            for (int i = 0; i < AI6_SE_CHANNELS; i++) mix_channel(&a->se[i], a->se_vol, accum, chunk);
        }
        if (a->voice_on) mix_channel(&a->voice, a->voice_vol, accum, chunk);

        int16_t *dst = out + done * 2u;
        for (size_t i = 0; i < chunk * 2u; i++) {
            float v = accum[i];
            if (v > 32767.0f) v = 32767.0f;
            else if (v < -32768.0f) v = -32768.0f;
            dst[i] = (int16_t)v;
        }
        done += chunk;
    }
}

static void lock_audio(Ai6Audio *a) { if (a->dev) SDL_LockAudioDevice(a->dev); }
static void unlock_audio(Ai6Audio *a) { if (a->dev) SDL_UnlockAudioDevice(a->dev); }

static void chan_set(Ai6Audio *a, AudioChannel *ch, int16_t *pcm, size_t frames, int loop) {
    if (a->dev == 0) {
        free(pcm);
        free(ch->pcm);
        ch->pcm = NULL;
        ch->frames = 0;
        ch->pos = 0;
        ch->loop = 0;
        atomic_store(&ch->playing, 0);
        return;
    }
    lock_audio(a);
    int16_t *old = ch->pcm;
    ch->pcm = pcm;
    ch->frames = frames;
    ch->pos = 0;
    ch->loop = loop;
    atomic_store(&ch->playing, (pcm && frames > 0) ? 1 : 0);
    ch->fade_vol = 1.0f;
    ch->fade_step = 0.0f;
    unlock_audio(a);
    /* Free outside audio mutex so real-time callback thread is never blocked on munmap/free */
    free(old);
}

static void chan_stop(Ai6Audio *a, AudioChannel *ch) {
    int16_t *old = NULL;
    lock_audio(a);
    atomic_store(&ch->playing, 0);
    ch->fade_step = 0.0f;
    old = ch->pcm;
    ch->pcm = NULL;
    ch->frames = 0;
    ch->pos = 0;
    ch->loop = 0;
    unlock_audio(a);
    free(old);
}

void ai6_audio_reap_stopped(Ai6Audio *a) {
    if (!a) return;
    int16_t *to_free[AI6_SE_CHANNELS + 2];
    int n = 0;
    lock_audio(a);
    if (!atomic_load(&a->bgm.playing) && a->bgm.pcm) {
        to_free[n++] = a->bgm.pcm;
        a->bgm.pcm = NULL;
        a->bgm.frames = 0;
        a->bgm.pos = 0;
    }
    for (int i = 0; i < AI6_SE_CHANNELS; i++) {
        if (!atomic_load(&a->se[i].playing) && a->se[i].pcm) {
            to_free[n++] = a->se[i].pcm;
            a->se[i].pcm = NULL;
            a->se[i].frames = 0;
            a->se[i].pos = 0;
        }
    }
    if (!atomic_load(&a->voice.playing) && a->voice.pcm) {
        to_free[n++] = a->voice.pcm;
        a->voice.pcm = NULL;
        a->voice.frames = 0;
        a->voice.pos = 0;
    }
    unlock_audio(a);
    for (int i = 0; i < n; i++) free(to_free[i]);
}

static void chan_fade(Ai6Audio *a, AudioChannel *ch, int frames_60hz) {
    if (frames_60hz <= 0) { chan_stop(a, ch); return; }
    float dur_samples = ((float)frames_60hz / 60.0f) * (float)MIX_RATE;
    lock_audio(a);
    if (atomic_load(&ch->playing)) ch->fade_step = -ch->fade_vol / (dur_samples > 1.0f ? dur_samples : 1.0f);
    unlock_audio(a);
}

Ai6Audio *ai6_audio_create(int headless) {
    Ai6Audio *a = (Ai6Audio *)calloc(1, sizeof(Ai6Audio));
    if (!a) return NULL;
    a->headless = headless;
    a->bgm_vol = 0.85f;
    a->se_vol = 0.90f;
    a->voice_vol = 0.95f;
    a->bgm_on = a->se_on = a->voice_on = 1;

    if (!headless && SDL_WasInit(SDL_INIT_AUDIO)) {
        SDL_AudioSpec want, have;
        SDL_zero(want);
        want.freq = MIX_RATE;
        want.format = AUDIO_S16SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = audio_callback;
        want.userdata = a;
        a->dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
        if (a->dev) SDL_PauseAudioDevice(a->dev, 0);
    }
    return a;
}

void ai6_audio_destroy(Ai6Audio *a) {
    if (!a) return;
    if (a->dev) SDL_CloseAudioDevice(a->dev);
    free(a->bgm.pcm);
    for (int i = 0; i < AI6_SE_CHANNELS; i++) free(a->se[i].pcm);
    free(a->voice.pcm);
    free(a);
}

void ai6_audio_set_archives(Ai6Audio *a, Ai6Archive *music, Ai6Archive *effect, Ai6Archive *voice) {
    if (!a) return;
    a->music_arc = music;
    a->effect_arc = effect;
    a->voice_arc = voice;
}

void ai6_audio_set_zip_overlay(Ai6Audio *a, Ai6ZipOverlay *zip) {
    if (!a) return;
    a->zip_overlay = zip;
}

void ai6_audio_set_volumes(Ai6Audio *a, int bgm_vol, int se_vol, int voice_vol) {
    if (!a) return;
    lock_audio(a);
    a->bgm_vol   = (bgm_vol < 0 ? 0 : bgm_vol > 127 ? 127 : bgm_vol) / 127.0f;
    a->se_vol    = (se_vol < 0 ? 0 : se_vol > 127 ? 127 : se_vol) / 127.0f;
    a->voice_vol = (voice_vol < 0 ? 0 : voice_vol > 127 ? 127 : voice_vol) / 127.0f;
    unlock_audio(a);
}

void ai6_audio_set_enables(Ai6Audio *a, int bgm_on, int se_on, int voice_on) {
    if (!a) return;
    lock_audio(a);
    a->bgm_on = bgm_on ? 1 : 0;
    a->se_on = se_on ? 1 : 0;
    a->voice_on = voice_on ? 1 : 0;
    unlock_audio(a);
}

static int read_audio_with_fallback(Ai6Archive *arc, Ai6ZipOverlay *zip, const char *name,
                                    uint8_t **raw, size_t *sz) {
    if (ai6_arc_read_name(arc, zip, name, raw, sz) == 0) return 0;

    /* Try .ogg / .wav extension fallback */
    const char *dot = strrchr(name, '.');
    const char *slash = strrchr(name, '/');
    const char *bslash = strrchr(name, '\\');
    if (dot && ((slash && dot < slash) || (bslash && dot < bslash))) dot = NULL;

    size_t stem_len = dot ? (size_t)(dot - name) : strlen(name);
    char alt[256];
    if (stem_len > sizeof(alt) - 5u) stem_len = sizeof(alt) - 5u;
    memcpy(alt, name, stem_len);

    memcpy(alt + stem_len, ".ogg", 5u);
    if (ai6_arc_read_name(arc, zip, alt, raw, sz) == 0) return 0;

    memcpy(alt + stem_len, ".wav", 5u);
    if (ai6_arc_read_name(arc, zip, alt, raw, sz) == 0) return 0;

    return -1;
}

static int play_from_arc(Ai6Audio *a, Ai6Archive *arc, AudioChannel *ch, const char *name, int loop) {
    if (!a || !arc || !name || !name[0]) return -1;
    if (a->dev == 0) {
        chan_set(a, ch, NULL, 0, 0);
        return 0;
    }
    /* Release old channel PCM before loading/decoding large WAV/OGG to prevent 2-3x RAM spikes */
    chan_stop(a, ch);
    uint8_t *raw = NULL;
    size_t sz = 0;
    if (read_audio_with_fallback(arc, a->zip_overlay, name, &raw, &sz) != 0) return -1;
    int16_t *pcm = NULL;
    size_t frames = 0;
    int rc = -1;
    if (sz >= 4 && memcmp(raw, "RIFF", 4) == 0) rc = decode_wav(raw, sz, &pcm, &frames);
    else if (sz >= 4 && memcmp(raw, "OggS", 4) == 0) rc = decode_ogg(raw, sz, &pcm, &frames);
    free(raw);
    if (rc != 0) return -1;
    chan_set(a, ch, pcm, frames, loop);
    return 0;
}

int  ai6_audio_bgm_play(Ai6Audio *a, const char *name, int loop) {
    return a ? play_from_arc(a, a->music_arc, &a->bgm, name, loop) : -1;
}
void ai6_audio_bgm_stop(Ai6Audio *a) { if (a) chan_stop(a, &a->bgm); }
void ai6_audio_bgm_fade(Ai6Audio *a, int frames) { if (a) chan_fade(a, &a->bgm, frames); }
int  ai6_audio_bgm_playing(Ai6Audio *a) { return a ? atomic_load(&a->bgm.playing) : 0; }

int  ai6_audio_se_play(Ai6Audio *a, int ch, const char *name, int loop) {
    if (!a || ch < 0 || ch >= AI6_SE_CHANNELS) return -1;
    return play_from_arc(a, a->effect_arc, &a->se[ch], name, loop);
}
void ai6_audio_se_stop(Ai6Audio *a, int ch) {
    if (a && ch >= 0 && ch < AI6_SE_CHANNELS) chan_stop(a, &a->se[ch]);
}
void ai6_audio_se_fade(Ai6Audio *a, int ch, int frames) {
    if (a && ch >= 0 && ch < AI6_SE_CHANNELS) chan_fade(a, &a->se[ch], frames);
}
int  ai6_audio_se_playing(Ai6Audio *a, int ch) {
    return (a && ch >= 0 && ch < AI6_SE_CHANNELS) ? atomic_load(&a->se[ch].playing) : 0;
}

int  ai6_audio_voice_play(Ai6Audio *a, const char *name) {
    if (!a || !a->voice_arc || !name || !name[0]) return -1;
    return play_from_arc(a, a->voice_arc, &a->voice, name, 0);
}
void ai6_audio_voice_stop(Ai6Audio *a) { if (a) chan_stop(a, &a->voice); }
int  ai6_audio_voice_playing(Ai6Audio *a) { return a ? atomic_load(&a->voice.playing) : 0; }

void ai6_audio_pause_all(Ai6Audio *a, int paused) {
    if (a && a->dev) SDL_PauseAudioDevice(a->dev, paused ? 1 : 0);
}
