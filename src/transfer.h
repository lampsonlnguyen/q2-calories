/* SPDX-License-Identifier: GPL-3.0-only
 * Files from and for other apps, in a folder at the top of the card. */
#ifndef CALORIES_TRANSFER_H
#define CALORIES_TRANSFER_H
#include "diary.h"

enum { FILE_LIMIT_SHOWN = 60, IMPORT_LIMIT = 100000 };

struct import {
    struct change *changes; /* for diary_apply(): only what is not in the diary yet */
    int count, room;
    int foods, activities, first, last; /* of all that the file has; the days */
    int here, unread;                   /* in the diary already; rows that could not be understood */
    bool day_first, either;             /* 1/2/2026 is 1 February; either: nothing in the file tells */
    bool full;                          /* it has more than can be taken */
};
/* A CSV file, or a ZIP file of some, by the names of its columns. day_first: 1, 0, or -1 to find out. False when it has nothing
 * for the diary, or cannot be read. */
bool import_read(struct import *import, const char *path, const char *diary_folder, int day_first);
void import_free(struct import *import);
/* Turns the changes round, to take back what diary_apply() did. */
void import_reverse(struct import *import);

struct import_file { char name[100]; long size; };
/* What could be read in the folder, by name */
int import_files(const char *folder, struct import_file *files, int limit);

/* Writes calories.csv and opennutritracker.zip there. How many entries, or -1. */
int export_diary(const char *diary_folder, const char *folder);
#endif
