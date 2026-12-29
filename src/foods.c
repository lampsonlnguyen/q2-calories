/* SPDX-License-Identifier: GPL-3.0-only */
#include "foods.h"
#include "files.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static unsigned next_letter(const unsigned char **text)
{
    const unsigned char *p = *text;
    unsigned code = *p++;
    int more = code < 0x80 ? 0 : code < 0xc0 ? -1 : code < 0xe0 ? 1 : code < 0xf0 ? 2 : 3;
    if (more > 0)
        code &= 0x3fu >> more;
    for (; more > 0 && (*p & 0xc0) == 0x80; --more)
        code = code << 6 | (*p++ & 0x3fu);
    *text = p;
    return more ? 0xfffd : code;
}

void plain_text(char *out, size_t size, const char *text)
{
    static const struct { unsigned short first, last; const char *with; } plain[] = {
        {0xa0, 0xa0, " "},
        {0xc0, 0x17f, "AAAAAA?CEEEEIIIIDNOOOOOxOUUUUY??aaaaaa?ceeeeiiiidnooooo/ouuuuy?y"
                      "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHhIiIiIiIiIi??JjKkkLlLlLlLlLlNnNnNnnNnOoOoOo??RrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUuWwYyYZzZzZzs"},
        {0x1a0, 0x1a1, "Oo"}, {0x1af, 0x1b0, "Uu"}, {0x218, 0x21b, "SsTt"},
        {0x1ea0, 0x1ef9, "AaAaAaAaAaAaAaAaAaAaAaAaEeEeEeEeEeEeEeEeIiIiOoOoOoOoOoOoOoOoOoOoOoOoUuUuUuUuUuUuUuYyYyYyYy"},
        {0x2010, 0x2015, "------"}, {0x2018, 0x201f, "''''\"\"\"\""},
    };
    const unsigned char *p = (const unsigned char *)text;
    size_t n = 0;
    while (*p && n + 1 < size) {
        unsigned code = next_letter(&p);
        if (code >= 0x300 && code < 0x370)
            continue; /* an accent of its own */
        char c = code >= 0x20 && code < 0x7f ? (char)code : '?';
        for (size_t i = 0; code >= 0x80 && i < sizeof plain / sizeof *plain; ++i)
            if (code >= plain[i].first && code <= plain[i].last)
                c = plain[i].with[code - plain[i].first];
        out[n++] = c;
    }
    out[n] = '\0';
}

static void folded(char out[NAME_SIZE], const char *name)
{
    plain_text(out, NAME_SIZE, name);
    for (char *c = out; *c; ++c)
        *c = (char)tolower((unsigned char)*c);
}

bool same_name(const char *a, const char *b)
{
    char x[NAME_SIZE], y[NAME_SIZE];
    folded(x, a);
    folded(y, b);
    return !strcmp(x, y);
}

/* "in<TAB>Apple<TAB>95<TAB>1 medium", the last part optional */
static bool read_food(char *line, struct food *food)
{
    char *part[4] = {line, NULL, NULL, NULL};
    for (int i = 1; i < 4 && part[i - 1]; ++i)
        if ((part[i] = strchr(part[i - 1], '\t')))
            *part[i]++ = '\0';
    if (!part[2] || (strcmp(part[0], "in") && strcmp(part[0], "out")) || !*part[1] || strlen(part[1]) >= NAME_SIZE)
        return false;
    int cal = read_calories(part[2]);
    if (cal < 0)
        return false;
    food->source = 0;
    food->out = *part[0] == 'o';
    food->cal = cal;
    snprintf(food->name, sizeof food->name, "%s", part[1]);
    snprintf(food->serving, sizeof food->serving, "%s", part[3] ? part[3] : "");
    return true;
}

static int find(const struct food *list, int count, const char *name, bool out)
{
    for (int i = 0; i < count; ++i)
        if (list[i].out == out && same_name(list[i].name, name))
            return i;
    return -1;
}

