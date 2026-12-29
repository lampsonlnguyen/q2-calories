/* SPDX-License-Identifier: GPL-3.0-only */
#include "transfer.h"
#include "files.h"

#include <ctype.h>
#include <dirent.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/stat.h>
#include <time.h>
#include <zlib.h>

#define EXPORT_CSV "calories.csv"
#define EXPORT_ZIP "opennutritracker.zip"

/* ---- Reading: a file, or a part of a ZIP file ---- */

struct source {
    FILE *file;
    z_stream z;
    bool packed, bad;
    uint32_t left; /* of the file */
    unsigned char in[8192], out[16384];
    size_t at, end;
};

static bool fill(struct source *s)
{
    s->at = s->end = 0;
    if (s->bad)
        return false;
    if (!s->packed) {
        s->end = fread(s->out, 1, s->left < sizeof s->out ? s->left : sizeof s->out, s->file);
        s->left -= (uint32_t)s->end;
        return s->end > 0;
    }
    s->z.next_out = s->out;
    s->z.avail_out = sizeof s->out;
    while (s->z.avail_out == sizeof s->out) {
        if (!s->z.avail_in && s->left) {
            size_t n = fread(s->in, 1, s->left < sizeof s->in ? s->left : sizeof s->in, s->file);
            if (!n) {
                s->bad = true;
                break;
            }
            s->left -= (uint32_t)n;
            s->z.next_in = s->in;
            s->z.avail_in = (uInt)n;
        }
        int result = inflate(&s->z, Z_NO_FLUSH);
        if (result == Z_STREAM_END) {
            s->left = 0;
            s->end = sizeof s->out - s->z.avail_out;
            s->z.avail_in = 0;
            return s->end > 0;
        }
        if (result != Z_OK) {
            s->bad = true;
            break;
        }
    }
    s->end = sizeof s->out - s->z.avail_out;
    return s->end > 0;
}

static int next(struct source *s) { return s->at < s->end || fill(s) ? s->out[s->at++] : EOF; }

/* ---- Tables ---- */

enum { RECORD_SIZE = 32768, CELLS = 128, NAMES = 6 };
enum column { DATE, TIME, MEAL, KIND, CAL, KJ, BURNED, BURNED_BY_HAND, ID, DELETED, AMOUNT, PER_100, COLUMNS };

struct reading {
    struct import *import;
    char *record;
    char delimiter;
    int column[COLUMNS], names[NAMES], name_count; /* -1 for none; names: the best first */
    bool activity[NAMES];                          /* that name is an activity's */
    bool table;                                    /* a header was found */
    bool day_first, over_first, over_second, unclear;
};

/* The names of columns as apps have them, without all that is no letter or digit. */
static const struct { const char *name; enum column column; } known[] = {
    {"date", DATE}, {"day", DATE}, {"datetime", DATE}, {"dateandtime", DATE}, {"timestamp", DATE}, {"entrydate", DATE}, {"loggedat", DATE},
    {"loggedon", DATE}, {"datelogged", DATE}, {"starttime", DATE},
    {"time", TIME}, {"timeofday", TIME}, {"localtime", TIME}, {"entrytime", TIME}, {"heure", TIME},
    {"meal", MEAL}, {"mealtype", MEAL}, {"group", MEAL}, {"diarygroup", MEAL}, {"mealcategory", MEAL}, {"mealtime", MEAL}, {"part", MEAL},
    {"typederepas", MEAL}, {"type", KIND}, {"kind", KIND}, {"category", KIND},
    {"calories", CAL}, {"calorieskcal", CAL}, {"kcal", CAL}, {"energykcal", CAL}, {"energy", CAL}, {"calorie", CAL}, {"cals", CAL},
    {"calskcal", CAL}, {"caloriescal", CAL}, {"caloriesin", CAL}, {"caloriesconsumed", CAL}, {"totalcalories", CAL}, {"energiekcal", CAL},
    {"energykj", KJ}, {"kj", KJ}, {"calorieskj", KJ}, {"kilojoules", KJ},
    {"exercisecalories", BURNED}, {"caloriesburned", BURNED}, {"caloriesburnedkcal", BURNED}, {"burnedkcal", BURNED}, {"kcalburned", BURNED},
    {"burnedcalories", BURNED}, {"caloriesout", BURNED}, {"userkcal", BURNED_BY_HAND},
    {"id", ID}, {"deleted", DELETED}, {"amount", AMOUNT}, {"kcalper100g", PER_100}};
