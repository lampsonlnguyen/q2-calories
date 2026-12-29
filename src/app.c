/* SPDX-License-Identifier: GPL-3.0-only */
#include "app.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

enum { RETURN_KEY = 170, CENTRE_KEY = 218, WHEEL_FINE = 16, WHEEL_DEFAULT = 28 * WHEEL_FINE, WHEEL_IDLE_MS = 1000,
       TOUCH_SLOP = 12, REPEAT_MS = 1000, FRAME_MS = 16,
       CAL_STEP = 5, CAL_PIXELS = 2, /* of the ruler: a finger's pixels for a calorie */
       SAVE = 100, DELETE, RULER };

static const char *const part_names[PARTS] = {"Morning", "Noon", "Evening"};

/* The keypad: a phone's nine keys, and three beside them. */
enum { KEY_DELETE = 3, KEY_DIGITS = 7, KEY_SPACE = 11 };
static char letter_key(int i) { return i == KEY_SPACE ? ' ' : (char)('1' + i / 4 * 3 + i % 4); }

/* On NAME there is room for four of what was found: the last one leads to the others, if there are more. */
static int shown(const struct app *app) { return app->found_count < SUGGESTIONS ? app->found_count : SUGGESTIONS; }
static bool more(const struct app *app, int i) { return app->found_count > SUGGESTIONS && i == SUGGESTIONS - 1; }

struct box { int x, y, w, h, code; };
/* The boxes of the page that are pressed: on NAME the suggestions, then the keys. */
static int boxes(const struct app *app, struct box out[SUGGESTIONS + KEYS])
{
    int n = 0;
    if (app->screen == KIND)
        for (; n < 2; ++n)
            out[n] = (struct box){18 + n * 173, 82, 166, 150, n};
    if (app->screen == NAME) {
        for (; n < shown(app); ++n)
            out[n] = (struct box){14 + n % 2 * 176, 74 + n / 2 * 36, 171, 32, n};
        for (int i = 0; i < KEYS; ++i)
            out[n++] = (struct box){14 + i % 4 * 88, 150 + i / 4 * 48, 83, 43, SUGGESTIONS + i};
    }
    if (app->screen == VALUE) {
        if (app->change >= 0)
            out[n++] = (struct box){52, 246, 130, 40, DELETE};
        out[n++] = app->change >= 0 ? (struct box){193, 246, 130, 40, SAVE} : (struct box){108, 246, 160, 40, SAVE};
        out[n++] = (struct box){0, 34, WIDTH, 204, RULER};
    }
    return n;
}

static int box_at(const struct app *app, int x, int y)
{
    struct box box[SUGGESTIONS + KEYS];
    int n = boxes(app, box);
    for (int i = 0; i < n; ++i)
        if (x >= box[i].x - 2 && x < box[i].x + box[i].w + 2 && y >= box[i].y - 2 && y < box[i].y + box[i].h + 2)
            return box[i].code;
    return -1;
}

static bool is_list(const struct app *app) { return app->screen != KIND && app->screen != NAME && app->screen != VALUE; }
static bool can_focus(const struct row *row) { return row->type != SECTION && row->type != HEADING && row->type != NOTE; }
static int view_height(const struct app *app) { return HEIGHT - app->look.bar_h; }

/* The end of a list stays clear of the screen's round corners. */
static float scroll_limit(const struct app *app)
{
    int most = app->height + 20 - view_height(app);
    return most > 0 ? (float)most : 0;
}
static void scroll_to(struct app *app, float to)
{
    float most = scroll_limit(app);
    app->scroll = to < 0 ? 0 : to > most ? most : to;
}

static void add_row(struct app *app, int type, int index, int h)
{
    if (app->row_count == ROW_LIMIT)
        return;
    app->rows[app->row_count++] = (struct row){type, index, app->height, h};
    app->height += h;
}

static const char *const sync_notes[] = {
    "Send your diary to your own servers.", "On a computer, copy the app's", "defaults/servers.example.ini to",
    "userdata/servers.ini and fill in yours.", "SparkyFitness, Schautrack, NutriTrace, wger,",
    "Home Assistant, InfluxDB, Intervals.icu,", "WebDAV and webhooks."};
static const char *const file_notes[] = {
    "Put a CSV or ZIP file that another app", "exported in the card's Calories folder,", "then open this page again."};
#define COUNT(list) (int)(sizeof(list) / sizeof *(list))

static const char *note_text(const struct app *app, int i)
{
    return app->screen == SYNC ? sync_notes[i] : app->screen == TRANSFER ? file_notes[i] : app->screen == IMPORT ? app->lines[i] :
           "What you add is remembered here.";
}

static void list_rows(struct app *app)
{
    int h = app->look.row_h, head = 34;
    app->row_count = app->height = 0;
    if (app->screen == DAY) {
        add_row(app, SUMMARY, 0, 76);
        for (int part = 0; part < PARTS; ++part) {
            add_row(app, SECTION, part, head);
            for (int i = 0; i < app->diary.count; ++i)
                if (app->diary.entries[i].day == app->day && app->diary.entries[i].part == part)
                    add_row(app, ENTRY, i, h);
            add_row(app, ADD, part, h);
        }
        app->height += 10;
        add_row(app, MY_FOODS, 0, h);
        add_row(app, SYNC_PAGE, 0, h);
        add_row(app, TRANSFER_PAGE, 0, h);
    } else if (app->screen == RESULTS) {
        bool new_name = app->found_count && !app->found[app->found_count - 1].food;
        if (new_name)
            add_row(app, NEW_NAME, app->found_count - 1, h);
        for (int i = 0; i < app->found_count - new_name; ++i)
            add_row(app, RESULT, i, app->look.tall_h);
    } else if (app->screen == HISTORY) {
        for (int i = 0; i < app->day_count; ++i)
            add_row(app, HISTORY_DAY, i, app->look.tall_h);
        if (app->day_count < DAY_LIMIT)
            add_row(app, EARLIER, 0, h);
    } else if (app->screen == MINE) {
        add_row(app, ADD_MINE, 0, h);
        for (int i = 0; i < app->foods.mine_count; ++i)
            add_row(app, MY_FOOD, i, h);
        if (!app->foods.mine_count)
            add_row(app, NOTE, 0, h);
    } else if (app->screen == SYNC) {
        if (app->servers.count)
            add_row(app, SYNC_NOW, 0, h);
        for (int i = 0; i < app->servers.count; ++i)
            add_row(app, SERVER, i, app->look.tall_h);
        for (int i = 0; !app->servers.count && i < COUNT(sync_notes); ++i)
            add_row(app, NOTE, i, i ? 24 : 40);
    } else if (app->screen == MODES) {
        for (int mode = 0; mode < 3; ++mode)
            if (mode != MODE_BOTH || server_gives(app->servers.at[app->server].type))
                add_row(app, MODE, mode, app->look.tall_h);
    } else if (app->screen == TRANSFER) {
        add_row(app, EXPORT, 0, app->look.tall_h);
        if (app->undo)
            add_row(app, UNDO, 0, h);
        add_row(app, HEADING, 0, head);
        for (int i = 0; i < app->file_count; ++i)
            add_row(app, IMPORT_FILE, i, app->look.tall_h);
        for (int i = 0; !app->file_count && i < COUNT(file_notes); ++i)
            add_row(app, NOTE, i, 24);
    } else if (app->screen == IMPORT) {
        app->height = 8;
        for (int i = 0; i < 4 && *app->lines[i]; ++i)
            add_row(app, NOTE, i, 26);
        app->height += 8;
        if (app->import.either)
            add_row(app, DATES, 0, h);
        if (app->import.count)
            add_row(app, IMPORT_ADD, 0, h);
    }
    if (app->focus >= app->row_count)
        app->focus = app->row_count - 1;
    for (int i = app->focus; !can_focus(&app->rows[app->focus]) && i < app->row_count; ++i)
        if (can_focus(&app->rows[i]))
            app->focus = i;
    scroll_to(app, app->scroll);
}

