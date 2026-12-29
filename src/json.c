/* SPDX-License-Identifier: GPL-3.0-only */
#include "json.h"

#include <stdarg.h>
#include <stdio.h>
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