static const struct { const char *name; bool activity; } known_names[] = {
    {"foodname", false}, {"name", false}, {"food", false}, {"fooditem", false}, {"item", false}, {"product", false}, {"productname", false},
    {"loggedfood", false}, {"summary", false}, {"nomdelaliment", false}, {"exercise", true}, {"exercisename", true}, {"activity", true},
    {"activityname", true}, {"specificactivity", true}, {"description", false}, {"mealname", false}};

/* One record, whose cells can have ends of lines in quotes. Its length, -1 at the end, -2 when it is too long. */
static int read_record(struct source *s, char record[RECORD_SIZE])
{
    int n = 0, c, before = '\n';
    bool quoted = false, any = false;
    while ((c = next(s)) != EOF) {
        any = true;
        if (c == '"') { /* one in the middle of a cell, as in 5" roll, is only a sign */
            if (quoted)
                quoted = false;
            else if (before == '"' || strchr(",;\t\n", before))
                quoted = true;
        } else if (c == '\n' && !quoted)
            break;
        if (c && n < RECORD_SIZE - 1)
            record[n++] = (char)c;
        else if (c)
            n = RECORD_SIZE;
        before = c;
    }
    if (!any && c == EOF)
        return -1;
    if (n >= RECORD_SIZE)
        return -2;
    record[n] = '\0';
    return n;
}

static int split(char *record, char delimiter, char *cell[CELLS])
{
    int count = 0;
    for (char *in = record; count < CELLS;) {
        char *out = in, *start = in;
        bool quoted = false;
        for (bool first = true; *in && (quoted || *in != delimiter); first = false, ++in) {
            if (*in != '"')
                *out++ = *in;
            else if (quoted && in[1] == '"')
                *out++ = *in++;
            else if (quoted || first)
                quoted = !quoted;
            else
                *out++ = *in;
        }
        bool more = *in != '\0';
        if (more)
            ++in;
        while (out > start && isspace((unsigned char)out[-1]))
            --out;
        *out = '\0';
        cell[count++] = start + strspn(start, " \t\r\n");
        if (!more)
            break;
    }
    return count;
}

static void bare(char out[64], const char *text)
{
    char plain[128];
    size_t n = 0;
    if (!strncmp(text, "\xef\xbb\xbf", 3))
        text += 3;
    plain_text(plain, sizeof plain, text);
    for (const char *c = plain; *c && n < 63; ++c)
        if (isalnum((unsigned char)*c))
            out[n++] = (char)tolower((unsigned char)*c);
    out[n] = '\0';
}

static bool read_header(struct reading *r, const char *record, char delimiter)
{
    char text[4096], *cell[CELLS], name[64];
    int column[COLUMNS], names[NAMES], name_count = 0;
    bool activity[NAMES];
    if (strlen(record) >= sizeof text)
        return false;
    strcpy(text, record);
    int count = split(text, delimiter, cell);
    for (int i = 0; i < COLUMNS; ++i)
        column[i] = -1;
    size_t best[COLUMNS];
    for (int i = 0; i < count; ++i) {
        bare(name, cell[i]);
        for (size_t k = 0; k < sizeof known / sizeof *known; ++k)
            if (!strcmp(name, known[k].name) && (column[known[k].column] < 0 || k < best[known[k].column])) {
                column[known[k].column] = i;
                best[known[k].column] = k;
            }
    }
    for (size_t k = 0; k < sizeof known_names / sizeof *known_names; ++k)
        for (int i = 0; i < count && name_count < NAMES; ++i) {
            bare(name, cell[i]);
            if (!strcmp(name, known_names[k].name)) {
                names[name_count] = i;
                activity[name_count++] = known_names[k].activity;
            }
        }
    if (column[DATE] < 0 || (column[CAL] < 0 && column[KJ] < 0 && column[BURNED] < 0 && (column[PER_100] < 0 || column[AMOUNT] < 0)))
        return false;
    memcpy(r->column, column, sizeof column);
    memcpy(r->names, names, sizeof names);
    memcpy(r->activity, activity, sizeof activity);
    r->name_count = name_count;
    r->delimiter = delimiter;
    r->table = true;
    return true;
}

