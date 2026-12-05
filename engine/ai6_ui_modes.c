#include "ai6_runtime.h"
#include "ai6_tables.h"
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void ai6_ui_draw_rect(Ai6Image *dst, int x, int y, int w, int h,
                      uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    if (!dst || !dst->bgra || a == 0 || w <= 0 || h <= 0) return;
    int x0 = x < 0 ? 0 : x;
    int y0 = y < 0 ? 0 : y;
    int x1 = (x + w > dst->w) ? dst->w : (x + w);
    int y1 = (y + h > dst->h) ? dst->h : (y + h);
    for (int py = y0; py < y1; py++) {
        uint8_t *dp = dst->bgra + ((size_t)py * (size_t)dst->w + (size_t)x0) * 4u;
        if (a == 255) {
            for (int px = x0; px < x1; px++, dp += 4) {
                dp[0] = b; dp[1] = g; dp[2] = r; dp[3] = 255;
            }
        } else {
            unsigned inv = 255u - a;
            for (int px = x0; px < x1; px++, dp += 4) {
                dp[0] = (uint8_t)((b * a + dp[0] * inv + 127u) / 255u);
                dp[1] = (uint8_t)((g * a + dp[1] * inv + 127u) / 255u);
                dp[2] = (uint8_t)((r * a + dp[2] * inv + 127u) / 255u);
                dp[3] = 255;
            }
        }
    }
}

void ai6_ui_draw_border(Ai6Image *dst, int x, int y, int w, int h,
                        uint8_t r, uint8_t g, uint8_t b, uint8_t a) {
    ai6_ui_draw_rect(dst, x, y, w, 2, r, g, b, a);
    ai6_ui_draw_rect(dst, x, y + h - 2, w, 2, r, g, b, a);
    ai6_ui_draw_rect(dst, x, y, 2, h, r, g, b, a);
    ai6_ui_draw_rect(dst, x + w - 2, y, 2, h, r, g, b, a);
}

static int pt_in(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

static void draw_str_utf8(Ai6Runtime *rt, int x, int y, int max_w, int px_sz,
                          const char *s, uint8_t r, uint8_t g, uint8_t b) {
    if (!rt->font || !s || !s[0]) return;
    ai6_font_set_size(rt->font, px_sz);
    ai6_font_draw_text(rt->font, &rt->screen, x, y, max_w, px_sz + 6, s, AI6_ENC_UTF8, r, g, b, 1);
}

static void composite_base_scene(Ai6Runtime *rt) {
    if (rt->mode == AI6_MODE_TRANSITION) {
        int W = rt->screen.w, H = rt->screen.h;
        size_t n = (size_t)W * (size_t)H;
        float t = rt->trans_prog;
        if (t < 0.0f) t = 0.0f;
        if (t > 1.0f) t = 1.0f;
        const uint8_t *a = rt->trans_from.bgra;
        const uint8_t *b = rt->trans_to.bgra;
        uint8_t *d = rt->screen.bgra;
        if (rt->trans_mode == 3 && rt->trans_mask) {
            int thresh = (int)(t * 280.0f) - 12;
            for (size_t i = 0; i < n; i++, a += 4, b += 4, d += 4) {
                int mv = (int)rt->trans_mask[i];
                int diff = thresh - mv;
                if (diff >= 24) {
                    d[0] = b[0]; d[1] = b[1]; d[2] = b[2]; d[3] = 255;
                } else if (diff <= 0) {
                    d[0] = a[0]; d[1] = a[1]; d[2] = a[2]; d[3] = 255;
                } else {
                    unsigned k = (unsigned)(diff * 255 / 24);
                    unsigned ik = 255u - k;
                    d[0] = (uint8_t)((b[0] * k + a[0] * ik + 127u) / 255u);
                    d[1] = (uint8_t)((b[1] * k + a[1] * ik + 127u) / 255u);
                    d[2] = (uint8_t)((b[2] * k + a[2] * ik + 127u) / 255u);
                    d[3] = 255;
                }
            }
        } else {
            unsigned k = (unsigned)(t * 255.0f);
            unsigned ik = 255u - k;
            for (size_t i = 0; i < n; i++, a += 4, b += 4, d += 4) {
                d[0] = (uint8_t)((b[0] * k + a[0] * ik + 127u) / 255u);
                d[1] = (uint8_t)((b[1] * k + a[1] * ik + 127u) / 255u);
                d[2] = (uint8_t)((b[2] * k + a[2] * ik + 127u) / 255u);
                d[3] = 255;
            }
        }
        return;
    }

    if (rt->mode == AI6_MODE_3DMAP && rt->map3d.loaded) {
        ai6_3dmap_render(&rt->map3d, &rt->screen, rt->font, rt->encoding);
        return;
    }

    /* Standard 2D layer composition: layer[0] -> screen with optional shake & fade */
    if (rt->layers[0].bgra) {
        if (rt->shake_x == 0 && rt->shake_y == 0) {
            ai6_image_blit(&rt->screen, 0, 0, &rt->layers[0], 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 0, 255);
        } else {
            ai6_image_fill(&rt->screen, 0, 0, 0, 255);
            ai6_image_blit(&rt->screen, rt->shake_x, rt->shake_y, &rt->layers[0], 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 0, 255);
        }
    }
    if (rt->fade_alpha > 0.005f) {
        uint8_t fa = (uint8_t)(rt->fade_alpha * 255.0f);
        ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, rt->fade_r, rt->fade_g, rt->fade_b, fa);
    }
}

