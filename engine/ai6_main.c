#include "ai6_runtime.h"
#include <SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#ifdef __ANDROID__
#include <jni.h>
#include <android/log.h>
#define ALOGI(...) __android_log_print(ANDROID_LOG_INFO, "ElfHub-AI6", __VA_ARGS__)
#define ALOGE(...) __android_log_print(ANDROID_LOG_ERROR, "ElfHub-AI6", __VA_ARGS__)
#else
#define ALOGI(...) do { fprintf(stderr, "[AI6] " __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#define ALOGE(...) do { fprintf(stderr, "[AI6 ERR] " __VA_ARGS__); fprintf(stderr, "\n"); } while (0)
#endif

/* Thread-safe command queue from Android Java UI thread -> SDL engine loop */
typedef enum {
    CMD_NONE = 0,
    CMD_TOGGLE_SKIP,
    CMD_TOGGLE_AUTO,
    CMD_OPEN_BACKLOG,
    CMD_OPEN_SAVE,
    CMD_OPEN_LOAD,
    CMD_OPEN_CONFIG,
    CMD_QUICK_SAVE,
    CMD_QUICK_LOAD,
    CMD_SET_SPEED,
    CMD_RETURN_TITLE,
    CMD_SCREENSHOT,
    CMD_SEND_KEY,
    CMD_QUIT
} EngineCmdType;

typedef struct {
    EngineCmdType type;
    int arg0;
    int arg1;
    char path[512];
} EngineCmd;

static SDL_mutex *g_cmd_mtx = NULL;
static EngineCmd  g_cmds[64];
static int        g_cmd_head = 0;
static int        g_cmd_tail = 0;
static volatile int g_quit_requested = 0;

static void push_cmd(const EngineCmd *c) {
    if (!g_cmd_mtx) return;
    SDL_LockMutex(g_cmd_mtx);
    int next = (g_cmd_head + 1) % 64;
    if (next != g_cmd_tail) {
        g_cmds[g_cmd_head] = *c;
        g_cmd_head = next;
    }
    SDL_UnlockMutex(g_cmd_mtx);
}

static void drain_cmds(Ai6Runtime *rt) {
    if (!g_cmd_mtx) return;
    SDL_LockMutex(g_cmd_mtx);
    while (g_cmd_tail != g_cmd_head) {
        EngineCmd c = g_cmds[g_cmd_tail];
        g_cmd_tail = (g_cmd_tail + 1) % 64;
        SDL_UnlockMutex(g_cmd_mtx);
        switch (c.type) {
        case CMD_TOGGLE_SKIP:  ai6_runtime_toggle_skip(rt); break;
        case CMD_TOGGLE_AUTO:  ai6_runtime_toggle_auto(rt); break;
        case CMD_OPEN_BACKLOG: ai6_runtime_open_backlog(rt); break;
        case CMD_OPEN_SAVE:    ai6_runtime_open_save(rt, 1); break;
        case CMD_OPEN_LOAD:    ai6_runtime_open_save(rt, 0); break;
        case CMD_OPEN_CONFIG:  ai6_runtime_open_config(rt); break;
        case CMD_QUICK_SAVE:   ai6_runtime_quick_save(rt); break;
        case CMD_QUICK_LOAD:   ai6_runtime_quick_load(rt); break;
        case CMD_SET_SPEED:    ai6_runtime_set_speed(rt, c.arg0); break;
        case CMD_RETURN_TITLE: ai6_runtime_return_title(rt); break;
        case CMD_SCREENSHOT:   ai6_runtime_save_bmp(rt, c.path); break;
        case CMD_SEND_KEY:     ai6_runtime_key(rt, c.arg0, c.arg1); break;
        case CMD_QUIT:         rt->mode = AI6_MODE_QUIT; g_quit_requested = 1; break;
        default: break;
        }
        SDL_LockMutex(g_cmd_mtx);
    }
    SDL_UnlockMutex(g_cmd_mtx);
}

