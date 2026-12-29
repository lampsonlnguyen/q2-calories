/* SPDX-License-Identifier: GPL-3.0-only */
#include "packs.h"

#include <ctype.h>
#include <fcntl.h>
#include <stdio.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

enum { TEXT_SIZE = 3 + NAME_SIZE + SERVING_SIZE, HEAD = 24, KEEP = 60, BLOCK = 2048, LONGEST = 400000 };

const char *pack_source(int source)
{
    static const char *const names[] = {"", "USDA", "USDA Brands", "Canada CNF", "UK CoFID", "Ciqual", "Open Food Facts"};
    return source > 0 && source < (int)(sizeof names / sizeof *names) ? names[source] : "";
}

static uint32_t u32(const unsigned char *p) { return p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24; }

bool pack_open(struct pack *p, const char *path)
{
    unsigned char head[HEAD];
    memset(p, 0, sizeof *p);
    p->fd = open(path, O_RDONLY | O_CLOEXEC);
    if (p->fd < 0)
        return false;
    off_t size = lseek(p->fd, 0, SEEK_END);
    if (pread(p->fd, head, HEAD, 0) == HEAD && !memcmp(head, "Q2FOOD1", 8)) {
        p->count = u32(head + 8);
        p->words = u32(head + 12);
        p->texts = u32(head + 16);
        /* Whole, or it was cut on its way to the card. */
        if (p->count < 1u << 26 && p->words < 1u << 28 && p->texts < 1u << 30 &&
            HEAD + 4 * (int64_t)p->count + 4 * (int64_t)p->words + p->texts == (int64_t)size && size < INT32_MAX) {
            p->words_at = HEAD + 4 * p->count;
            p->texts_at = p->words_at + 4 * p->words;
            return true;
        }
    }
    close(p->fd);
    p->fd = -1;
    p->count = p->words = 0;
    return false;
}

/* A food's text, with NULs after it; false when the card does not give it. */
static bool read_text(const struct pack *p, uint32_t food, char text[TEXT_SIZE + 2])
{
    unsigned char at[4];
    memset(text, 0, TEXT_SIZE + 2);
    if (food >= p->count || pread(p->fd, at, 4, (off_t)HEAD + 4 * (off_t)food) != 4 || u32(at) >= p->texts)
        return false;
    return pread(p->fd, text, TEXT_SIZE, (off_t)p->texts_at + (off_t)u32(at)) > 3;
}

/* How the name from this word on compares with the typed keys: 0 when it begins with them. */
static int compare(const struct pack *p, uint32_t word, const char *keys, int n)
{
    char text[TEXT_SIZE + 2];
    if (!read_text(p, word >> 6, text) || (word & 63) >= NAME_SIZE)
        return 1;
    const char *name = text + 3 + (word & 63);
    for (int i = 0; i < n; ++i) {
        int have = name[i] ? (unsigned char)typing_key((char)tolower((unsigned char)name[i])) : 0;
        if (have != (unsigned char)keys[i])
            return have - (unsigned char)keys[i];
    }
    return 0;
}

/* The first word that is not before the keys or, with after, the first past all that begin with them. */
static uint32_t bound(const struct pack *p, const char *keys, int n, bool after, uint32_t from)
{
    uint32_t to = p->words;
    while (from < to) {
        uint32_t middle = from + (to - from) / 2;
        unsigned char word[4];
        if (pread(p->fd, word, 4, (off_t)p->words_at + 4 * (off_t)middle) != 4)
            return p->words;
        int order = compare(p, u32(word), keys, n);
        if (order < 0 || (after && !order))
            from = middle + 1;
        else
            to = middle;
    }
    return from;
}

/* The best words are kept: those that begin a name first, then by the food's rank. */
struct best { uint32_t order[KEEP]; int count; };
static void keep(struct best *b, uint32_t word)
{
    uint32_t order = (word & 63 ? 1u << 31 : 0) | word >> 6;
    for (int i = 0; i < b->count; ++i)
        if ((b->order[i] & ~(1u << 31)) == word >> 6) { /* another word of the same name */
            if (order >= b->order[i])
                return;
            memmove(&b->order[i], &b->order[i + 1], (size_t)(--b->count - i) * sizeof *b->order);
            break;
        }
    if (b->count == KEEP && order >= b->order[KEEP - 1])
        return;
    int at = b->count < KEEP ? b->count++ : KEEP - 1;
    for (; at > 0 && b->order[at - 1] > order; --at)
        b->order[at] = b->order[at - 1];
    b->order[at] = order;
}

