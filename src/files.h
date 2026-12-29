/* SPDX-License-Identifier: GPL-3.0-only
 * Small text files on the card: read whole, written whole and renamed into place. */
#ifndef CALORIES_FILES_H
#define CALORIES_FILES_H
#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>

/* The text, "" for a file that is not there; to be freed. ok is false when it is there but could not be read. */
char *read_file(const char *path, bool *ok);
/* Cuts the next line off, without its end; NULL after the last. */
char *next_line(char **rest);
/* Adds a line to text; false when it does not fit. */
bool keep_line(char *text, size_t size, const char *line);
/* 0 to 9999, or -1 */
int read_calories(const char *text);
FILE *save_begin(const char *path);
bool save_end(FILE *file, const char *path);
void save_drop(FILE *file, const char *path); /* what is there stays */
#endif