/* 1,234 is a thousand and more, unless commas are for decimals: they are where cells are not parted by them. */
static bool read_number(const char *text, char delimiter, double *number)
{
    char plain[40];
    size_t n = 0;
    const char *point = strrchr(text, '.'), *comma = strrchr(text, ',');
    const char *decimal = point;
    if (comma && point)
        decimal = comma > point ? comma : point;
    else if (comma)
        decimal = delimiter == ',' && strspn(comma + 1, "0123456789") == 3 && strncmp(text, "0,", 2) ? NULL : comma;
    if (decimal && strchr(text, *decimal) != decimal)
        decimal = NULL; /* there are two: 1.234.567 */
    if (!strncmp(text, "\xe2\x88\x92", 3)) { /* a real minus sign */
        plain[n++] = '-';
        text += 3;
    }
    bool digits = false;
    for (; *text && n < sizeof plain - 1; ++text) {
        if (isdigit((unsigned char)*text)) {
            plain[n++] = *text;
            digits = true;
        } else if (text == decimal)
            plain[n++] = '.';
        else if (*text == '-' && !n)
            plain[n++] = '-';
        else if (isalpha((unsigned char)*text))
            break; /* 320 kcal */
    }
    plain[n] = '\0';
    *number = atof(plain);
    return digits;
}

static bool real_day(int y, int m, int d)
{
    static const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    return y > 1969 && y < 2100 && m > 0 && m < 13 && d > 0 && d <= days[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 || y % 400 == 0));
}

static int read_hour(const char *text)
{
    const char *colon = strchr(text, ':');
    if (!colon || colon == text || !isdigit((unsigned char)colon[-1]))
        return -1;
    const char *start = colon - 1;
    if (start > text && isdigit((unsigned char)start[-1]))
        --start;
    int hour = atoi(start);
    for (const char *c = colon; *c; ++c)
        if (tolower((unsigned char)c[0]) == 'm' && c > colon + 1) {
            int half = tolower((unsigned char)c[-1]);
            if (half == 'p' && hour < 12) hour += 12;
            if (half == 'a' && hour == 12) hour = 0;
        }
    return hour < 24 ? hour : -1;
}

/* 0 for none. The order of 1/2/2026 is what the file shows it to be. */
static int read_day(struct reading *r, const char *text)
{
    static const char months[] = "janfebmaraprmayjunjulaugsepoctnovdec";
    int number[3], count = 0, digits[3], month = 0;
    char sign = 0;
    for (const char *c = text; *c && count < 3;) {
        if (isdigit((unsigned char)*c)) {
            digits[count] = (int)strspn(c, "0123456789");
            if (digits[count] > 8)
                return 0;
            number[count] = atoi(c);
            c += digits[count++];
            if (count == 1)
                sign = *c;
            if (*c == ':')
                return 0; /* only a time */
        } else if (isalpha((unsigned char)*c)) {
            size_t n = 0;
            char word[4] = "";
            for (; isalpha((unsigned char)c[n]); ++n)
                if (n < 3)
                    word[n] = (char)tolower((unsigned char)c[n]);
            const char *at = n >= 3 && !month ? strstr(months, word) : NULL;
            if (at && (at - months) % 3 == 0)
                month = (int)(at - months) / 3 + 1;
            c += n;
        } else
            ++c;
    }
    int y, m, d;
    if (count >= 1 && digits[0] == 8 && !month)
        y = number[0] / 10000, m = number[0] / 100 % 100, d = number[0] % 100;
    else if (month && count >= 2) {
        bool year_first = digits[0] == 4;
        y = number[year_first ? 0 : 1], m = month, d = number[year_first ? 1 : 0];
    } else if (count < 3)
        return 0;
    else if (digits[0] == 4)
        y = number[0], m = number[1], d = number[2];
    else {
        bool day_first = sign == '.' || r->day_first;
        if (sign != '.') {
            r->over_first = r->over_first || number[0] > 12;
            r->over_second = r->over_second || number[1] > 12;
            r->unclear = r->unclear || number[0] != number[1];
        }
        y = number[2], m = number[day_first ? 1 : 0], d = number[day_first ? 0 : 1];
    }
    if (y < 100)
        y += 2000;
    return real_day(y, m, d) ? (y * 100 + m) * 100 + d : 0;
}

