/* SPDX-License-Identifier: GPL-3.0-only */
#include "sync.h"
#include "card_settle.h"
#include "diary.h"
#include "files.h"
#include "http.h"
#include "json.h"

#include <ctype.h>
#include <curl/curl.h>
#include <errno.h>
#include <pthread.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

enum { BODY_SIZE = 256 * 1024, KEY_SIZE = 24, REMOTE_SIZE = 96 };
#define SOURCE "Q2 Calories"

/* ---- Settings ---- */

static const struct { const char *id, *title, *url; } kinds[SERVER_TYPES] = {
    [SPARKYFITNESS] = {"sparkyfitness", "SparkyFitness", ""}, [SCHAUTRACK] = {"schautrack", "Schautrack", ""},
    [NUTRITRACE] = {"nutritrace", "NutriTrace", ""},          [WGER] = {"wger", "wger", "https://wger.de"},
    [HOMEASSISTANT] = {"homeassistant", "Home Assistant", ""}, [INFLUXDB] = {"influxdb", "InfluxDB", ""},
    [INTERVALS] = {"intervals", "Intervals.icu", "https://intervals.icu"}, [WEBHOOK] = {"webhook", "Webhook", ""},
    [WEBDAV] = {"webdav", "WebDAV", ""},
};
const char *server_title(enum server_type type) { return kinds[type].title; }
bool server_gives(enum server_type type) { return type == SPARKYFITNESS || type == SCHAUTRACK || type == NUTRITRACE; }

static const char *const modes[] = {"send", "both", "off"};
static void load_modes(struct servers *s, const char *folder)
{
    char path[512];
    bool ok;
    snprintf(path, sizeof path, "%.440s/sync-modes.tsv", folder);
    char *text = read_file(path, &ok), *rest = text;
    for (char *line; (line = next_line(&rest));) {
        char *mode = strchr(line, '\t');
        if (!mode)
            continue;
        *mode++ = '\0';
        for (int i = 0; i < s->count; ++i)
            for (int m = 0; m < 3; ++m)
                if (!strcasecmp(s->at[i].name, line) && !strcmp(mode, modes[m]) && (m != MODE_BOTH || server_gives(s->at[i].type)))
                    s->at[i].mode = (enum sync_mode)m;
    }
    free(text);
}

bool servers_save_modes(const struct servers *s, const char *folder)
{
    char path[512];
    snprintf(path, sizeof path, "%.440s/sync-modes.tsv", folder);
    FILE *file = save_begin(path);
    if (!file)
        return false;
    for (int i = 0; i < s->count; ++i)
        fprintf(file, "%s\t%s\n", s->at[i].name, modes[s->at[i].mode]);
    return save_end(file, path);
}

static char *trimmed(char *text)
{
    text += strspn(text, " \t");
    size_t n = strlen(text);
    while (n && isspace((unsigned char)text[n - 1]))
        text[--n] = '\0';
    return text;
}

static bool usable(const struct server *s)
{
    if (strncmp(s->url, "http://", 7) && strncmp(s->url, "https://", 8))
        return false;
    for (const char *c = s->url; *c; ++c)
        if ((unsigned char)*c <= ' ' || *c == '"')
            return false;
    if (s->type == INFLUXDB && !*s->bucket)
        return false;
    return *s->key || s->type == WEBHOOK || s->type == WEBDAV;
}

void servers_load(struct servers *s, const char *folder)
{
    char path[512];
    bool ok;
    memset(s, 0, sizeof *s);
    snprintf(path, sizeof path, "%.440s/servers.ini", folder);
    char *text = read_file(path, &ok), *rest = text;
    struct server *server = NULL;
    if (rest && !strncmp(rest, "\xef\xbb\xbf", 3))
        rest += 3;
    for (char *line; (line = next_line(&rest));) {
        line = trimmed(line);
        if (*line == '[') {
            server = NULL;
            char *end = strchr(line, ']');
            if (!end || s->count == SERVER_LIMIT)
                continue;
            *end = '\0';
            char *name = trimmed(line + 1);
            size_t n = strcspn(name, " \t");
            for (int i = 0; i < SERVER_TYPES; ++i)
                if (strlen(kinds[i].id) == n && !strncasecmp(name, kinds[i].id, n)) {
                    server = &s->at[s->count++];
                    server->type = (enum server_type)i;
                    snprintf(server->name, sizeof server->name, "%s", name);
                    snprintf(server->url, sizeof server->url, "%s", kinds[i].url);
                }
            continue;
        }
        char *value = strchr(line, '=');
        if (!server || !value || *line == '#' || *line == ';')
            continue;
        *value++ = '\0';
        const char *key = trimmed(line);
        value = trimmed(value);
        struct { const char *key; char *to; size_t size; } fields[] = {
            {"url", server->url, sizeof server->url}, {"key", server->key, sizeof server->key},
            {"user", server->user, sizeof server->user}, {"password", server->password, sizeof server->password},
            {"org", server->org, sizeof server->org}, {"bucket", server->bucket, sizeof server->bucket}};
        for (size_t i = 0; i < sizeof fields / sizeof *fields; ++i)
            if (!strcasecmp(key, fields[i].key) && *value) {
                if (strlen(value) >= fields[i].size)
                    fields[i].to[0] = '\0'; /* a cut one would be sent to the wrong place */
                else
                    strcpy(fields[i].to, value);
            }
    }
    free(text);
    load_modes(s, folder);
    for (int i = 0; i < s->count; ++i) {
        server = &s->at[i];
        size_t n = strlen(server->url);
        while (n && server->url[n - 1] == '/' && server->type != WEBHOOK)
            server->url[--n] = '\0';
        if (!usable(server))
            server->status = SYNC_SETTINGS;
        for (int j = 0; j < i; ++j) /* they would share what is remembered */
            if (!strcasecmp(s->at[j].name, server->name))
                server->status = SYNC_SETTINGS;
    }
}

