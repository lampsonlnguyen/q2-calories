/* SPDX-License-Identifier: GPL-3.0-only
 * The little of JSON that talking to the servers needs. */
#ifndef CALORIES_JSON_H
#define CALORIES_JSON_H
#include <stdbool.h>
#include <stddef.h>

/* Adds text to out, printf's way; what does not fit is cut, which *ok then says. */
void add_text(char *out, size_t size, bool *ok, const char *format, ...) __attribute__((format(printf, 4, 5)));
/* The same, as a JSON string with its quotes. */
void add_json(char *out, size_t size, bool *ok, const char *text);

/* Where the value is: of an object's member, or of a list's item. NULL when there is none, or value is not one. */
const char *json_member(const char *value, const char *name);
const char *json_item(const char *value, int index);
/* The item after this one of the same list */
const char *json_next(const char *item);
/* Whether text is one value from end to end: false when it was cut. */
bool json_whole(const char *text);
/* A string without its escapes, or a number as text, cut to fit; false for anything else. */
bool json_string(const char *value, char *out, size_t size);
/* A number, or a string that is one; or_else for anything else. */
double json_number(const char *value, double or_else);
/* A string or a number as text; false for anything else, or when it does not fit. */
bool json_text(const char *value, char *out, size_t size);
#endif