/* ---- Message Box + Quick Toolbar ---- */

static void draw_message_box(Ai6Runtime *rt, float dt_sec) {
    if (!rt->msg_visible || rt->msg_hide_ui || !rt->cur_text[0]) return;
    const int bx = 24, by = 434, bw = 752, bh = 152;
    ai6_ui_draw_rect(&rt->screen, bx, by, bw, bh, 12, 10, 18, (uint8_t)rt->msg_box_alpha);
    ai6_ui_draw_border(&rt->screen, bx, by, bw, bh, 210, 175, 190, 160);

    /* Advance text reveal */
    size_t total_cps = 0;
    {
        size_t p = 0;
        while (p < rt->cur_text_len) {
            if (ai6_decode_next(rt->cur_text, rt->cur_text_len, &p, rt->encoding) == 0) break;
            total_cps++;
        }
    }
    float cps_rate = 25.0f + (float)rt->msg_speed * 1.4f;
    if (rt->skip_mode) rt->text_reveal_chars = (float)total_cps;
    else if (rt->text_reveal_chars < (float)total_cps) {
        rt->text_reveal_chars += dt_sec * cps_rate * (float)rt->speed_mult;
        if (rt->text_reveal_chars > (float)total_cps) rt->text_reveal_chars = (float)total_cps;
    }

    /* Draw revealed glyphs */
    if (rt->font) {
        ai6_font_set_size(rt->font, 22);
        int cx = bx + 22, cy = by + 18;
        int max_x = bx + bw - 22;
        size_t p = 0, drawn = 0;
        size_t limit = (size_t)rt->text_reveal_chars;
        while (p < rt->cur_text_len && drawn < limit) {
            uint32_t cp = ai6_decode_next(rt->cur_text, rt->cur_text_len, &p, rt->encoding);
            if (cp == 0) break;
            drawn++;
            if (cp == '\n') { cx = bx + 22; cy += 28; continue; }
            if (cp == '\r') continue;
            int adv = ai6_font_measure_cp(rt->font, cp);
            if (cx + adv > max_x && cx > bx + 22) { cx = bx + 22; cy += 28; }
            if (cy + 24 < by + bh - 24) {
                ai6_font_draw_cp(rt->font, &rt->screen, cx, cy, cp, 248, 245, 250, 1);
            }
            cx += adv;
        }
    }

    /* Blinking continue indicator when text finished */
    if ((size_t)rt->text_reveal_chars >= total_cps && ((rt->tick_ms / 380) & 1)) {
        draw_str_utf8(rt, bx + bw - 34, by + bh - 48, 30, 18, "▼", 240, 110, 165);
    }

    /* Compact bottom quick-action strip (matching mes_open.area layout) */
    static const char *k_btns[7] = { "存档", "读档", "快存", "快读", "回看", "自动", "快进" };
    int btn_w = 64, btn_h = 22, gap = 6;
    int sx = bx + bw - 7 * (btn_w + gap) - 6;
    int sy = by + bh - btn_h - 6;
    for (int i = 0; i < 7; i++) {
        int x = sx + i * (btn_w + gap);
        int hov = pt_in(rt->mouse_x, rt->mouse_y, x, sy, btn_w, btn_h);
        int active = (i == 5 && rt->auto_mode) || (i == 6 && rt->skip_mode);
        uint8_t br = active ? 215 : hov ? 90 : 34;
        uint8_t bg = active ? 70  : hov ? 52 : 28;
        uint8_t bb = active ? 130 : hov ? 78 : 44;
        ai6_ui_draw_rect(&rt->screen, x, sy, btn_w, btn_h, br, bg, bb, 220);
        ai6_ui_draw_border(&rt->screen, x, sy, btn_w, btn_h, 190, 150, 175, 140);
        draw_str_utf8(rt, x + 16, sy + 2, btn_w - 8, 14, k_btns[i], 245, 245, 250);
    }
}