/* Until the ids are made, the change's other fields hold what is needed for that. */
enum { ONE, MEAL_SUM, DAY_SUM };
static void add(struct reading *r, const struct entry *e, int sum)
{
    struct import *m = r->import;
    if (m->count == m->room) {
        int room = m->room ? m->room * 2 : 1024;
        struct change *more = m->room < IMPORT_LIMIT ? realloc(m->changes, (size_t)room * sizeof *more) : NULL;
        if (!more) {
            m->full = true;
            return;
        }
        m->changes = more;
        m->room = room;
    }
    m->changes[m->count] = (struct change){.what = ENTRY_NEW, .entry = *e, .was = (uint32_t)m->count, .before = sum};
    ++m->count;
}


static bool has_word(const char *text, const char *const *words)
{
    char plain[64];
    bare(plain, text);
    for (; *words; ++words)
        if (strstr(plain, *words))
            return true;
    return false;
}

static void read_row(struct reading *r, char *cell[CELLS], int count)
{
    static const char *const burned[] = {"exercise", "outtake", "burned", "activity", "workout", NULL};
    const char *text[COLUMNS];
    double number = 0, amount;
    for (int i = 0; i < COLUMNS; ++i)
        text[i] = r->column[i] >= 0 && r->column[i] < count ? cell[r->column[i]] : "";
    if (read_number(text[DELETED], r->delimiter, &number) ? number != 0 : tolower((unsigned char)*text[DELETED]) == 't')
        return;
    struct entry e = {.id = ""};
    bool any = read_number(text[CAL], r->delimiter, &number);
    if (!any && (any = read_number(text[KJ], r->delimiter, &number)))
        number /= 4.184;
    if (!any && (any = read_number(text[PER_100], r->delimiter, &number) && read_number(text[AMOUNT], r->delimiter, &amount)))
        number *= amount / 100;
    if (!any || number == 0) {
        double out;
        if (read_number(text[BURNED_BY_HAND], r->delimiter, &out) || read_number(text[BURNED], r->delimiter, &out)) {
            any = e.out = true;
            number = out;
        }
    }
    if (!any)
        return;
    int name = 0;
    while (name < r->name_count && (r->names[name] >= count || !*cell[r->names[name]]))
        ++name;
    e.out = e.out || number < 0 || (name < r->name_count && r->activity[name]) || has_word(text[KIND], burned) || has_word(text[MEAL], burned);
    number = number < 0 ? -number : number;
    e.day = read_day(r, text[DATE]);
    if (!e.day || number > CAL_LIMIT) {
        ++r->import->unread;
        return;
    }
    e.cal = (int)(number + 0.5);
    int hour = read_hour(text[TIME]);
    e.part = meal_part(text[MEAL], -1);
    if (e.part < 0)
        e.part = meal_part(text[KIND], hour >= 0 ? hour : read_hour(text[DATE]));
    if (e.part < 0)
        e.part = 1;
    int sum = ONE;
    if (name < r->name_count)
        entry_name(e.name, cell[r->names[name]]);
    if (!*e.name && e.out)
        entry_name(e.name, text[KIND]);
    if (!*e.name && !e.out) {
        entry_name(e.name, text[MEAL]);
        sum = *e.name ? MEAL_SUM : DAY_SUM;
        if (!*e.name)
            strcpy(e.name, "Day's Total");
    }
    if (!*e.name || (!e.cal && (e.out || sum)))
        return; /* what a day burns by itself is no activity */
    if (*text[ID]) {
        const char *own = strncmp(text[ID], "q2-", 3) ? NULL : text[ID] + 3;
        if (own && strlen(own) == 16 && strspn(own, "0123456789abcdef") == 16)
            strcpy(e.id, own);
        else
            snprintf(e.id, sizeof e.id, "1%015llx", (unsigned long long)(hash_long(text[ID]) >> 4));
    }
    add(r, &e, sum);
}

