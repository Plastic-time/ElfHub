#ifndef AI6_RMT_H
#define AI6_RMT_H

#include <stddef.h>
#include <stdint.h>

#define AI6_IMAGE_MAX_DIM    4096
#define AI6_IMAGE_MAX_PIXELS 16777216u

typedef struct {
    int32_t x;
    int32_t y;
    int32_t w;
    int32_t h;
    uint8_t *bgra; /* w * h * 4 bytes, top-down, B, G, R, A */
} Ai6Image;

typedef int (*Ai6ImageBaseResolver)(void *ctx, const char *base_name,
                                    uint8_t **out_data, size_t *out_size);

int  ai6_rmt_decode(const uint8_t *data, size_t size, Ai6Image *out);
int  ai6_rmt_decode_ex(const uint8_t *data, size_t size,
                       Ai6ImageBaseResolver resolver, void *ctx,
                       int depth, Ai6Image *out);
int  ai6_gxx_decode(const uint8_t *data, size_t size, int bpp, Ai6Image *out);
void ai6_image_free(Ai6Image *img);
int  ai6_image_alloc(Ai6Image *img, int w, int h);
void ai6_image_fill(Ai6Image *img, uint8_t r, uint8_t g, uint8_t b, uint8_t a);
void ai6_image_blit(Ai6Image *dst, int dx, int dy, const Ai6Image *src,
                    int sx, int sy, int sw, int sh, int use_alpha, uint8_t opacity);
void ai6_image_blit_copy(Ai6Image *dst, int dx, int dy, const Ai6Image *src,
                         int sx, int sy, int sw, int sh, int copy_alpha);
void ai6_image_blit_colorkey(Ai6Image *dst, int dx, int dy, const Ai6Image *src,
                             int sx, int sy, int sw, int sh, uint32_t colorkey);
void ai6_image_fill_rect_argb(Ai6Image *dst, int x, int y, int w, int h,
                              uint32_t color, int write_alpha);

#endif /* AI6_RMT_H */
