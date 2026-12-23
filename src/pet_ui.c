#include "pet_ui.h"

#include <string.h>

/* Compact 5x7 column-major ASCII bitmap font (0x20..0x7E, bit 0 = top row) */
static const uint8_t FONT_5X7[95][5] = {
    {0x00, 0x00, 0x00, 0x00, 0x00}, /* ' ' */
    {0x00, 0x00, 0x5F, 0x00, 0x00}, /* '!' */
    {0x00, 0x07, 0x00, 0x07, 0x00}, /* '"' */
    {0x14, 0x7F, 0x14, 0x7F, 0x14}, /* '#' */
    {0x24, 0x2A, 0x7F, 0x2A, 0x12}, /* '$' */
    {0x23, 0x13, 0x08, 0x64, 0x62}, /* '%' */
    {0x36, 0x49, 0x55, 0x22, 0x50}, /* '&' */
    {0x00, 0x05, 0x03, 0x00, 0x00}, /* ''' */
    {0x00, 0x1C, 0x22, 0x41, 0x00}, /* '(' */
    {0x00, 0x41, 0x22, 0x1C, 0x00}, /* ')' */
    {0x14, 0x08, 0x3E, 0x08, 0x14}, /* '*' */
    {0x08, 0x08, 0x3E, 0x08, 0x08}, /* '+' */
    {0x00, 0x50, 0x30, 0x00, 0x00}, /* ',' */
    {0x08, 0x08, 0x08, 0x08, 0x08}, /* '-' */
    {0x00, 0x60, 0x60, 0x00, 0x00}, /* '.' */
    {0x20, 0x10, 0x08, 0x04, 0x02}, /* '/' */
    {0x3E, 0x51, 0x49, 0x45, 0x3E}, /* '0' */
    {0x00, 0x42, 0x7F, 0x40, 0x00}, /* '1' */
    {0x42, 0x61, 0x51, 0x49, 0x46}, /* '2' */
    {0x21, 0x41, 0x45, 0x4B, 0x31}, /* '3' */
    {0x18, 0x14, 0x12, 0x7F, 0x10}, /* '4' */
    {0x27, 0x45, 0x45, 0x45, 0x39}, /* '5' */
    {0x3C, 0x4A, 0x49, 0x49, 0x30}, /* '6' */
    {0x01, 0x71, 0x09, 0x05, 0x03}, /* '7' */
    {0x36, 0x49, 0x49, 0x49, 0x36}, /* '8' */
    {0x06, 0x49, 0x49, 0x29, 0x1E}, /* '9' */
    {0x00, 0x36, 0x36, 0x00, 0x00}, /* ':' */
    {0x00, 0x56, 0x36, 0x00, 0x00}, /* ';' */
    {0x08, 0x14, 0x22, 0x41, 0x00}, /* '<' */
    {0x14, 0x14, 0x14, 0x14, 0x14}, /* '=' */
    {0x00, 0x41, 0x22, 0x14, 0x08}, /* '>' */
    {0x02, 0x01, 0x51, 0x09, 0x06}, /* '?' */
    {0x32, 0x49, 0x79, 0x41, 0x3E}, /* '@' */
    {0x7E, 0x11, 0x11, 0x11, 0x7E}, /* 'A' */
    {0x7F, 0x49, 0x49, 0x49, 0x36}, /* 'B' */
    {0x3E, 0x41, 0x41, 0x41, 0x22}, /* 'C' */
    {0x7F, 0x41, 0x41, 0x22, 0x1C}, /* 'D' */
    {0x7F, 0x49, 0x49, 0x49, 0x41}, /* 'E' */
    {0x7F, 0x09, 0x09, 0x09, 0x01}, /* 'F' */
    {0x3E, 0x41, 0x49, 0x49, 0x7A}, /* 'G' */
    {0x7F, 0x08, 0x08, 0x08, 0x7F}, /* 'H' */
    {0x00, 0x41, 0x7F, 0x41, 0x00}, /* 'I' */
    {0x20, 0x40, 0x41, 0x3F, 0x01}, /* 'J' */
    {0x7F, 0x08, 0x14, 0x22, 0x41}, /* 'K' */
    {0x7F, 0x40, 0x40, 0x40, 0x40}, /* 'L' */
    {0x7F, 0x02, 0x0C, 0x02, 0x7F}, /* 'M' */
    {0x7F, 0x04, 0x08, 0x10, 0x7F}, /* 'N' */
    {0x3E, 0x41, 0x41, 0x41, 0x3E}, /* 'O' */
    {0x7F, 0x09, 0x09, 0x09, 0x06}, /* 'P' */
    {0x3E, 0x41, 0x51, 0x21, 0x5E}, /* 'Q' */
    {0x7F, 0x09, 0x19, 0x29, 0x46}, /* 'R' */
    {0x46, 0x49, 0x49, 0x49, 0x31}, /* 'S' */
    {0x01, 0x01, 0x7F, 0x01, 0x01}, /* 'T' */
    {0x3F, 0x40, 0x40, 0x40, 0x3F}, /* 'U' */
    {0x1F, 0x20, 0x40, 0x20, 0x1F}, /* 'V' */
    {0x3F, 0x40, 0x38, 0x40, 0x3F}, /* 'W' */
    {0x63, 0x14, 0x08, 0x14, 0x63}, /* 'X' */
    {0x07, 0x08, 0x70, 0x08, 0x07}, /* 'Y' */
    {0x61, 0x51, 0x49, 0x45, 0x43}, /* 'Z' */
    {0x00, 0x7F, 0x41, 0x41, 0x00}, /* '[' */
    {0x02, 0x04, 0x08, 0x10, 0x20}, /* '\' */
    {0x00, 0x41, 0x41, 0x7F, 0x00}, /* ']' */
    {0x04, 0x02, 0x01, 0x02, 0x04}, /* '^' */
    {0x40, 0x40, 0x40, 0x40, 0x40}, /* '_' */
    {0x00, 0x01, 0x02, 0x04, 0x00}, /* '`' */
    {0x20, 0x54, 0x54, 0x54, 0x78}, /* 'a' */
    {0x7F, 0x48, 0x44, 0x44, 0x38}, /* 'b' */
    {0x38, 0x44, 0x44, 0x44, 0x20}, /* 'c' */
    {0x38, 0x44, 0x44, 0x48, 0x7F}, /* 'd' */
    {0x38, 0x54, 0x54, 0x54, 0x18}, /* 'e' */
    {0x08, 0x7E, 0x09, 0x01, 0x02}, /* 'f' */
    {0x0C, 0x52, 0x52, 0x52, 0x3E}, /* 'g' */
    {0x7F, 0x08, 0x04, 0x04, 0x78}, /* 'h' */
    {0x00, 0x44, 0x7D, 0x40, 0x00}, /* 'i' */
    {0x20, 0x40, 0x44, 0x3D, 0x00}, /* 'j' */
    {0x7F, 0x10, 0x28, 0x44, 0x00}, /* 'k' */
    {0x00, 0x41, 0x7F, 0x40, 0x00}, /* 'l' */
    {0x7C, 0x04, 0x18, 0x04, 0x78}, /* 'm' */
    {0x7C, 0x08, 0x04, 0x04, 0x78}, /* 'n' */
    {0x38, 0x44, 0x44, 0x44, 0x38}, /* 'o' */
    {0x7C, 0x14, 0x14, 0x14, 0x08}, /* 'p' */
    {0x08, 0x14, 0x14, 0x18, 0x7C}, /* 'q' */
    {0x7C, 0x08, 0x04, 0x04, 0x08}, /* 'r' */
    {0x48, 0x54, 0x54, 0x54, 0x20}, /* 's' */
    {0x04, 0x3F, 0x44, 0x40, 0x20}, /* 't' */
    {0x3C, 0x40, 0x40, 0x20, 0x7C}, /* 'u' */
    {0x1C, 0x20, 0x40, 0x20, 0x1C}, /* 'v' */
    {0x3C, 0x40, 0x30, 0x40, 0x3C}, /* 'w' */
    {0x44, 0x28, 0x10, 0x28, 0x44}, /* 'x' */
    {0x0C, 0x50, 0x50, 0x50, 0x3C}, /* 'y' */
    {0x44, 0x64, 0x54, 0x4C, 0x44}, /* 'z' */
    {0x00, 0x08, 0x36, 0x41, 0x00}, /* '{' */
    {0x00, 0x00, 0x7F, 0x00, 0x00}, /* '|' */
    {0x00, 0x41, 0x36, 0x08, 0x00}, /* '}' */
    {0x10, 0x08, 0x08, 0x10, 0x08}  /* '~' */
};