static void read_table(struct reading *r, struct source *s)
{
    char *cell[CELLS];
    int length;
    r->table = false;
    for (int line = 0; (length = read_record(s, r->record)) != -1; ++line) {
        if (length == -2) {
            r->import->unread += r->table;
            continue;
        }
        if (!r->table || (line < 30 && length < 2000)) {
            bool header = false;
            for (const char *d = ",;\t"; *d && !header; ++d)
                header = (!r->table || *d == r->delimiter) && read_header(r, r->record, *d);
            if (header)
                continue;
        }
        if (r->table)
            read_row(r, cell, split(r->record, r->delimiter, cell));
        else if (line > 60)
            return;
    }
}

/* ---- ZIP ---- */

static uint32_t little(const unsigned char *p, int bytes)
{
    uint32_t n = 0;
    while (bytes--)
        n = n << 8 | p[bytes];
    return n;
}

static bool table_name(const char *name)
{
    const char *dot = strrchr(name, '.');
    return dot && (!strcasecmp(dot, ".csv") || !strcasecmp(dot, ".tsv") || !strcasecmp(dot, ".txt"));
}

static void read_zip(struct reading *r, struct source *s, long size)
{
    unsigned char *tail = malloc(65557), head[46];
    long length = size < 65557 ? size : 65557, end = -1;
    if (tail && !fseek(s->file, size - length, SEEK_SET) && fread(tail, 1, (size_t)length, s->file) == (size_t)length)
        for (long i = length - 22; i >= 0 && end < 0; --i)
            if (little(tail + i, 4) == 0x06054b50)
                end = i;
    int count = end < 0 ? 0 : (int)little(tail + end + 10, 2);
    long at = end < 0 ? 0 : (long)little(tail + end + 16, 4);
    free(tail);
    for (int i = 0; i < count; ++i) {
        char name[256];
        if (fseek(s->file, at, SEEK_SET) || fread(head, 1, 46, s->file) != 46 || little(head, 4) != 0x02014b50)
            return;
        size_t n = little(head + 28, 2);
        uint32_t method = little(head + 10, 2), packed = little(head + 20, 4), where = little(head + 42, 4);
        at += 46 + (long)(n + little(head + 30, 2) + little(head + 32, 2));
        if (n >= sizeof name || fread(name, 1, n, s->file) != n)
            continue;
        name[n] = '\0';
        if (!table_name(name) || !strncmp(name, "__MACOSX", 8) || head[8] & 1 || (method && method != 8) || packed == 0xffffffff)
            continue;
        if (fseek(s->file, (long)where, SEEK_SET) || fread(head, 1, 30, s->file) != 30 || little(head, 4) != 0x04034b50 ||
            fseek(s->file, (long)(little(head + 26, 2) + little(head + 28, 2)), SEEK_CUR))
            continue;
        s->left = packed;
        s->at = s->end = 0;
        s->bad = false;
        s->packed = method == 8;
        memset(&s->z, 0, sizeof s->z);
        if (s->packed && inflateInit2(&s->z, -MAX_WBITS) != Z_OK)
            return;
        read_table(r, s);
        if (s->packed)
            inflateEnd(&s->z);
        r->import->unread += s->bad;
    }
}

static bool read_all(struct reading *r, const char *path)
{
    struct import *m = r->import;
    struct source *s = calloc(1, sizeof *s);
    unsigned char start[4] = {0};
    m->count = m->unread = 0;
    m->full = r->over_first = r->over_second = r->unclear = false;
    s = s && (s->file = fopen(path, "rb")) ? s : (free(s), NULL);
    if (!s)
        return false;
    fseek(s->file, 0, SEEK_END);
    long size = ftell(s->file);
    rewind(s->file);
    bool zip = fread(start, 1, 4, s->file) == 4 && little(start, 4) == 0x04034b50;
    if (zip)
        read_zip(r, s, size);
    else if (size > 0) {
        rewind(s->file);
        s->left = (uint32_t)size;
        read_table(r, s);
    }
    bool ok = !ferror(s->file);
    fclose(s->file);
    free(s);
    return ok;
}

/* ---- What of it is new ---- */

