/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CALORIES_APP_H
#define CALORIES_APP_H
#include "diary.h"
#include "draw.h"
#include "packs.h"
#include "sync.h"
#include "transfer.h"
#include <time.h>

enum screen { DAY, KIND, NAME, RESULTS, VALUE, HISTORY, MINE, SYNC, MODES, TRANSFER, IMPORT };
enum { SUGGESTIONS = 4, RESULT_LIMIT = 60, KEYS = 12, ROW_LIMIT = ENTRY_LIMIT + 16, DAY_LIMIT = 4000, SPAN = 30 };

struct row {
    enum { SUMMARY, SECTION, ENTRY, ADD, MY_FOODS, HISTORY_DAY, MY_FOOD, ADD_MINE, NEW_NAME, RESULT, EARLIER, SYNC_PAGE, SYNC_NOW, SERVER, MODE,
           TRANSFER_PAGE, EXPORT, UNDO, HEADING, IMPORT_FILE, DATES, IMPORT_ADD, NOTE } type;
    int index; /* of the part, entry, day or food */
    int y, h;
};

struct app {
    Look look;
    enum screen screen;
    bool quit, still; /* still: Q2 Pod's Reduce Motion */
    bool failed;      /* the last change was not saved */
    int today, day;   /* 20261229: now, and the day that is shown */
    int hour;

    /* Lists: their rows, and how far they are scrolled. */
    struct row rows[ROW_LIMIT];
    int row_count, focus, height;
    float scroll;

    /* What is being added, or changed. */
    int part;   /* -1: one of My Foods, not an entry */
    int change; /* the entry, or the food of My Foods; -1 for a new one */
    bool out, sure; /* sure: Delete was pressed once */
    bool below;     /* the wheel went on below 0: Centre is for Delete */
    struct typing typing;
    bool digits;
    int64_t typed_at;
    struct match found[RESULT_LIMIT + 1]; /* all that was found; the last one has no food when what was typed can be a new name */
    int found_count;
    struct food stored[RESULT_LIMIT];     /* the ones that are from the card's databases */
    int chosen;                           /* the row of the page of results that was opened, -1 for a box */
    char name[NAME_SIZE], hint[96];
    float cal; /* where the ruler is */

    /* Input */
    int wheel, wheel_units, run;
    int64_t wheel_at, run_at;
    int turned;     /* the wheel's travel since spin_at */
    float spin;     /* its speed now: 200 is a turn a second */
    int64_t spin_at;
    int touch, touch_x, touch_y, last_x, last_y; /* touch: the button or row under it, -1 for none */
    bool dragged, down;
    int64_t moved_at, ticked_at;
    float speed; /* of what a finger has thrown, in pixels a millisecond */

    struct totals days[DAY_LIMIT];
    int day_count, span; /* span: so many days are listed, with entries or not; before them, those with some */
    struct foods foods;
    struct diary diary;
    struct servers servers;
    bool sync_wanted, syncing; /* the main loop's part: it starts the one and says the other */
    int server;                /* whose page is open */

    /* Import and export. What takes long waits in work until the page says so: then the main loop calls app_work(). */
    enum { NO_WORK, READ_FILE, ADD_FILE, TAKE_BACK, WRITE_FILES } work;
    char exchange[448]; /* the folder */
    struct import_file files[FILE_LIMIT_SHOWN];
    int file_count, file;
    struct import import;
    int day_first; /* as import_read() has it */
    bool undo;     /* import holds what would take the last one back */
    char said[64], lines[4][64];
    struct pack packs[PACKS]; /* the generic foods, then the brands */
};

/* folder: the app's own */
void app_init(struct app *app, const char *folder, const struct tm *now);
void app_config(struct app *app, const char *config, const char *card, int minute);
void app_clock(struct app *app, const struct tm *now);
/* It began, or has ended with app->servers as they are now. */
void app_syncing(struct app *app, bool syncing);
/* What a server had. False: not now, ask again after the next message. */
bool app_got(struct app *app, const struct change *changes, int count);
void app_work(struct app *app);
void app_input(struct app *app, const char *message, int64_t now);
/* Moves what moves by itself. How long the picture then stays as it is, in ms; -1 for good. */
int app_tick(struct app *app, int64_t now);
void app_draw(const struct app *app, uint32_t *pixels, unsigned stride, int64_t now);
#endif