/*
 * 32x32 monochrome cat-buddy sprites.
 * Rows 0..4 stay clear on the base silhouette so the LV.3 crown sits cleanly.
 */
static const char *const SPRITE_NORMAL[32] = {
    "................................",
    "................................",
    "................................",
    "................................",
    "................................",
    "......##................##......",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#......#..........#......#...",
    "...#........................#...",
    "..#..........................#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#......###........###......#..",
    "..#.....#.##........##.#.....#..",
    "..#.....####........####.....#..",
    "..#......##..........##......#..",
    "..#..........................#..",
    "..#............##............#..",
    "...#.........#.##.#.........#...",
    "...#..........####..........#...",
    "....#......................#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    "........#..............#........",
    ".......#...#........#...#.......",
    ".......#...#........#...#.......",
    "........###..######..###........",
    "................................",
    "................................"
};

static const char *const SPRITE_HAPPY[32] = {
    "................................",
    "................................",
    "................................",
    "................................",
    "................................",
    "......##................##......",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#........................#...",
    "...#..#..................#..#...",
    "..#..###................###..#..",
    "..#...#..................#...#..",
    "..#..........................#..",
    "..#......##..........##......#..",
    "..#.....#..#........#..#.....#..",
    "..#....#....#......#....#....#..",
    "..#..........................#..",
    "..#...##................##...#..",
    "...#...........##...........#...",
    "...#........#..##..#........#...",
    "....#........######........#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    ".......#................#.......",
    "......#..#.#........#.#..#......",
    "......#...#..........#...#......",
    ".......###...######...###.......",
    "................................",
    "................................",
    "................................"
};