static void reveal(struct app *app)
{
    const struct row *row = &app->rows[app->focus];
    int above = row->y;
    if (app->focus && !can_focus(row - 1))
        above -= row[-1].h; /* its section's name too */
    int below = row->y + row->h + 24 - view_height(app);
    if (app->scroll > (float)above)
        scroll_to(app, (float)above);
    else if (app->scroll < (float)below)
        scroll_to(app, (float)below);
}

/* After a finger has moved the list the choice is a row in sight: Centre never opens one that can't be seen. */
static void follow(struct app *app)
{
    int top = (int)app->scroll, end = top + view_height(app) - 20, first = -1, last = -1;
    for (int i = 0; i < app->row_count; ++i)
        if (can_focus(&app->rows[i]) && app->rows[i].y >= top && app->rows[i].y + app->rows[i].h <= end) {
            last = i;
            if (first < 0)
                first = i;
        }
    if (first >= 0)
        app->focus = app->focus < first ? first : app->focus > last ? last : app->focus;
}

static int day_before(int day)
{
    static const int lengths[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int y = day / 10000, m = day / 100 % 100, d = day % 100;
    if (d > 1)
        return day - 1;
    if (m == 1)
        return (y - 1) * 10000 + 1231;
    return (y * 100 + m - 1) * 100 + lengths[m - 2] + (m == 3 && y % 4 == 0 && (y % 100 || y % 400 == 0));
}

/* The last days, with entries or not, so that a forgotten one can be filled in; before them, the ones with entries. */
static void list_days(struct app *app)
{
    static struct totals logged[DAY_LIMIT];
    int count = diary_days(app->diary.folder, logged, DAY_LIMIT), day = app->today, n = 0;
    for (int at = 0, left = app->span; n < DAY_LIMIT && (left || at < count);) {
        bool has = at < count && (!left || logged[at].day >= day);
        if (left && (!has || logged[at].day == day)) {
            app->days[n++] = has ? logged[at++] : (struct totals){.day = day};
            day = day_before(day);
            --left;
        } else
            app->days[n++] = logged[at++];
    }
    app->day_count = n;
}

static void go(struct app *app, enum screen screen)
{
    app->screen = screen;
    app->focus = 0;
    app->scroll = app->speed = 0;
    app->wheel = app->run = app->turned = 0;
    app->spin = 0;
    app->touch = -1;
    app->down = app->sure = app->below = false;
    if (screen == HISTORY)
        list_days(app);
    if (screen == TRANSFER)
        app->file_count = import_files(app->exchange, app->files, FILE_LIMIT_SHOWN);
    if (is_list(app))
        list_rows(app);
}

static void go_row(struct app *app, enum screen screen, int type, int index)
{
    go(app, screen);
    for (int i = 0; i < app->row_count; ++i)
        if ((int)app->rows[i].type == type && app->rows[i].index == index)
            app->focus = i;
    reveal(app);
}

static void show_day(struct app *app, int day)
{
    app->day = day;
    diary_open(&app->diary, day);
    app->failed = false;
    go(app, DAY);
}

static void add_found(struct app *app, const struct match *match)
{
    if (app->found_count == RESULT_LIMIT)
        return;
    for (int i = 0; i < app->found_count; ++i)
        if (same_name(app->found[i].food->name, match->food->name))
            return;
    app->found[app->found_count++] = *match;
}

static void search_pack(struct app *app, int pack, bool corrected, int *stored)
{
    int from = *stored, room = pack ? (RESULT_LIMIT - from) / (PACKS - pack) : RESULT_LIMIT / 2;
    int count = pack_search(&app->packs[pack], &app->typing, corrected, app->stored + from, room);
    for (int i = from; i < from + count; ++i) {
        struct match match = {.food = &app->stored[i]};
        foods_reading(&app->typing, match.food->name, &match);
        add_found(app, &match);
    }
    *stored += count;
}

static void suggest(struct app *app)
{
    struct match own[16];
    int count = foods_match(&app->foods, &app->typing, app->out, own, app->typing.count ? 16 : SUGGESTIONS), stored = 0;
    app->found_count = 0;
    for (int i = 0; i < count; ++i)
        if (own[i].how != BY_GUESS)
            add_found(app, &own[i]);
    if (!app->out)
        search_pack(app, 0, false, &stored);
    /* A likely mistake in a common name comes before a rare brand that is spelled so. */
    for (int i = 0; i < count; ++i)
        if (own[i].how == BY_GUESS)
            add_found(app, &own[i]);
    for (int i = 1; i < PACKS && !app->out; ++i)
        search_pack(app, i, false, &stored);
    if (!app->found_count && !app->out)
        search_pack(app, 0, true, &stored);
    if (!app->typing.count)
        return;
    char text[NAME_SIZE];
    typing_text(&app->typing, text);
    if (!app->found_count || !same_name(app->found[0].food->name, text))
        app->found[app->found_count++] = (struct match){.food = NULL}; /* for the name as it was typed */
}

static void start_name(struct app *app)
{
    app->typing.count = 0;
    app->digits = false;
    go(app, NAME);
    suggest(app);
}

static void start_new(struct app *app, int part)
{
    app->part = part;
    app->change = -1;
    app->out = false;
    go(app, KIND);
}

static void open_value(struct app *app, const struct food *picked, const char *name, int cal)
{
    if (name != app->name)
        snprintf(app->name, sizeof app->name, "%s", name);
    const struct food *food = foods_find(&app->foods, app->name, app->out), *usual = foods_built_in(&app->foods, app->name, app->out);
    /* A line of the owner's own with a serving says more than the built-in one. */
    if (food && *food->serving)
        usual = food;
    if (picked && picked->source)
        usual = picked;
    if (!food)
        food = usual;
    if (cal < 0)
        cal = food ? food->cal : app->out ? 150 : 200;
    if (usual)
        snprintf(app->hint, sizeof app->hint, "%d cal " DOT_SIGN " %s%s%s", usual->cal, usual->serving, usual->source ? " " DOT_SIGN " " : "",
                 pack_source(usual->source));
    else
        snprintf(app->hint, sizeof app->hint, "%s", food ? "From My Foods" : "New " DOT_SIGN " saved to My Foods");
    app->cal = (float)cal;
    go(app, VALUE);
}

/* One of what was found, or the name as it was typed. */
static void pick(struct app *app, int i, int row)
{
    const struct food *food = app->found[i].food;
    char text[NAME_SIZE];
    typing_text(&app->typing, text);
    size_t n = strlen(text);
    while (n && text[n - 1] == ' ')
        text[--n] = '\0';
    if (!food && !n)
        return;
    app->chosen = row;
    open_value(app, food, food ? food->name : text, -1);
}

static void press_key(struct app *app, int i, int64_t now)
{
    struct typing *t = &app->typing;
    if (i == KEY_DELETE) {
        /* Predictive text loses a press; multi-tap a letter, with all the presses that made it. */
        bool keys = app->found_count && app->found[0].food && app->found[0].how == BY_KEYS;
        if (t->count)
            while (--t->count > 0 && !keys && t->at[t->count].again) {}
        app->typed_at = 0;
    } else if (i == KEY_DIGITS) {
        app->digits = !app->digits;
        app->typed_at = 0;
        return;
    } else {
        char key = letter_key(i);
        struct press press = {.key = key == ' ' && app->digits ? '0' : key, .digit = app->digits};
        const struct press *last = t->count ? &t->at[t->count - 1] : NULL;
        press.again = !press.digit && key != ' ' && last && !last->digit && last->key == key && app->typed_at && now - app->typed_at < REPEAT_MS;
        char text[NAME_SIZE];
        typing_text(t, text);
        size_t length = strlen(text);
        if (t->count == PRESS_LIMIT || (length == NAME_SIZE - 1 && !press.again) || (key == ' ' && !app->digits && (!length || text[length - 1] == ' ')))
            return;
        t->at[t->count++] = press;
        app->typed_at = now;
    }
    int keys_before = shown(app), focus = app->focus;
    suggest(app);
    if (focus >= keys_before) /* the wheel stays on its key */
        app->focus = focus - keys_before + shown(app);
    else
        app->focus = 0;
}

static int value(const struct app *app) { return (int)(app->cal + 0.5f); }

/* A new or changed entry, or one that is deleted; then back to its list. */
static void finish(struct app *app, bool remove)
{
    int cal = value(app), part = app->part, change = app->change;
    if (part < 0) {
        if (change >= 0 && remove)
            foods_forget(&app->foods, change);
        else
            foods_use(&app->foods, app->name, app->out, cal);
        app->failed = !foods_save(&app->foods);
        go(app, MINE);
        return;
    }
    if (change >= 0) {
        app->sync_wanted = app->servers.count > 0;
        app->failed = !(remove ? diary_remove(&app->diary, change) : diary_set(&app->diary, change, cal));
        if (remove || app->failed) {
            go_row(app, DAY, ADD, part);
            return;
        }
        go_row(app, DAY, ENTRY, change);
    } else {
        struct entry entry = {.day = app->day, .part = part, .out = app->out, .cal = cal};
        snprintf(entry.name, sizeof entry.name, "%s", app->name);
        app->sync_wanted = app->servers.count > 0;
        app->failed = !diary_add(&app->diary, &entry);
        go_row(app, DAY, ADD, part);
        if (app->failed)
            return;
    }
    /* The entry is on the card. What it says about the next suggestion is not worth an alarm: My Foods tells when it can't be read. */
    foods_use(&app->foods, app->name, app->out, cal);
    foods_save(&app->foods);
}

static void day_name(const struct app *app, int day, char out[32])
{
    static const char *const week[] = {"Sun", "Mon", "Tue", "Wed", "Thu", "Fri", "Sat"};
    static const char *const months[] = {"Jan", "Feb", "Mar", "Apr", "May", "Jun", "Jul", "Aug", "Sep", "Oct", "Nov", "Dec"};
    static const int shift[] = {0, 3, 2, 5, 0, 3, 5, 1, 4, 6, 2, 4};
    int y = day / 10000, m = day / 100 % 100, d = day % 100, s = m < 3 ? y - 1 : y;
    if (day == app->today)
        snprintf(out, 32, "Today");
    else if (y == app->today / 10000)
        snprintf(out, 32, "%s, %s %d", week[(s + s / 4 - s / 100 + s / 400 + shift[m - 1] + d) % 7], months[m - 1], d);
    else
        snprintf(out, 32, "%s %d, %d", months[m - 1], d, y);
}

/* A page of its own shows what a file would bring, before anything is added. */
static void read_import(struct app *app)
{
    char path[560];
    snprintf(path, sizeof path, "%s/%s", app->exchange, app->files[app->file].name);
    import_free(&app->import);
    app->undo = false;
    struct import *m = &app->import;
    bool ok = import_read(m, path, app->diary.folder, app->day_first);
    int n = 0;
    memset(app->lines, 0, sizeof app->lines);
    if (!ok) {
        snprintf(app->lines[n++], sizeof *app->lines, "Nothing here that this app can read.");
        if (m->unread)
            snprintf(app->lines[n], sizeof *app->lines, "%d lines without a date it knows", m->unread);
    } else {
        char first[32], last[32];
        day_name(app, m->first, first);
        day_name(app, m->last, last);
        snprintf(app->lines[n++], sizeof *app->lines, "%d food%s " DOT_SIGN " %d activit%s", m->foods, m->foods == 1 ? "" : "s", m->activities,
                 m->activities == 1 ? "y" : "ies");
        snprintf(app->lines[n++], sizeof *app->lines, m->first == m->last ? "%s" : "%s to %s", first, last);
        if (m->here)
            snprintf(app->lines[n++], sizeof *app->lines, "%d in your diary already", m->here);
        if (m->full)
            snprintf(app->lines[n], sizeof *app->lines, "Too long: only a part was read");
        else if (m->unread)
            snprintf(app->lines[n], sizeof *app->lines, "%d line%s not understood", m->unread, m->unread == 1 ? "" : "s");
    }
    go(app, IMPORT);
}

void app_work(struct app *app)
{
    int work = app->work, count = app->import.count;
    app->work = NO_WORK;
    if (work == READ_FILE)
        read_import(app);
    else if (work == WRITE_FILES) {
        int n = export_diary(app->diary.folder, app->exchange);
        if (n < 0)
            snprintf(app->said, sizeof app->said, "The card can't be written");
        else
            snprintf(app->said, sizeof app->said, "%d entr%s in the Calories folder", n, n == 1 ? "y" : "ies");
        go(app, TRANSFER);
    } else if (work == ADD_FILE || work == TAKE_BACK) {
        bool ok = diary_apply(&app->diary, app->import.changes, count);
        app->undo = work == ADD_FILE;
        if (app->undo) /* after a failure too: some months can be done */
            import_reverse(&app->import);
        else
            import_free(&app->import);
        if (!ok)
            snprintf(app->said, sizeof app->said, "The card can't be written");
        else
            snprintf(app->said, sizeof app->said, "%d entr%s %s", count, count == 1 ? "y" : "ies", app->undo ? "added" : "taken back");
        app->sync_wanted = app->servers.count > 0;
        go(app, TRANSFER);
    }
}

bool app_got(struct app *app, const struct change *changes, int count)
{
    if (!is_list(app) || app->screen == RESULTS || app->work || app->down)
        return false; /* an entry is being added or changed */
    /* What they are is remembered by the next sync. */
    app->failed = !diary_apply(&app->diary, changes, count);
    app->sync_wanted = !app->failed;
    float scroll = app->scroll;
    int focus = app->focus;
    go(app, app->screen);
    app->focus = focus < app->row_count ? focus : app->row_count - 1;
    list_rows(app);
    scroll_to(app, scroll);
    return true;
}

static void activate(struct app *app, int code, int64_t now)
{
    switch (app->screen) {
    case KIND:
        app->out = code == 1;
        start_name(app);
        break;
    case NAME:
        if (code >= SUGGESTIONS)
            press_key(app, code - SUGGESTIONS, now);
        else if (code < app->found_count && more(app, code))
            go(app, RESULTS);
        else if (code < app->found_count)
            pick(app, code, -1);
        break;
    case VALUE:
        if (code == SAVE)
            app->sure = false;
        if (code == DELETE && !app->sure)
            app->sure = true;
        else if (code == SAVE || code == DELETE)
            finish(app, code == DELETE);
        break;
    default: {
        const struct row row = app->rows[code];
        app->focus = code;
        switch (row.type) {
        case SUMMARY:
            if (app->day == app->today)
                app->span = SPAN;
            go(app, HISTORY);
            break;
        case EARLIER: {
            int from = app->day_count;
            /* Those with entries are listed already: on to the first day that is new. */
            int before = app->today;
            for (int i = 0; i < app->span; ++i)
                before = day_before(before);
            app->span += SPAN;
            go(app, HISTORY);
            for (int i = 0; i < app->day_count; ++i)
                if (app->days[i].day == before)
                    from = i;
            app->focus = from < app->row_count ? from : app->row_count - 1;
            reveal(app);
            break;
        }
        case NEW_NAME: case RESULT: pick(app, row.index, code); break;
        case ADD: start_new(app, row.index); break;
        case ADD_MINE: start_new(app, -1); break;
        case SYNC_PAGE: go(app, SYNC); break;
        case SYNC_NOW: app->sync_wanted = !app->syncing; break;
        case SERVER:
            app->server = row.index;
            go_row(app, MODES, MODE, (int)app->servers.at[row.index].mode);
            break;
        case MODE:
            app->servers.at[app->server].mode = (enum sync_mode)row.index;
            app->failed = !servers_save_modes(&app->servers, app->diary.folder);
            app->sync_wanted = true;
            break;
        case TRANSFER_PAGE:
            *app->said = '\0';
            go(app, TRANSFER);
            break;
        case EXPORT: app->work = WRITE_FILES; break;
        case UNDO: app->work = TAKE_BACK; break;
        case IMPORT_FILE:
            app->file = row.index;
            app->day_first = -1;
            app->work = READ_FILE;
            break;
        case DATES:
            app->day_first = !app->import.day_first;
            app->work = READ_FILE;
            break;
        case IMPORT_ADD: app->work = ADD_FILE; break;
        case MY_FOODS: app->failed = false; go(app, MINE); break;
        case HISTORY_DAY: show_day(app, app->days[row.index].day); break;
        case ENTRY: {
            const struct entry *entry = &app->diary.entries[row.index];
            app->change = row.index;
            app->part = entry->part;
            app->out = entry->out;
            open_value(app, NULL, entry->name, entry->cal);
            break;
        }
        case MY_FOOD: {
            const struct food *food = &app->foods.mine[row.index];
            app->change = row.index;
            app->part = -1;
            app->out = food->out;
            open_value(app, NULL, food->name, food->cal);
            break;
        }
        default: break;
        }
    }
    }
}

static void back(struct app *app)
{
    switch (app->screen) {
    case DAY:
        if (app->day == app->today)
            app->quit = true;
        else
            go_row(app, HISTORY, HISTORY_DAY, 0);
        for (int i = 0; app->screen == HISTORY && i < app->day_count; ++i)
            if (app->days[i].day == app->day) {
                app->focus = i;
                reveal(app);
            }
        break;
    case KIND:
        if (app->part < 0) go(app, MINE);
        else go_row(app, DAY, ADD, app->part);
        break;
    case NAME: {
        bool out = app->out;
        go(app, KIND);
        app->focus = out;
        break;
    }
    case RESULTS: go(app, NAME); break;
    case VALUE:
        if (app->change < 0 && app->chosen >= 0) {
            go(app, RESULTS);
            app->focus = app->chosen;
            reveal(app);
        } else if (app->change < 0) {
            go(app, NAME);
            suggest(app);
        } else if (app->part < 0) go_row(app, MINE, MY_FOOD, app->change);
        else go_row(app, DAY, ENTRY, app->change);
        break;
    case HISTORY: show_day(app, app->today); break;
    case MINE: go_row(app, DAY, MY_FOODS, 0); break;
    case SYNC: go_row(app, DAY, SYNC_PAGE, 0); break;
    case MODES: go_row(app, SYNC, SERVER, app->server); break;
    case TRANSFER: go_row(app, DAY, TRANSFER_PAGE, 0); break;
    case IMPORT:
        import_free(&app->import);
        go_row(app, TRANSFER, IMPORT_FILE, app->file);
        break;
    }
}

/* How fast the wheel turns, over the last tenth of a second. What it was before a rest or a turn the other way doesn't count. */
static void wheel_speed(struct app *app, int travel, int64_t now)
{
    int64_t ms = now - app->spin_at;
    if (ms > 150 || (app->turned > 0 && travel < 0) || (app->turned < 0 && travel > 0)) {
        app->spin = 0;
        app->spin_at = now;
        app->turned = travel;
        return;
    }
    app->turned += travel;
    if (ms < 30)
        return;
    float speed = (float)abs(app->turned) * 1000 / (float)ms, part = ms < 90 ? (float)ms / 90 : 1;
    app->spin += (speed - app->spin) * part;
    app->spin_at = now;
    app->turned = 0;
}

/* Clockwise is positive. What is short of a step is kept for the next message. */
static int wheel_steps(struct app *app, int travel, int64_t now)
{
    int units = app->screen == VALUE ? app->wheel_units / 2 : app->wheel_units; /* the ruler has many more steps than a list */
    if (now - app->wheel_at >= WHEEL_IDLE_MS || (app->wheel > 0 && travel < 0) || (app->wheel < 0 && travel > 0))
        app->wheel = 0;
    app->wheel_at = now;
    wheel_speed(app, travel, now);
    int fine = app->wheel + travel * WHEEL_FINE;
    app->wheel = fine % units;
    return -(fine / units);
}

/* A slow turn goes line by line however long it is; only a fast one takes bigger steps. */
static void turn_value(struct app *app, int steps, int64_t now)
{
    int way = steps < 0 ? -1 : 1, cal = value(app);
    if (now - app->run_at > 250 || (app->run < 0) != (way < 0))
        app->run = 0;
    app->run_at = now;
    app->speed = 0;
    app->sure = false;
    if (way > 0 && app->below) { /* back from Delete to 0 */
        app->below = false;
        steps -= way;
    } else if (way < 0 && !cal && !app->run && app->change >= 0)
        app->below = true; /* not at the end of a spin to 0, which is a value like others */
    for (; steps; steps -= way) {
        app->run += way;
        int step = abs(app->run) < 4 || app->spin < 130 ? CAL_STEP : app->spin < 280 ? 10 : app->spin < 440 ? 25 : 50;
        cal = way > 0 ? (cal / step + 1) * step : (cal - 1) / step * step;
        cal = cal < 0 ? 0 : cal > CAL_LIMIT ? CAL_LIMIT : cal;
    }
    app->cal = (float)cal;
}

static void turn(struct app *app, int steps, int64_t now)
{
    if (!steps)
        return;
    app->speed = 0;
    if (app->screen == VALUE)
        turn_value(app, app->out ? -steps : steps, now); /* what is burned grows to the left of 0: anticlockwise */
    else if (is_list(app)) {
        int way = steps < 0 ? -1 : 1;
        for (; steps; steps -= way) {
            int next = app->focus + way;
            while (next >= 0 && next < app->row_count && !can_focus(&app->rows[next]))
                next += way;
            if (next < 0 || next >= app->row_count)
                break;
            app->focus = next;
        }
        reveal(app);
    } else if (app->screen == KIND)
        app->focus = steps > 0;
    else { /* round and round, as on Q2 Pod's own keyboard */
        int count = shown(app) + KEYS;
        app->focus = ((app->focus + steps) % count + count) % count;
    }
}

static void move_ruler(struct app *app, float by)
{
    app->cal += app->out ? -by : by;
    if (app->cal < 0 || app->cal > CAL_LIMIT) {
        app->cal = app->cal < 0 ? 0 : CAL_LIMIT;
        app->speed = 0;
    }
}
/* The ruler comes to rest on a line. */
static void settle(struct app *app)
{
    app->speed = 0;
    if (app->screen == VALUE)
        app->cal = (float)((value(app) + CAL_STEP / 2) / CAL_STEP * CAL_STEP);
}

static int row_at(const struct app *app, int y)
{
    int at = y - app->look.bar_h + (int)app->scroll;
    for (int i = 0; y >= app->look.bar_h && i < app->row_count; ++i)
        if (at >= app->rows[i].y && at < app->rows[i].y + app->rows[i].h)
            return can_focus(&app->rows[i]) ? i : -1;
    return -1;
}
static int under(const struct app *app, int x, int y) { return is_list(app) ? row_at(app, y) : box_at(app, x, y); }

static void touch(struct app *app, char phase, int x, int y, int64_t now)
{
    bool list = is_list(app);
    if (phase == 'd') {
        app->down = true;
        app->dragged = app->speed != 0; /* a finger that stops the list opens nothing */
        app->speed = 0;
        app->touch = app->dragged ? -1 : under(app, x, y);
        if (app->dragged && !list)
            app->touch = RULER;
        app->touch_x = app->last_x = x;
        app->touch_y = app->last_y = y;
        app->moved_at = now;
        app->wheel = 0;
        return;
    }
    if (!app->down)
        return; /* it began on the page before */
    if (phase == 'm') {
        bool ruler = app->touch == RULER;
        if (!list && !ruler)
            return;
        if (!app->dragged && abs(ruler ? x - app->touch_x : y - app->touch_y) > TOUCH_SLOP) {
            app->dragged = true;
            app->sure = app->below = false;
            app->last_x = x;
            app->last_y = y;
            if (list) app->touch = -1;
        }
        if (!app->dragged)
            return;
        float by = (float)(ruler ? app->last_x - x : app->last_y - y);
        int64_t ms = now > app->moved_at ? now - app->moved_at : 1;
        app->speed = (app->speed + by / (float)ms) / 2;
        app->moved_at = now;
        app->last_x = x;
        app->last_y = y;
        if (ruler) move_ruler(app, by / CAL_PIXELS);
        else {
            scroll_to(app, app->scroll + by);
            follow(app);
        }
        return;
    }
    app->down = false;
    if (app->dragged) {
        float fast = app->speed < 0 ? -app->speed : app->speed;
        if (app->still || now - app->moved_at > 80 || fast < 0.15f)
            settle(app);
        else if (fast > 3)
            app->speed = app->speed < 0 ? -3 : 3;
        app->ticked_at = now;
        app->touch = -1;
        return;
    }
    int at = app->touch;
    app->touch = -1;
    app->speed = 0;
    if (at >= 0 && at != RULER && under(app, x, y) == at)
        activate(app, at, now);
}

void app_input(struct app *app, const char *message, int64_t now)
{
    if (app->work)
        return;
    char phase;
    int a, b;
    if (sscanf(message, "w %d", &a) == 1) {
        if (!app->down && abs(a) < 100000)
            turn(app, wheel_steps(app, a, now), now);
    } else if (sscanf(message, "t %c %d %d", &phase, &a, &b) == 3)
        touch(app, phase, a, b, now);
    else if (sscanf(message, "k %c %d", &phase, &a) == 2 && phase == 'u') {
        if (app->speed != 0 || app->down) /* the finger's work ends here */
            settle(app);
        app->down = false;
        app->touch = -1;
        if (a == RETURN_KEY)
            back(app);
        else if (a == CENTRE_KEY)
            activate(app, app->screen == VALUE ? app->below ? DELETE : SAVE : app->screen == NAME && app->focus >= shown(app) ?
                          app->focus - shown(app) + SUGGESTIONS : app->focus, now);
    }
}

int app_tick(struct app *app, int64_t now)
{
    if (app->speed != 0 && !app->down) {
        int ms = now - app->ticked_at > 100 ? 100 : (int)(now - app->ticked_at);
        app->ticked_at = now;
        float by = app->speed * (float)ms, before = app->scroll;
        app->speed -= app->speed * (float)ms / 325;
        if (app->screen == VALUE) move_ruler(app, by / CAL_PIXELS);
        else {
            scroll_to(app, before + by);
            follow(app);
        }
        if ((app->speed < 0.03f && app->speed > -0.03f) || (is_list(app) && ms && app->scroll == before))
            settle(app);
        if (app->speed != 0)
            return FRAME_MS;
    }
    /* The letter that a key can still turn is underlined. */
    int64_t left = app->typed_at + REPEAT_MS - now;
    return app->screen == NAME && app->typed_at && left > 0 && left <= REPEAT_MS ? (int)left + 1 : -1;
}

void app_config(struct app *app, const char *config, const char *card, int minute)
{
    look_read(&app->look, config, card, minute);
    app->still = look_value(config, "Q2POD", "REDUCEMOTION", 2, 0);
    int percent = look_value(config, "Q2POD", "WHEELSENSITIVITY", 201, 50);
    if (percent < 10 || percent % 10)
        percent = 50;
    app->wheel = 0;
    app->wheel_units = (WHEEL_DEFAULT * 50 + percent / 2) / percent;
    if (is_list(app))
        list_rows(app); /* a theme has its own row height */
}

void app_clock(struct app *app, const struct tm *now)
{
    int today = ((now->tm_year + 1900) * 100 + now->tm_mon + 1) * 100 + now->tm_mday;
    bool follow = app->day == app->today && app->screen == DAY;
    app->hour = now->tm_hour;
    if (today == app->today)
        return;
    app->today = today; /* what is being added stays on its day */
    if (follow)
        show_day(app, today);
}

void app_init(struct app *app, const char *folder, const struct tm *now)
{
    char built_in[512], mine[512];
    memset(app, 0, sizeof *app);
    app->touch = -1;
    app->span = SPAN;
    app->wheel_units = WHEEL_DEFAULT;
    look_read(&app->look, "", "", 0);
    snprintf(app->diary.folder, sizeof app->diary.folder, "%.420s/userdata", folder);
    snprintf(built_in, sizeof built_in, "%.420s/defaults/foods.tsv", folder);
    snprintf(mine, sizeof mine, "%.440s/foods.tsv", app->diary.folder);
    foods_load(&app->foods, built_in, mine);
    static const char *const packs[PACKS] = {"foods", "brands", "openfoodfacts"};
    for (int i = 0; i < PACKS; ++i) {
        snprintf(built_in, sizeof built_in, "%.420s/defaults/%s.fdb", folder, packs[i]);
        pack_open(&app->packs[i], built_in);
    }
    snprintf(app->exchange, sizeof app->exchange, "%.420s/exchange", folder);
    servers_load(&app->servers, app->diary.folder);
    app->sync_wanted = app->servers.count > 0;
    app_clock(app, now);
}

void app_syncing(struct app *app, bool syncing)
{
    app->syncing = syncing;
    if (syncing)
        app->sync_wanted = false;
}

/* ---- Drawing ---- */

static void commas(char *out, size_t size, int n)
{
    const char *sign = n < 0 ? MINUS_SIGN : "";
    n = abs(n);
    if (n >= 1000000) snprintf(out, size, "%s%d,%03d,%03d", sign, n / 1000000, n / 1000 % 1000, n % 1000);
    else if (n >= 1000) snprintf(out, size, "%s%d,%03d", sign, n / 1000, n % 1000);
    else snprintf(out, size, "%s%d", sign, n);
}

static void in_out(char out[80], struct totals sum)
{
    char in[16], burned[16];
    commas(in, sizeof in, sum.in);
    commas(burned, sizeof burned, sum.out);
    snprintf(out, 80, "Intake %s " DOT_SIGN " Outtake %s", in, burned);
}

static void chevron(const struct canvas *c, int middle, uint32_t ink)
{
    stroke(c, 325, middle - 7, 332, middle, 2, ink);
    stroke(c, 332, middle, 325, middle + 7, 2, ink);
}

static void server_state(const struct app *app, const struct server *s, char out[80])
{
    static const char *const says[] = {
        [SYNC_NEVER] = "Not sent yet", [SYNC_BUSY] = "Syncing\033", [SYNC_DONE] = "Up to date", [SYNC_OFFLINE] = "Can't be reached",
        [SYNC_REFUSED] = "Key or password refused", [SYNC_FAILED] = "Not everything was synced",
        [SYNC_CARD] = "The card can't be written", [SYNC_SETTINGS] = "Check servers.ini"};
    if (s->mode == MODE_OFF)
        snprintf(out, 80, "Off");
    else if (app->syncing && s->status != SYNC_SETTINGS)
        snprintf(out, 80, "%s", says[SYNC_BUSY]);
    else if (s->status == SYNC_FAILED && s->code)
        snprintf(out, 80, "%s " DOT_SIGN " HTTP %d", says[SYNC_FAILED], s->code);
    else
        snprintf(out, 80, "%s", says[s->status]);
}

static void draw_row(const struct app *app, const struct canvas *c, int i)
{
    const struct row *row = &app->rows[i];
    const Look *look = c->look;
    int y = look->bar_h + row->y - (int)app->scroll, x = look->text_x, end = 340, h = row->h, middle = y + h / 2;
    if (y >= HEIGHT || y + h <= look->bar_h)
        return;
    bool selected = i == app->focus && can_focus(row), held = i == app->touch && !app->dragged;
    uint32_t back = selected ? look->row : look->page, ink = selected ? look->row_ink : look->ink, soft = selected ? look->row_quiet : look->second;
    if (held)
        back = blend(back, ink, 52);
    if (selected || held) {
        if (look->pill)
            round_fill(c, 6, y, WIDTH - 12, h, h > 48 ? 24 : h / 2, back);
        else {
            fill(c, 0, y, WIDTH, h, back);
            if (selected)
                fill(c, 0, y, WIDTH, 1, look->row_line);
        }
    }
    char text[80], number[24];
    switch (row->type) {
    case SUMMARY: {
        struct totals sum = diary_total(&app->diary, app->day, -1);
        commas(number, sizeof number, sum.in - sum.out);
        snprintf(text, sizeof text, "%s cal", number);
        label(c, BIG, LEFT, x, y + 8, 280, 36, text, ink);
        in_out(text, sum);
        label(c, SMALL, LEFT, x, y + 46, 280, 20, text, soft);
        chevron(c, middle, ink);
        break;
    }
    case SECTION: {
        struct totals sum = diary_total(&app->diary, app->day, row->index);
        label(c, SMALL, LEFT, x, y + 8, 200, 24, part_names[row->index], look->quiet);
        if (sum.in || sum.out) {
            commas(number, sizeof number, sum.in - sum.out);
            snprintf(text, sizeof text, "%s cal", number);
            label(c, SMALL, RIGHT, x, y + 8, end - x, 24, text, look->quiet);
        }
        break;
    }
    case ENTRY: case MY_FOOD: {
        bool entry = row->type == ENTRY, out = entry ? app->diary.entries[row->index].out : app->foods.mine[row->index].out;
        commas(number, sizeof number, entry ? app->diary.entries[row->index].cal : app->foods.mine[row->index].cal);
        snprintf(text, sizeof text, "%s%s", out ? MINUS_SIGN : "", number);
        label(c, BODY, RIGHT, x, y, end - x, h, text, ink);
        int room = end - x - text_width(c, BODY, text) - 12;
        plain_text(text, sizeof text, entry ? app->diary.entries[row->index].name : app->foods.mine[row->index].name);
        label(c, BODY, LEFT, x, y, room, h, text, ink);
        break;
    }
    case ADD: case ADD_MINE:
        stroke(c, x + 1, middle, x + 13, middle, 2, ink);
        stroke(c, x + 7, middle - 6, x + 7, middle + 6, 2, ink);
        label(c, BODY, LEFT, x + 24, y, 240, h, row->type == ADD ? "Add" : "New Food or Activity", ink);
        break;
    case EARLIER: label(c, BODY, LEFT, x, y, 240, h, "Earlier Days", ink); break;
    case MY_FOODS:
        label(c, BODY, LEFT, x, y, 240, h, "My Foods", ink);
        chevron(c, middle, ink);
        break;
    case SYNC_PAGE: {
        bool wrong = false;
        for (int j = 0; j < app->servers.count; ++j)
            wrong = wrong || app->servers.at[j].status > SYNC_DONE;
        label(c, BODY, LEFT, x, y, 100, h, "Sync", ink);
        if (app->servers.count)
            label(c, SMALL, RIGHT, x, y, 312 - x, h, app->syncing ? "Syncing\033" : wrong ? "Not everything was synced" : "", soft);
        chevron(c, middle, ink);
        break;
    }
    case SYNC_NOW:
        label(c, BODY, LEFT, x, y, 240, h, app->syncing ? "Syncing\033" : "Sync Now", ink);
        break;
    case SERVER: {
        const struct server *s = &app->servers.at[row->index];
        const char *more = strpbrk(s->name, " \t");
        plain_text(number, sizeof number, more ? more + 1 : "");
        snprintf(text, sizeof text, "%s%s%s", server_title(s->type), more ? " " DOT_SIGN " " : "", number);
        label(c, BODY, LEFT, x, y + 4, end - x, h / 2, text, ink);
        server_state(app, s, text);
        label(c, SMALL, LEFT, x, y + h / 2 + 2, end - x, h / 2 - 6, text, soft);
        break;
    }
    case MODE: {
        static const char *const names[] = {"Send", "Send and Get", "Off"};
        static const char *const about[] = {"What you log here goes there", "Also what is logged there, 14 days back", "Nothing goes either way"};
        label(c, BODY, LEFT, x, y + 4, 250, h / 2, names[row->index], ink);
        label(c, SMALL, LEFT, x, y + h / 2 + 2, 285, h / 2 - 6, about[row->index], soft);
        if ((int)app->servers.at[app->server].mode == row->index) {
            stroke(c, 316, middle, 322, middle + 6, 2, ink);
            stroke(c, 322, middle + 6, 333, middle - 7, 2, ink);
        }
        break;
    }
    case TRANSFER_PAGE:
        label(c, BODY, LEFT, x, y, 260, h, "Import & Export", ink);
        chevron(c, middle, ink);
        break;
    case EXPORT:
        label(c, BODY, LEFT, x, y + 4, end - x, h / 2, "Export Diary", ink);
        label(c, SMALL, LEFT, x, y + h / 2 + 2, end - x, h / 2 - 6, *app->said ? app->said : "To the card's Calories folder", soft);
        break;
    case UNDO: label(c, BODY, LEFT, x, y, 260, h, "Undo Import", ink); break;
    case HEADING: label(c, SMALL, LEFT, x, y + 8, 260, 24, "Import", look->quiet); break;
    case IMPORT_FILE: {
        const struct import_file *file = &app->files[row->index];
        plain_text(text, sizeof text, file->name);
        label(c, BODY, LEFT, x, y + 4, 312 - x, h / 2, text, ink);
        snprintf(text, sizeof text, file->size < 1048576 ? "%ld KB" : "%ld MB", file->size < 1048576 ? (file->size + 1023) / 1024 : file->size / 1048576);
        label(c, SMALL, LEFT, x, y + h / 2 + 2, 240, h / 2 - 6, text, soft);
        chevron(c, middle, ink);
        break;
    }
    case DATES:
        label(c, BODY, LEFT, x, y, 200, h, "1/2 is", ink);
        label(c, BODY, RIGHT, x, y, end - x, h, app->import.day_first ? "1 February" : "January 2", soft);
        break;
    case IMPORT_ADD:
        commas(number, sizeof number, app->import.count);
        snprintf(text, sizeof text, "Add %s to Diary", number);
        stroke(c, x + 1, middle, x + 13, middle, 2, ink);
        stroke(c, x + 7, middle - 6, x + 7, middle + 6, 2, ink);
        label(c, BODY, LEFT, x + 24, y, 280, h, text, ink);
        break;
    case NOTE:
        label(c, SMALL, LEFT, x, y, end - x, h, note_text(app, row->index), app->screen == IMPORT ? look->ink : look->quiet);
        break;
    case NEW_NAME: {
        char name[NAME_SIZE];
        typing_text(&app->typing, name);
        stroke(c, x + 1, middle, x + 13, middle, 2, ink);
        stroke(c, x + 7, middle - 6, x + 7, middle + 6, 2, ink);
        snprintf(text, sizeof text, "New: %s", name);
        label(c, BODY, LEFT, x + 24, y, end - x - 24, h, text, ink);
        break;
    }
    case RESULT: {
        const struct food *food = app->found[row->index].food;
        commas(number, sizeof number, food->cal);
        label(c, BODY, RIGHT, x, y + 4, end - x, h / 2, number, ink);
        plain_text(text, sizeof text, food->name);
        label(c, BODY, LEFT, x, y + 4, end - x - text_width(c, BODY, number) - 12, h / 2, text, ink);
        const struct food *usual = *food->serving ? food : foods_built_in(&app->foods, food->name, food->out);
        const char *source = food->source ? pack_source(food->source) : food >= app->foods.mine && food < app->foods.mine + MINE_LIMIT ? "My Foods" : "";
        snprintf(text, sizeof text, "%s%s%s", usual && usual->cal == food->cal ? usual->serving : "",
                 usual && usual->cal == food->cal && *source ? " " DOT_SIGN " " : "", source);
        label(c, SMALL, LEFT, x, y + h / 2 + 2, end - x, h / 2 - 6, text, soft);
        break;
    }
    case HISTORY_DAY: {
        const struct totals *sum = &app->days[row->index];
        day_name(app, sum->day, text);
        label(c, BODY, LEFT, x, y + 4, 180, h / 2, text, ink);
        commas(number, sizeof number, sum->in - sum->out);
        if (sum->count)
            label(c, BODY, RIGHT, x, y + 4, 312 - x, h / 2, number, ink);
        if (sum->count)
            in_out(text, *sum);
        else
            snprintf(text, sizeof text, "No entries");
        label(c, SMALL, LEFT, x, y + h / 2 + 2, 270, h / 2 - 6, text, soft);
        chevron(c, middle, ink);
        break;
    }
    }
}

static void button(const struct app *app, const struct canvas *c, const struct box *box, int radius, bool lit, const char *text)
{
    uint32_t tile = lit ? c->look->lit : c->look->rest, ink = lit ? c->look->lit_ink : c->look->ink;
    if (app->down && app->touch == box->code)
        tile = blend(tile, ink, 52);
    round_fill(c, box->x, box->y, box->w, box->h, radius, tile);
    if (text)
        label(c, BUTTON, CENTRE, box->x + 4, box->y, box->w - 8, box->h, text, ink);
}

static void draw_kind(const struct app *app, const struct canvas *c)
{
    static const char *const names[] = {"Intake", "Outtake"}, *const about[] = {"Food and drink", "Exercise"};
    struct box box[SUGGESTIONS + KEYS];
    boxes(app, box);
    for (int i = 0; i < 2; ++i) {
        bool lit = app->focus == i;
        uint32_t ink = lit ? c->look->lit_ink : c->look->ink;
        int x = box[i].x + box[i].w / 2, y = box[i].y + 48;
        button(app, c, &box[i], 18, lit, NULL);
        stroke(c, x - 14, y, x + 14, y, 4, ink);
        if (!i)
            stroke(c, x, y - 14, x, y + 14, 4, ink);
        label(c, BUTTON, CENTRE, box[i].x, box[i].y + 82, box[i].w, 26, names[i], ink);
        label(c, SMALL, CENTRE, box[i].x, box[i].y + 108, box[i].w, 20, about[i], blend(lit ? c->look->lit : c->look->rest, ink, 190));
    }
}

static void draw_name(const struct app *app, const struct canvas *c, int64_t now)
{
    const Look *look = c->look;
    char typed[NAME_SIZE], name[NAME_SIZE] = "";
    typing_text(&app->typing, typed);
    /* The field shows what the presses are taken for, and how the first suggestion goes on. */
    const struct match *first = app->found_count && app->found[0].food ? &app->found[0] : NULL;
    const char *rest = "";
    bool turning = app->typing.count && app->typed_at && now - app->typed_at < REPEAT_MS && !app->digits;
    if (first && first->how == BY_KEYS)
        turning = false; /* the presses are taken for a letter each */
    if (first && app->typing.count) {
        plain_text(name, sizeof name, first->food->name);
        size_t n = strlen(typed);
        if (first->how == BY_KEYS) {
            snprintf(typed, sizeof typed, "%.*s", first->length, name + first->from);
            rest = name + first->from + first->length;
        } else if (first->how == BY_TEXT && n <= strlen(name)) {
            char start[NAME_SIZE];
            snprintf(start, sizeof start, "%.*s", (int)n, name);
            if (same_name(start, typed))
                rest = name + n;
        }
    }
    round_fill(c, 14, 36, 347, 32, 8, look->rest);
    if (!app->typing.count)
        label(c, BODY, LEFT, 32, 36, 310, 32, app->out ? "Activity" : "Food or drink", look->quiet);
    /* A long name keeps its end in sight. */
    const char *tail = typed;
    while (text_width(c, BODY, tail) > 300)
        ++tail;
    int x = 26 + text_width(c, BODY, tail);
    label(c, BODY, LEFT, 26, 36, 310, 32, tail, look->ink);
    if (*rest)
        label(c, BODY, LEFT, x + 2, 36, 350 - x, 32, rest, look->quiet);
    fill(c, x, 42, 2, 20, look->lit);
    const char *letters = turning ? typing_letters(app->typing.at[app->typing.count - 1].key) : "";
    int turns = 0;
    for (int i = app->typing.count - 1; turning && app->typing.at[i].again; --i)
        ++turns;

    struct box box[SUGGESTIONS + KEYS];
    int n = boxes(app, box);
    for (int i = 0; i < shown(app); ++i) {
        const struct food *food = app->found[i].food;
        bool lit = app->focus == i;
        uint32_t ink = lit ? look->lit_ink : look->ink;
        char number[24] = "New";
        button(app, c, &box[i], 8, lit, NULL);
        if (more(app, i)) {
            snprintf(name, sizeof name, "More");
            snprintf(number, sizeof number, "%d", app->found_count - i);
        } else if (food) {
            commas(number, sizeof number, food->cal);
            plain_text(name, sizeof name, food->name);
        } else
            typing_text(&app->typing, name);
        int wide = text_width(c, SMALL, number);
        label(c, SMALL, LEFT, box[i].x + 10, box[i].y, 171 - 28 - wide, 32, name, ink);
        label(c, SMALL, LEFT, box[i].x + 161 - wide, box[i].y, wide + 2, 32, number, blend(lit ? look->lit : look->rest, ink, 160));
    }
    for (int i = 0; i < KEYS; ++i) {
        const struct box *key = &box[n - KEYS + i];
        char text[12];
        bool lit = app->focus == shown(app) + i;
        if (i == KEY_DELETE) snprintf(text, sizeof text, "Del");
        else if (i == KEY_DIGITS) snprintf(text, sizeof text, "%s", app->digits ? "abc" : "123");
        else if (i == KEY_SPACE) snprintf(text, sizeof text, "%s", app->digits ? "0" : "space");
        else if (app->digits) snprintf(text, sizeof text, "%c", letter_key(i));
        else snprintf(text, sizeof text, "%s", i ? typing_letters(letter_key(i)) : "-'&");
        /* The key whose letters are being turned through shows which one is in the text. */
        if (*letters && !lit && i != KEY_SPACE && typing_letters(letter_key(i)) == letters && i != KEY_DELETE && i != KEY_DIGITS && i) {
            button(app, c, key, 8, false, NULL);
            int at = key->x + (key->w - text_width(c, BUTTON, letters)) / 2;
            for (int j = 0; letters[j]; ++j) {
                char one[2] = {letters[j], '\0'};
                int w = text_width(c, BUTTON, one);
                bool on = j == turns % (int)strlen(letters);
                label(c, BUTTON, LEFT, at, key->y, w + 1, key->h, one, on ? look->ink : look->quiet);
                if (on)
                    fill(c, at, key->y + key->h - 11, w, 2, look->lit);
                at += w;
            }
        } else
            button(app, c, key, 8, lit, text);
    }
}

static void draw_value(const struct app *app, const struct canvas *c)
{
    const Look *look = c->look;
    char text[96];
    plain_text(text, sizeof text, app->name);
    label(c, BUTTON, CENTRE, 30, 40, WIDTH - 60, 26, text, look->ink);
    label(c, SMALL, CENTRE, 20, 66, WIDTH - 40, 20, app->hint, look->quiet);
    snprintf(text, sizeof text, "%d", value(app));
    label(c, DIGITS, CENTRE, 0, 94, WIDTH, 50, text, look->ink);
    label(c, SMALL, CENTRE, 0, 146, WIDTH, 18, app->out ? "cal burned" : "cal", look->quiet);

    /* The ruler runs under a mark that stays in the middle. An activity's runs to the left, as if below 0. */
    enum { TOP = 178, MIDDLE = WIDTH / 2 };
    int from = ((int)app->cal - MIDDLE / CAL_PIXELS) / CAL_STEP - 2;
    for (int i = from < 0 ? 0 : from; i <= CAL_LIMIT / CAL_STEP + 1; ++i) {
        int cal = i * CAL_STEP, off = (int)(((float)cal - app->cal) * CAL_PIXELS + (cal >= app->cal ? 0.5f : -0.5f));
        if (off > WIDTH - MIDDLE + 40)
            break;
        int x = app->out ? MIDDLE - off : MIDDLE + off, away = abs(off);
        unsigned near = away > 185 ? 40 : 255u - (unsigned)away * 215 / 185; /* paler towards the edges */
        bool label_here = cal % 50 == 0;
        int tall = label_here ? 26 : cal % 25 ? 12 : 18;
        fill(c, x - 1, TOP, 2, tall, blend(look->page, look->ink, label_here ? near : near / 2));
        if (label_here) {
            snprintf(text, sizeof text, "%d", cal);
            label(c, SMALL, CENTRE, x - 30, TOP + 30, 60, 20, text, blend(look->page, look->ink, near * 3 / 4));
        }
    }
    round_fill(c, MIDDLE - 2, TOP - 8, 4, 38, 2, look->lit);

    struct box box[SUGGESTIONS + KEYS];
    int n = boxes(app, box);
    for (int i = 0; i < n; ++i) {
        if (box[i].code == SAVE)
            button(app, c, &box[i], 20, !app->below, app->change < 0 && app->part >= 0 ? "Add" : "Save");
        else if (box[i].code == DELETE)
            button(app, c, &box[i], 20, app->below, app->sure ? "Sure?" : "Delete");
    }
}

void app_draw(const struct app *app, uint32_t *pixels, unsigned stride, int64_t now)
{
    const Look *look = &app->look;
    struct canvas c = {pixels, stride, look, 0, HEIGHT};
    fill(&c, 0, 0, WIDTH, HEIGHT, look->page);
    if (is_list(app)) {
        c.top = look->bar_h;
        for (int i = 0; i < app->row_count; ++i)
            draw_row(app, &c, i);
        c.top = 0;
    }
    fill(&c, 0, 0, WIDTH, look->bar_h, look->bar);
    fill(&c, 0, look->bar_h - 1, WIDTH, 1, look->bar_line);
    char title[80], day[32];
    const char *kind = app->out ? "Outtake" : "Intake", *where = app->part < 0 ? "My Foods" : part_names[app->part];
    day_name(app, app->day, day);
    switch (app->screen) {
    case DAY: snprintf(title, sizeof title, "%s", day); break;
    case KIND: snprintf(title, sizeof title, "Add to %s", where); break;
    case RESULTS: snprintf(title, sizeof title, "Results"); break;
    case HISTORY: snprintf(title, sizeof title, "History"); break;
    case MODES: snprintf(title, sizeof title, "%s", server_title(app->servers.at[app->server].type)); break;
    case TRANSFER: snprintf(title, sizeof title, "Import & Export"); break;
    case IMPORT: snprintf(title, sizeof title, "Import"); break;
    case SYNC: snprintf(title, sizeof title, "Sync"); break;
    case MINE: snprintf(title, sizeof title, "My Foods"); break;
    default: snprintf(title, sizeof title, "%s " DOT_SIGN " %s", where, kind); break;
    }
    static const char *const works[] = {"", "Reading\033", "Adding\033", "Taking Back\033", "Writing\033"};
    if (app->work)
        snprintf(title, sizeof title, "%s", works[app->work]);
    /* What failed is in the title, always in sight. */
    bool unread = (app->screen == DAY && app->diary.locked) || (app->screen == MINE && app->foods.locked);
    if (is_list(app) && (unread || (app->failed && (app->screen == DAY || app->screen == MINE || app->screen == MODES)))) {
        size_t n = strlen(title);
        snprintf(title + n, sizeof title - n, " " DOT_SIGN " %s", unread ? "Not Loaded" : "Not Saved");
    }
    label(&c, TITLE, CENTRE, 40, 0, WIDTH - 80, look->bar_h, title, look->ink);
    if (app->screen == KIND) draw_kind(app, &c);
    if (app->screen == NAME) draw_name(app, &c, now);
    if (app->screen == VALUE) draw_value(app, &c);
}