static int by_day(const void *a, const void *b)
{
    const struct change *x = a, *y = b;
    return x->entry.day != y->entry.day ? x->entry.day - y->entry.day : x->was < y->was ? -1 : 1;
}

/* A day's sum is left out where the same file has what it is the sum of. */
static void drop_sums(struct import *m)
{
    int kept = 0;
    for (int from = 0, to; from < m->count; from = to) {
        bool parts = false;
        for (to = from; to < m->count && m->changes[to].entry.day == m->changes[from].entry.day; ++to)
            parts = parts || (!m->changes[to].entry.out && m->changes[to].before != DAY_SUM);
        for (int i = from; i < to; ++i)
            if (!parts || m->changes[i].before != DAY_SUM)
                m->changes[kept++] = m->changes[i];
    }
    m->count = kept;
}

/* An id by what it says, so that the same file, or a longer one of the same app, brings nothing twice. The calories of a sum are
 * left out of it: they grow while the day goes on. */
static void make_ids(struct import *m)
{
    for (int i = 0; i < m->count; ++i) {
        struct entry *e = &m->changes[i].entry;
        if (*e->id)
            continue;
        int same = 0, cal = m->changes[i].before ? -1 : e->cal;
        for (int j = i - 1; j >= 0 && m->changes[j].entry.day == e->day; --j) {
            const struct entry *other = &m->changes[j].entry;
            same += other->part == e->part && other->out == e->out && (cal < 0 || other->cal == cal) && !strcmp(other->name, e->name);
        }
        char text[NAME_SIZE + 60];
        snprintf(text, sizeof text, "%d %d %d %d %d %s", e->day, e->part, e->out, cal, same, e->name);
        snprintf(e->id, sizeof e->id, "1%015llx", (unsigned long long)(hash_long(text) >> 4));
    }
}

static bool compare(struct import *m, const char *folder)
{
    struct diary *d = calloc(1, sizeof *d);
    int kept = 0;
    if (!d)
        return false;
    snprintf(d->folder, sizeof d->folder, "%s", folder);
    for (int i = 0; i < m->count; ++i) {
        struct change c = m->changes[i];
        bool sum = c.before != ONE;
        diary_open(d, c.entry.day);
        const struct entry *there = diary_find(d, c.entry.id);
        c.was = 0;
        c.before = 0;
        if (there && sum && there->cal != c.entry.cal) {
            c.what = ENTRY_SET;
            c.was = entry_hash(there);
            c.before = there->cal;
        } else if (there) {
            ++m->here;
            continue;
        }
        m->changes[kept++] = c;
    }
    m->count = kept;
    free(d);
    return true;
}

bool import_read(struct import *m, const char *path, const char *folder, int day_first)
{
    struct reading r = {.import = m, .day_first = day_first > 0, .record = malloc(RECORD_SIZE)};
    memset(m, 0, sizeof *m);
    bool ok = r.record && read_all(&r, path);
    if (ok && day_first < 0 && r.over_first && !r.over_second) {
        r.day_first = true;
        ok = read_all(&r, path);
    }
    m->day_first = r.day_first;
    m->either = r.unclear && !r.over_first && !r.over_second;
    free(r.record);
    if (!ok || !m->count) {
        import_free(m);
        return false;
    }
    qsort(m->changes, (size_t)m->count, sizeof *m->changes, by_day);
    drop_sums(m);
    make_ids(m);
    m->first = m->changes[0].entry.day;
    m->last = m->changes[m->count - 1].entry.day;
    for (int i = 0; i < m->count; ++i)
        ++*(m->changes[i].entry.out ? &m->activities : &m->foods);
    return compare(m, folder);
}

void import_free(struct import *m)
{
    int unread = m->unread;
    free(m->changes);
    memset(m, 0, sizeof *m);
    m->unread = unread;
}

void import_reverse(struct import *m)
{
    for (int i = 0; i < m->count; ++i) {
        struct change *c = &m->changes[i];
        c->was = entry_hash(&c->entry);
        if (c->what == ENTRY_NEW)
            c->what = ENTRY_GONE;
        else {
            int cal = c->before;
            c->before = c->entry.cal;
            c->entry.cal = cal;
        }
    }
}