static const char *const SPRITE_HUNGRY[32] = {
    "................................",
    "................................",
    "................................",
    "................................",
    "................................",
    "......##................##......",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#........................#...",
    "...#........................#...",
    "..#..........................#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#......###........###......#..",
    "..#.....#..#........#..#.....#..",
    "..#.....#.##........##.#.....#..",
    "..#......##..........##......#..",
    "..#..........................#..",
    "..#...........####...........#..",
    "...#.........#....#.........#...",
    "...#.........#....#.........#...",
    "....#.........####.........#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    "........#..#........#..#........",
    ".......#...#........#...#.......",
    ".......#...#........#...#.......",
    "........###..######..###........",
    "................................",
    "................................"
};

static const char *const SPRITE_SLEEPY[32] = {
    "................................",
    "................................",
    "........................####....",
    "..........................#.....",
    ".........................#......",
    "......##................####....",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#........................#...",
    "...#........................#...",
    "..#..........................#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#.....#####......#####.....#..",
    "..#......###........###......#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#..........................#..",
    "...#..........####..........#...",
    "...#..........#..#..........#...",
    "....#..........##..........#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    "........#..............#........",
    ".......#...#........#...#.......",
    ".......#...#........#...#.......",
    "........###..######..###........",
    "................................",
    "................................"
};