static int handle_message_toolbar_click(Ai6Runtime *rt) {
    if (!rt->msg_visible || rt->msg_hide_ui || !rt->mouse_clicked) return 0;
    const int bx = 24, by = 434, bw = 752, bh = 152;
    int btn_w = 64, btn_h = 22, gap = 6;
    int sx = bx + bw - 7 * (btn_w + gap) - 6;
    int sy = by + bh - btn_h - 6;
    for (int i = 0; i < 7; i++) {
        int x = sx + i * (btn_w + gap);
        if (pt_in(rt->mouse_x, rt->mouse_y, x, sy, btn_w, btn_h)) {
            if (i == 0) ai6_runtime_open_save(rt, 1);
            else if (i == 1) ai6_runtime_open_save(rt, 0);
            else if (i == 2) ai6_runtime_quick_save(rt);
            else if (i == 3) ai6_runtime_quick_load(rt);
            else if (i == 4) ai6_runtime_open_backlog(rt);
            else if (i == 5) ai6_runtime_toggle_auto(rt);
            else if (i == 6) ai6_runtime_toggle_skip(rt);
            return 1;
        }
    }
    return 0;
}

/* ---- Title Screen (Native title_00.area / title_p1.rmt) ---- */

static void update_draw_title(Ai6Runtime *rt) {
    const Ai6Area *area = &rt->title_area[rt->title_page & 1];
    const Ai6Image *sheet = &rt->title_btn1;
    int hover_id = -1;
    int hover_rect = -1;

    if (area->count > 0) {
        hover_rect = ai6_area_hit(area, rt->mouse_x, rt->mouse_y, &hover_id);
        /* Draw native title buttons from title_p1.rmt / title_p2.rmt if loaded */
        int btn_slot = 0;
        for (uint32_t i = 0; i < area->count; i++) {
            const Ai6AreaRect *r = &area->rects[i];
            if (r->id < 0) continue;
            int rw = r->right - r->left;
            int rh = r->bottom - r->top;
            int is_hov = ((int)i == hover_rect);
            if (sheet->bgra && rw > 0 && rh > 0 && (btn_slot * 4 + 2) * rh <= sheet->h) {
                int sx = (rt->title_page == 1 && rw * 2 <= sheet->w) ? rw : 0;
                int sy = (btn_slot * 4 + (is_hov ? 1 : 0)) * rh;
                ai6_image_blit(&rt->screen, r->left, r->top, sheet, sx, sy, rw, rh, 1, 255);
            } else {
                static const char *k_main_labels[5] = { "开始游戏", "读取存档", "鉴赏模式", "环境设定", "结束游戏" };
                const char *lbl = (r->id >= 0 && r->id < 5) ? k_main_labels[r->id] : "选项";
                ai6_ui_draw_rect(&rt->screen, r->left, r->top, rw, rh, is_hov ? 210 : 28, is_hov ? 65 : 22, is_hov ? 120 : 38, 210);
                ai6_ui_draw_border(&rt->screen, r->left, r->top, rw, rh, 240, 180, 200, 200);
                draw_str_utf8(rt, r->left + 20, r->top + 10, rw - 40, 20, lbl, 255, 250, 252);
            }
            btn_slot++;
        }
    }

    if (rt->key_down) {
        rt->title_hover = (rt->title_hover + 1) % 4;
    } else if (rt->key_up) {
        rt->title_hover = (rt->title_hover + 3) % 4;
    }

    if (rt->mouse_clicked && hover_id >= 0) {
        ai6_vm_push_int(rt->vm, hover_id + 1);
        rt->mode = AI6_MODE_RUNNING;
    } else if (rt->key_enter) {
        int sel = (hover_id >= 0) ? hover_id : (rt->title_hover >= 0 ? rt->title_hover : 0);
        ai6_vm_push_int(rt->vm, sel + 1);
        rt->mode = AI6_MODE_RUNNING;
    }
}

/* ---- Choices (CNormalSelect) ---- */

static void update_draw_choice(Ai6Runtime *rt) {
    int count = rt->choice_count;
    if (count <= 0) { ai6_vm_push_int(rt->vm, 0); rt->mode = AI6_MODE_RUNNING; return; }
    int bw = 540, bh = 44, gap = 12;
    int total_h = count * bh + (count - 1) * gap;
    int bx = (AI6_SCREEN_W - bw) / 2;
    int by = (AI6_SCREEN_H - 120 - total_h) / 2;
    if (by < 40) by = 40;

    if (rt->key_up) rt->choice_hover = (rt->choice_hover + count - 1) % count;
    if (rt->key_down) rt->choice_hover = (rt->choice_hover + 1) % count;

    for (int i = 0; i < count; i++) {
        int y = by + i * (bh + gap);
        if (pt_in(rt->mouse_x, rt->mouse_y, bx, y, bw, bh)) rt->choice_hover = i;
        int hov = (i == rt->choice_hover);
        ai6_ui_draw_rect(&rt->screen, bx, y, bw, bh, hov ? 195 : 20, hov ? 55 : 18, hov ? 115 : 30, 225);
        ai6_ui_draw_border(&rt->screen, bx, y, bw, bh, hov ? 255 : 180, hov ? 200 : 150, hov ? 225 : 175, 220);
        if (rt->font) {
            ai6_font_set_size(rt->font, 20);
            ai6_font_draw_text(rt->font, &rt->screen, bx + 20, y + 10, bw - 40, 24,
                               rt->choices[i].label, rt->encoding, 255, 250, 255, 1);
        }
        if (rt->mouse_clicked && pt_in(rt->mouse_x, rt->mouse_y, bx, y, bw, bh)) {
            ai6_vm_push_int(rt->vm, rt->choices[i].value);
            rt->mode = AI6_MODE_RUNNING;
            return;
        }
    }
    if (rt->key_enter && rt->choice_hover >= 0 && rt->choice_hover < count) {
        ai6_vm_push_int(rt->vm, rt->choices[rt->choice_hover].value);
        rt->mode = AI6_MODE_RUNNING;
    }
}