/* ---- What a server has ---- */

struct record {
    char key[KEY_SIZE]; /* an entry's id, or "d20261229" or "m202612" */
    uint32_t hash;
    int day;
    char remote[REMOTE_SIZE]; /* what the server calls it */
    bool seen;
};
struct run {
    struct server *server;
    const char *folder;
    const struct foods *foods;
    int today;
    struct diary *diary;
    struct record *records;
    int count, room;
    FILE *journal;
    char journal_path[512], ca[512];
    char *body, *reply;
    bool body_ok, stop, incomplete; /* stop: nothing more can be sent now; incomplete: something was not taken */
    char error[160];
};

static uint32_t hash_text(uint32_t hash, const char *text)
{
    do
        hash = (hash ^ (unsigned char)*text) * 16777619u;
    while (*text++);
    return hash;
}
static uint32_t hash_number(uint32_t hash, int n)
{
    char text[16];
    snprintf(text, sizeof text, "%d", n);
    return hash_text(hash, text);
}
#define HASH 0x811c9dc5u

static struct record *find(struct run *r, const char *key)
{
    for (int i = 0; i < r->count; ++i)
        if (!strcmp(r->records[i].key, key))
            return &r->records[i];
    return NULL;
}

static struct record *keep(struct run *r, const char *key)
{
    struct record *record = find(r, key);
    if (record)
        return record;
    if (r->count == r->room) {
        int room = r->room ? r->room * 2 : 256;
        struct record *more = realloc(r->records, (size_t)room * sizeof *more);
        if (!more)
            return NULL;
        r->records = more;
        r->room = room;
    }
    record = &r->records[r->count++];
    memset(record, 0, sizeof *record);
    snprintf(record->key, sizeof record->key, "%s", key);
    return record;
}

static void drop(struct run *r, struct record *record) { *record = r->records[--r->count]; }

/* On the card at once: what was sent must not be sent as new again if the app is closed now. */
static void note(struct run *r, const char *key, uint32_t hash, int day, const char *remote)
{
    struct record *record = keep(r, key);
    if (record) {
        record->hash = hash;
        record->day = day;
        record->seen = true;
        snprintf(record->remote, sizeof record->remote, "%s", remote);
    }
    if (!record || fprintf(r->journal, "%s\t%u\t%d\t%s\n", key, hash, day, remote) < 0 || fflush(r->journal)) {
        r->server->status = SYNC_CARD;
        r->stop = true;
    }
}
static void note_gone(struct run *r, struct record *record)
{
    if (fprintf(r->journal, "%s\t-\n", record->key) < 0 || fflush(r->journal)) {
        r->server->status = SYNC_CARD;
        r->stop = true;
    }
    drop(r, record);
}

static uint32_t address(const struct server *s)
{
    uint32_t hash = hash_text(HASH, s->url);
    hash = hash_text(hash, s->user);
    return hash_text(hash_text(hash, s->org), s->bucket);
}

static bool journal_open(struct run *r)
{
    char name[40];
    size_t n = 0;
    for (const char *c = r->server->name; *c && n < sizeof name - 1; ++c)
        name[n++] = isalnum((unsigned char)*c) ? (char)tolower((unsigned char)*c) : '-';
    name[n] = '\0';
    snprintf(r->journal_path, sizeof r->journal_path, "%.440s/sync-%s.tsv", r->folder, name);
    bool ok;
    char *text = read_file(r->journal_path, &ok), *rest = text, *line = ok ? next_line(&rest) : NULL;
    unsigned server;
    /* For another address none of it holds. */
    bool ours = line && sscanf(line, "server\t%u", &server) == 1 && server == address(r->server);
    while (ours && (line = next_line(&rest))) {
        char *part[4] = {line, NULL, NULL, NULL};
        for (int i = 1; i < 4 && part[i - 1]; ++i)
            if ((part[i] = strchr(part[i - 1], '\t')))
                *part[i]++ = '\0';
        if (!part[1] || strlen(line) >= KEY_SIZE)
            continue;
        if (!strcmp(part[1], "-")) {
            struct record *record = find(r, line);
            if (record)
                drop(r, record);
        } else if (part[3] && strlen(part[3]) < REMOTE_SIZE) {
            struct record *record = keep(r, line);
            if (!record)
                break;
            record->hash = (uint32_t)strtoul(part[1], NULL, 10);
            record->day = atoi(part[2]);
            strcpy(record->remote, part[3]);
        }
    }
    free(text);
    if (!ok)
        return false;
    /* Written anew: shorter, and whole after one that was cut. */
    FILE *file = save_begin(r->journal_path);
    if (!file)
        return false;
    fprintf(file, "server\t%u\n", address(r->server));
    for (int i = 0; i < r->count; ++i)
        fprintf(file, "%s\t%u\t%d\t%s\n", r->records[i].key, r->records[i].hash, r->records[i].day, r->records[i].remote);
    if (!save_end(file, r->journal_path))
        return false;
    r->journal = fopen(r->journal_path, "a");
    return r->journal != NULL;
}

/* ---- Requests ---- */

static int cancelled; /* atomic */

static void body_start(struct run *r) { r->body[0] = '\0'; r->body_ok = true; }
#define ADD(...) add_text(r->body, BODY_SIZE, &r->body_ok, __VA_ARGS__)
static void add_string(struct run *r, const char *name, const char *value)
{
    ADD("\"%s\":", name);
    add_json(r->body, BODY_SIZE, &r->body_ok, value);
}

static bool good(int status) { return status >= 200 && status < 300; }

/* path: after the server's address. The body is r->body when it has a type. A failure that the next request would only meet
 * again ends this server's turn. */