static const char *const SPRITE_UNCOMFORT[32] = {
    "................................",
    "................................",
    "................................",
    "................................",
    "............................#...",
    "......##................##.#.#..",
    ".....#..#..............#..##.#..",
    "....#....#............#....##...",
    "....#.....############.....#....",
    "...#........................#...",
    "...#........................#...",
    "..#..........................#..",
    "..#..........................#..",
    "..#......###........###......#..",
    "..#.....#..............#.....#..",
    "..#.....####........####.....#..",
    "..#......##..........##......#..",
    "..#..........................#..",
    "..#..........................#..",
    "..#.........##.##.##.........#..",
    "...#.......#..#..#..#.......#...",
    "...#........................#...",
    "....#......................#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    "........#..............#........",
    ".......#...#........#...#.......",
    ".......#...#........#...#.......",
    "........###..######..###........",
    "................................",
    "................................"
};

static const char *const SPRITE_SICK[32] = {
    "................................",
    "................................",
    "................................",
    "................................",
    "................................",
    "......##................##......",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#........................#...",
    "...#........................#...",
    "..#..........................#..",
    "..#..........................#..",
    "..#.....#...#......#...#.....#..",
    "..#......#.#........#.#......#..",
    "..#.......#..........#.......#..",
    "..#......#.#........#.#......#..",
    "..#.....#...#......#...#.....#..",
    "..#..........................#..",
    "..#..........######..........#..",
    "...#........#......#........#...",
    "...#........................#...",
    "....#......................#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    "........#..............#........",
    ".......#...#........#...#.......",
    ".......#...#........#...#.......",
    "........###..######..###........",
    "................................",
    "................................"
};

static const char *const SPRITE_SCARED[32] = {
    "................................",
    "....#......................#....",
    "....#......................#....",
    "................................",
    "....#......................#....",
    "......##................##......",
    ".....#..#..............#..#.....",
    "....#....#............#....#....",
    "....#.....############.....#....",
    "...#........................#...",
    "...#........................#...",
    "..#..........................#..",
    "..#......####......####......#..",
    "..#.....#....#....#....#.....#..",
    "..#.....#.###......###.#.....#..",
    "..#.....#.###......###.#.....#..",
    "..#.....#....#....#....#.....#..",
    "..#......####......####......#..",
    "..#..........................#..",
    "..#...........####...........#..",
    "...#.........#....#.........#...",
    "...#.........#....#.........#...",
    "....#.........####.........#....",
    ".....#....................#.....",
    "......###..............###......",
    "........################........",
    ".......#................#.......",
    "......#...#..........#...#......",
    "......#...#..........#...#......",
    ".......###...######...###.......",
    "................................",
    "................................"
};

static const char *const OVERLAY_LV2_BOW[5] = {
    ".......##.##........",
    "......#######.......",
    ".......##.##........",
    "....................",
    "...................."
};

static const char *const OVERLAY_LV3_CROWN[5] = {
    ".....#...##...#.....",
    ".....##.#..#.##.....",
    ".....##########.....",
    ".....#..#..#..#.....",
    ".....##########....."
};

static void fb_set_pixel(uint8_t buf[OLED_PAGES][OLED_WIDTH], int x, int y, bool on) {
    if (x < 0 || x >= (int)OLED_WIDTH || y < 0 || y >= (int)OLED_HEIGHT) {
        return;
    }
    uint8_t page = (uint8_t)(y >> 3);
    uint8_t mask = (uint8_t)(1U << (y & 7));
    if (on) {
        buf[page][x] |= mask;
    } else {
        buf[page][x] &= (uint8_t)(~mask);
    }
}

static void fb_fill_rect(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                         int x, int y, int w, int h, bool on) {
    for (int dy = 0; dy < h; dy++) {
        for (int dx = 0; dx < w; dx++) {
            fb_set_pixel(buf, x + dx, y + dy, on);
        }
    }
}

static void fb_draw_rect(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                         int x, int y, int w, int h, bool on) {
    if (w <= 0 || h <= 0) {
        return;
    }
    for (int dx = 0; dx < w; dx++) {
        fb_set_pixel(buf, x + dx, y, on);
        fb_set_pixel(buf, x + dx, y + h - 1, on);
    }
    for (int dy = 0; dy < h; dy++) {
        fb_set_pixel(buf, x, y + dy, on);
        fb_set_pixel(buf, x + w - 1, y + dy, on);
    }
}