void foods_load(struct foods *f, const char *built_in, const char *mine)
{
    memset(f, 0, sizeof *f);
    snprintf(f->path, sizeof f->path, "%s", mine);
    bool ok;
    char *text = read_file(built_in, &ok), *rest = text;
    for (char *line; (line = next_line(&rest)) && f->built_in_count < BUILT_IN_LIMIT;)
        f->built_in_count += read_food(line, &f->built_in[f->built_in_count]);
    free(text);
    rest = text = read_file(mine, &ok);
    f->locked = !ok;
    for (char *line; (line = next_line(&rest));) {
        char whole[256];
        struct food food;
        size_t length = strlen(line);
        snprintf(whole, sizeof whole, "%s", line);
        if (read_food(line, &food)) {
            if (f->mine_count == MINE_LIMIT)
                f->locked = true; /* saving would lose the ones past the end */
            else if (find(f->mine, f->mine_count, food.name, food.out) < 0)
                f->mine[f->mine_count++] = food;
        } else if (length && (length >= sizeof whole || !keep_line(f->other, sizeof f->other, whole)))
            f->locked = true;
    }
    free(text);
}

bool foods_save(struct foods *f)
{
    if (f->locked)
        return false;
    FILE *file = save_begin(f->path);
    if (!file)
        return false;
    fputs(f->other, file);
    for (int i = 0; i < f->mine_count; ++i) {
        const struct food *food = &f->mine[i];
        fprintf(file, "%s\t%s\t%d%s%s\n", food->out ? "out" : "in", food->name, food->cal, *food->serving ? "\t" : "", food->serving);
    }
    return save_end(file, f->path);
}

const struct food *foods_built_in(const struct foods *f, const char *name, bool out)
{
    int i = find(f->built_in, f->built_in_count, name, out);
    return i < 0 ? NULL : &f->built_in[i];
}

const struct food *foods_find(const struct foods *f, const char *name, bool out)
{
    int i = find(f->mine, f->mine_count, name, out);
    return i < 0 ? foods_built_in(f, name, out) : &f->mine[i];
}

void foods_use(struct foods *f, const char *name, bool out, int cal)
{
    struct food food = {.out = out, .cal = cal};
    int i = find(f->mine, f->mine_count, name, out);
    if (i >= 0)
        food = f->mine[i];
    else if (f->mine_count == MINE_LIMIT)
        return;
    else {
        snprintf(food.name, sizeof food.name, "%s", name);
        i = f->mine_count++;
    }
    food.cal = cal;
    memmove(&f->mine[1], &f->mine[0], (size_t)i * sizeof food);
    f->mine[0] = food;
}

void foods_forget(struct foods *f, int i)
{
    if (i < 0 || i >= f->mine_count)
        return;
    --f->mine_count;
    memmove(&f->mine[i], &f->mine[i + 1], (size_t)(f->mine_count - i) * sizeof f->mine[0]);
}

const char *typing_letters(char key)
{
    static const char *const letters[] = {"-'&.,", "abc", "def", "ghi", "jkl", "mno", "pqrs", "tuv", "wxyz"};
    return key >= '1' && key <= '9' ? letters[key - '1'] : key == ' ' ? " " : "";
}

void typing_text(const struct typing *t, char out[NAME_SIZE])
{
    int n = 0;
    for (int i = 0; i < t->count && n < NAME_SIZE - 1;) {
        const struct press *press = &t->at[i++];
        int turns = 0;
        while (i < t->count && t->at[i].again)
            ++i, ++turns;
        const char *letters = typing_letters(press->key);
        char c = press->digit ? press->key : letters[(size_t)turns % strlen(letters)];
        out[n] = !n || out[n - 1] == ' ' ? (char)toupper((unsigned char)c) : c;
        ++n;
    }
    out[n] = '\0';
}

/* A character as the key that types it. A digit's own code is apart from its key's. */
char typing_key(char c)
{
    if (c >= 'a' && c <= 'z')
        return "22233344455566677778889999"[c - 'a'];
    return c >= '0' && c <= '9' ? (char)(c + 64) : c == ' ' ? ' ' : '1';
}

int typing_keys(const struct typing *t, char out[PRESS_LIMIT + 2])
{
    for (int i = 0; i < t->count; ++i)
        out[i] = t->at[i].digit ? (char)(t->at[i].key + 64) : t->at[i].key;
    out[t->count] = '\0';
    return t->count;
}