/* ---- Area Select (CAreaSelect) ---- */

static void update_draw_area_select(Ai6Runtime *rt) {
    const Ai6Area *area = &rt->areas[rt->area_slot & 3];
    int hit_id = -1;
    int hit_idx = ai6_area_hit(area, rt->mouse_x, rt->mouse_y, &hit_id);
    if (hit_idx >= 0) {
        const Ai6AreaRect *r = &area->rects[hit_idx];
        ai6_ui_draw_border(&rt->screen, r->left, r->top, r->right - r->left, r->bottom - r->top, 255, 200, 100, 220);
    }
    if (rt->mouse_clicked && hit_id >= 0) {
        rt->vm->globals[0][0].number = hit_id;
        rt->mode = AI6_MODE_RUNNING;
    } else if (rt->mouse_rclicked || rt->key_cancel) {
        rt->vm->globals[0][0].number = -1;
        rt->mode = AI6_MODE_RUNNING;
    }
}

/* ---- Interactive 3D Mansion Mode ---- */

static void update_draw_3dmap(Ai6Runtime *rt, float dt_sec) {
    ai6_3dmap_step_anim(&rt->map3d, dt_sec);

    /* Subtle on-screen touch zone hints */
    ai6_ui_draw_rect(&rt->screen, 16, 536, 176, 48, 12, 14, 22, 165);
    draw_str_utf8(rt, 24, 544, 160, 14, "点击中央前进 / 两侧转向", 220, 225, 238);
    draw_str_utf8(rt, 24, 564, 160, 14, "点击下方后退 / 右键菜单", 180, 190, 210);

    int action = -1;
    if (rt->key_up) action = 0;
    else if (rt->key_down) action = 1;
    else if (rt->key_left) action = 2;
    else if (rt->key_right) action = 3;
    else if (rt->mouse_clicked) {
        int id = -1;
        if (ai6_area_hit(&rt->map_area, rt->mouse_x, rt->mouse_y, &id) >= 0) {
            if (id == 0) action = 0;
            else if (id == 256) action = 1;
            else if (id == 512) action = 2;
            else if (id == 768) action = 3;
        } else {
            if (rt->mouse_x < 200) action = 2;
            else if (rt->mouse_x >= 600) action = 3;
            else if (rt->mouse_y >= 450) action = 1;
            else action = 0;
        }
    }

    if (action >= 0) {
        ai6_3dmap_action(&rt->map3d, action);
        int ev = ai6_3dmap_check_event(&rt->map3d);
        if (ev != 0xFFFF) {
            rt->vm->globals[0][3].number = rt->map3d.dir;
            ai6_vm_push_int(rt->vm, ev);
            rt->mode = AI6_MODE_RUNNING;
        }
    } else if (rt->mouse_rclicked || rt->key_cancel) {
        ai6_runtime_open_save(rt, 1);
    }
}

/* ---- Save / Load 100-Slot UI ---- */