static void fb_draw_hline(uint8_t buf[OLED_PAGES][OLED_WIDTH], int x0, int x1, int y) {
    for (int x = x0; x <= x1; x++) {
        fb_set_pixel(buf, x, y, true);
    }
}

static void fb_draw_char(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                         int x, int y, char c, bool fg_on) {
    if (c < 0x20 || c > 0x7E) {
        c = '?';
    }
    const uint8_t *glyph = FONT_5X7[(unsigned char)c - 0x20];
    for (int col = 0; col < 5; col++) {
        uint8_t bits = glyph[col];
        for (int row = 0; row < 7; row++) {
            bool on = ((bits >> row) & 1U) != 0U;
            if (on) {
                fb_set_pixel(buf, x + col, y + row, fg_on);
            }
        }
    }
}

static void fb_draw_text(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                         int x, int y, const char *str, bool fg_on) {
    if (str == NULL) {
        return;
    }
    int cx = x;
    for (size_t i = 0; str[i] != '\0'; i++) {
        if (cx + 5 > (int)OLED_WIDTH) {
            break;
        }
        fb_draw_char(buf, cx, y, str[i], fg_on);
        cx += 6;
    }
}

static void fb_draw_text_carousel(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                                  int x, int y, const char *str,
                                  int clip_x0, int clip_x1,
                                  int inv_x0, int inv_x1) {
    if (str == NULL) {
        return;
    }
    int cx = x;
    for (size_t i = 0; str[i] != '\0'; i++) {
        char c = str[i];
        if (c < 0x20 || c > 0x7E) {
            c = '?';
        }
        const uint8_t *glyph = FONT_5X7[(unsigned char)c - 0x20];
        for (int col = 0; col < 5; col++) {
            int px = cx + col;
            if (px < clip_x0 || px > clip_x1) {
                continue;
            }
            bool fg_on = (px < inv_x0 || px > inv_x1);
            uint8_t bits = glyph[col];
            for (int row = 0; row < 7; row++) {
                if (((bits >> row) & 1U) != 0U) {
                    fb_set_pixel(buf, px, y + row, fg_on);
                }
            }
        }
        cx += 6;
    }
}

static const char *const *sprite_for_mood(PetMood mood) {
    switch (mood) {
        case MOOD_HAPPY:     return SPRITE_HAPPY;
        case MOOD_HUNGRY:    return SPRITE_HUNGRY;
        case MOOD_SLEEPY:    return SPRITE_SLEEPY;
        case MOOD_UNCOMFORT: return SPRITE_UNCOMFORT;
        case MOOD_SICK:      return SPRITE_SICK;
        case MOOD_SCARED:    return SPRITE_SCARED;
        case MOOD_NORMAL:
        default:             return SPRITE_NORMAL;
    }
}

static void draw_sprite_32x32(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                              int ox, int oy,
                              const PetState *pet,
                              uint8_t anim_frame) {
    const char *const *rows = sprite_for_mood(pet->mood);
    int bob_y = (int)(anim_frame & 1U);

    for (int r = 0; r < 32; r++) {
        int dy = r + bob_y;
        if (dy >= 32) {
            continue;
        }
        const char *line = rows[r];
        for (int c = 0; c < 32; c++) {
            if (line[c] == '#') {
                fb_set_pixel(buf, ox + c, oy + dy, true);
            }
        }
    }

    /* Blink animation on NORMAL alternate frame */
    if (pet->mood == MOOD_NORMAL && (anim_frame & 3U) == 3U) {
        fb_fill_rect(buf, ox + 8, oy + 14 + bob_y, 5, 4, false);
        fb_fill_rect(buf, ox + 19, oy + 14 + bob_y, 5, 4, false);
        fb_draw_hline(buf, ox + 8, ox + 12, oy + 16 + bob_y);
        fb_draw_hline(buf, ox + 19, ox + 23, oy + 16 + bob_y);
    }

    /* Level accessory overlays (lightweight growth progression) */
    if (pet->level == 2U) {
        for (int r = 0; r < 3; r++) {
            for (int c = 0; c < 20; c++) {
                if (OVERLAY_LV2_BOW[r][c] == '#') {
                    fb_set_pixel(buf, ox + 6 + c, oy + 24 + r + bob_y, true);
                }
            }
        }
    } else if (pet->level >= 3U) {
        for (int r = 0; r < 5; r++) {
            for (int c = 0; c < 20; c++) {
                if (OVERLAY_LV3_CROWN[r][c] == '#') {
                    fb_set_pixel(buf, ox + 6 + c, oy + r + bob_y, true);
                }
            }
        }
    }
}

