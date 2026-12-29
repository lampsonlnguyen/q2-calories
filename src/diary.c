/* SPDX-License-Identifier: GPL-3.0-only */
#include "diary.h"
#include "files.h"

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
        if (d->entries[i].day == day && (part < 0 || d->entries[i].part == part))
            *(d->entries[i].out ? &sum.out : &sum.in) += d->entries[i].cal;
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
        struct totals sums[32] = {{0, 0, 0}};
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
        }
        free(text);
        for (int i = 31; i > 0 && count < limit; --i)
            if (sums[i].day)
                days[count++] = sums[i];
    }
    qsort(days, (size_t)count, sizeof *days, newest_first);
    return count;
}
