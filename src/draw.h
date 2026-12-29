/* SPDX-License-Identifier: GPL-3.0-only
 * Shapes and text in the Q2's portrait framebuffer, after q2-utilities' src/app.c. */
#ifndef CALORIES_DRAW_H
#define CALORIES_DRAW_H
#include "look.h"

enum { WIDTH = 375, HEIGHT = 320 };
#define MINUS_SIGN "\036"
#define DOT_SIGN "\037"
enum role { BODY, SMALL, TITLE, BUTTON, BIG, DIGITS };
enum align { LEFT, CENTRE, RIGHT };

struct canvas { uint32_t *pixels; unsigned stride; const Look *look; int top, end; /* the rows that are drawn */ };

uint32_t blend(uint32_t under, uint32_t over, unsigned alpha);
void fill(const struct canvas *c, int x, int y, int w, int h, uint32_t color);
void round_fill(const struct canvas *c, int x, int y, int w, int h, int radius, uint32_t color);
void stroke(const struct canvas *c, int x0, int y0, int x1, int y1, float width, uint32_t color);
int text_width(const struct canvas *c, enum role role, const char *text);
/* In a box: centred in its height, cut with an ellipsis to its width. */
void label(const struct canvas *c, enum role role, enum align align, int x, int y, int w, int h, const char *text, uint32_t color);
#endif
