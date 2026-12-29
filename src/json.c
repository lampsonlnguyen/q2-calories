/* SPDX-License-Identifier: GPL-3.0-only */
#include "json.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void add_text(char *out, size_t size, bool *ok, const char *format, ...)
{
    size_t n = strlen(out);
    va_list args;
    va_start(args, format);
    int more = vsnprintf(out + n, size - n, format, args);
    va_end(args);
    if (more < 0 || (size_t)more >= size - n)
        *ok = false;
}

void add_json(char *out, size_t size, bool *ok, const char *text)
{
    add_text(out, size, ok, "\"");
    for (; *text; ++text) {
        unsigned char c = (unsigned char)*text;
        if (c == '"' || c == '\\')
            add_text(out, size, ok, "\\%c", c);
        else if (c < 0x20)
            add_text(out, size, ok, "\\u%04x", c);
        else
            add_text(out, size, ok, "%c", c);
    }
    add_text(out, size, ok, "\"");
}

static const char *space(const char *p) { return p + strspn(p, " \t\r\n"); }

static const char *past_string(const char *p)
{
    for (++p; *p && *p != '"'; ++p)
        if (*p == '\\' && !*++p)
            return NULL;
    return *p ? p + 1 : NULL;
}

/* Past a value, without looking at what kinds of brackets pair up. */
static const char *past(const char *p)
{
    int depth = 0;
    do {
        p = space(p);
        if (*p == '"') {
            if (!(p = past_string(p)))
                return NULL;
        } else if (*p == '{' || *p == '[')
            ++depth, ++p;
        else if (*p == '}' || *p == ']')
            --depth, ++p;
        else if (depth && (*p == ',' || *p == ':'))
            ++p;
        else {
            size_t n = strcspn(p, ",:]}[{\" \t\r\n");
            if (!n)
                return NULL;
            p += n;
        }
    } while (depth > 0);
    return depth ? NULL : p;
}

const char *json_member(const char *value, const char *name)
{
    size_t n = strlen(name);
    const char *p = value ? space(value) : "";
    if (*p != '{')
        return NULL;
    for (p = space(p + 1); *p == '"'; p = space(p + 1)) {
        bool found = !strncmp(p + 1, name, n) && p[1 + n] == '"';
        if (!(p = past_string(p)) || *(p = space(p)) != ':')
            return NULL;
        p = space(p + 1);
        if (found)
            return p;
        if (!(p = past(p)) || *(p = space(p)) != ',')
            return NULL;
    }
    return NULL;
}

const char *json_item(const char *value, int index)
{
    const char *p = value ? space(value) : "";
    if (*p != '[' || *(p = space(p + 1)) == ']')
        return NULL;
    for (; index > 0; --index) {
        if (!(p = past(p)) || *(p = space(p)) != ',')
            return NULL;
        p = space(p + 1);
    }
    return *p ? p : NULL;
}

const char *json_next(const char *item)
{
    const char *p = item ? past(item) : NULL;
    return p && *(p = space(p)) == ',' && *(p = space(p + 1)) ? p : NULL;
}

bool json_whole(const char *text)
{
    const char *p = past(text);
    return p && !*space(p);
}

static unsigned hex4(const char *p)
{
    unsigned n = 0;
    for (int i = 0; i < 4; ++i) {
        const char *digits = "0123456789abcdef", *at = p[i] ? strchr(digits, p[i] >= 'A' && p[i] <= 'F' ? p[i] + 32 : p[i]) : NULL;
        if (!at)
            return 0;
        n = n * 16 + (unsigned)(at - digits);
    }
    return n;
}

bool json_string(const char *value, char *out, size_t size)
{
    if (!value || !size || *value != '"')
        return json_text(value, out, size);
    size_t n = 0;
    for (const char *p = value + 1; *p && *p != '"' && n + 5 < size; ++p) {
        if (*p != '\\') {
            out[n++] = *p;
            continue;
        }
        if (*++p != 'u') {
            out[n++] = *p == 'n' || *p == 't' || *p == 'r' || *p == 'b' || *p == 'f' ? ' ' : *p;
            if (!*p)
                break;
            continue;
        }
        unsigned code = hex4(p + 1);
        if (!code)
            continue;
        p += 4;
        if (code >= 0xd800 && code < 0xdc00 && p[1] == '\\' && p[2] == 'u') {
            unsigned low = hex4(p + 3);
            code = low >= 0xdc00 && low < 0xe000 ? 0x10000 + ((code - 0xd800) << 10) + (low - 0xdc00) : '?';
            p += low ? 6 : 0;
        }
        if (code >= 0xd800 && code < 0xe000)
            code = '?';
        if (code < 0x80)
            out[n++] = (char)code;
        else {
            int more = code < 0x800 ? 1 : code < 0x10000 ? 2 : 3;
            out[n++] = (char)((more == 1 ? 0xc0 : more == 2 ? 0xe0 : 0xf0) | code >> 6 * more);
            while (more--)
                out[n++] = (char)(0x80 | (code >> 6 * more & 63));
        }
    }
    out[n] = '\0';
    return true;
}

double json_number(const char *value, double or_else)
{
    char text[40];
    return json_text(value, text, sizeof text) && strspn(text, "0123456789.-") == strlen(text) ? atof(text) : or_else;
}

bool json_text(const char *value, char *out, size_t size)
{
    if (!value || !size)
        return false;
    size_t n;
    if (*value == '"') {
        n = strcspn(++value, "\"\\"); /* the ones that are read have no escapes */
        if (value[n] != '"')
            return false;
    } else if (!(n = strspn(value, "0123456789.-")))
        return false;
    if (!n || n >= size)
        return false;
    memcpy(out, value, n);
    out[n] = '\0';
    return true;
}