static int ask(struct run *r, const char *method, const char *path, const char *type, const char *extra)
{
    struct server *s = r->server;
    char url[640], auth[600], why[96] = "";
    if (__atomic_load_n(&cancelled, __ATOMIC_ACQUIRE)) {
        r->stop = true;
        return 0;
    }
    if (type && !r->body_ok) {
        r->incomplete = true;
        snprintf(r->error, sizeof r->error, "too much for one request");
        return 0;
    }
    snprintf(url, sizeof url, "%s%s", s->url, path);
    struct http q = {.method = method, .url = url, .type = type, .body = type ? r->body : NULL, .ca = r->ca, .cancelled = &cancelled};
    int n = 0;
    if (s->type == INTERVALS) {
        q.user = "API_KEY";
        q.password = s->key;
    } else if (*s->user) {
        q.user = s->user;
        q.password = s->password;
    } else if (*s->key) {
        bool token = s->type == WGER || s->type == INFLUXDB;
        snprintf(auth, sizeof auth, "Authorization: %s %s", token ? "Token" : "Bearer", s->key);
        q.headers[n++] = auth;
    }
    if (extra)
        q.headers[n] = extra;
    int status = http_send(&q, r->reply, why, sizeof why);
    if (good(status))
        return status;
    if (!status) {
        r->stop = true;
        if (!__atomic_load_n(&cancelled, __ATOMIC_ACQUIRE))
            s->status = SYNC_OFFLINE;
        snprintf(r->error, sizeof r->error, "%s", why);
        return 0;
    }
    if (status == 404 && strcmp(method, "POST"))
        return status; /* gone there: the caller knows what that means */
    snprintf(r->error, sizeof r->error, "HTTP %d for %s %.100s", status, method, path);
    s->code = status;
    r->incomplete = true;
    if (status == 401 || status == 403 || status == 429 || status >= 500 || status < 400) {
        r->stop = true;
        s->status = status == 401 || status == 403 ? SYNC_REFUSED : SYNC_FAILED;
    }
    return status;
}

static const char *date(int day, char out[16])
{
    snprintf(out, 16, "%04d-%02d-%02d", day / 10000 % 10000, day / 100 % 100, day % 100);
    return out;
}

/* ---- Servers that take entries ---- */

/* An entry that came from a server has an id made of that server's name and its id there: "2", five digits, ten digits. The
 * address is not in it, so that the server can move. */
static void got_id(const struct run *r, const char *remote, char id[ID_SIZE])
{
    char name[40];
    size_t n = 0;
    for (const char *c = r->server->name; *c && n < sizeof name - 1; ++c)
        name[n++] = (char)tolower((unsigned char)*c);
    name[n] = '\0';
    snprintf(id, ID_SIZE, "2%05x%010llx", (unsigned)(hash_long(name) >> 44), (unsigned long long)(hash_long(remote) >> 24));
}
static bool is_theirs(const struct run *r, const char *id)
{
    char own[ID_SIZE];
    got_id(r, "", own);
    return !strncmp(id, own, 6);
}

/* The app does not ask how long an activity took: its list has 30 minutes, and more calories are taken for more time. */
static int seconds(const struct run *r, const struct entry *e)
{
    const struct food *usual = foods_built_in(r->foods, e->name, true);
    int time = usual && usual->cal && e->cal ? 1800 * e->cal / usual->cal : 1800;
    return time < 60 ? 60 : time > 6 * 3600 ? 6 * 3600 : time;
}

static bool sparky_ok(struct run *r, int sent)
{
    if (json_item(json_member(r->reply, "processed"), sent - 1))
        return true;
    r->incomplete = true;
    snprintf(r->error, sizeof r->error, "SparkyFitness did not take an entry: %.80s",
             json_member(r->reply, "errors") ? json_member(r->reply, "errors") : r->reply);
    return false;
}

static void sparky_food(struct run *r, const struct entry *e)
{
    static const char *const meals[PARTS] = {"breakfast", "lunch", "dinner"};
    char day[16], remote[REMOTE_SIZE] = "";
    body_start(r);
    ADD("[{\"type\":\"Nutrition\",\"source\":\"" SOURCE "\",\"source_id\":\"q2-%s\",\"date\":\"%s\",\"meal_type\":\"%s\",\"calories\":%d,",
        e->id, date(e->day, day), meals[e->part], e->cal);
    add_string(r, "food_name", e->name);
    ADD("}]");
    if (good(ask(r, "POST", "/api/health-data", "application/json", NULL)) && sparky_ok(r, 1)) {
        json_text(json_member(json_member(json_item(json_member(r->reply, "processed"), 0), "data"), "id"), remote, sizeof remote);
        note(r, e->id, entry_hash(e), e->day, remote);
    }
}

/* It replaces all that this source has on a day by what one request brings: they go together, a day at a time. */
static void sparky_workouts(struct run *r, int day)
{
    char text[16];
    int count = 0;
    body_start(r);
    ADD("[");
    for (int i = 0; i < r->diary->count; ++i) {
        const struct entry *e = &r->diary->entries[i];
        if (e->day != day || !e->out || is_theirs(r, e->id))
            continue;
        ADD("%s{\"type\":\"Workout\",\"source\":\"" SOURCE "\",\"source_id\":\"q2-%s\",\"date\":\"%s\",\"duration\":%d,\"caloriesBurned\":%d,",
            count++ ? "," : "", e->id, date(day, text), seconds(r, e), e->cal);
        add_string(r, "activityType", e->name);
        ADD("}");
    }
    ADD("]");
    if (!count || !good(ask(r, "POST", "/api/health-data", "application/json", "X-Workout-Model-Version: 2")) || !sparky_ok(r, count))
        return;
    for (int i = 0; i < r->diary->count && !r->stop; ++i) {
        const struct entry *e = &r->diary->entries[i];
        if (e->day != day || !e->out || is_theirs(r, e->id))
            continue;
        char remote[REMOTE_SIZE] = "", id[REMOTE_SIZE];
        for (int j = 0; j < count; ++j) {
            const char *data = json_member(json_item(json_member(r->reply, "processed"), j), "data");
            if (json_text(json_member(data, "source_id"), id, sizeof id) && !strcmp(id + (strncmp(id, "q2-", 3) ? 0 : 3), e->id))
                if (json_text(json_member(data, "id"), id, sizeof id - 4))
                    snprintf(remote, sizeof remote, "out:%.80s", id);
        }
        note(r, e->id, entry_hash(e), day, remote);
    }
}

