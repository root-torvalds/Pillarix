#pragma once

#include <stdint.h>

typedef struct {
    int width;
    int rows;
    int bitmap_left;
    int bitmap_top;
    int advance_x;
    unsigned int pixel_offset;
} FontGlyphInfo;

int font_get_glyph_info(char c, FontGlyphInfo *out);
const unsigned char *font_get_bitmaps(void);

void print_char(char c, unsigned int start_x, unsigned int start_y, unsigned char r, unsigned char g, unsigned char b, unsigned char a);
void printf(const void *buffer, unsigned int start_x, unsigned int start_y, unsigned char r, unsigned char g, unsigned char b, unsigned char a);
uint32_t measure_text(const char* str);