static void update_draw_save_load(Ai6Runtime *rt) {
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 10, 10, 18, 232);
    draw_str_utf8(rt, 28, 20, 300, 24, rt->sl_is_save ? "存档管理 (SAVE)" : "读取存档 (LOAD)", 250, 225, 240);

    /* Close button */
    int cx = 710, cy = 18, cw = 72, ch = 30;
    int chov = pt_in(rt->mouse_x, rt->mouse_y, cx, cy, cw, ch);
    ai6_ui_draw_rect(&rt->screen, cx, cy, cw, ch, chov ? 200 : 50, chov ? 55 : 42, chov ? 95 : 64, 240);
    draw_str_utf8(rt, cx + 18, cy + 5, 50, 16, "返回", 255, 255, 255);
    if ((rt->mouse_clicked && chov) || rt->mouse_rclicked || rt->key_cancel) {
        rt->mode = rt->sl_from_title ? AI6_MODE_RUNNING : rt->prev_mode;
        return;
    }

    /* Page tabs 1..10 */
    for (int p = 0; p < 10; p++) {
        int tx = 28 + p * 74, ty = 62, tw = 66, th = 28;
        int sel = (p == rt->sl_page);
        int hov = pt_in(rt->mouse_x, rt->mouse_y, tx, ty, tw, th);
        ai6_ui_draw_rect(&rt->screen, tx, ty, tw, th, sel ? 225 : hov ? 70 : 30, sel ? 75 : hov ? 55 : 28, sel ? 134 : hov ? 85 : 46, 235);
        char lbl[16]; snprintf(lbl, sizeof(lbl), "P%d", p + 1);
        draw_str_utf8(rt, tx + 22, ty + 4, 40, 15, lbl, 255, 255, 255);
        if (rt->mouse_clicked && hov) rt->sl_page = p;
    }

    /* 2 cols x 5 rows = 10 slots per page */
    for (int i = 0; i < 10; i++) {
        int slot = rt->sl_page * 10 + i + 1;
        int col = i / 5, row = i % 5;
        int sx = 28 + col * 380, sy = 106 + row * 94, sw = 364, sh = 82;
        int exists = ai6_save_slot_exists(rt->save_dir, slot);
        int hov = pt_in(rt->mouse_x, rt->mouse_y, sx, sy, sw, sh);
        ai6_ui_draw_rect(&rt->screen, sx, sy, sw, sh, hov ? 64 : 26, hov ? 44 : 24, hov ? 78 : 38, 235);
        ai6_ui_draw_border(&rt->screen, sx, sy, sw, sh, hov ? 235 : 90, hov ? 120 : 80, hov ? 175 : 115, 220);

        char num[32];
        snprintf(num, sizeof(num), "No.%03d %s", slot, exists ? "已保存" : "空槽位");
        draw_str_utf8(rt, sx + 16, sy + 16, sw - 32, 18, num, exists ? 255 : 150, exists ? 245 : 150, exists ? 250 : 165);
        draw_str_utf8(rt, sx + 16, sy + 46, sw - 32, 14,
                      exists ? (rt->sl_is_save ? "点击覆盖此存档" : "点击读取进度") : (rt->sl_is_save ? "点击新建存档" : "---"),
                      185, 190, 210);

        if (rt->mouse_clicked && hov) {
            if (rt->sl_is_save) {
                ai6_runtime_save_slot(rt, slot);
                rt->mode = rt->prev_mode;
                return;
            } else if (exists) {
                if (ai6_runtime_load_slot(rt, slot) == 0) return;
            }
        }
    }
}

/* ---- Backlog Overlay ---- */

static void update_draw_backlog(Ai6Runtime *rt) {
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 10, 10, 18, 236);
    draw_str_utf8(rt, 28, 18, 300, 22, "对话回看 (BACKLOG)", 250, 220, 240);
    draw_str_utf8(rt, 540, 22, 240, 14, "滚轮/上下键翻页 · 点击语音重播", 180, 185, 205);

    if (rt->wheel_delta > 0 || rt->key_up) rt->backlog_scroll++;
    if (rt->wheel_delta < 0 || rt->key_down) rt->backlog_scroll--;
    int max_sc = rt->backlog_count > 5 ? rt->backlog_count - 5 : 0;
    if (rt->backlog_scroll < 0) rt->backlog_scroll = 0;
    if (rt->backlog_scroll > max_sc) rt->backlog_scroll = max_sc;

    int show = rt->backlog_count < 5 ? rt->backlog_count : 5;
    for (int i = 0; i < show; i++) {
        int age = rt->backlog_scroll + (show - 1 - i);
        int idx = (rt->backlog_head - 1 - age + AI6_MAX_BACKLOG * 2) % AI6_MAX_BACKLOG;
        const Ai6BacklogItem *it = &rt->backlog[idx];
        int y = 64 + i * 102;
        int hov = pt_in(rt->mouse_x, rt->mouse_y, 28, y, 744, 92);
        ai6_ui_draw_rect(&rt->screen, 28, y, 744, 92, hov ? 48 : 24, hov ? 36 : 22, hov ? 64 : 36, 225);
        ai6_ui_draw_border(&rt->screen, 28, y, 744, 92, 110, 90, 130, 160);
        if (it->voice[0]) {
            draw_str_utf8(rt, 700, y + 8, 64, 14, "🔊重播", 240, 160, 200);
            if (rt->mouse_clicked && hov) ai6_audio_voice_play(rt->audio, it->voice);
        }
        if (rt->font) {
            ai6_font_set_size(rt->font, 18);
            ai6_font_draw_text(rt->font, &rt->screen, 42, y + 12, 650, 24, it->text, rt->encoding, 245, 242, 248, 1);
        }
    }

    if (rt->mouse_rclicked || rt->key_cancel) rt->mode = rt->prev_mode;
}

/* ---- Config Overlay ---- */

