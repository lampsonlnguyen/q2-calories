/* SPDX-License-Identifier: GPL-3.0-only */
#include "files.h"
#include "card_settle.h"

#include <errno.h>
#include <stdlib.h>
#include <string.h>

enum { FILE_LIMIT = 1024 * 1024 };

char *read_file(const char *path, bool *ok)
{
    size_t size = 0, room = 4096;
    char *text = malloc(room);
    FILE *file = fopen(path, "r");
    *ok = text && (file || errno == ENOENT);
    while (file && *ok) {
        size_t n = fread(text + size, 1, room - size - 1, file);
        size += n;
        if (!n)
            break;
        if (size == room - 1) {
            char *more = room < FILE_LIMIT ? realloc(text, room * 2) : NULL;
            if (more) {
                text = more;
                room *= 2;
            } else
                *ok = false;
        }
    }
    if (file) {
        /* A NUL would hide what follows it, and saving would lose that. */
        if (ferror(file) || (text && memchr(text, '\0', size)))
            *ok = false;
        fclose(file);
    }
    if (text)
        text[*ok ? size : 0] = '\0';
    return text;
}

char *next_line(char **rest)
{
    char *line = *rest;
    if (!line || !*line)
        return NULL;
    char *end = line + strcspn(line, "\n");
    *rest = *end ? end + 1 : end;
    *end = '\0';
    if (end > line && end[-1] == '\r')
        end[-1] = '\0';
    return line;
}

bool keep_line(char *text, size_t size, const char *line)
{
    size_t n = strlen(text), more = strlen(line);
    if (n + more + 2 > size)
        return false;
    memcpy(text + n, line, more);
    memcpy(text + n + more, "\n", 2);
    return true;
}

int read_calories(const char *text)
{
    size_t digits = strspn(text, "0123456789");
    return digits && digits <= 4 && !text[digits] ? atoi(text) : -1;
}

FILE *save_begin(const char *path)
{
    char temp[520];
    snprintf(temp, sizeof temp, "%s.new", path);
    return fopen(temp, "w");
}

void save_drop(FILE *file, const char *path)
{
    char temp[520];
    snprintf(temp, sizeof temp, "%s.new", path);
    fclose(file);
    unlink(temp);
}

bool save_end(FILE *file, const char *path)
{
    char temp[520];
    snprintf(temp, sizeof temp, "%s.new", path);
    bool ok = !ferror(file) && !fflush(file) && !fsync(fileno(file));
    if (fclose(file) || !ok || rename(temp, path)) {
        unlink(temp);
        return false;
    }
    card_settle(path);
    return true;
}
