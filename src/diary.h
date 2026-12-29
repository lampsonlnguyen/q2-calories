/* SPDX-License-Identifier: GPL-3.0-only
 * What was eaten and burned, a file for each month: userdata/log-2026-12.tsv. */
#ifndef CALORIES_DIARY_H
#define CALORIES_DIARY_H
#include "foods.h"

enum { ENTRY_LIMIT = 3000, PARTS = 3 };
struct entry {
    int day; /* 20261229 */
    int part; /* morning, noon, evening */
    bool out;
    int cal;
    char name[NAME_SIZE];
};
struct diary {
    char folder[448];
    int month; /* 202612 */
    struct entry entries[ENTRY_LIMIT];
    int count;
    char other[4096]; /* as in struct foods */
    bool locked;
};
struct totals { int day, in, out; };

/* Opens the month of this day, if it is not open. */
void diary_open(struct diary *d, int day);
/* False: nothing was written, and what is open is as it was. */
bool diary_add(struct diary *d, const struct entry *entry);
bool diary_set(struct diary *d, int index, int cal);
bool diary_remove(struct diary *d, int index);
struct totals diary_total(const struct diary *d, int day, int part); /* part -1: all */
/* The days with entries, the newest first. */
int diary_days(const char *folder, struct totals *days, int limit);
#endif
