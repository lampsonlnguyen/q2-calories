/* SPDX-License-Identifier: GPL-3.0-only */
#include "diary.h"
#include "files.h"

#include <ctype.h>
#include <dirent.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

static const char *const parts[PARTS] = {"morning", "noon", "evening"};

static const char *month_file(const char *folder, int month, char path[512])
{
    snprintf(path, 512, "%s/log-%04d-%02d.tsv", folder, month / 100, month % 100);
    return path;
}

/* "2026-12-29<TAB>morning<TAB>in<TAB>95<TAB>Apple<TAB>4f0c5a1be2d39687", the id optional */
static bool read_entry(char *line, struct entry *entry)
{
    char *part[5] = {line, NULL, NULL, NULL, NULL}, end;
    for (int i = 1; i < 5; ++i) {
        if (!(part[i] = strchr(part[i - 1], '\t')))
            return false;
        *part[i]++ = '\0';
    }
    char *id = strchr(part[4], '\t');
    if (id)
        *id++ = '\0';
    if (id && (strlen(id) >= ID_SIZE || !*id || id[strspn(id, "0123456789abcdef")]))
        return false;
    strcpy(entry->id, id ? id : "");
    int year, month, day;
    if (sscanf(part[0], "%4d-%2d-%2d%c", &year, &month, &day, &end) != 3 || year < 1970 || month < 1 || month > 12 || day < 1 || day > 31)
        return false;
    entry->day = (year * 100 + month) * 100 + day;
    for (entry->part = 0; entry->part < PARTS && strcmp(part[1], parts[entry->part]);)
        ++entry->part;
    entry->out = !strcmp(part[2], "out");
    entry->cal = read_calories(part[3]);
    if (entry->part == PARTS || (!entry->out && strcmp(part[2], "in")) || entry->cal < 0 || !*part[4] || strlen(part[4]) >= NAME_SIZE)
        return false;
    strcpy(entry->name, part[4]);
    return true;
}

/* One for a line without: the same each time it is read. */
static void old_id(const struct diary *d, struct entry *e)
{
    int same = 0;
    for (int i = 0; i < d->count; ++i)
        same += d->entries[i].day == e->day && d->entries[i].part == e->part && d->entries[i].out == e->out && !strcmp(d->entries[i].name, e->name);
    uint64_t hash = 0xcbf29ce484222325u;
    char text[NAME_SIZE + 40];
    snprintf(text, sizeof text, "%d %d %d %d %s", e->day, e->part, e->out, same, e->name);
    for (const char *c = text; *c; ++c)
        hash = (hash ^ (unsigned char)*c) * 0x100000001b3u;
    snprintf(e->id, sizeof e->id, "0%015llx", (unsigned long long)(hash >> 4));
}

static void new_id(struct entry *e)
{
    unsigned char bytes[8];
    FILE *random = fopen("/dev/urandom", "r");
    if (!random || fread(bytes, 1, sizeof bytes, random) != sizeof bytes) {
        struct timespec now;
        clock_gettime(CLOCK_REALTIME, &now);
        uint64_t n = (uint64_t)now.tv_sec << 30 ^ (uint64_t)now.tv_nsec;
        memcpy(bytes, &n, sizeof bytes);
    }
    if (random)
        fclose(random);
    bytes[0] |= 0x80; /* never one of old_id() */
    for (int i = 0; i < 8; ++i)
        snprintf(e->id + 2 * i, 3, "%02x", bytes[i]);
}

void diary_open(struct diary *d, int day)
{
    int month = day / 100;
    if (d->month == month && !d->locked)
        return;
    d->month = month;
    d->count = 0;
    d->other[0] = '\0';
    char path[512];
    bool ok;
    char *text = read_file(month_file(d->folder, month, path), &ok), *rest = text;
    d->locked = !ok;
    for (char *line; (line = next_line(&rest));) {
        char whole[256];
        size_t length = strlen(line);
        struct entry entry;
        snprintf(whole, sizeof whole, "%s", line);
        if (read_entry(line, &entry) && entry.day / 100 == month) {
            if (d->count < ENTRY_LIMIT) {
                for (int i = 0; i < d->count; ++i)
                    if (!strcmp(d->entries[i].id, entry.id)) /* a line copied by hand */
                        entry.id[0] = '\0';
                if (!*entry.id)
                    old_id(d, &entry);
                d->entries[d->count++] = entry;
            } else
                d->locked = true;
        } else if (length && (length >= sizeof whole || !keep_line(d->other, sizeof d->other, whole)))
            d->locked = true;
    }
    free(text);
}