static void gather(const struct pack *p, const char *keys, int n, struct best *best)
{
    uint32_t from = bound(p, keys, n, false, 0), to = bound(p, keys, n, true, from);
    if (to - from > LONGEST)
        to = from + LONGEST;
    while (from < to) {
        unsigned char words[BLOCK * 4];
        uint32_t some = to - from < BLOCK ? to - from : BLOCK;
        if (pread(p->fd, words, some * 4, (off_t)p->words_at + 4 * (off_t)from) != (ssize_t)(some * 4))
            return;
        for (uint32_t i = 0; i < some; ++i) {
            uint32_t word = u32(words + 4 * i), order = (word & 63 ? 1u << 31 : 0) | word >> 6;
            if (best->count < KEEP || order < best->order[KEEP - 1])
                keep(best, word);
        }
        from += some;
    }
}

int pack_search(const struct pack *p, const struct typing *t, bool corrected, struct food *found, int limit)
{
    char keys[PRESS_LIMIT + 2], text[NAME_SIZE], other[PRESS_LIMIT + 2];
    struct best best = {.count = 0};
    int n = typing_keys(t, keys), count = 0;
    if (!p->count || n < 2)
        return 0;
    typing_text(t, text);
    size_t text_n = strlen(text);
    /* Multi-tap has more presses than letters: what it spells is looked up by the keys of its letters. */
    int letters = 0;
    for (; text[letters]; ++letters)
        other[letters] = typing_key((char)tolower((unsigned char)text[letters]));
    if (!corrected) {
        gather(p, keys, n, &best);
        if (letters != n && letters > 1)
            gather(p, other, letters, &best);
    } else {
        /* Every way to mend one mistake: a key swapped with the next, left out, one too many, or another one. */
        const char *typed[2] = {keys, other};
        int lengths[2] = {n, letters};
        for (int way = letters == n; way < 2; ++way) {
            const char *k = typed[way];
            char try[PRESS_LIMIT + 2];
            int length = lengths[way];
            if (length < 5 || length > 24)
                continue;
            for (int i = 0; i <= length; ++i) {
                if (i + 1 < length && k[i] != k[i + 1]) {
                    memcpy(try, k, (size_t)length);
                    try[i] = k[i + 1], try[i + 1] = k[i];
                    gather(p, try, length, &best);
                }
                if (i < length) {
                    memcpy(try, k, (size_t)i);
                    memcpy(try + i, k + i + 1, (size_t)(length - i - 1));
                    gather(p, try, length - 1, &best);
                }
                for (char c = '2'; c <= '9'; ++c) {
                    memcpy(try, k, (size_t)i);
                    try[i] = c;
                    memcpy(try + i + 1, k + i, (size_t)(length - i));
                    gather(p, try, length + 1, &best);
                    if (i < length && c != k[i]) {
                        memcpy(try, k, (size_t)length);
                        try[i] = c;
                        gather(p, try, length, &best);
                    }
                }
            }
        }
    }
    /* What is spelled as typed comes before what only has the same keys. */
    for (int pass = 0; pass < 2; ++pass)
        for (int i = 0; i < best.count && count < limit; ++i) {
            char whole[TEXT_SIZE + 2];
            if (!read_text(p, best.order[i] & ~(1u << 31), whole))
                continue;
            const char *name = whole + 3, *serving = name + strlen(name) + 1;
            bool spelled = false;
            for (const char *c = name; *c && !spelled; ++c)
                spelled = (c == name || strchr(" -(", c[-1])) && !strncasecmp(c, text, text_n);
            if (spelled != !pass || strlen(name) >= NAME_SIZE || strlen(serving) >= SERVING_SIZE)
                continue;
            struct food *food = &found[count++];
            memset(food, 0, sizeof *food);
            food->cal = (unsigned char)whole[0] | (unsigned char)whole[1] << 8;
            food->cal = food->cal > CAL_LIMIT ? CAL_LIMIT : food->cal;
            food->source = (unsigned char)whole[2];
            strcpy(food->name, name); /* they fit: see above */
            strcpy(food->serving, serving);
        }
    return count;
}