static void draw_stat_bar(uint8_t buf[OLED_PAGES][OLED_WIDTH],
                          int y,
                          const char *label,
                          float val) {
    int ival = (int)(val + 0.5f);
    if (ival < 0) {
        ival = 0;
    }
    if (ival > 100) {
        ival = 100;
    }

    fb_draw_text(buf, 37, y, label, true);
    fb_draw_rect(buf, 57, y, 49, 7, true);
    int fill_w = (ival * 45) / 100;
    if (fill_w > 0) {
        fb_fill_rect(buf, 59, y + 2, fill_w, 3, true);
    }

    char num[8];
    snprintf(num, sizeof(num), "%3d", ival);
    fb_draw_text(buf, 108, y, num, true);
}

static const char *status_line_for_mood(const PetState *pet) {
    if (pet->toast[0] != '\0') {
        return pet->toast;
    }
    switch (pet->mood) {
        case MOOD_SCARED:    return "WARN: SCARED!";
        case MOOD_SICK:      return "WARN: SICK! FEED+REST";
        case MOOD_SLEEPY:    return "WARN: SLEEPY! REST";
        case MOOD_HUNGRY:    return "WARN: HUNGRY! FEED";
        case MOOD_UNCOMFORT: return "WARN: UNCOMF! HOT/WET";
        default:             return NULL;
    }
}

static int clamp_int(int v, int lo, int hi) {
    if (v < lo) {
        return lo;
    }
    if (v > hi) {
        return hi;
    }
    return v;
}

void pet_ui_init(OledCanvas *canvas) {
    if (canvas == NULL) {
        return;
    }
    memset(canvas->buf, 0, sizeof(canvas->buf));
    canvas->dirty_pages = 0xFFU;
}

