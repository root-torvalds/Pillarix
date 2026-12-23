#include <stddef.h>
#include "../../font.h"
#include "../kernel/kernel/kernel.h"

int font_get_glyph_info(char c, FontGlyphInfo *out) {
    if (!out) return 0;
    GlyphMetrics g = get_glyph_metrics(c);
    out->width        = g.width;
    out->rows         = g.rows;
    out->bitmap_left  = g.bitmap_left;
    out->bitmap_top   = g.bitmap_top;
    out->advance_x    = g.advance_x;
    out->pixel_offset = g.pixel_offset;
    return (g.width > 0 && g.rows > 0) ? 1 : 0;
}

const unsigned char *font_get_bitmaps(void) {
    return font_bitmaps;
}

/**
 * Отрисовка одного ASCII-символа на экране.
 * Если активен 2D-конвейер VirtIO GPU (VirGL), символ растеризуется на GPU
 * из текстурного атласа шрифта; иначе используется CPU-фолбек для ранней загрузки.
 */
void print_char(char c, unsigned int start_x, unsigned int start_y,
                unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    if (a == 0) return;

    if (virgl_is_pipeline_ready()) {
        if (virgl_draw_char(c, start_x, start_y, r, g, b, a) == 0) {
            return;
        }
    }

    GlyphMetrics glyph = get_glyph_metrics(c);
    if (glyph.width == 0 || glyph.rows == 0) {
        return;
    }

    unsigned int glyph_x = start_x + glyph.bitmap_left;
    unsigned int glyph_y = start_y - glyph.bitmap_top;

    for (int row = 0; row < glyph.rows; row++) {
        for (int col = 0; col < glyph.width; col++) {
            size_t pixel_index = glyph.pixel_offset + (row * glyph.width) + col;
            unsigned char alpha = font_bitmaps[pixel_index];

            if (alpha > 0) {
                unsigned int final_alpha = ((unsigned int)alpha * (unsigned int)a) / 255;
                if (final_alpha > 0) {
                    drawPoint(glyph_x + col, glyph_y + row, r, g, b, (unsigned char)final_alpha);
                }
            }
        }
    }
}

void printf(const void *buffer, unsigned int start_x, unsigned int start_y,
            unsigned char r, unsigned char g, unsigned char b, unsigned char a) {
    if (buffer == (void*)0 || a == 0) return;

    const char *ptr = (const char *)buffer;

    /* Быстрый аппаратный путь: вся строка отправляется на VirtIO GPU одним батчем DRAW_VBO */
    if (virgl_is_pipeline_ready()) {
        if (virgl_draw_text(ptr, start_x, start_y, r, g, b, a) == 0) {
            return;
        }
    }

    unsigned int current_x = start_x;
    for (int i = 0; ptr[i] != '\0'; i++) {
        char c = ptr[i];
        print_char(c, current_x, start_y, r, g, b, a);
        GlyphMetrics glyph = get_glyph_metrics(c);
        current_x += glyph.advance_x;
    }
}

uint32_t measure_text(const char* str) {
    if (!str) return 0;
    uint32_t width = 0;
    for (int i = 0; str[i] != '\0'; i++) {
        GlyphMetrics glyph = get_glyph_metrics(str[i]);
        width += glyph.advance_x;
    }
    return width;
}
