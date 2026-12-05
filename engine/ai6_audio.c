#include "ai6_audio.h"
#include <SDL.h>
#include <vorbis/vorbisfile.h>
#include <stdlib.h>
#include <string.h>
#include <stdio.h>

#define MIX_RATE 44100

typedef struct {
    int16_t *pcm;       /* interleaved stereo 44100 Hz */
    size_t   frames;    /* stereo frame count */
    size_t   pos;
    int      loop;
    int      playing;
    float    fade_vol;
    float    fade_step; /* per mixed frame */
} AudioChannel;

struct Ai6Audio {
    int headless;
    SDL_AudioDeviceID dev;
    Ai6Archive *music_arc;
    Ai6Archive *effect_arc;
    Ai6Archive *voice_arc;
    AudioChannel bgm;
    AudioChannel se[AI6_SE_CHANNELS];
    AudioChannel voice;
    float bgm_vol;
    float se_vol;
    float voice_vol;
    int bgm_on;
    int se_on;
    int voice_on;
};

static uint16_t le16(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int resample_to_stereo_44100(const int16_t *src, size_t src_frames, int channels, int rate,
                                    int16_t **out_pcm, size_t *out_frames) {
    if (!src || src_frames == 0 || channels <= 0 || rate <= 0) return -1;
    size_t dst_frames = (rate == MIX_RATE)
        ? src_frames
        : (size_t)(((uint64_t)src_frames * (uint64_t)MIX_RATE + (uint64_t)(rate / 2)) / (uint64_t)rate);
    if (dst_frames == 0) return -1;
    int16_t *dst = (int16_t *)malloc(dst_frames * 2u * sizeof(int16_t));
    if (!dst) return -1;

    if (rate == MIX_RATE && channels == 2) {
        memcpy(dst, src, dst_frames * 2u * sizeof(int16_t));
    } else {
        double ratio = (double)rate / (double)MIX_RATE;
        for (size_t i = 0; i < dst_frames; i++) {
            double sp = i * ratio;
            size_t idx = (size_t)sp;
            if (idx >= src_frames) idx = src_frames - 1;
            int16_t l, r;
            if (channels == 1) {
                l = r = src[idx];
            } else {
                l = src[idx * (size_t)channels];
                r = src[idx * (size_t)channels + 1];
            }
            dst[i * 2]     = l;
            dst[i * 2 + 1] = r;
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
    while (p + 8 <= size) {
        uint32_t csz = le32(data + p + 4);
        if (p + 8 + csz > size) csz = (uint32_t)(size - (p + 8));
        if (memcmp(data + p, "fmt ", 4) == 0 && csz >= 16) {
            fmt  = le16(data + p + 8);
            ch   = le16(data + p + 10);
            rate = (int)le32(data + p + 12);
            bps  = le16(data + p + 22);
        } else if (memcmp(data + p, "data", 4) == 0) {
            pcm_data = data + p + 8;
            pcm_bytes = csz;
        }
        p += 8u + csz + (csz & 1u);
    }
    if (fmt != 1 || !pcm_data || pcm_bytes == 0 || ch <= 0 || rate <= 0) return -1;
    if (bps == 16) {
        size_t frames = pcm_bytes / (size_t)(ch * 2);
        return resample_to_stereo_44100((const int16_t *)pcm_data, frames, ch, rate, out_pcm, out_frames);
    } else if (bps == 8) {
        size_t samples = pcm_bytes;
        int16_t *tmp = (int16_t *)malloc(samples * sizeof(int16_t));
        if (!tmp) return -1;
        for (size_t i = 0; i < samples; i++) tmp[i] = (int16_t)(((int)pcm_data[i] - 128) << 8);
        int rc = resample_to_stereo_44100(tmp, samples / (size_t)ch, ch, rate, out_pcm, out_frames);
        free(tmp);
        return rc;
    }
    return -1;
}

typedef struct { const uint8_t *buf; size_t size; size_t pos; } MemOgg;

static size_t ogg_read(void *ptr, size_t sz, size_t nm, void *ds) {
    MemOgg *m = (MemOgg *)ds;
    size_t want = sz * nm;
    if (m->pos >= m->size) return 0;
    size_t avail = m->size - m->pos;
    if (want > avail) want = avail;
    memcpy(ptr, m->buf + m->pos, want);
    m->pos += want;
    return want / (sz ? sz : 1);
}
static int ogg_seek(void *ds, ogg_int64_t off, int whence) {
    MemOgg *m = (MemOgg *)ds;
    int64_t np = (whence == SEEK_SET) ? off : (whence == SEEK_CUR) ? (int64_t)m->pos + off : (int64_t)m->size + off;
    if (np < 0 || (size_t)np > m->size) return -1;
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
    if (!vi || vi->channels <= 0 || vi->rate <= 0) { ov_clear(&vf); return -1; }
    int ch = vi->channels;
    int rate = (int)vi->rate;
    ogg_int64_t total = ov_pcm_total(&vf, -1);
    size_t cap = (total > 0) ? (size_t)total * (size_t)ch : 65536u;
    int16_t *pcm = (int16_t *)malloc(cap * sizeof(int16_t));
    if (!pcm) { ov_clear(&vf); return -1; }

    size_t got_samples = 0;
    int section = 0;
    char tmp[8192];
    for (;;) {
        long n = ov_read(&vf, tmp, sizeof(tmp), 0, 2, 1, &section);
        if (n <= 0) break;
        size_t s = (size_t)n / 2u;
        if (got_samples + s > cap) {
            cap = (got_samples + s) * 2u;
            int16_t *np = (int16_t *)realloc(pcm, cap * sizeof(int16_t));
            if (!np) { free(pcm); ov_clear(&vf); return -1; }
            pcm = np;
        }
        memcpy(pcm + got_samples, tmp, (size_t)n);
        got_samples += s;
    }
    ov_clear(&vf);
    int rc = resample_to_stereo_44100(pcm, got_samples / (size_t)ch, ch, rate, out_pcm, out_frames);
    free(pcm);
    return rc;
}

static void mix_channel(AudioChannel *ch, float gain, float *accum, size_t frames) {
    if (!ch->playing || !ch->pcm || ch->frames == 0) return;
    for (size_t i = 0; i < frames; i++) {
        if (ch->fade_step != 0.0f) {
            ch->fade_vol += ch->fade_step;
            if (ch->fade_vol <= 0.0f) {
                ch->fade_vol = 0.0f;
                ch->fade_step = 0.0f;
                ch->playing = 0;
                break;
            }
        }
        if (ch->pos >= ch->frames) {
            if (ch->loop) ch->pos = 0;
            else { ch->playing = 0; break; }
        }
        float g = gain * ch->fade_vol;
        accum[i * 2]     += (float)ch->pcm[ch->pos * 2]     * g;
        accum[i * 2 + 1] += (float)ch->pcm[ch->pos * 2 + 1] * g;
        ch->pos++;
    }
}

static void audio_callback(void *userdata, Uint8 *stream, int len) {
    Ai6Audio *a = (Ai6Audio *)userdata;
    int16_t *out = (int16_t *)stream;
    size_t frames = (size_t)len / 4u;
    float stack_buf[4096];
    float *accum = (frames * 2u <= 4096u) ? stack_buf : (float *)calloc(frames * 2u, sizeof(float));
    if (!accum) { memset(stream, 0, (size_t)len); return; }
    if (accum == stack_buf) memset(accum, 0, frames * 2u * sizeof(float));

    if (a->bgm_on) mix_channel(&a->bgm, a->bgm_vol, accum, frames);
    if (a->se_on) {
        for (int i = 0; i < AI6_SE_CHANNELS; i++) mix_channel(&a->se[i], a->se_vol, accum, frames);
    }
    if (a->voice_on) mix_channel(&a->voice, a->voice_vol, accum, frames);

    for (size_t i = 0; i < frames * 2u; i++) {
        float v = accum[i];
        if (v > 32767.0f) v = 32767.0f;
        else if (v < -32768.0f) v = -32768.0f;
        out[i] = (int16_t)v;
    }
    if (accum != stack_buf) free(accum);
}

static void lock_audio(Ai6Audio *a) { if (a->dev) SDL_LockAudioDevice(a->dev); }
static void unlock_audio(Ai6Audio *a) { if (a->dev) SDL_UnlockAudioDevice(a->dev); }

static void chan_set(Ai6Audio *a, AudioChannel *ch, int16_t *pcm, size_t frames, int loop) {
    lock_audio(a);
    free(ch->pcm);
    ch->pcm = pcm;
    ch->frames = frames;
    ch->pos = 0;
    ch->loop = loop;
    ch->playing = (a->dev != 0 && pcm && frames > 0) ? 1 : 0;
    ch->fade_vol = 1.0f;
    ch->fade_step = 0.0f;
    unlock_audio(a);
}

static void chan_stop(Ai6Audio *a, AudioChannel *ch) {
    lock_audio(a);
    ch->playing = 0;
    ch->fade_step = 0.0f;
    unlock_audio(a);
}

static void chan_fade(Ai6Audio *a, AudioChannel *ch, int frames_60hz) {
    if (frames_60hz <= 0) { chan_stop(a, ch); return; }
    float dur_samples = ((float)frames_60hz / 60.0f) * (float)MIX_RATE;
    lock_audio(a);
    if (ch->playing) ch->fade_step = -ch->fade_vol / (dur_samples > 1.0f ? dur_samples : 1.0f);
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

    if (!headless) {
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

static int play_from_arc(Ai6Audio *a, Ai6Archive *arc, AudioChannel *ch, const char *name, int loop) {
    if (!a || !arc || !name || !name[0]) return -1;
    uint8_t *raw = NULL;
    size_t sz = 0;
    if (ai6_arc_read_name(arc, NULL, name, &raw, &sz) != 0) return -1;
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
    return play_from_arc(a, a->music_arc, &a->bgm, name, loop);
}
void ai6_audio_bgm_stop(Ai6Audio *a) { if (a) chan_stop(a, &a->bgm); }
void ai6_audio_bgm_fade(Ai6Audio *a, int frames) { if (a) chan_fade(a, &a->bgm, frames); }
int  ai6_audio_bgm_playing(Ai6Audio *a) { return a ? a->bgm.playing : 0; }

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
    return (a && ch >= 0 && ch < AI6_SE_CHANNELS) ? a->se[ch].playing : 0;
}

int  ai6_audio_voice_play(Ai6Audio *a, const char *name) {
    if (!a || !a->voice_arc || !name || !name[0]) return -1;
    char buf[160];
    if (!strchr(name, '.')) {
        snprintf(buf, sizeof(buf), "%s.ogg", name);
        name = buf;
    }
    return play_from_arc(a, a->voice_arc, &a->voice, name, 0);
}
void ai6_audio_voice_stop(Ai6Audio *a) { if (a) chan_stop(a, &a->voice); }
int  ai6_audio_voice_playing(Ai6Audio *a) { return a ? a->voice.playing : 0; }

void ai6_audio_pause_all(Ai6Audio *a, int paused) {
    if (a && a->dev) SDL_PauseAudioDevice(a->dev, paused ? 1 : 0);
}