void pet_ui_render(OledCanvas *canvas, const PetState *pet, uint8_t anim_frame) {
    if (canvas == NULL || pet == NULL) {
        return;
    }

    uint8_t next_buf[OLED_PAGES][OLED_WIDTH];
    memset(next_buf, 0, sizeof(next_buf));

    /* Top bar: y=0..7 (strictly <= 21 chars) */
    char top[24];
    int lvl = clamp_int((int)pet->level, 1, 9);
    if (pet->sht20_ok) {
        int tc = clamp_int((int)(pet->temp_c + 0.5f), -9, 99);
        int hr = clamp_int((int)(pet->hum_rh + 0.5f), 0, 99);
        int ci = clamp_int((int)(pet->comfort_index + 0.5f), 0, 100);
        snprintf(top, sizeof(top), "LV.%d %2dC %2d%% CI:%d", lvl, tc, hr, ci);
    } else {
        snprintf(top, sizeof(top), "LV.%d T:-- H:-- ERR", lvl);
    }
    fb_draw_text(next_buf, 1, 0, top, true);

    /* Divider y=9 */
    fb_draw_hline(next_buf, 0, (int)OLED_WIDTH - 1, 9);

    /* Middle region: left 32x32 sprite + right 4 stat bars */
    draw_sprite_32x32(next_buf, 2, 11, pet, anim_frame);
    draw_stat_bar(next_buf, 11, "SAT", pet->satiety);
    draw_stat_bar(next_buf, 19, "HAP", pet->happiness);
    draw_stat_bar(next_buf, 27, "ENG", pet->energy);
    draw_stat_bar(next_buf, 35, "AFF", pet->affinity);

    /* Divider y=44 */
    fb_draw_hline(next_buf, 0, (int)OLED_WIDTH - 1, 44);

    /* Status / warning / toast row y=46..52 */
    const char *msg = status_line_for_mood(pet);
    if (msg != NULL) {
        fb_draw_text(next_buf, 1, 46, msg, true);
    } else {
        char info[24];
        int vit = clamp_int((int)(pet->vitality + 0.5f), 0, 100);
        snprintf(info, sizeof(info), "MOOD:%-6s VIT:%3d", pet_mood_name(pet->mood), vit);
        fb_draw_text(next_buf, 1, 46, info, true);
    }

    /* Bottom flowing circular carousel menu y=55..63 */
    static const char *const labels[MENU_COUNT] = {"Feed", "Play", "Rest", "Reset"};
    static const int box_x0 = 44;
    static const int box_x1 = 83; /* width = 40 px */
    static const int clip_x0 = 8;
    static const int clip_x1 = 119;

    fb_fill_rect(next_buf, box_x0, 55, (box_x1 - box_x0) + 1, 9, true);

    for (int offset = -1; offset <= 2; offset++) {
        int idx = ((int)pet->selected_menu + offset + (int)MENU_COUNT) % (int)MENU_COUNT;
        const char *lbl = labels[idx];
        int text_w = (int)strlen(lbl) * 6 - 1;
        int center_x = 64 + offset * MENU_ITEM_STRIDE_PX + (int)pet->menu_scroll_px;
        int text_x = center_x - text_w / 2;
        fb_draw_text_carousel(next_buf, text_x, 56, lbl,
                              clip_x0, clip_x1, box_x0, box_x1);
    }

    /* Clear edge margins and draw circular scroll indicator arrows */
    fb_fill_rect(next_buf, 0, 55, 8, 9, false);
    fb_fill_rect(next_buf, 120, 55, 8, 9, false);
    fb_draw_char(next_buf, 1, 56, '<', true);
    fb_draw_char(next_buf, 122, 56, '>', true);

    /* Track changed pages so OLED flush sends only dirty pages over I2C2 */
    for (uint8_t p = 0; p < OLED_PAGES; p++) {
        if (memcmp(canvas->buf[p], next_buf[p], OLED_WIDTH) != 0) {
            memcpy(canvas->buf[p], next_buf[p], OLED_WIDTH);
            canvas->dirty_pages |= (uint8_t)(1U << p);
        }
    }
}

void pet_ui_dump_ascii(const OledCanvas *canvas, FILE *out) {
    if (canvas == NULL || out == NULL) {
        return;
    }

    fputc('+', out);
    for (uint32_t x = 0; x < OLED_WIDTH; x++) {
        fputc('-', out);
    }
    fputs("+\n", out);

    /* Render 2 vertical pixels per terminal row using ASCII shading */
    for (uint32_t y = 0; y < OLED_HEIGHT; y += 2U) {
        fputc('|', out);
        for (uint32_t x = 0; x < OLED_WIDTH; x++) {
            uint8_t p0 = (uint8_t)(y >> 3);
            uint8_t b0 = (uint8_t)(1U << (y & 7U));
            uint8_t p1 = (uint8_t)((y + 1U) >> 3);
            uint8_t b1 = (uint8_t)(1U << ((y + 1U) & 7U));
            bool top = (canvas->buf[p0][x] & b0) != 0U;
            bool bot = (canvas->buf[p1][x] & b1) != 0U;
            if (top && bot) {
                fputc('#', out);
            } else if (top) {
                fputc('^', out);
            } else if (bot) {
                fputc('_', out);
            } else {
                fputc(' ', out);
            }
        }
        fputs("|\n", out);
    }

    fputc('+', out);
    for (uint32_t x = 0; x < OLED_WIDTH; x++) {
        fputc('-', out);
    }
    fputs("+\n", out);
}
