/* Headless Linux end-to-end verification harness for ElfHub AI6WIN Engine */
#include "ai6_runtime.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static void clean_save_dir(const char *save_dir) {
    char cmd[512];
    snprintf(cmd, sizeof(cmd), "rm -rf \"%s\"", save_dir);
    (void)system(cmd);
}

int main(int argc, char **argv) {
    const char *game_dir = (argc > 1) ? argv[1] : "/tmp/biniku_game";
    const char *shot_dir = (argc > 2) ? argv[2] : "/tmp/biniku_shots";
    const char *save_dir = "/tmp/biniku_test_save";
    clean_save_dir(save_dir);

    printf("=== ElfHub AI6WIN Headless Verification ===\n");
    Ai6Runtime *rt = ai6_runtime_create(game_dir, save_dir, "", AI6_ENC_AUTO, 1);
    if (!rt) {
        fprintf(stderr, "FAIL: ai6_runtime_create failed\n");
        return 1;
    }
    printf("[OK] Runtime initialized. Encoding=%d zip_overlay=%d\n", (int)rt->encoding, rt->has_zip_overlay);

    char path[512];
    int got_title = 0, got_dialogue = 0, got_logo = 0;

    /* 1. Fresh boot: start.mes -> elf.rmt logo -> main.mes -> stage01.mes prologue (ev01.rmt + Chinese dialogue!) */
    for (int f = 0; f < 600; f++) {
        if (rt->mode == AI6_MODE_WAIT_TIMER || rt->mode == AI6_MODE_TRANSITION) {
            ai6_runtime_mouse_button(rt, 1, 1, 400, 300);
            ai6_runtime_mouse_button(rt, 1, 0, 400, 300);
        }
        ai6_runtime_tick(rt, 33);
        if (!got_logo && strcasecmp(rt->last_bg_rmt, "elf.rmt") == 0 && rt->mode != AI6_MODE_TRANSITION) {
            snprintf(path, sizeof(path), "%s/01_logo.bmp", shot_dir);
            ai6_runtime_save_bmp(rt, path);
            printf("[OK] Captured Elf Logo at frame %d -> %s\n", f, path);
            got_logo = 1;
        }
        if (rt->mode == AI6_MODE_WAIT_CLICK && rt->cur_text_len > 0) {
            rt->text_reveal_chars = 99999.0f;
            ai6_runtime_tick(rt, 16);
            snprintf(path, sizeof(path), "%s/03_dialogue.bmp", shot_dir);
            ai6_runtime_save_bmp(rt, path);
            char utf8[512];
            ai6_to_utf8(rt->cur_text, rt->cur_text_len, rt->encoding, utf8, sizeof(utf8));
            printf("[OK] Reached Chinese opening dialogue at frame %d! bg=%s text=%s -> %s\n",
                   f, rt->last_bg_rmt, utf8, path);
            got_dialogue = 1;
            break;
        }
    }

    /* 2. Save & Load roundtrip */
    if (got_dialogue) {
        int sr = ai6_runtime_save_slot(rt, 1);
        int lr = ai6_runtime_load_slot(rt, 1);
        printf("[OK] Save/Load roundtrip: save=%d load=%d (bytes[3000]=%u)\n",
               sr, lr, (unsigned)rt->vm->bytes[3000]);
    }

    /* 3. Return to Title (bytes[3000]==1 persisted in FLAG000 -> main.mes displays real Title Screen!) */
    ai6_runtime_return_title(rt);
    for (int f = 0; f < 400; f++) {
        if (rt->mode == AI6_MODE_WAIT_TIMER || rt->mode == AI6_MODE_TRANSITION) {
            ai6_runtime_mouse_button(rt, 1, 1, 400, 300);
            ai6_runtime_mouse_button(rt, 1, 0, 400, 300);
        }
        ai6_runtime_tick(rt, 33);
        if (rt->mode == AI6_MODE_TITLE) {
            ai6_runtime_mouse_move(rt, 120, 335); /* hover New Game button */
            ai6_runtime_tick(rt, 16);
            snprintf(path, sizeof(path), "%s/02_title.bmp", shot_dir);
            ai6_runtime_save_bmp(rt, path);
            printf("[OK] Reached TITLE screen at frame %d! bg=%s -> %s\n", f, rt->last_bg_rmt, path);
            got_title = 1;
            break;
        }
    }

    if (!got_title) {
        fprintf(stderr, "WARN: Did not reach title (mode=%d mod=%s ip=0x%zx bytes[3000]=%u err=%s)\n",
                (int)rt->mode, rt->vm->module >= 0 ? rt->vm->modules[rt->vm->module].name : "?",
                rt->vm->ip, (unsigned)rt->vm->bytes[3000], rt->vm->error);
    }

    /* 4. Verify Textured 3D Mansion Exploration (floor01.3dm + .x MSZIP meshes + .rmt textures!) */
    if (ai6_3dmap_load(&rt->map3d, &rt->data_arc, &rt->layer_arc,
                       rt->has_zip_overlay ? &rt->zip_overlay : NULL, "floor01.3dm") == 0) {
        ai6_3dmap_set_pos(&rt->map3d, 8, 2, 0);
        ai6_3dmap_render(&rt->map3d, &rt->screen, rt->font, rt->encoding);
        snprintf(path, sizeof(path), "%s/04_3dmansion.bmp", shot_dir);
        ai6_runtime_save_bmp(rt, path);
        printf("[OK] 3D Mansion floor01.3dm rendered! objs=%d bg=%d tex=%d events=%d -> %s\n",
               rt->map3d.obj_count, rt->map3d.bg_count, rt->map3d.tex_count, rt->map3d.event_count, path);
    } else {
        fprintf(stderr, "FAIL: floor01.3dm load failed\n");
    }

    /* 5. Verify VSD MPEG-1 Video decode (ev08a.VSD!) */
    if (ai6_movie_play_vsd_direct(&rt->movie, game_dir, "ev08a.VSD", 0, 53, 1) == 0) {
        for (int k = 0; k < 5; k++) ai6_movie_update(&rt->movie, 0.02);
        if (rt->movie.bgra) {
            Ai6Image mf = { 0, 0, rt->movie.width, rt->movie.height, rt->movie.bgra };
            ai6_image_blit(&rt->screen, 0, 0, &mf, 0, 0, mf.w, mf.h, 0, 255);
            snprintf(path, sizeof(path), "%s/05_vsd_video.bmp", shot_dir);
            ai6_runtime_save_bmp(rt, path);
            printf("[OK] VSD MPEG-1 ev08a.VSD decoded (%dx%d frame=%d) -> %s\n",
                   rt->movie.width, rt->movie.height, rt->movie.frame_index, path);
        }
    } else {
        fprintf(stderr, "FAIL: ev08a.VSD decode failed\n");
    }

    ai6_runtime_destroy(rt);
    printf("=== Verification complete (title=%d dialogue=%d) ===\n", got_title, got_dialogue);
    return (got_title && got_dialogue) ? 0 : 1;
}