static void update_draw_config(Ai6Runtime *rt) {
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 10, 12, 20, 236);
    draw_str_utf8(rt, 36, 24, 300, 24, "游戏设置 (CONFIG)", 250, 225, 240);

    char line[128];
    snprintf(line, sizeof(line), "文字速度: %d%%    (左右键/点击调整)", rt->msg_speed);
    draw_str_utf8(rt, 48, 100, 700, 20, line, 240, 240, 245);
    snprintf(line, sizeof(line), "对话框不透明度: %d%%", (rt->msg_box_alpha * 100) / 255);
    draw_str_utf8(rt, 48, 156, 700, 20, line, 240, 240, 245);
    snprintf(line, sizeof(line), "快进倍率: %dx", rt->speed_mult);
    draw_str_utf8(rt, 48, 212, 700, 20, line, 240, 240, 245);
    draw_str_utf8(rt, 48, 280, 700, 16, "提示：按返回键或右键关闭设置", 175, 180, 200);

    if (rt->key_left)  { rt->msg_speed = rt->msg_speed > 10 ? rt->msg_speed - 10 : 10; }
    if (rt->key_right) { rt->msg_speed = rt->msg_speed < 100 ? rt->msg_speed + 10 : 100; }
    if (rt->mouse_rclicked || rt->key_cancel || (rt->mouse_clicked && rt->mouse_y < 60)) {
        rt->mode = rt->prev_mode;
    }
}

/* ---- Galleries: CG / NG / BGM / Movie / Scene / Dresser / Credits ---- */

static void update_draw_cg_gallery(Ai6Runtime *rt) {
    if (rt->gallery_view_group >= 0) {
        const Ai6CgGroup *grp = &k_ai6_cg_groups[rt->gallery_view_group];
        if (rt->gallery_img.bgra) {
            ai6_image_blit(&rt->screen, 0, 0, &rt->gallery_img, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 0, 255);
        }
        char info[64];
        snprintf(info, sizeof(info), "CG %d/%d  差分 %d/%d", rt->gallery_view_group + 1, AI6_CG_GROUP_COUNT, rt->gallery_view_var + 1, grp->count);
        ai6_ui_draw_rect(&rt->screen, 14, 14, 240, 28, 10, 10, 16, 175);
        draw_str_utf8(rt, 22, 18, 224, 14, info, 245, 240, 250);
        if (rt->mouse_clicked || rt->key_enter || rt->key_right) {
            rt->gallery_view_var++;
            if (rt->gallery_view_var >= grp->count) {
                rt->gallery_view_group = -1;
            } else {
                const char *fn = k_ai6_cg_items[grp->start + rt->gallery_view_var].file;
                uint8_t *raw = NULL; size_t sz = 0;
                if (ai6_arc_read_name(&rt->layer_arc, rt->has_zip_overlay ? &rt->zip_overlay : NULL, fn, &raw, &sz) == 0) {
                    ai6_image_free(&rt->gallery_img);
                    ai6_rmt_decode(raw, sz, &rt->gallery_img);
                    free(raw);
                }
            }
        } else if (rt->mouse_rclicked || rt->key_cancel) {
            rt->gallery_view_group = -1;
        }
        return;
    }

    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 12, 10, 20, 240);
    char hdr[64];
    int pages = (AI6_CG_GROUP_COUNT + 11) / 12;
    snprintf(hdr, sizeof(hdr), "CG 鉴赏  (%d / %d 页)", rt->gallery_page + 1, pages);
    draw_str_utf8(rt, 28, 18, 300, 22, hdr, 250, 220, 240);

    for (int i = 0; i < 12; i++) {
        int g = rt->gallery_page * 12 + i;
        if (g >= AI6_CG_GROUP_COUNT) break;
        int col = i % 4, row = i / 4;
        int x = 28 + col * 190, y = 70 + row * 155, w = 174, h = 136;
        int hov = pt_in(rt->mouse_x, rt->mouse_y, x, y, w, h);
        const Ai6CgGroup *grp = &k_ai6_cg_groups[g];
        ai6_ui_draw_rect(&rt->screen, x, y, w, h, hov ? 78 : 28, hov ? 42 : 24, hov ? 88 : 42, 235);
        ai6_ui_draw_border(&rt->screen, x, y, w, h, hov ? 240 : 100, hov ? 120 : 85, hov ? 175 : 120, 220);
        char lbl[64];
        snprintf(lbl, sizeof(lbl), "#%03d\n%s\n(%d张)", g + 1, k_ai6_cg_items[grp->start].file, grp->count);
        draw_str_utf8(rt, x + 12, y + 26, w - 24, 15, lbl, 240, 235, 245);
        if (rt->mouse_clicked && hov) {
            rt->gallery_view_group = g;
            rt->gallery_view_var = 0;
            const char *fn = k_ai6_cg_items[grp->start].file;
            uint8_t *raw = NULL; size_t sz = 0;
            if (ai6_arc_read_name(&rt->layer_arc, rt->has_zip_overlay ? &rt->zip_overlay : NULL, fn, &raw, &sz) == 0) {
                ai6_image_free(&rt->gallery_img);
                ai6_rmt_decode(raw, sz, &rt->gallery_img);
                free(raw);
            }
        }
    }
    if (rt->key_right || rt->wheel_delta < 0) rt->gallery_page = (rt->gallery_page + 1) % pages;
    if (rt->key_left  || rt->wheel_delta > 0) rt->gallery_page = (rt->gallery_page + pages - 1) % pages;
    if (rt->mouse_rclicked || rt->key_cancel) rt->mode = AI6_MODE_RUNNING;
}

