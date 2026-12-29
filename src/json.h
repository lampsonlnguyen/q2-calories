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
/* A string or a number as text; false for anything else, or when it does not fit. */
bool json_text(const char *value, char *out, size_t size);
#endif