#ifdef __ANDROID__
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6ToggleSkip(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_TOGGLE_SKIP, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6ToggleAuto(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_TOGGLE_AUTO, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6OpenBacklog(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_OPEN_BACKLOG, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6OpenSave(JNIEnv *e, jclass c, jboolean isSave) {
    (void)e; (void)c; EngineCmd cmd = { isSave ? CMD_OPEN_SAVE : CMD_OPEN_LOAD, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6OpenConfig(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_OPEN_CONFIG, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6QuickSave(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_QUICK_SAVE, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6QuickLoad(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_QUICK_LOAD, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6SetSpeed(JNIEnv *e, jclass c, jint mult) {
    (void)e; (void)c; EngineCmd cmd = { CMD_SET_SPEED, (int)mult, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6ReturnTitle(JNIEnv *e, jclass c) {
    (void)e; (void)c; EngineCmd cmd = { CMD_RETURN_TITLE, 0, 0, "" }; push_cmd(&cmd);
}
JNIEXPORT jint JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6SaveScreenshot(JNIEnv *env, jclass c, jstring jpath) {
    (void)c;
    if (!jpath) return -1;
    const char *s = (*env)->GetStringUTFChars(env, jpath, NULL);
    EngineCmd cmd = { CMD_SCREENSHOT, 0, 0, "" };
    if (s) { snprintf(cmd.path, sizeof(cmd.path), "%s", s); (*env)->ReleaseStringUTFChars(env, jpath, s); }
    push_cmd(&cmd);
    return 0;
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6SendKey(JNIEnv *e, jclass c, jint key, jboolean down) {
    (void)e; (void)c; EngineCmd cmd = { CMD_SEND_KEY, (int)key, down ? 1 : 0, "" }; push_cmd(&cmd);
}
JNIEXPORT void JNICALL Java_io_github_elfhub_ElfEngineBridge_nativeAi6Quit(JNIEnv *e, jclass c) {
    (void)e; (void)c; g_quit_requested = 1; EngineCmd cmd = { CMD_QUIT, 0, 0, "" }; push_cmd(&cmd);
}
#endif

static void compute_viewport(int win_w, int win_h, SDL_Rect *dst) {
    if (win_w <= 0 || win_h <= 0) { dst->x = 0; dst->y = 0; dst->w = AI6_SCREEN_W; dst->h = AI6_SCREEN_H; return; }
    float sx = (float)win_w / (float)AI6_SCREEN_W;
    float sy = (float)win_h / (float)AI6_SCREEN_H;
    float sc = sx < sy ? sx : sy;
    dst->w = (int)((float)AI6_SCREEN_W * sc + 0.5f);
    dst->h = (int)((float)AI6_SCREEN_H * sc + 0.5f);
    dst->x = (win_w - dst->w) / 2;
    dst->y = (win_h - dst->h) / 2;
}

static void map_to_logical(int px, int py, const SDL_Rect *vp, int *lx, int *ly) {
    if (vp->w <= 0 || vp->h <= 0) { *lx = px; *ly = py; return; }
    *lx = ((px - vp->x) * AI6_SCREEN_W) / vp->w;
    *ly = ((py - vp->y) * AI6_SCREEN_H) / vp->h;
    if (*lx < 0) *lx = 0; else if (*lx >= AI6_SCREEN_W) *lx = AI6_SCREEN_W - 1;
    if (*ly < 0) *ly = 0; else if (*ly >= AI6_SCREEN_H) *ly = AI6_SCREEN_H - 1;
}

static Ai6Encoding parse_enc(const char *s) {
    if (!s) return AI6_ENC_AUTO;
    if (strcasecmp(s, "cp936") == 0 || strcasecmp(s, "gbk") == 0) return AI6_ENC_CP936;
    if (strcasecmp(s, "cp932") == 0 || strcasecmp(s, "sjis") == 0) return AI6_ENC_CP932;
    if (strcasecmp(s, "utf8") == 0 || strcasecmp(s, "utf-8") == 0) return AI6_ENC_UTF8;
    return AI6_ENC_AUTO;
}

int main(int argc, char **argv) {
    const char *game_dir = ".";
    const char *save_dir = "";
    const char *font_path = "";
    const char *enc_str = "auto";

    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--game-dir") == 0 && i + 1 < argc) game_dir = argv[++i];
        else if (strcmp(argv[i], "--save-dir") == 0 && i + 1 < argc) save_dir = argv[++i];
        else if (strcmp(argv[i], "--font") == 0 && i + 1 < argc) font_path = argv[++i];
        else if (strcmp(argv[i], "--encoding") == 0 && i + 1 < argc) enc_str = argv[++i];
        else if (argv[i][0] != '-') game_dir = argv[i];
    }

    ALOGI("Starting AI6WIN engine: game_dir=%s save_dir=%s enc=%s", game_dir, save_dir, enc_str);
    g_quit_requested = 0;
    g_cmd_head = g_cmd_tail = 0;

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO | SDL_INIT_EVENTS) != 0) {
        ALOGE("SDL_Init failed: %s", SDL_GetError());
        return 1;
    }
    g_cmd_mtx = SDL_CreateMutex();

    SDL_SetHint(SDL_HINT_RENDER_SCALE_QUALITY, "1");
#ifdef SDL_HINT_TOUCH_MOUSE_EVENTS
    SDL_SetHint(SDL_HINT_TOUCH_MOUSE_EVENTS, "0");
#endif

    Uint32 win_flags = SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE;
#ifdef __ANDROID__
    win_flags |= SDL_WINDOW_FULLSCREEN;
#endif
    SDL_Window *win = SDL_CreateWindow("ElfHub AI6WIN", SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       AI6_SCREEN_W, AI6_SCREEN_H, win_flags);
    if (!win) {
        ALOGE("SDL_CreateWindow failed: %s", SDL_GetError());
        SDL_Quit();
        return 1;
    }
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC);
    if (!ren) ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_SOFTWARE);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_STREAMING,
                                         AI6_SCREEN_W, AI6_SCREEN_H);

    Ai6Runtime *rt = ai6_runtime_create(game_dir, save_dir, font_path, parse_enc(enc_str), 0);
    if (!rt) {
        ALOGE("Failed to initialize AI6WIN runtime for %s", game_dir);
        SDL_DestroyTexture(tex);
        SDL_DestroyRenderer(ren);
        SDL_DestroyWindow(win);
        SDL_DestroyMutex(g_cmd_mtx);
        SDL_Quit();
        return 2;
    }

    Uint32 last_ticks = SDL_GetTicks();
    int paused = 0;
    int two_finger_down = 0;

    while (!g_quit_requested) {
        int win_w = AI6_SCREEN_W, win_h = AI6_SCREEN_H;
        SDL_GetWindowSize(win, &win_w, &win_h);
        SDL_Rect vp;
        compute_viewport(win_w, win_h, &vp);

        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            switch (ev.type) {
            case SDL_QUIT:
                g_quit_requested = 1;
                break;
            case SDL_APP_WILLENTERBACKGROUND:
                paused = 1;
                ai6_audio_pause_all(rt->audio, 1);
                ai6_save_write_global(rt->save_dir, rt->vm);
                break;
            case SDL_APP_DIDENTERFOREGROUND:
                paused = 0;
                ai6_audio_pause_all(rt->audio, 0);
                last_ticks = SDL_GetTicks();
                break;
            case SDL_MOUSEMOTION: {
                int lx, ly;
                map_to_logical(ev.motion.x, ev.motion.y, &vp, &lx, &ly);
                ai6_runtime_mouse_move(rt, lx, ly);
                break;
            }
            case SDL_MOUSEBUTTONDOWN:
            case SDL_MOUSEBUTTONUP: {
                int lx, ly;
                map_to_logical(ev.button.x, ev.button.y, &vp, &lx, &ly);
                ai6_runtime_mouse_button(rt, ev.button.button, ev.type == SDL_MOUSEBUTTONDOWN, lx, ly);
                break;
            }
            case SDL_FINGERDOWN: {
                int px = (int)(ev.tfinger.x * (float)win_w);
                int py = (int)(ev.tfinger.y * (float)win_h);
                int lx, ly;
                map_to_logical(px, py, &vp, &lx, &ly);
                if (SDL_GetNumTouchFingers(ev.tfinger.touchId) >= 2) {
                    two_finger_down = 1;
                    ai6_runtime_mouse_button(rt, 3, 1, lx, ly);
                } else {
                    two_finger_down = 0;
                    ai6_runtime_mouse_button(rt, 1, 1, lx, ly);
                }
                break;
            }
            case SDL_FINGERMOTION: {
                int px = (int)(ev.tfinger.x * (float)win_w);
                int py = (int)(ev.tfinger.y * (float)win_h);
                int lx, ly;
                map_to_logical(px, py, &vp, &lx, &ly);
                ai6_runtime_mouse_move(rt, lx, ly);
                break;
            }
            case SDL_FINGERUP: {
                int px = (int)(ev.tfinger.x * (float)win_w);
                int py = (int)(ev.tfinger.y * (float)win_h);
                int lx, ly;
                map_to_logical(px, py, &vp, &lx, &ly);
                ai6_runtime_mouse_button(rt, two_finger_down ? 3 : 1, 0, lx, ly);
                break;
            }
            case SDL_MOUSEWHEEL:
                ai6_runtime_mouse_wheel(rt, ev.wheel.y);
                break;
            case SDL_KEYDOWN:
            case SDL_KEYUP:
                ai6_runtime_key(rt, ev.key.keysym.sym, ev.type == SDL_KEYDOWN);
                break;
            default:
                break;
            }
        }

        drain_cmds(rt);

        if (paused) {
            SDL_Delay(50);
            continue;
        }

        Uint32 now = SDL_GetTicks();
        Uint32 dt = now - last_ticks;
        last_ticks = now;
        if (dt == 0) dt = 1;

        if (ai6_runtime_tick(rt, dt) != 0) break;

        SDL_UpdateTexture(tex, NULL, rt->screen.bgra, AI6_SCREEN_W * 4);
        SDL_SetRenderDrawColor(ren, 0, 0, 0, 255);
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, &vp);
        SDL_RenderPresent(ren);

        Uint32 frame_ms = SDL_GetTicks() - now;
        if (frame_ms < 16) SDL_Delay(16 - frame_ms);
    }

    ai6_runtime_destroy(rt);
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_DestroyMutex(g_cmd_mtx);
    g_cmd_mtx = NULL;
    SDL_Quit();
    return 0;
}
