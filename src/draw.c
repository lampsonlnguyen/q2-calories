/* SPDX-License-Identifier: GPL-3.0-only */
#include "draw.h"
#include "font.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const Face *face(const struct canvas *c, enum role role)
{
    static const Face faces[2][6] = {
        {FACE_R17, FACE_R14, FACE_R17, FACE_R18, FACE_R28, FACE_RD},
        {FACE_H19, FACE_R14, FACE_H15, FACE_H15, FACE_H26, FACE_HD},
    };
    static const Face modern_title = FACE_B18;
    return role == TITLE && c->look->theme == 2 ? &modern_title : &faces[c->look->classic][role];
}

uint32_t blend(uint32_t bg, uint32_t fg, unsigned alpha)
{
    unsigned rb = ((bg & 0xff00ff) * (255 - alpha) + (fg & 0xff00ff) * alpha) >> 8;
    unsigned g = ((bg & 0x00ff00) * (255 - alpha) + (fg & 0x00ff00) * alpha) >> 8;
    return (rb & 0xff00ff) | (g & 0x00ff00);
}

void fill(const struct canvas *c, int x, int y, int w, int h, uint32_t color)
{
    /* Logical (x, y) is (HEIGHT - 1 - y, x) in the Q2 portrait buffer. */
    int top = y < c->top ? c->top : y, end = y + h > c->end ? c->end : y + h;
    for (int column = x < 0 ? 0 : x; column < x + w && column < WIDTH; ++column) {
        uint32_t *row = c->pixels + (unsigned)column * c->stride;
        for (int px = HEIGHT - end; px < HEIGHT - top; ++px)
            row[px] = 0xff000000u | color;
    }
}

static void plot(const struct canvas *c, int x, int y, uint32_t color, unsigned alpha)
{
    if (!alpha || x < 0 || x >= WIDTH || y < c->top || y >= c->end)
        return;
    uint32_t *pixel = &c->pixels[(unsigned)x * c->stride + (unsigned)(HEIGHT - 1 - y)];
    *pixel = 0xff000000u | (alpha == 255 ? color : blend(*pixel, color, alpha));
}

/* Coverage of a rounded box's pixel, four samples each way at the corners. */
static unsigned round_alpha(int x, int y, int w, int h, int radius)
{
    if (x < 0 || y < 0 || x >= w || y >= h)
        return 0;
    int cx = x < radius ? radius : x >= w - radius ? w - radius : -1;
    int cy = y < radius ? radius : y >= h - radius ? h - radius : -1;
    if (cx < 0 || cy < 0)
        return 255;
    int hits = 0, from = 2 * x + 1 - 2 * cx, down = 2 * y + 1 - 2 * cy, away = from * from + down * down;
    if (away <= (2 * radius - 2) * (2 * radius - 2) || away >= (2 * radius + 2) * (2 * radius + 2))
        return away <= radius * radius * 4 ? 255 : 0; /* well inside or outside */
    for (int sy = 0; sy < 4; sy++)
        for (int sx = 0; sx < 4; sx++) {
            int dx = x * 8 + sx * 2 + 1 - cx * 8, dy = y * 8 + sy * 2 + 1 - cy * 8;
            hits += dx * dx + dy * dy <= radius * radius * 64;
        }
    return (unsigned)(hits * 255 / 16);
}

void round_fill(const struct canvas *c, int x, int y, int w, int h, int radius, uint32_t color)
{
    if (y >= c->end || y + h <= c->top)
        return;
    for (int col = 0; col < w; col++) {
        int edge = 0;
        for (unsigned alpha; edge < h / 2 && (alpha = round_alpha(col, edge, w, h, radius)) < 255; ++edge) {
            plot(c, x + col, y + edge, color, alpha);
            plot(c, x + col, y + h - 1 - edge, color, alpha);
        }
        fill(c, x + col, y + edge, 1, h - 2 * edge, color);
    }
}

/* A line with round ends, width px thick (under 5). A pixel is measured only within 3 px of the
 * line's course; most of its box is not even looked at. */
void stroke(const struct canvas *c, int x0, int y0, int x1, int y1, float width, uint32_t color)
{
    int dx = x1 - x0, dy = y1 - y0, length2 = dx * dx + dy * dy;
    int top = (y0 < y1 ? y0 : y1) - 3, bottom = (y0 > y1 ? y0 : y1) + 3;
    int beside = dx ? 3 * abs(dy) / abs(dx) + 5 : bottom - top; /* at least 3 px from the course, in rows */
    for (int x = (x0 < x1 ? x0 : x1) - 3; x <= (x0 > x1 ? x0 : x1) + 3; ++x) {
        int course = y0 + (dx ? (x - x0) * dy / dx : 0);
        int from = course - beside > top ? course - beside : top, to = course + beside < bottom ? course + beside : bottom;
        for (int y = from; y <= to; ++y) {
            int px = x - x0, py = y - y0, off = px * dy - py * dx;
            if ((int64_t)off * off > 9 * (int64_t)length2)
                continue;
            float t = length2 ? (float)(px * dx + py * dy) / (float)length2 : 0;
            t = t < 0 ? 0 : t > 1 ? 1 : t;
            float ax = (float)px - t * (float)dx, ay = (float)py - t * (float)dy;
            float cover = width / 2 + 0.5f - sqrtf(ax * ax + ay * ay);
            plot(c, x, y, color, cover <= 0 ? 0 : cover >= 1 ? 255 : (unsigned)(cover * 255));
        }
    }
}

static int glyph(const Face *f, char c)
{
    unsigned char code = (unsigned char)c;
    if (code < f->first || code > f->last)
        code = f->last > '?' ? '?' : f->first; /* the digits have no question mark */
    return code - f->first;
}

int text_width(const struct canvas *c, enum role role, const char *text)
{
    const Face *f = face(c, role);
    int width = 0;
    for (; *text; ++text)
        width += f->advance[glyph(f, *text)];
    return width;
}

void label(const struct canvas *c, enum role role, enum align align, int x, int y, int w, int h, const char *text, uint32_t color)
{
    if (y >= c->end || y + h <= c->top)
        return;
    const Face *f = face(c, role);
    char cut[96];
    int width = text_width(c, role, text);
    if (width > w && role != DIGITS) {
        int room = w - f->advance[glyph(f, *GLYPH_ELLIPSIS)];
        size_t n = 0;
        for (width = 0; text[n] && n < sizeof cut - 2 && width + f->advance[glyph(f, text[n])] <= room; ++n)
            width += f->advance[glyph(f, text[n])];
        snprintf(cut, sizeof cut, "%.*s" GLYPH_ELLIPSIS, (int)n, text);
        text = cut;
        width = text_width(c, role, text);
    }
    x += align == LEFT ? 0 : align == CENTRE ? (w - width) / 2 : w - width;
    y += (h - f->height) / 2;
    for (; *text; ++text) {
        int index = glyph(f, *text), wide = f->advance[index] + 2;
        const unsigned char *bitmap = f->pixels + f->offset[index];
        for (int row = 0, i = 0; row < f->height; ++row)
            for (int col = 0; col < wide; ++col, ++i)
                plot(c, x - 1 + col, y + row, color, (bitmap[i / 2] >> i % 2 * 4 & 15) * 17u);
        x += wide - 2;
    }
}