static void schautrack(struct run *r, const struct entry *e, const struct record *had)
{
    char path[160], day[16], once[80], remote[REMOTE_SIZE] = "";
    uint32_t hash = entry_hash(e);
    body_start(r);
    ADD("{\"date\":\"%s\",\"calories\":%d,", date(e->day, day), e->out ? -e->cal : e->cal);
    add_string(r, "name", e->name);
    ADD("}");
    if (had && *had->remote) {
        snprintf(path, sizeof path, "/api/v1/entries/%s", had->remote);
        int status = ask(r, "PATCH", path, "application/json", NULL);
        if (good(status)) {
            snprintf(remote, sizeof remote, "%s", had->remote);
            note(r, e->id, hash, e->day, remote);
        }
        if (status != 404)
            return;
    }
    snprintf(once, sizeof once, "Idempotency-Key: q2-%s-%u", e->id, hash);
    if (!good(ask(r, "POST", "/api/v1/entries", "application/json", once)))
        return;
    json_text(json_member(r->reply, "id"), remote, sizeof remote);
    note(r, e->id, hash, e->day, remote);
}

/* cal 0 and no name: an activity that was deleted here, as it cannot be there */
static bool nutritrace(struct run *r, const char *id, int day, const char *name, int cal, int time)
{
    char text[16];
    body_start(r);
    ADD("{\"date\":\"%s\",\"kcal\":%d,\"duration_min\":%d,\"external_id\":\"q2-%s\",", date(day, text), cal, time, id);
    add_string(r, "name", name);
    ADD("}");
    return good(ask(r, "POST", "/api/v1/activity", "application/json", NULL));
}

static bool webhook(struct run *r, const char *event, const char *id, int day, const struct entry *e)
{
    static const char *const parts[PARTS] = {"morning", "noon", "evening"};
    char text[16];
    struct totals sum = diary_total(r->diary, day, -1);
    body_start(r);
    ADD("{\"source\":\"q2-calories\",\"event\":\"%s\",\"id\":\"%s\",\"date\":\"%s\",\"day_intake\":%d,\"day_outtake\":%d", event, id, date(day, text), sum.in, sum.out);
    if (e) {
        ADD(",\"part\":\"%s\",\"kind\":\"%s\",\"calories\":%d,", parts[e->part], e->out ? "outtake" : "intake", e->cal);
        add_string(r, "name", e->name);
    }
    ADD("}");
    return good(ask(r, "POST", "", "application/json", NULL));
}

/* False when it is still there. */
static bool delete_entry(struct run *r, const struct record *record)
{
    char path[160];
    const char *where = "/api/v1/entries/";
    switch (r->server->type) {
    case NUTRITRACE: return nutritrace(r, record->key, record->day, "Deleted", 0, 0);
    case WEBHOOK: return webhook(r, "deleted", record->key, record->day, NULL);
    case SPARKYFITNESS: where = !strncmp(record->remote, "out:", 4) ? "/api/exercise-entries/" : "/api/food-entries/"; break;
    default: break;
    }
    if (!*record->remote)
        return true;
    snprintf(path, sizeof path, "%s%s", where, record->remote + (strncmp(record->remote, "out:", 4) ? 0 : 4));
    int status = ask(r, "DELETE", path, NULL, NULL);
    return good(status) || status == 404;
}

static void send_entries(struct run *r)
{
    uint32_t workouts = 0; /* the days whose activities changed, for SparkyFitness */
    const struct diary *d = r->diary;
    for (int i = 0; i < r->count; ++i)
        r->records[i].seen = false;
    for (int i = 0; i < d->count && !r->stop; ++i) {
        const struct entry *e = &d->entries[i];
        struct record *had = find(r, e->id);
        if (had)
            had->seen = true;
        if ((had && had->hash == entry_hash(e)) || is_theirs(r, e->id))
            continue;
        switch (r->server->type) {
        case SPARKYFITNESS:
            if (e->out) workouts |= 1u << e->day % 100;
            else sparky_food(r, e);
            break;
        case SCHAUTRACK: {
            struct record before;
            if (had) before = *had; /* the list can move */
            schautrack(r, e, had ? &before : NULL);
            break;
        }
        case NUTRITRACE:
            if (e->out && nutritrace(r, e->id, e->day, e->name, e->cal, seconds(r, e) / 60))
                note(r, e->id, entry_hash(e), e->day, "");
            break;
        default:
            if (webhook(r, had ? "changed" : "added", e->id, e->day, e))
                note(r, e->id, entry_hash(e), e->day, "");
        }
    }
    for (int day = 1; day < 32 && !r->stop; ++day)
        if (workouts >> day & 1)
            sparky_workouts(r, d->month * 100 + day);
    for (int i = 0; i < r->count && !r->stop;) {
        struct record *record = &r->records[i];
        if (record->seen || record->day / 100 != d->month || is_theirs(r, record->key)) { /* a month's own has no day */
            ++i;
            continue;
        }
        struct record gone = *record; /* asking does not move the list */
        if (delete_entry(r, &gone))
            note_gone(r, record);
        else
            ++i;
    }
}

/* ---- Servers that take a day's totals ---- */

/* The two measurements that hold them, made when they are not there. */
static bool wger_category(struct run *r, const char *name, char *id, size_t size)
{
    char path[160];
    snprintf(path, sizeof path, "/api/v2/measurement-category/?name=%s", strstr(name, "in") ? "Calorie%20intake" : "Calorie%20outtake");
    if (!good(ask(r, "GET", path, NULL, NULL)))
        return false;
    if (json_text(json_member(json_item(json_member(r->reply, "results"), 0), "id"), id, size))
        return true;
    body_start(r);
    ADD("{\"name\":\"%s\",\"unit\":\"kcal\"}", name);
    return good(ask(r, "POST", "/api/v2/measurement-category/", "application/json", NULL)) && json_text(json_member(r->reply, "id"), id, size);
}