static void update_draw_bgm_mode(Ai6Runtime *rt) {
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 12, 10, 20, 240);
    draw_str_utf8(rt, 28, 20, 300, 22, "音乐鉴赏 (BGM MODE)", 250, 220, 240);
    for (int i = 0; i < AI6_BGM_COUNT; i++) {
        int col = i / 8, row = i % 8;
        int x = 32 + col * 376, y = 72 + row * 60, w = 356, h = 48;
        int hov = pt_in(rt->mouse_x, rt->mouse_y, x, y, w, h);
        int playing = (rt->bgm_playing_idx == i);
        ai6_ui_draw_rect(&rt->screen, x, y, w, h, playing ? 195 : hov ? 66 : 28, playing ? 55 : hov ? 44 : 24, playing ? 115 : hov ? 82 : 42, 235);
        char lbl[64];
        snprintf(lbl, sizeof(lbl), "Track %02d  -  %s", i + 1, k_ai6_bgms[i].file);
        draw_str_utf8(rt, x + 16, y + 12, w - 32, 17, lbl, 250, 245, 250);
        if (rt->mouse_clicked && hov) {
            rt->bgm_playing_idx = i;
            ai6_audio_bgm_play(rt->audio, k_ai6_bgms[i].file, 1);
        }
    }
    if (rt->mouse_rclicked || rt->key_cancel) rt->mode = AI6_MODE_RUNNING;
}

static void update_draw_movie_view(Ai6Runtime *rt) {
    if (rt->movie.active) {
        if (rt->mouse_rclicked || rt->key_cancel || rt->mouse_clicked) {
            ai6_movie_stop(&rt->movie);
            ai6_audio_se_stop(rt->audio, 2);
        }
        return;
    }
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 12, 10, 20, 240);
    draw_str_utf8(rt, 28, 20, 300, 22, "动态影像鉴赏 (MOVIE)", 250, 220, 240);
    for (int i = 0; i < AI6_MOVIE_COUNT; i++) {
        int col = i % 4, row = i / 4;
        int x = 28 + col * 190, y = 66 + row * 72, w = 176, h = 60;
        int hov = pt_in(rt->mouse_x, rt->mouse_y, x, y, w, h);
        ai6_ui_draw_rect(&rt->screen, x, y, w, h, hov ? 86 : 28, hov ? 44 : 24, hov ? 96 : 42, 235);
        char lbl[64];
        snprintf(lbl, sizeof(lbl), "#%02d %s", i + 1, k_ai6_movies[i].file);
        draw_str_utf8(rt, x + 10, y + 18, w - 20, 15, lbl, 245, 240, 250);
        if (rt->mouse_clicked && hov) {
            uint8_t *raw = NULL; size_t sz = 0;
            if (ai6_arc_read_name(&rt->data_arc, NULL, k_ai6_movies[i].file, &raw, &sz) == 0) {
                ai6_movie_load_mov(&rt->movie, raw, sz);
                free(raw);
                if (ai6_movie_play_entry(&rt->movie, rt->game_dir, 0) == 0) {
                    const Ai6MovEntry *e = &rt->movie.table.entries[0];
                    if (e->wav_name[0]) ai6_audio_se_play(rt->audio, 2, e->wav_name, 1);
                }
            }
        }
    }
    if (rt->mouse_rclicked || rt->key_cancel) {
        ai6_vm_push_int(rt->vm, 0);
        rt->mode = AI6_MODE_RUNNING;
    }
}

static void update_draw_simple_extra(Ai6Runtime *rt, const char *title, int push_ret) {
    ai6_ui_draw_rect(&rt->screen, 0, 0, AI6_SCREEN_W, AI6_SCREEN_H, 12, 10, 20, 235);
    draw_str_utf8(rt, 36, 30, 500, 24, title, 250, 225, 240);
    draw_str_utf8(rt, 36, 90, 720, 18, "点击右键或按返回键退出此鉴赏模式", 200, 205, 225);
    if (rt->mouse_rclicked || rt->key_cancel || rt->mouse_clicked) {
        if (push_ret) ai6_vm_push_int(rt->vm, 0);
        rt->mode = AI6_MODE_RUNNING;
    }
}

