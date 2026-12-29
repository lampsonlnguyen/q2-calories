/* SPDX-License-Identifier: GPL-3.0-only
 * What was eaten and burned, a file for each month: userdata/log-2026-12.tsv. */
#ifndef CALORIES_DIARY_H
#define CALORIES_DIARY_H
#include "foods.h"
#include <stdint.h>

enum { ENTRY_LIMIT = 3000, PARTS = 3, ID_SIZE = 20, MONTH_LIMIT = 600 };
struct entry {
    int day; /* 20261229 */
    int part; /* morning, noon, evening */
    bool out;
    int cal;
    char name[NAME_SIZE];
    char id[ID_SIZE]; /* its own for good, for the servers; diary_add() gives one */
};
struct diary {
    char folder[448];
    int month; /* 202612 */
    struct entry entries[ENTRY_LIMIT];
    int count;
    char other[4096]; /* as in struct foods */
    bool locked;
};
struct totals { int day, in, out, count; }; /* count: of the entries, as one can have 0 calories */

/* A change that comes from elsewhere: a file or a server. */
struct change {
    enum { ENTRY_NEW, ENTRY_SET, ENTRY_GONE } what;
    struct entry entry; /* found by its id */
    uint32_t was;       /* ENTRY_SET and ENTRY_GONE: done only while the entry's entry_hash() is this */
    int before;         /* ENTRY_SET: the calories it had */
};

/* Opens the month of this day, if it is not open. */
void diary_open(struct diary *d, int day);
/* False: nothing was written, and what is open is as it was. */
bool diary_add(struct diary *d, const struct entry *entry);
bool diary_set(struct diary *d, int index, int cal);
bool diary_remove(struct diary *d, int index);
struct totals diary_total(const struct diary *d, int day, int part); /* part -1: all */
/* The months with a file, such as 202612, the newest first */
int diary_months(const char *folder, int months[MONTH_LIMIT]);
/* The days with entries, the newest first. */
int diary_days(const char *folder, struct totals *days, int limit);

uint32_t entry_hash(const struct entry *entry); /* of all but the id */
uint64_t hash_long(const char *text);
struct entry *diary_find(struct diary *d, const char *id);
/* A name from elsewhere as an entry can hold it: one line, cut between two letters. */
void entry_name(char out[NAME_SIZE], const char *text);
/* The part of the day that another app's word for a meal means; by the hour when it means none, -1 for not known. */
int meal_part(const char *meal, int hour);
/* In any of the months; *open, which may be one of them, is kept up to date. A NEW one whose id is there already is left out.
 * False when the card could not be written: the months before that one are done. */
bool diary_apply(struct diary *open, const struct change *changes, int count);
#endif