static bool wger_value(struct run *r, const char *category, const char *day, int cal, char *id, size_t size)
{
    char path[160];
    body_start(r);
    ADD("{\"category\":\"%s\",\"date\":\"%s\",\"value\":%d,\"notes\":\"" SOURCE "\"}", category, day, cal);
    if (*id) {
        snprintf(path, sizeof path, "/api/v2/measurement/%s/", id);
        int status = ask(r, "PATCH", path, "application/json", NULL);
        if (status != 404)
            return good(status);
    }
    return good(ask(r, "POST", "/api/v2/measurement/", "application/json", NULL)) && json_text(json_member(r->reply, "id"), id, size);
}

static bool wger(struct run *r, struct totals sum, const char *day, char remote[REMOTE_SIZE])
{
    struct record *known = find(r, "categories");
    char category[2][44] = {"", ""}, id[2][44] = {"", ""}, both[REMOTE_SIZE];
    if (known)
        sscanf(known->remote, "%43[^ ] %43s", category[0], category[1]);
    if (!*category[0] || !*category[1]) {
        if (!wger_category(r, "Calorie intake", category[0], sizeof category[0]) || !wger_category(r, "Calorie outtake", category[1], sizeof category[1]))
            return false;
        snprintf(both, sizeof both, "%s %s", category[0], category[1]);
        note(r, "categories", 0, 0, both);
    }
    sscanf(remote, "%43[^ ] %43s", id[0], id[1]);
    if (r->stop || !wger_value(r, category[0], day, sum.in, id[0], sizeof id[0]) || !wger_value(r, category[1], day, sum.out, id[1], sizeof id[1]))
        return false;
    snprintf(remote, REMOTE_SIZE, "%s %s", id[0], id[1]);
    return true;
}

/* As a part of an address */
static void escaped(char *out, size_t size, const char *text)
{
    size_t n = 0;
    for (; *text && n + 4 < size; ++text)
        if (isalnum((unsigned char)*text) || strchr("-_.~", *text))
            out[n++] = *text;
        else
            n += (size_t)snprintf(out + n, size - n, "%%%02X", (unsigned char)*text);
    out[n] = '\0';
}

static bool influx(struct run *r, struct totals sum)
{
    char path[512], org[200], bucket[200];
    struct tm noon = {.tm_year = sum.day / 10000 - 1900, .tm_mon = sum.day / 100 % 100 - 1, .tm_mday = sum.day % 100, .tm_hour = 12};
    escaped(org, sizeof org, r->server->org);
    escaped(bucket, sizeof bucket, r->server->bucket);
    snprintf(path, sizeof path, "/api/v2/write?org=%s&bucket=%s&precision=s", org, bucket);
    body_start(r);
    ADD("calories,source=q2 intake=%di,outtake=%di,net=%di %lld\n", sum.in, sum.out, sum.in - sum.out, (long long)timegm(&noon));
    return good(ask(r, "POST", path, "text/plain; charset=utf-8", NULL));
}

static bool intervals(struct run *r, struct totals sum, const char *day)
{
    char path[80];
    snprintf(path, sizeof path, "/api/v1/athlete/0/wellness/%s", day);
    body_start(r);
    ADD("{\"kcalConsumed\":%d}", sum.in);
    return good(ask(r, "PUT", path, "application/json", NULL));
}

static void send_day(struct run *r, struct totals sum)
{
    char key[KEY_SIZE], day[16], remote[REMOTE_SIZE] = "";
    snprintf(key, sizeof key, "d%d", sum.day);
    const struct record *had = find(r, key);
    uint32_t hash = hash_number(hash_number(HASH, sum.in), sum.out);
    if (had && had->hash == hash)
        return;
    if (had)
        snprintf(remote, sizeof remote, "%s", had->remote);
    date(sum.day, day);
    bool sent = r->server->type == WGER ? wger(r, sum, day, remote) : r->server->type == INFLUXDB ? influx(r, sum) : intervals(r, sum, day);
    if (sent)
        note(r, key, hash, sum.day, remote);
    else if (!r->stop)
        r->incomplete = true;
}

static void send_days(struct run *r)
{
    int month = r->diary->month * 100;
    uint32_t used = 0;
    for (int i = 0; i < r->diary->count; ++i)
        used |= 1u << r->diary->entries[i].day % 100;
    for (int day = 1; day < 32 && !r->stop; ++day) {
        char key[KEY_SIZE];
        snprintf(key, sizeof key, "d%d", month + day);
        if (used >> day & 1 || find(r, key)) /* one that is empty now is set to 0 */
            send_day(r, diary_total(r->diary, month + day, -1));
    }
}

/* ---- The others ---- */

/* Home Assistant forgets a state like this when it restarts: today's go there every time. */
static void home_assistant(struct run *r)
{
    static const char *const ids[] = {"intake", "outtake", "net"}, *const names[] = {"Calorie intake", "Calorie outtake", "Net calories"};
    static const char *const icons[] = {"food-apple", "run", "scale-balance"};
    diary_open(r->diary, r->today);
    if (r->diary->locked) {
        r->incomplete = true;
        return;
    }
    struct totals sum = diary_total(r->diary, r->today, -1);
    int values[] = {sum.in, sum.out, sum.in - sum.out};
    char path[80], day[16];
    for (int i = 0; i < 3 && !r->stop; ++i) {
        snprintf(path, sizeof path, "/api/states/sensor.q2_calories_%s", ids[i]);
        body_start(r);
        ADD("{\"state\":%d,\"attributes\":{\"friendly_name\":\"%s\",\"unit_of_measurement\":\"kcal\",\"state_class\":\"measurement\","
            "\"icon\":\"mdi:%s\",\"date\":\"%s\"}}", values[i], names[i], icons[i], date(r->today, day));
        ask(r, "POST", path, "application/json", NULL);
    }
}