/* The mistakes (one letter wrong, missing, too many, or two swapped) between typed and the best beginning of name. */
static int mistakes(const char *typed, int n, const char *name, int limit)
{
    int rows[3][NAME_SIZE + 1] = {{0}}, m = (int)strlen(name);
    if (m > n + limit)
        m = n + limit;
    int *before = rows[0], *last = rows[1], *now = rows[2];
    for (int j = 0; j <= m; ++j)
        last[j] = j;
    for (int i = 1; i <= n; ++i) {
        int best = now[0] = i;
        for (int j = 1; j <= m; ++j) {
            int cost = last[j - 1] + (typed[i - 1] != name[j - 1]);
            if (last[j] + 1 < cost) cost = last[j] + 1;
            if (now[j - 1] + 1 < cost) cost = now[j - 1] + 1;
            if (i > 1 && j > 1 && typed[i - 1] == name[j - 2] && typed[i - 2] == name[j - 1] && before[j - 2] + 1 < cost)
                cost = before[j - 2] + 1;
            now[j] = cost;
            if (cost < best) best = cost;
        }
        if (best > limit)
            return best;
        int *free_row = before;
        before = last;
        last = now;
        now = free_row;
    }
    int best = last[0];
    for (int j = 1; j <= m; ++j)
        if (last[j] < best) best = last[j];
    return best;
}

struct query { char text[NAME_SIZE], keys[PRESS_LIMIT + 2]; int text_n, keys_n; };

/* How good a match is, lower being better; -1 for none. What begins the name comes before what begins a later word: quick
 * presses of one key are a letter in one reading and several in the other, and both should be in sight. */
static int rate(const struct query *q, const char *food_name, struct match *match)
{
    char name[NAME_SIZE], keys[NAME_SIZE];
    folded(name, food_name);
    int n = (int)strlen(name), best = -1;
    for (int i = 0; i <= n; ++i)
        keys[i] = name[i] ? typing_key(name[i]) : '\0';
    if (!strcmp(name, q->text)) {
        match->how = BY_TEXT;
        return 0;
    }
    for (int i = 0; i < n; ++i) {
        if (i && name[i - 1] != ' ' && name[i - 1] != '-' && name[i - 1] != '(')
            continue;
        int rating = -1, how = BY_TEXT;
        if (!strncmp(name + i, q->text, (size_t)q->text_n))
            rating = i ? 4 : 1;
        else if (!strncmp(keys + i, q->keys, (size_t)q->keys_n)) {
            how = BY_KEYS;
            rating = i ? 5 : n == q->keys_n ? 2 : 3;
        } else {
            how = BY_GUESS;
            int allowed = q->text_n >= 6 ? 2 : q->text_n >= 3, wrong;
            if (allowed && (wrong = mistakes(q->text, q->text_n, name + i, allowed)) <= allowed)
                rating = 6 + 2 * wrong + (i > 0);
            allowed = q->keys_n >= 8 ? 2 : q->keys_n >= 4;
            if (allowed && (wrong = mistakes(q->keys, q->keys_n, keys + i, allowed)) <= allowed && (rating < 0 || 8 + 2 * wrong < rating))
                rating = 8 + 2 * wrong + (i > 0);
        }
        if (rating >= 0 && (best < 0 || rating < best)) {
            best = rating;
            match->how = how;
            match->from = i;
            match->length = q->keys_n;
        }
    }
    return best;
}

static void start_query(struct query *q, const struct typing *t)
{
    typing_text(t, q->text);
    for (char *c = q->text; *c; ++c)
        *c = (char)tolower((unsigned char)*c);
    q->text_n = (int)strlen(q->text);
    q->keys_n = typing_keys(t, q->keys);
}

void foods_reading(const struct typing *t, const char *name, struct match *match)
{
    struct query q = {0};
    start_query(&q, t);
    int rating = rate(&q, name, match);
    if (rating < 0 || rating > 5)
        match->how = BY_GUESS;
}

int foods_match(const struct foods *f, const struct typing *t, bool out, struct match *found, int limit)
{
    struct query q = {0};
    int count = 0, ratings[16];
    if (limit > 16)
        limit = 16;
    start_query(&q, t);
    for (int i = 0; i < f->mine_count + f->built_in_count; ++i) {
        const struct food *food = i < f->mine_count ? &f->mine[i] : &f->built_in[i - f->mine_count];
        if (food->out != out)
            continue;
        struct match match = {.food = food, .how = BY_TEXT};
        int rating = q.keys_n ? rate(&q, food->name, &match) : 0;
        /* Equals stay in order: the owner's own first, then as in the file. */
        if (rating < 0 || (count == limit && rating >= ratings[count - 1]))
            continue;
        if (i >= f->mine_count && find(f->mine, f->mine_count, food->name, out) >= 0)
            continue;
        int at = count < limit ? count++ : limit - 1;
        for (; at > 0 && ratings[at - 1] > rating; --at) {
            ratings[at] = ratings[at - 1];
            found[at] = found[at - 1];
        }
        ratings[at] = rating;
        found[at] = match;
    }
    return count;
}