static int by_name(const void *a, const void *b) { return strcasecmp(((const struct import_file *)a)->name, ((const struct import_file *)b)->name); }

int import_files(const char *folder, struct import_file *files, int limit)
{
    int count = 0;
    DIR *dir = opendir(folder);
    for (struct dirent *item; dir && count < limit && (item = readdir(dir));) {
        const char *dot = strrchr(item->d_name, '.');
        char path[800];
        struct stat about;
        if (*item->d_name == '.' || !dot || !strcmp(item->d_name, EXPORT_ZIP) || (!table_name(item->d_name) && strcasecmp(dot, ".zip")) ||
            strlen(item->d_name) >= sizeof files->name)
            continue;
        snprintf(path, sizeof path, "%s/%s", folder, item->d_name);
        if (stat(path, &about) || !S_ISREG(about.st_mode))
            continue;
        strcpy(files[count].name, item->d_name);
        files[count++].size = (long)about.st_size;
    }
    if (dir)
        closedir(dir);
    qsort(files, (size_t)count, sizeof *files, by_name);
    return count;
}

/* ---- Export ---- */

static const char *const meals[PARTS] = {"Breakfast", "Lunch", "Dinner"};

static void quoted(char out[2 * NAME_SIZE + 4], const char *text)
{
    size_t n = 0;
    out[n++] = '"';
    for (; *text; ++text) {
        if (*text == '"')
            out[n++] = '"';
        out[n++] = *text;
    }
    out[n++] = '"';
    out[n] = '\0';
}

/* A ZIP file whose parts are written as they come: what is only known after them is put before them then. */
struct part { const char *name; long at; uint32_t crc, size; };

static void put(unsigned char **p, uint32_t n, int bytes)
{
    for (; bytes--; n >>= 8)
        *(*p)++ = (unsigned char)n;
}

static void part_head(FILE *file, const struct part *part, bool central, time_t now)
{
    unsigned char head[46], *p = head;
    struct tm t;
    localtime_r(&now, &t);
    put(&p, central ? 0x02014b50 : 0x04034b50, 4);
    if (central)
        put(&p, 20, 2);
    put(&p, 20, 2);     /* the version that is needed */
    put(&p, 1 << 11, 2); /* UTF-8 */
    put(&p, 0, 2);      /* stored */
    put(&p, (uint32_t)(t.tm_hour << 11 | t.tm_min << 5 | t.tm_sec / 2), 2);
    put(&p, t.tm_year < 80 ? 0x21 : (uint32_t)((t.tm_year - 80) << 9 | (t.tm_mon + 1) << 5 | t.tm_mday), 2);
    put(&p, part->crc, 4);
    put(&p, part->size, 4);
    put(&p, part->size, 4);
    put(&p, (uint32_t)strlen(part->name), 2);
    put(&p, 0, 2);
    if (central) {
        put(&p, 0, 2), put(&p, 0, 2), put(&p, 0, 2), put(&p, 0, 4);
        put(&p, (uint32_t)part->at, 4);
    }
    fwrite(head, 1, (size_t)(p - head), file);
    fputs(part->name, file);
}

static void part_text(FILE *file, struct part *part, const char *text)
{
    size_t n = strlen(text);
    part->crc = (uint32_t)crc32(part->crc, (const Bytef *)text, (uInt)n);
    part->size += (uint32_t)n;
    fwrite(text, 1, n, file);
}

static int by_part(const void *a, const void *b)
{
    const struct entry *x = a, *y = b;
    return x->day != y->day ? x->day - y->day : x->part != y->part ? x->part - y->part : strcmp(x->id, y->id);
}

/* what: 0 for calories.csv, 1 and 2 for the foods and the activities of OpenNutriTracker. Its CSV reader takes the columns it
 * finds by name; its own quick entries are 100 g of a food with the calories for 100 g. */