void ai6_ui_update_and_draw(Ai6Runtime *rt, float dt_sec) {
    composite_base_scene(rt);

    switch (rt->mode) {
    case AI6_MODE_WAIT_CLICK: {
        draw_message_box(rt, dt_sec);
        if (handle_message_toolbar_click(rt)) break;

        size_t total_cps = 0, p = 0;
        while (p < rt->cur_text_len) {
            if (ai6_decode_next(rt->cur_text, rt->cur_text_len, &p, rt->encoding) == 0) break;
            total_cps++;
        }
        int text_done = ((size_t)rt->text_reveal_chars >= total_cps);

        if (rt->mouse_rclicked) {
            rt->msg_hide_ui = !rt->msg_hide_ui;
            break;
        }
        if (rt->wheel_delta > 0) {
            ai6_runtime_open_backlog(rt);
            break;
        }
        if (rt->auto_mode && text_done && !ai6_audio_voice_playing(rt->audio)) {
            rt->auto_timer += dt_sec;
            if (rt->auto_timer >= 1.2f) {
                rt->cur_text[0] = 0; rt->cur_text_len = 0;
                rt->mode = AI6_MODE_RUNNING;
            }
        }
        if (rt->skip_mode || rt->key_ctrl) {
            rt->cur_text[0] = 0; rt->cur_text_len = 0;
            rt->mode = AI6_MODE_RUNNING;
        } else if (rt->mouse_clicked || rt->key_enter) {
            if (rt->msg_hide_ui) {
                rt->msg_hide_ui = 0;
            } else if (!text_done) {
                rt->text_reveal_chars = (float)total_cps;
            } else {
                rt->cur_text[0] = 0; rt->cur_text_len = 0;
                rt->mode = AI6_MODE_RUNNING;
            }
        }
        break;
    }
    case AI6_MODE_TITLE:        update_draw_title(rt); break;
    case AI6_MODE_CHOICE:       draw_message_box(rt, dt_sec); update_draw_choice(rt); break;
    case AI6_MODE_AREA_SELECT:  update_draw_area_select(rt); break;
    case AI6_MODE_3DMAP:        update_draw_3dmap(rt, dt_sec); break;
    case AI6_MODE_SAVE_LOAD:    update_draw_save_load(rt); break;
    case AI6_MODE_BACKLOG:      update_draw_backlog(rt); break;
    case AI6_MODE_CONFIG:       update_draw_config(rt); break;
    case AI6_MODE_CG_GALLERY:   update_draw_cg_gallery(rt); break;
    case AI6_MODE_BGM_MODE:     update_draw_bgm_mode(rt); break;
    case AI6_MODE_MOVIE_VIEW:   update_draw_movie_view(rt); break;
    case AI6_MODE_NG_GALLERY:   update_draw_simple_extra(rt, "NG CG 鉴赏", 0); break;
    case AI6_MODE_SCENE_MODE:   update_draw_simple_extra(rt, "场景回想 (SCENE REPLAY)", 1); break;
    case AI6_MODE_DRESSER:      update_draw_simple_extra(rt, "换装模式 (DRESSER)", 1); break;
    case AI6_MODE_CREDITS:
        rt->credits_scroll += dt_sec * 40.0f;
        draw_str_utf8(rt, 280, 540, 300, 18, "Staff Roll — 点击跳过", 240, 235, 245);
        if (rt->mouse_clicked || rt->key_enter || rt->key_cancel || rt->credits_scroll > 400.0f) {
            rt->mode = AI6_MODE_RUNNING;
        }
        break;
    case AI6_MODE_CONFIRM_EXIT: {
        ai6_ui_draw_rect(&rt->screen, 220, 210, 360, 170, 18, 16, 28, 240);
        ai6_ui_draw_border(&rt->screen, 220, 210, 360, 170, 225, 90, 145, 230);
        draw_str_utf8(rt, 290, 240, 240, 22, "确定要退出游戏吗？", 255, 245, 250);
        int y_hov = pt_in(rt->mouse_x, rt->mouse_y, 260, 310, 110, 40);
        int n_hov = pt_in(rt->mouse_x, rt->mouse_y, 430, 310, 110, 40);
        ai6_ui_draw_rect(&rt->screen, 260, 310, 110, 40, y_hov ? 220 : 165, 55, 105, 240);
        ai6_ui_draw_rect(&rt->screen, 430, 310, 110, 40, n_hov ? 85 : 50, 55, 78, 240);
        draw_str_utf8(rt, 294, 320, 60, 18, "退出", 255, 255, 255);
        draw_str_utf8(rt, 464, 320, 60, 18, "取消", 255, 255, 255);
        if ((rt->mouse_clicked && y_hov) || rt->key_enter) rt->mode = AI6_MODE_QUIT;
        else if ((rt->mouse_clicked && n_hov) || rt->mouse_rclicked || rt->key_cancel) rt->mode = AI6_MODE_RUNNING;
        break;
    }
    default:
        draw_message_box(rt, dt_sec);
        break;
    }
}