static void add_csv(struct run *r, const char *text)
{
    ADD("\"");
    for (; *text; ++text)
        ADD(*text == '"' ? "\"\"" : "%c", *text);
    ADD("\"");
}

static void webdav(struct run *r)
{
    static const char *const meals[PARTS] = {"Breakfast", "Lunch", "Dinner"};
    const struct diary *d = r->diary;
    char path[64], day[16];
    body_start(r);
    ADD("Date,Meal,Type,Name,Calories\r\n");
    for (int i = 0; i < d->count; ++i) {
        const struct entry *e = &d->entries[i];
        ADD("%s,%s,%s,", date(e->day, day), meals[e->part], e->out ? "Outtake" : "Intake");
        add_csv(r, e->name);
        ADD(",%d\r\n", e->cal);
    }
    snprintf(path, sizeof path, "/calories-%04d-%02d.csv", d->month / 100, d->month % 100);
    if (ask(r, "PUT", path, "text/csv; charset=utf-8", NULL) == 404) {
        r->incomplete = true; /* the folder is not there */
        r->server->code = 404;
    }
}

static uint32_t month_hash(const struct diary *d)
{
    uint32_t hash = HASH;
    for (int i = 0; i < d->count; ++i)
        hash = hash_text(hash_number(hash, (int)entry_hash(&d->entries[i])), d->entries[i].id);
    return hash;
}

static void send_months(struct run *r)
{
    int months[MONTH_LIMIT], count = diary_months(r->folder, months); /* the newest first */
    for (int i = 0; i < count && !r->stop; ++i) {
        char key[KEY_SIZE];
        bool incomplete = r->incomplete;
        r->diary->month = 0;
        diary_open(r->diary, months[i] * 100 + 1);
        if (r->diary->locked) {
            r->incomplete = true; /* read in part: the rest would pass for deleted */
            snprintf(r->error, sizeof r->error, "the log of %d could not be read", months[i]);
            continue;
        }
        uint32_t hash = month_hash(r->diary);
        snprintf(key, sizeof key, "m%d", months[i]);
        const struct record *had = find(r, key);
        if (had && had->hash == hash)
            continue;
        r->incomplete = false;
        switch (r->server->type) {
        case WGER: case INFLUXDB: case INTERVALS: send_days(r); break;
        case WEBDAV: webdav(r); break;
        default: send_entries(r);
        }
        if (!r->stop && !r->incomplete)
            note(r, key, hash, 0, "");
        r->incomplete = r->incomplete || incomplete;
    }
}

/* ---- What was logged there ---- */

enum { GET_DAYS = 14, CHANGE_LIMIT = 2000 };
static struct change *got;
static int got_count;

static void change(struct run *r, int what, const struct entry *e, uint32_t was)
{
    if (!got)
        got = malloc(CHANGE_LIMIT * sizeof *got);
    if (got && got_count < CHANGE_LIMIT)
        got[got_count++] = (struct change){.what = what, .entry = *e, .was = was};
    else
        r->incomplete = true;
}

static struct entry *here(struct run *r, int day, const char *id)
{
    diary_open(r->diary, day);
    if (r->diary->locked) {
        r->incomplete = r->stop = true;
        snprintf(r->error, sizeof r->error, "the log of %d could not be read", day / 100);
        return NULL;
    }
    return diary_find(r->diary, id);
}

/* One that is there: nothing is written yet, only what differs from the diary is put on the list. */
static void take(struct run *r, const char *remote, struct entry *e)
{
    uint32_t hash = entry_hash(e);
    if (!*e->name || e->cal < 0 || e->cal > CAL_LIMIT)
        return;
    for (int i = 0; i < r->count; ++i) { /* it came from here */
        const struct record *ours = &r->records[i];
        if (!is_theirs(r, ours->key) && (*ours->remote ? !strcmp(ours->remote, remote) : ours->hash == hash))
            return;
    }
    got_id(r, remote, e->id);
    struct record *had = find(r, e->id);
    if (had)
        had->seen = true;
    if (had && had->hash == hash)
        return;
    int day = had ? had->day : e->day;
    uint32_t was = had ? had->hash : 0;
    const struct entry *there = here(r, e->day, e->id);
    if (!there && day != e->day)
        there = here(r, day, e->id);
    if (r->stop)
        return;
    if (there && entry_hash(there) == hash) {
        note(r, e->id, hash, e->day, "<");
    } else if (!had && !there) {
        change(r, ENTRY_NEW, e, 0);
    } else if (!there || entry_hash(there) != was) {
        note(r, e->id, hash, e->day, "<"); /* deleted or changed here: that stays */
    } else if (there->day == e->day) {
        change(r, ENTRY_SET, e, was);
    } else {
        change(r, ENTRY_GONE, there, was);
        change(r, ENTRY_NEW, e, 0);
    }
}

static int rounded(double n) { return n < -CAL_LIMIT || n > CAL_LIMIT ? -1 : (int)(n < 0 ? n - 0.5 : n + 0.5); }
static int hour_of(const char *time)
{
    int hour;
    return sscanf(time, "%2d:", &hour) == 1 && hour >= 0 && hour < 24 ? hour : -1;
}
static int day_of(const char *text)
{
    int y, m, d;
    return sscanf(text, "%4d-%2d-%2d", &y, &m, &d) == 3 && y > 1969 && m > 0 && m < 13 && d > 0 && d < 32 ? (y * 100 + m) * 100 + d : 0;
}

static bool get(struct run *r, const char *path)
{
    if (!good(ask(r, "GET", path, NULL, NULL)))
        return false;
    if (json_whole(r->reply))
        return true;
    r->incomplete = true;
    snprintf(r->error, sizeof r->error, "the answer to %.80s is too long or not JSON", path);
    return false;
}