static int write_entries(FILE *file, struct part *part, const char *folder, int what)
{
    static const char *const hours[PARTS] = {"08:00:00", "12:30:00", "18:30:00"}, *const slots[PARTS] = {"breakfast", "lunch", "dinner"};
    int months[MONTH_LIMIT], total = 0;
    struct diary *d = calloc(1, sizeof *d);
    if (!d)
        return -1;
    snprintf(d->folder, sizeof d->folder, "%s", folder);
    for (int i = diary_months(folder, months) - 1; i >= 0; --i) {
        diary_open(d, months[i] * 100 + 1);
        if (d->locked) {
            total = -1;
            break;
        }
        qsort(d->entries, (size_t)d->count, sizeof *d->entries, by_part);
        for (int j = 0; j < d->count; ++j) {
            const struct entry *e = &d->entries[j];
            char line[600], name[2 * NAME_SIZE + 4], day[16];
            snprintf(day, sizeof day, "%04d-%02d-%02d", e->day / 10000 % 10000, e->day / 100 % 100, e->day % 100);
            quoted(name, e->name);
            if (!what)
                fprintf(file, "%s,%s,%s,%s,%d,q2-%s\r\n", day, meals[e->part], e->out ? "Outtake" : "Intake", name, e->cal, e->id);
            else if (what == 1 + e->out) {
                if (e->out)
                    snprintf(line, sizeof line, "q2-%s,%sT%s.000,0,%d,99999,%s,user-entered kcal,0,conditioningExercise,%d\n", e->id, day,
                             hours[e->part], e->cal, name, e->cal);
                else
                    snprintf(line, sizeof line, "q2-%s,%sT%s.000,%s,100,g,q2-%s,%s,custom,100,gml,gml,%d,0,0,0\n", e->id, day, hours[e->part],
                             slots[e->part], e->id, name, e->cal);
                part_text(file, part, line);
            } else
                continue;
            ++total;
        }
    }
    free(d);
    return total;
}

int export_diary(const char *diary_folder, const char *folder)
{
    char path[512];
    mkdir(folder, 0755);
    snprintf(path, sizeof path, "%.440s/" EXPORT_CSV, folder);
    FILE *file = save_begin(path);
    if (!file)
        return -1;
    fputs("\xef\xbb\xbf" "Date,Meal,Type,Name,Calories,ID\r\n", file); /* the mark tells spreadsheets that it is UTF-8 */
    int count = write_entries(file, NULL, diary_folder, 0);
    if (count < 0) {
        save_drop(file, path);
        return -1;
    }
    if (!save_end(file, path))
        return -1;

    snprintf(path, sizeof path, "%.440s/" EXPORT_ZIP, folder);
    if (!(file = save_begin(path)))
        return -1;
    struct part parts[] = {{.name = "user_activity.csv"}, {.name = "user_intake.csv"}, {.name = "user_tracked_day.csv"}};
    static const char *const heads[] = {
        "id,date,duration,burned_kcal,activity_code,specific_activity,description,mets,type,user_kcal\n",
        ("id,date_time,type,amount,unit,meal_code,meal_name,meal_source,meal_quantity,meal_unit,meal_serving_unit,kcal_per_100g,"
        "carbs_per_100g,fat_per_100g,protein_per_100g\n"),
        "day,calorie_goal,calories_tracked\n"}; /* without rows: they would replace the goals it has */
    time_t now = time(NULL);
    bool ok = true;
    for (int i = 0; i < 3; ++i) {
        parts[i].at = ftell(file);
        part_head(file, &parts[i], false, now);
        part_text(file, &parts[i], heads[i]);
        ok = ok && (i == 2 || write_entries(file, &parts[i], diary_folder, 2 - i) >= 0);
        long end = ftell(file);
        fseek(file, parts[i].at, SEEK_SET);
        part_head(file, &parts[i], false, now);
        fseek(file, end, SEEK_SET);
    }
    long from = ftell(file);
    for (int i = 0; i < 3; ++i)
        part_head(file, &parts[i], true, now);
    unsigned char tail[22], *p = tail;
    long to = ftell(file);
    put(&p, 0x06054b50, 4), put(&p, 0, 4), put(&p, 3, 2), put(&p, 3, 2);
    put(&p, (uint32_t)(to - from), 4), put(&p, (uint32_t)from, 4), put(&p, 0, 2);
    fwrite(tail, 1, sizeof tail, file);
    if (!ok) {
        save_drop(file, path);
        return -1;
    }
    return save_end(file, path) ? count : -1;
}