static bool save(const struct diary *d)
{
    char path[512];
    FILE *file = d->locked ? NULL : save_begin(month_file(d->folder, d->month, path));
    if (!file)
        return false;
    fputs(d->other, file);
    for (int i = 0; i < d->count; ++i) {
        const struct entry *e = &d->entries[i];
        fprintf(file, "%04d-%02d-%02d\t%s\t%s\t%d\t%s\t%s\n", e->day / 10000, e->day / 100 % 100, e->day % 100,
                parts[e->part], e->out ? "out" : "in", e->cal, e->name, e->id);
    }
    return save_end(file, path);
}

bool diary_add(struct diary *d, const struct entry *entry)
{
    if (d->count == ENTRY_LIMIT)
        return false;
    d->entries[d->count] = *entry;
    new_id(&d->entries[d->count++]);
    if (save(d))
        return true;
    --d->count;
    return false;
}

bool diary_set(struct diary *d, int i, int cal)
{
    int before = d->entries[i].cal;
    d->entries[i].cal = cal;
    if (save(d))
        return true;
    d->entries[i].cal = before;
    return false;
}

bool diary_remove(struct diary *d, int i)
{
    struct entry gone = d->entries[i];
    size_t after = (size_t)(d->count - i - 1) * sizeof gone;
    memmove(&d->entries[i], &d->entries[i + 1], after);
    --d->count;
    if (save(d))
        return true;
    memmove(&d->entries[i + 1], &d->entries[i], after);
    d->entries[i] = gone;
    ++d->count;
    return false;
}

struct totals diary_total(const struct diary *d, int day, int part)
{
    struct totals sum = {.day = day};
    for (int i = 0; i < d->count; ++i)
        if (d->entries[i].day == day && (part < 0 || d->entries[i].part == part)) {
            *(d->entries[i].out ? &sum.out : &sum.in) += d->entries[i].cal;
            ++sum.count;
        }
    return sum;
}

static int newest_first(const void *a, const void *b)
{
    return ((const struct totals *)b)->day - ((const struct totals *)a)->day;
}
static int latest_month(const void *a, const void *b) { return *(const int *)b - *(const int *)a; }

int diary_months(const char *folder, int months[MONTH_LIMIT])
{
    int count = 0;
    DIR *dir = opendir(folder);
    for (struct dirent *item; dir && (item = readdir(dir));) {
        int year, month, end = 0;
        if (sscanf(item->d_name, "log-%4d-%2d.tsv%n", &year, &month, &end) == 2 && end && !item->d_name[end] && month > 0 && month < 13 &&
            year > 1969 && count < MONTH_LIMIT)
            months[count++] = year * 100 + month;
    }
    if (dir)
        closedir(dir);
    qsort(months, (size_t)count, sizeof *months, latest_month);
    return count;
}

int diary_days(const char *folder, struct totals *days, int limit)
{
    int months[MONTH_LIMIT], month_count = diary_months(folder, months), count = 0;
    for (int m = 0; m < month_count; ++m) {
        struct totals sums[32] = {{0, 0, 0, 0}};
        char path[512];
        bool ok;
        char *text = read_file(month_file(folder, months[m], path), &ok), *rest = text;
        for (char *line; (line = next_line(&rest));) {
            struct entry e;
            if (!read_entry(line, &e) || e.day / 100 != months[m])
                continue;
            struct totals *sum = &sums[e.day % 100];
            sum->day = e.day;
            *(e.out ? &sum->out : &sum->in) += e.cal;
            ++sum->count;
        }
        free(text);
        for (int i = 31; i > 0 && count < limit; --i)
            if (sums[i].day)
                days[count++] = sums[i];
    }
    qsort(days, (size_t)count, sizeof *days, newest_first);
    return count;
}