static void set_name(struct entry *e, const char *value, const char *or_else)
{
    char text[200] = "";
    json_string(value, text, sizeof text);
    entry_name(e->name, text);
    if (!*e->name)
        strcpy(e->name, or_else);
}

static bool get_sparky(struct run *r, int day)
{
    char path[120], text[16], id[REMOTE_SIZE], meal[60], time[20];
    date(day, text);
    snprintf(path, sizeof path, "/api/food-entries/range/%s/%s", text, text);
    if (!get(r, path))
        return false;
    for (const char *item = json_item(r->reply, 0); item && !r->stop; item = json_next(item)) {
        struct entry e = {.day = day, .cal = rounded(json_number(json_member(item, "calories"), -1))};
        *meal = *time = '\0';
        json_string(json_member(item, "meal_type"), meal, sizeof meal);
        json_string(json_member(item, "entry_time"), time, sizeof time);
        e.part = meal_part(meal, hour_of(time));
        e.part = e.part < 0 ? 1 : e.part;
        set_name(&e, json_member(item, "food_name"), "Food");
        if (json_text(json_member(item, "id"), id, sizeof id))
            take(r, id, &e);
    }
    snprintf(path, sizeof path, "/api/v2/exercise-entries/by-date?selectedDate=%s", text);
    if (r->stop || !get(r, path))
        return false;
    for (const char *item = json_item(r->reply, 0); item && !r->stop; item = json_next(item)) {
        double cal = json_number(json_member(item, "calories_burned"), 0);
        for (const char *one = json_item(json_member(item, "exercises"), 0); one; one = json_next(one))
            cal += json_number(json_member(one, "calories_burned"), 0);
        struct entry e = {.day = day, .part = 1, .out = true, .cal = rounded(cal)};
        set_name(&e, json_member(item, "name"), "Exercise");
        strcpy(id, "out:");
        if (e.cal > 0 && json_text(json_member(item, "id"), id + 4, sizeof id - 4))
            take(r, id, &e);
    }
    return !r->stop;
}

static bool get_schautrack(struct run *r, int from)
{
    char path[300], first[16], last[16], cursor[200] = "", id[REMOTE_SIZE], text[40], escape[600];
    do {
        date(from, first), date(r->today, last);
        escaped(escape, sizeof escape, cursor);
        if (snprintf(path, sizeof path, "/api/v1/entries?from=%s&to=%s&limit=200%s%s", first, last, *cursor ? "&cursor=" : "", escape) >= (int)sizeof path || !get(r, path))
            return false;
        const char *list = json_member(r->reply, "data");
        if (!list) {
            r->incomplete = true;
            snprintf(r->error, sizeof r->error, "Schautrack's answer has no list of entries");
            return false;
        }
        for (const char *item = json_item(list, 0); item && !r->stop; item = json_next(item)) {
            int cal = rounded(json_number(json_member(item, "calories"), 0));
            struct entry e = {.out = cal < 0, .cal = abs(cal)};
            *text = '\0';
            json_string(json_member(item, "date"), text, sizeof text);
            e.day = day_of(text);
            *text = '\0';
            json_string(json_member(item, "local_time"), text, sizeof text);
            e.part = meal_part("", hour_of(text));
            e.part = e.part < 0 ? 1 : e.part;
            set_name(&e, json_member(item, "name"), e.out ? "Exercise" : "Food");
            if (e.day && json_text(json_member(item, "id"), id, sizeof id))
                take(r, id, &e);
        }
        if (!json_string(json_member(r->reply, "next_cursor"), cursor, sizeof cursor))
            *cursor = '\0';
    } while (*cursor && !r->stop);
    return !r->stop;
}

/* Its foods have no id: the time they were added stands for one. */
static bool get_nutritrace(struct run *r, int day)
{
    char path[80], text[16], id[REMOTE_SIZE], added[32];
    snprintf(path, sizeof path, "/api/v1/diary/%s", date(day, text));
    if (!get(r, path))
        return false;
    for (const char *item = json_item(json_member(r->reply, "items"), 0); item && !r->stop; item = json_next(item)) {
        double times = json_number(json_member(item, "quantity"), 1), cal = json_number(json_member(json_member(item, "nutrition"), "calories"), -1);
        if (cal < 0)
            cal = json_number(json_member(item, "calories"), 0);
        if (json_item(json_member(item, "_splitItems"), 0)) {
            cal = 0;
            for (const char *one = json_item(json_member(item, "_splitItems"), 0); one; one = json_next(one)) {
                double each = json_number(json_member(one, "quantity"), 1);
                cal += json_number(json_member(json_member(one, "nutrition"), "calories"), 0) * (each != 0 ? each : 1);
            }
            times = 1;
        }
        int meal = (int)json_number(json_member(item, "meal"), 1);
        struct entry e = {.day = day, .part = meal >= 0 && meal < PARTS ? meal : 1, .cal = rounded(cal * (times != 0 ? times : 1))};
        set_name(&e, json_member(item, "name"), "Food");
        *added = '\0';
        json_string(json_member(item, "addedAt"), added, sizeof added);
        snprintf(id, sizeof id, "%s %s %.40s", text, added, e.name);
        take(r, id, &e);
    }
    return !r->stop;
}