uint64_t hash_long(const char *text)
{
    uint64_t hash = 0xcbf29ce484222325u;
    for (; *text; ++text)
        hash = (hash ^ (unsigned char)*text) * 0x100000001b3u;
    return hash;
}

static uint32_t hash_text(uint32_t hash, const char *text)
{
    do
        hash = (hash ^ (unsigned char)*text) * 16777619u;
    while (*text++);
    return hash;
}

uint32_t entry_hash(const struct entry *e)
{
    int numbers[] = {e->day, e->part * 2 + e->out, e->cal};
    uint32_t hash = 0x811c9dc5u;
    for (int i = 0; i < 3; ++i) {
        char text[16];
        snprintf(text, sizeof text, "%d", numbers[i]);
        hash = hash_text(hash, text);
    }
    return hash_text(hash, e->name);
}

struct entry *diary_find(struct diary *d, const char *id)
{
    for (int i = 0; i < d->count; ++i)
        if (!strcmp(d->entries[i].id, id))
            return &d->entries[i];
    return NULL;
}

void entry_name(char out[NAME_SIZE], const char *text)
{
    size_t n = 0;
    for (; *text && n < NAME_SIZE - 1; ++text) {
        bool blank = (unsigned char)*text <= ' ' || *text == 127;
        if (!blank)
            out[n++] = *text;
        else if (n && out[n - 1] != ' ')
            out[n++] = ' ';
    }
    if ((*text & 0xc0) == 0x80) { /* cut inside a letter */
        while (n && (out[n - 1] & 0xc0) == 0x80)
            --n;
        n -= n > 0;
    }
    while (n && out[n - 1] == ' ')
        --n;
    out[n] = '\0';
}

int meal_part(const char *meal, int hour)
{
    static const struct { const char *word; int part; } words[] = {
        {"breakfast", 0}, {"morning", 0}, {"brunch", 0}, {"petit", 0}, {"afternoon", 1}, {"lunch", 1}, {"noon", 1}, {"midday", 1},
        {"dinner", 2}, {"supper", 2}, {"evening", 2}, {"night", 2}};
    char plain[80];
    plain_text(plain, sizeof plain, meal);
    for (char *c = plain; *c; ++c)
        *c = (char)tolower((unsigned char)*c);
    for (size_t i = 0; i < sizeof words / sizeof *words; ++i)
        if (strstr(plain, words[i].word))
            return words[i].part;
    return hour < 0 ? -1 : hour < 11 ? 0 : hour < 16 ? 1 : 2;
}

static bool apply_month(struct diary *d, const struct change *changes, int count, int month)
{
    bool changed = false;
    diary_open(d, month * 100 + 1);
    for (int i = 0; i < count; ++i) {
        const struct change *c = &changes[i];
        if (c->entry.day / 100 != month)
            continue;
        struct entry *there = diary_find(d, c->entry.id);
        if (c->what == ENTRY_NEW) {
            if (there)
                continue;
            if (d->count == ENTRY_LIMIT || d->locked)
                return false;
            d->entries[d->count++] = c->entry;
        } else {
            if (!there || entry_hash(there) != c->was)
                continue;
            if (c->what == ENTRY_SET)
                *there = c->entry;
            else {
                memmove(there, there + 1, (size_t)(d->entries + d->count - there - 1) * sizeof *there);
                --d->count;
            }
        }
        changed = true;
    }
    return !changed || save(d);
}

bool diary_apply(struct diary *open, const struct change *changes, int count)
{
    struct diary *other = calloc(1, sizeof *other);
    bool ok = other != NULL;
    if (other)
        snprintf(other->folder, sizeof other->folder, "%s", open->folder);
    for (int last = 0; ok;) {
        int month = 0;
        for (int i = 0; i < count; ++i) {
            int m = changes[i].entry.day / 100;
            if (m > last && (!month || m < month))
                month = m;
        }
        if (!month)
            break;
        struct diary *d = month == open->month ? open : other;
        ok = apply_month(d, changes, count, month);
        if (!ok) { /* as it is on the card */
            d->month = 0;
            diary_open(d, month * 100 + 1);
        }
        last = month;
    }
    free(other);
    return ok;
}