static void get_entries(struct run *r)
{
    struct tm first = {.tm_year = r->today / 10000 - 1900, .tm_mon = r->today / 100 % 100 - 1, .tm_mday = r->today % 100 - GET_DAYS + 1, .tm_hour = 12};
    time_t at = timegm(&first);
    int days[GET_DAYS];
    bool all[GET_DAYS];
    for (int i = 0; i < GET_DAYS; ++i, at += 86400) {
        struct tm day;
        gmtime_r(&at, &day);
        days[i] = ((day.tm_year + 1900) * 100 + day.tm_mon + 1) * 100 + day.tm_mday;
        all[i] = false;
    }
    for (int i = 0; i < r->count; ++i)
        r->records[i].seen = false;
    if (r->server->type == SCHAUTRACK) {
        bool ok = get_schautrack(r, days[0]);
        for (int i = 0; i < GET_DAYS; ++i)
            all[i] = ok;
    } else
        for (int i = GET_DAYS - 1; i >= 0 && !r->stop; --i) /* today first */
            all[i] = r->server->type == SPARKYFITNESS ? get_sparky(r, days[i]) : get_nutritrace(r, days[i]);
    /* Deleted there */
    for (int i = 0; i < r->count && !r->stop;) {
        struct record *record = &r->records[i];
        bool asked = false;
        for (int d = 0; d < GET_DAYS; ++d)
            asked = asked || (all[d] && days[d] == record->day);
        if (record->seen || !asked || !is_theirs(r, record->key)) {
            ++i;
            continue;
        }
        const struct entry *there = here(r, record->day, record->key);
        if (r->stop)
            break;
        if (!there)
            note_gone(r, record);
        else {
            if (entry_hash(there) == record->hash)
                change(r, ENTRY_GONE, there, record->hash);
            ++i;
        }
    }
}

static void sync_server(struct server *s, const char *folder, const struct foods *foods, int today, FILE *log)
{
    struct run r = {.server = s, .folder = folder, .foods = foods, .today = today};
    if (s->status == SYNC_SETTINGS)
        return;
    if (s->mode == MODE_OFF) {
        s->status = SYNC_NEVER;
        return;
    }
    s->status = SYNC_BUSY;
    s->code = 0;
    r.diary = calloc(1, sizeof *r.diary);
    r.body = malloc(BODY_SIZE);
    r.reply = malloc(REPLY_SIZE);
    snprintf(r.ca, sizeof r.ca, "%.440s/ca.pem", folder);
    if (!r.diary || !r.body || !r.reply)
        s->status = SYNC_FAILED;
    else {
        snprintf(r.diary->folder, sizeof r.diary->folder, "%s", folder);
        if (s->type == HOMEASSISTANT)
            home_assistant(&r);
        else if (!journal_open(&r))
            s->status = SYNC_CARD;
        else {
            send_months(&r);
            /* Only after what is new here is known there: it would come back as theirs. */
            if (s->mode == MODE_BOTH && !r.stop)
                get_entries(&r);
        }
    }
    if (s->status == SYNC_BUSY)
        s->status = __atomic_load_n(&cancelled, __ATOMIC_ACQUIRE) ? SYNC_NEVER : r.incomplete ? SYNC_FAILED : SYNC_DONE;
    if (log && s->status != SYNC_DONE && s->status != SYNC_NEVER)
        fprintf(log, "%s: %s\n", s->name, *r.error ? r.error : s->status == SYNC_CARD ? "the card could not be written" : "failed");
    if (r.journal)
        fclose(r.journal);
    free(r.records);
    free(r.diary);
    free(r.body);
    free(r.reply);
}

static void sync_all(struct servers *s, const char *folder, const char *built_in, int today)
{
    char path[512];
    struct foods *foods = malloc(sizeof *foods);
    snprintf(path, sizeof path, "%.440s/sync.log", folder);
    unlink(path);
    if (foods) {
        foods_load(foods, built_in, "/nonexistent");
        FILE *log = fopen(path, "w"); /* without the keys: people show it to others */
        for (int i = 0; i < s->count && !__atomic_load_n(&cancelled, __ATOMIC_ACQUIRE); ++i)
            sync_server(&s->at[i], folder, foods, today, log);
        if (log) {
            bool empty = ftell(log) == 0;
            fclose(log);
            if (empty)
                unlink(path);
        }
    }
    free(foods);
}

/* ---- The thread ---- */

static pthread_t thread;
static bool active; /* the caller's */
static int finished; /* atomic */
static struct { struct servers servers; char folder[448], built_in[512]; int today; } job; /* the thread's until it has finished */

static void *work(void *unused)
{
    (void)unused;
    sync_all(&job.servers, job.folder, job.built_in, job.today);
    __atomic_store_n(&finished, 1, __ATOMIC_RELEASE);
    return NULL;
}

bool sync_start(const struct servers *s, const char *folder, const char *built_in, int today)
{
    if (active || !s->count || curl_global_init(CURL_GLOBAL_DEFAULT) != CURLE_OK)
        return false;
    job.servers = *s;
    snprintf(job.folder, sizeof job.folder, "%s", folder);
    snprintf(job.built_in, sizeof job.built_in, "%s", built_in);
    job.today = today;
    finished = cancelled = 0;
    got_count = 0;
    active = !pthread_create(&thread, NULL, work, NULL);
    if (!active)
        curl_global_cleanup();
    return active;
}

static void join(void)
{
    pthread_join(thread, NULL);
    active = false;
    curl_global_cleanup();
}

bool sync_poll(struct servers *s)
{
    if (!active)
        return false;
    if (!__atomic_load_n(&finished, __ATOMIC_ACQUIRE))
        return true;
    join();
    for (int i = 0; i < s->count && i < job.servers.count; ++i) { /* the mode can have been changed meanwhile */
        s->at[i].status = job.servers.at[i].status;
        s->at[i].code = job.servers.at[i].code;
    }
    return false;
}

int sync_changes(const struct change **changes)
{
    *changes = got;
    return active ? 0 : got_count;
}

void sync_stop(void)
{
    if (!active)
        return;
    __atomic_store_n(&cancelled, 1, __ATOMIC_RELEASE);
    /* curl does not give up while it looks up a name: what has not ended by then ends with the process. */
    for (int i = 0; i < 25 && !__atomic_load_n(&finished, __ATOMIC_ACQUIRE); ++i)
        nanosleep(&(struct timespec){.tv_nsec = 20000000}, NULL);
    if (__atomic_load_n(&finished, __ATOMIC_ACQUIRE))
        join();
}
