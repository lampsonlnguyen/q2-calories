/* SPDX-License-Identifier: GPL-3.0-only
 * Drives the app as Q2 Pod does, with its messages, on a folder of its own. With a third argument it leaves pictures there. */
#include "app.h"
#include "files.h"

#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#define CHECK(what) do { if (!(what)) { fprintf(stderr, "%s:%d: %s\n", __FILE__, __LINE__, #what); exit(1); } } while (0)

static struct app app;
static int64_t now = 100000;
static char folder[256];
static const char *pictures;
static struct tm today = {.tm_year = 126, .tm_mon = 11, .tm_mday = 29, .tm_hour = 9};

static void picture(const char *name)
{
    static uint32_t pixels[WIDTH * (HEIGHT + 2)];
    for (int i = 0; i < WIDTH * (HEIGHT + 2); ++i)
        pixels[i] = 0x12345678;
    app_draw(&app, pixels, HEIGHT + 2, now);
    for (int x = 0; x < WIDTH; ++x) /* nothing beside the picture */
        CHECK(pixels[x * (HEIGHT + 2) + HEIGHT] == 0x12345678 && pixels[x * (HEIGHT + 2) + HEIGHT + 1] == 0x12345678);
    if (!pictures || !name)
        return;
    char path[512];
    snprintf(path, sizeof path, "%s/%s.ppm", pictures, name);
    FILE *file = fopen(path, "wb");
    CHECK(file);
    fprintf(file, "P6 %d %d 255\n", WIDTH, HEIGHT);
    for (int y = 0; y < HEIGHT; ++y)
        for (int x = 0; x < WIDTH; ++x) {
            uint32_t p = pixels[x * (HEIGHT + 2) + HEIGHT - 1 - y];
            fputc(p >> 16 & 255, file), fputc(p >> 8 & 255, file), fputc(p & 255, file);
        }
    fclose(file);
}

static void send(const char *message)
{
    app_input(&app, message, now);
    now += 10;
    picture(NULL);
}
static void tap(int x, int y)
{
    char m[32];
    snprintf(m, sizeof m, "t d %d %d", x, y), send(m);
    snprintf(m, sizeof m, "t u %d %d", x, y), send(m);
}
static void centre(void) { send("k d 218"), send("k u 218"); }
static void back(void) { send("k d 170"), send("k u 170"); }
static void wheel(int steps) /* clockwise is positive; one message a step */
{
    int travel = app.screen == VALUE ? 14 : 28;
    for (int i = abs(steps); i; --i) {
        char m[16];
        snprintf(m, sizeof m, "w %d", steps > 0 ? -travel : travel);
        send(m);
    }
}
/* Keys as on a phone: digits for the letter keys, space, '<' for Del, '#' for 123 */
static void key(char k)
{
    int i = k == '<' ? 3 : k == '#' ? 7 : k == ' ' ? 11 : (k - '1') / 3 * 4 + (k - '1') % 3;
    tap(14 + i % 4 * 88 + 40, 150 + i / 4 * 48 + 20);
}
static void keys(const char *text) { for (; *text; ++text) key(*text); }
/* As multi-tap: slow between letters */
static void letters(const char *text)
{
    for (; *text; ++text) {
        now += 1500;
        if (*text == ' ') { key(' '); continue; }
        for (char k = '1'; k <= '9'; ++k) {
            const char *at = strchr(typing_letters(k), *text);
            if (at) for (long n = at - typing_letters(k); n >= 0; --n) key(k);
        }
    }
}
static const char *first(void) { return app.found_count && app.found[0].food ? app.found[0].food->name : ""; }
static void typed_new(void) { app.typing.count = 0; now += 5000; app.digits = false; }
static void open_name(bool out)
{
    while (app.screen != DAY) back();
    for (app.focus = 0; app.rows[app.focus].type != ADD;) ++app.focus;
    centre();
    CHECK(app.screen == KIND);
    if (out) wheel(1);
    centre();
    CHECK(app.screen == NAME && app.out == out);
}

static char *contents(const char *name)
{
    char path[512];
    bool ok;
    snprintf(path, sizeof path, "%s/%s", folder, name);
    char *text = read_file(path, &ok);
    CHECK(ok);
    return text;
}
static void put(const char *name, const char *text)
{
    char path[512];
    snprintf(path, sizeof path, "%s/%s", folder, name);
    FILE *file = fopen(path, "w");
    CHECK(file && fputs(text, file) >= 0 && !fclose(file));
}
static void has(const char *name, const char *text)
{
    char *all = contents(name);
    if (!strstr(all, text)) { fprintf(stderr, "%s lacks %s:\n%s", name, text, all); exit(1); }
    free(all);
}

static void check_typing(void)
{
    static const struct { const char *keys, *name; } quick[] = {
        {"226262", "Banana"}, {"2775", "Apple"}, {"746", "Pho"}, {"226 6", "Banh Mi"}, {"24425", "Chicken Breast"},
        {"7423", "Rice"}, {"6663", "Noodles"}, {"76668", "Smoothie"},
    };
    open_name(false);
    picture("name-empty");
    for (size_t i = 0; i < sizeof quick / sizeof *quick; ++i) { /* one press a letter, however fast */
        typed_new();
        keys(quick[i].keys);
        bool found = false;
        for (int j = 0; j < app.found_count; ++j)
            found = found || (app.found[j].food && !strcmp(app.found[j].food->name, quick[i].name));
        if (!found) fprintf(stderr, "%s: %s, %s\n", quick[i].keys, quick[i].name, first());
        CHECK(found);
        if (!i) picture("name-quick");
    }
    static const struct { const char *text, *name; } wrong[] = {
        {"bannana", "Banana"}, {"brocoli", "Broccoli"}, {"avacado", "Avocado"}, {"spagetti", "Spaghetti Bolognese"},
        {"cofee", "Coffee"}, {"omlette", "Omelette"}, {"sandwhich", "Sandwich"}, {"yoghurt", "Yogurt"}, {"chese", "Cheese"},
    };
    for (size_t i = 0; i < sizeof wrong / sizeof *wrong; ++i) {
        typed_new();
        letters(wrong[i].text);
        if (strcmp(first(), wrong[i].name)) fprintf(stderr, "%s: %s\n", wrong[i].text, first());
        CHECK(!strcmp(first(), wrong[i].name) && !app.found[app.found_count - 1].food);
        if (!i) picture("name-corrected");
    }
    typed_new();
    keys("22626");
    key('<'); /* predictive: one press less */
    CHECK(app.typing.count == 4);
    typed_new();
    letters("zz"); /* nothing is called that: a letter less, with its four presses */
    key('<');
    CHECK(app.typing.count == 4);
    typed_new();
    keys("44"); /* the same key again: h */
    char text[NAME_SIZE];
    typing_text(&app.typing, text);
    CHECK(!strcmp(text, "H"));
    now += 1500;
    keys("#7");
    typing_text(&app.typing, text);
    CHECK(!strcmp(text, "H7"));
    for (int i = 0; i < 300; ++i) key((char)('1' + i * 7 % 9)); /* no more than there is room for */
    typing_text(&app.typing, text);
    CHECK(strlen(text) == NAME_SIZE - 1);
    typed_new();
    keys(" "); /* no name begins with a space */
    CHECK(!app.typing.count);
}

static void check_flow(void)
{
    while (app.screen != DAY) back();
    app.focus = 0;
    picture("day-empty");
    wheel(1);
    CHECK(app.rows[app.focus].type == ADD && app.rows[app.focus].index == 0);
    centre();
    picture("kind");
    centre();
    typed_new();
    keys("2775");
    app.focus = 0;
    centre();
    CHECK(app.screen == VALUE && !strcmp(app.name, "Apple") && app.cal == 95);
    picture("value");
    wheel(1);
    CHECK(app.cal == 100);
    wheel(-2);
    CHECK(app.cal == 90);
    wheel(2);
    centre();
    CHECK(app.screen == DAY && app.diary.count == 1);
    has("userdata/log-2026-12.tsv", "2026-12-29\tmorning\tin\t100\tApple\t");
    has("userdata/foods.tsv", "in\tApple\t100\n");

    open_name(false); /* the last one comes first, with its value, before anything is typed */
    CHECK(!strcmp(first(), "Apple") && app.found[0].food->cal == 100);

    typed_new();
    letters("lams stew"); /* a name of one's own */
    CHECK(!app.found[app.found_count - 1].food);
    picture("name-own");
    tap(14 + (app.found_count - 1) % 2 * 176 + 50, 74 + (app.found_count - 1) / 2 * 36 + 10);
    CHECK(app.screen == VALUE && !strcmp(app.name, "Lams Stew") && app.cal == 200);
    /* the ruler under a finger: to the left for more */
    send("t d 300 190");
    for (int x = 290; x >= 100; x -= 10) {
        char m[32];
        snprintf(m, sizeof m, "t m %d 190", x);
        send(m);
    }
    CHECK(app.cal > 270);
    send("t u 100 190");
    float thrown = app.cal;
    for (int i = 0; i < 400 && app_tick(&app, now) >= 0; ++i) now += 16;
    CHECK(app.speed == 0 && app.cal > thrown && (int)app.cal % 5 == 0);
    app.cal = 420;
    picture("value-own");
    tap(180, 265);
    CHECK(app.screen == DAY && app.diary.count == 2);
    has("userdata/foods.tsv", "in\tLams Stew\t420\nin\tApple\t100\n");

    app.focus = app.row_count - 4; /* evening */
    centre(), wheel(1), centre();
    CHECK(app.out);
    picture("name-outtake");
    typed_new();
    keys("7866");
    CHECK(!strcmp(first(), "Running"));
    app.focus = 0;
    centre(), centre();
    has("userdata/log-2026-12.tsv", "evening\tout\t330\tRunning\t");
    struct totals sum = diary_total(&app.diary, 20261229, -1);
    CHECK(sum.in == 520 && sum.out == 330);
    app.focus = 0, app.scroll = 0;
    picture("day");

    /* change one, then delete one with the wheel, and one by touch */
    app.focus = 2;
    CHECK(app.rows[2].type == ENTRY);
    centre();
    CHECK(app.screen == VALUE && app.change == 0);
    picture("value-change");
    wheel(1), centre();
    CHECK(app.diary.entries[0].cal == 105 && app.rows[app.focus].type == ENTRY);
    centre();
    app.cal = 5;
    wheel(2);
    wheel(-9); /* a spin ends at 0, which is saved like others */
    CHECK(app.cal == 0 && !app.below);
    centre();
    CHECK(app.diary.count == 3 && app.diary.entries[0].cal == 0 && app.rows[app.focus].type == ENTRY);
    centre();
    now += 400, wheel(-1);
    CHECK(app.below);
    wheel(1);
    CHECK(!app.below && app.cal == 0);
    now += 400, wheel(-1);
    picture("value-below");
    centre();
    CHECK(app.sure && app.diary.count == 3);
    centre();
    CHECK(app.diary.count == 2 && !strcmp(app.diary.entries[0].name, "Lams Stew"));
    app.focus = 2;
    centre();
    tap(110, 265);
    CHECK(app.sure && app.diary.count == 2);
    tap(110, 265);
    CHECK(app.diary.count == 1 && app.screen == DAY);

    app.focus = app.row_count - 3;
    centre();
    CHECK(app.screen == MINE && app.foods.mine_count == 3);
    picture("my-foods");
    app.focus = 1;
    centre(), tap(110, 265), tap(110, 265);
    CHECK(app.screen == MINE && app.foods.mine_count == 2);
    app.focus = 0;
    centre(), centre();
    typed_new();
    letters("broth"), app.focus = app.found_count - 1, centre();
    CHECK(!strcmp(app.name, "Broth"));
    app.cal = 15;
    centre();
    CHECK(app.screen == MINE && app.foods.mine_count == 3 && app.diary.count == 1);
    back();
    CHECK(app.screen == DAY && !app.quit);
    back();
    CHECK(app.quit);
    app.quit = false;
}

/* The place of a name in what was found, or -1 */
static int place(const char *name)
{
    for (int i = 0; i < app.found_count; ++i)
        if (app.found[i].food && !strcmp(app.found[i].food->name, name)) return i;
    return -1;
}

/* A thumb on the wheel: its travel comes in as the firmware's UI loop passes. */
static void spin(int turns_in_100, int speed) /* speed: 200 is a turn a second */
{
    char m[16];
    double at = 0;
    int sent = 0, whole = abs(turns_in_100) * 2;
    while (sent < whole) {
        at += speed * .016;
        int travel = (at < whole ? (int)at : whole) - sent;
        sent += travel;
        snprintf(m, sizeof m, "w %d", turns_in_100 > 0 ? -travel : travel);
        if (travel) app_input(&app, m, now);
        now += 16;
    }
    now += 1200;
}

static void check_wheel(void)
{
    open_name(false), typed_new(), keys("2775"), app.focus = 0, centre();
    static const struct { int speed, least, most; } turns[] = {{40, 210, 210}, {100, 210, 210}, {200, 240, 420}, {400, 700, 1600}};
    for (int i = 0; i < 4; ++i) { /* three turns: how far depends on the speed */
        app.cal = 0;
        spin(300, turns[i].speed);
        if (app.cal < turns[i].least || app.cal > turns[i].most) fprintf(stderr, "%d a second: %.0f\n", turns[i].speed, (double)app.cal);
        CHECK(app.cal >= turns[i].least && app.cal <= turns[i].most);
    }
    app_config(&app, "[Q2POD]\nWHEELSENSITIVITY = 200\n", "", 600); /* more steps, not bigger ones */
    app.cal = 0;
    spin(100, 100);
    CHECK(app.cal == 285 || app.cal == 280);
    app_config(&app, "", "", 600);
    while (app.screen != DAY) back();
}

/* What is burned lies to the left of 0. */
static void check_outtake(void)
{
    int count = app.diary.count;
    open_name(true), typed_new(), keys("7866"), app.focus = 0, centre();
    CHECK(app.screen == VALUE && app.out && app.cal == 330);
    app.cal = 0;
    wheel(1);
    CHECK(app.cal == 0);
    wheel(-3);
    CHECK(app.cal == 15);
    wheel(1);
    CHECK(app.cal == 10);
    app.cal = 100;
    picture("value-outtake");
    send("t d 100 190"); /* a finger to the right, for more */
    for (int x = 110; x <= 300; x += 10) {
        char m[32];
        snprintf(m, sizeof m, "t m %d 190", x);
        send(m);
    }
    CHECK(app.cal > 170);
    float thrown = app.cal;
    send("t u 300 190");
    for (int i = 0; i < 400 && app_tick(&app, now) >= 0; ++i) now += 16;
    CHECK(app.speed == 0 && app.cal > thrown);
    app.cal = 5;
    centre();
    CHECK(app.diary.count == count + 1);
    for (app.focus = 0; app.rows[app.focus].type != ENTRY || app.rows[app.focus].index != count;) ++app.focus;
    centre(), wheel(1);
    CHECK(app.cal == 0 && !app.below);
    now += 400, wheel(1); /* on past 0: Delete */
    CHECK(app.below);
    picture("value-outtake-below");
    centre(), centre();
    CHECK(app.diary.count == count && app.screen == DAY);
}

static void check_zero_and_scroll(void)
{
    int count = app.diary.count;
    open_name(false), typed_new(), letters("zzq"), app.focus = app.found_count - 1, centre();
    CHECK(app.screen == VALUE);
    app.cal = 0;
    picture("value-zero");
    centre(); /* celery */
    CHECK(app.screen == DAY && app.diary.count == count + 1 && !app.diary.entries[count].cal);
    has("userdata/log-2026-12.tsv", "\tmorning\tin\t0\tZzq\t");
    CHECK(diary_remove(&app.diary, count));
    for (int i = 0; i < 12; ++i) {
        struct entry entry = {.day = app.today, .cal = i, .name = "Long day"};
        CHECK(diary_add(&app.diary, &entry));
    }
    open_name(false), back(), back(), app.focus = 0, app.scroll = 0;
    for (int pass = 0; pass < 2; ++pass) { /* down with a finger, then up */
        send(pass ? "t d 180 60" : "t d 180 300");
        for (int i = 1; i <= 24; ++i) {
            char m[32];
            snprintf(m, sizeof m, "t m 180 %d", pass ? 60 + i * 10 : 300 - i * 10);
            send(m);
            const struct row *row = &app.rows[app.focus];
            CHECK(i < 3 || (row->y >= (int)app.scroll && row->y + row->h <= (int)app.scroll + HEIGHT - app.look.bar_h));
        }
        now += 200, send(pass ? "t u 180 300" : "t u 180 60");
        CHECK(pass ? app.scroll == 0 : app.focus > 1);
    }
    while (app.diary.count > count) CHECK(diary_remove(&app.diary, app.diary.count - 1));
    open_name(false), back(), back();
}

static void check_packs(const char *sample)
{
    open_name(false), typed_new(), keys("542"); /* jic */
    CHECK(place("Jicama, raw") == 0 && place("Jicama Wraps, Trader Joe's") > 0);
    CHECK(app.found_count > 30 && !app.found[app.found_count - 1].food);
    picture("name-more");
    tap(200, 125); /* More */
    CHECK(app.screen == RESULTS && app.rows[0].type == NEW_NAME && app.rows[1].type == RESULT);
    app.focus = 1;
    picture("results");
    wheel(1);
    int focus = app.focus;
    centre();
    CHECK(app.screen == VALUE && !strncmp(app.name, "Jicama", 6));
    back();
    CHECK(app.screen == RESULTS && app.focus == focus);
    app.focus = 1, centre();
    CHECK(app.cal == 46 && strstr(app.hint, "1 cup, 120 g") && strstr(app.hint, "USDA"));
    picture("value-pack");
    back(), back();
    CHECK(app.screen == NAME);
    typed_new(), letters("hao hao"); /* a later word, spelled out, from Open Food Facts */
    CHECK(place("Mi Hao Hao, Acecook") == 0);
    typed_new(), letters("honey nut");
    CHECK(place("Honey Nut Cheerios") == 0 && app.found_count == 2); /* the same one is not there twice */
    typed_new(), keys("5422262"); /* jicaama */
    CHECK(place("Jicama, raw") >= 0);
    typed_new(), keys("226262"); /* the app's own list is before the databases */
    CHECK(place("Banana") == 0 && place("Bananas, raw") > 0);
    open_name(true), typed_new(), keys("542");
    CHECK(place("Jicama, raw") < 0);
    /* Damaged files are refused or do no harm. */
    char path[512];
    static char whole[65536];
    snprintf(path, sizeof path, "%s/foods.fdb", sample);
    FILE *file = fopen(path, "rb");
    size_t size = file ? fread(whole, 1, sizeof whole, file) : 0;
    CHECK(size > 100 && size < sizeof whole && !fclose(file));
    snprintf(path, sizeof path, "%s/damaged.fdb", folder);
    unsigned seed = 3;
    for (int i = 0; i < 400; ++i) {
        static char bad[65536];
        memcpy(bad, whole, size);
        for (int j = 0; j < 40; ++j) seed = seed * 1103515245 + 12345, bad[24 + (seed >> 8) % (size - 24)] = (char)(seed >> 20);
        CHECK((file = fopen(path, "wb")) && fwrite(bad, 1, i ? size : size / 2, file) && !fclose(file));
        struct pack pack;
        static struct food found[RESULT_LIMIT];
        CHECK(pack_open(&pack, path) == !!i);
        pack_search(&pack, &app.typing, i % 8 == 0, found, RESULT_LIMIT);
        if (i) close(pack.fd);
    }
    while (app.screen != DAY) back();
}

static void check_history(void)
{
    put("userdata/log-2026-11.tsv", "# mine\n2026-11-30\tnoon\tin\t700\tPhở Bò\n2026-11-02\tnoon\tin\t1\tTea\nnot a line\n");
    app.focus = 0;
    centre();
    CHECK(app.screen == HISTORY && app.day_count == 31 && app.days[0].day == 20261229 && app.days[1].day == 20261228 && !app.days[1].count);
    CHECK(app.days[28].day == 20261201 && app.days[29].day == 20261130 && app.days[29].count == 1 && app.days[30].day == 20261102 && app.rows[31].type == EARLIER);
    picture("history");
    app.focus = 1, centre(); /* yesterday, without an entry yet */
    CHECK(app.day == 20261228 && !diary_total(&app.diary, 20261228, -1).count);
    open_name(false), typed_new(), keys("2775"), app.focus = 0, centre(), centre();
    has("userdata/log-2026-12.tsv", "2026-12-28\tmorning\tin\t");
    back();
    CHECK(app.screen == HISTORY && app.focus == 1 && app.days[1].count == 1);
    app.focus = 31, centre(); /* Earlier Days */
    CHECK(app.day_count == 60 && app.focus == 30 && app.days[30].day == 20261129 && app.days[57].day == 20261102 && app.days[57].count == 1);
    for (int i = 0; i < 12; ++i) app.focus = app.day_count, centre();
    CHECK(app.day_count == 420 && app.days[419].day == 20251105 && app.days[363].day == 20251231);
    picture("history-earlier");
    app.focus = 29;
    centre();
    CHECK(app.day == 20261130 && app.diary.count == 2);
    picture("day-past");
    open_name(false), typed_new(), keys("2775"), app.focus = 0, centre(), centre();
    has("userdata/log-2026-11.tsv", "# mine\nnot a line\n"); /* what is not ours is kept */
    has("userdata/log-2026-11.tsv", "2026-11-30\tmorning\tin\t");
    has("userdata/log-2026-11.tsv", "Phở Bò");
    back();
    CHECK(app.screen == HISTORY && app.focus == 29);
    back();
    CHECK(app.screen == DAY && app.day == app.today);
    centre();
    CHECK(app.day_count == 31);
    back();
    for (int i = 0; i < app.diary.count; ++i) /* as it was before */
        if (app.diary.entries[i].day == 20261228) CHECK(diary_remove(&app.diary, i--));

    today.tm_mday = 30; /* midnight */
    app_clock(&app, &today);
    CHECK(app.day == 20261230);
    today.tm_mday = 29;
    app_clock(&app, &today);
}

static void check_sync_page(void)
{
    while (app.screen != DAY) back();
    app.focus = app.row_count - 2;
    centre();
    CHECK(app.screen == SYNC && app.rows[0].type == NOTE);
    centre();
    picture("sync-none");
    back();
    CHECK(app.screen == DAY && app.rows[app.focus].type == SYNC_PAGE);
    put("userdata/servers.ini", "# mine\n[sparkyfitness]\nurl = http://192.168.1.10:3004/\nkey=abc\n[WebDAV nas]\r\nurl=https://nas/x\r\nuser=me\npassword=p=w\n"
                                "[wger]\n[nothing]\nurl=http://x\n[webhook]\nurl=ftp://x\n[homeassistant]\nurl=http://ha:8123\nkey=k\n");
    servers_load(&app.servers, app.diary.folder);
    const struct server *s = app.servers.at;
    CHECK(app.servers.count == 5 && s[0].type == SPARKYFITNESS && !strcmp(s[0].url, "http://192.168.1.10:3004") && !strcmp(s[0].key, "abc"));
    CHECK(s[1].type == WEBDAV && !strcmp(s[1].password, "p=w") && !s[1].status && s[2].status == SYNC_SETTINGS && s[3].status == SYNC_SETTINGS && !s[4].status);
    app.servers.at[0].status = SYNC_DONE, app.servers.at[1].status = SYNC_OFFLINE, app.servers.at[4].status = SYNC_FAILED, app.servers.at[4].code = 500;
    centre();
    CHECK(app.rows[0].type == SYNC_NOW && app.row_count == 6);
    picture("sync");
    centre();
    CHECK(app.sync_wanted);
    app_syncing(&app, true);
    CHECK(!app.sync_wanted);
    centre();
    CHECK(!app.sync_wanted);
    app_syncing(&app, false);
    app.sync_wanted = false;
    app.focus = 1;
    centre();
    CHECK(app.screen == MODES && app.row_count == 3 && app.focus == MODE_SEND);
    wheel(1), centre();
    CHECK(app.servers.at[0].mode == MODE_BOTH && app.sync_wanted);
    picture("modes");
    back();
    CHECK(app.screen == SYNC && app.focus == 1);
    wheel(1), centre();
    CHECK(app.screen == MODES && app.row_count == 2); /* WebDAV gives nothing back */
    wheel(1), centre(), back(), back();
    has("userdata/sync-modes.tsv", "sparkyfitness\tboth\nWebDAV nas\toff\n");
    servers_load(&app.servers, app.diary.folder);
    CHECK(app.servers.at[0].mode == MODE_BOTH && app.servers.at[1].mode == MODE_OFF);
    picture("day-sync");

    /* What a server had comes in on a list, not while an entry is being made. */
    struct change got[2] = {{.what = ENTRY_NEW, .entry = {.day = 20261229, .part = 1, .cal = 77, .name = "Plum", .id = "2000000000000001"}},
                            {.what = ENTRY_NEW, .entry = {.day = 20260704, .part = 2, .cal = 88, .name = "Corn", .id = "2000000000000002"}}};
    int count = app.diary.count;
    open_name(false);
    CHECK(!app_got(&app, got, 2));
    back(), back();
    CHECK(app_got(&app, got, 2) && app.diary.count == count + 1);
    has("userdata/log-2026-07.tsv", "\t88\tCorn\t2000000000000002\n");
    CHECK(app_got(&app, got, 2) && app.diary.count == count + 1);
    got[0].what = got[1].what = ENTRY_GONE;
    got[0].was = entry_hash(&got[0].entry), got[1].was = 1; /* the second was changed here */
    CHECK(app_got(&app, got, 2) && app.diary.count == count);
    has("userdata/log-2026-07.tsv", "Corn");
    app.servers.count = 0;
}

static void check_transfer_page(void)
{
    while (app.screen != DAY) back();
    app.focus = app.row_count - 1;
    centre();
    CHECK(app.screen == TRANSFER && !app.file_count);
    picture("transfer-none");
    centre();
    CHECK(app.work);
    picture(NULL);
    centre(); /* waits */
    app_work(&app);
    CHECK(app.screen == TRANSFER && !app.work && app.file_count == 1 && strstr(app.said, "entries in"));
    put("exchange/loseit.csv", "Date,Name,Type,Calories\n02/01/2026,Apple,Breakfast,95\n02/01/2026,Pho,Lunch,450\n03/01/2026,Run,Exercise,-300\nx,Bad,Lunch,5\n");
    put("exchange/notes.txt", "hello\n");
    back(), centre();
    CHECK(app.file_count == 3);
    picture("transfer");
    app.focus = 3, centre(), app_work(&app);
    CHECK(app.screen == IMPORT && app.import.count == 3 && app.rows[app.focus].type == DATES && app.import.first == 20260201);
    picture("import");
    centre(), app_work(&app);
    CHECK(app.import.first == 20260102 && app.import.day_first);
    wheel(1), centre(), app_work(&app);
    CHECK(app.screen == TRANSFER && app.undo && !strcmp(app.said, "3 entries added"));
    has("userdata/log-2026-01.tsv", "2026-01-02\tnoon\tin\t450\tPho\t1");
    picture("transfer-undo");
    app.focus = 1;
    CHECK(app.rows[1].type == UNDO);
    centre(), app_work(&app);
    CHECK(!app.undo && !strcmp(app.said, "3 entries taken back"));
    char *log = contents("userdata/log-2026-01.tsv");
    CHECK(!*log);
    free(log);
    app.focus = app.row_count - 1, centre(), app_work(&app);
    CHECK(app.screen == IMPORT && !app.import.count);
    picture("import-none");
    centre(), back();
    CHECK(app.screen == TRANSFER);
    back();
    CHECK(app.screen == DAY && app.rows[app.focus].type == TRANSFER_PAGE);
}

static void check_failures(void)
{
    /* A log that cannot be read is not replaced. */
    char path[512];
    snprintf(path, sizeof path, "%s/userdata/log-2026-10.tsv", folder);
    mkdir(path, 0755);
    diary_open(&app.diary, 20261001);
    CHECK(app.diary.locked);
    struct entry entry = {.day = 20261001, .cal = 5, .name = "Tea"};
    CHECK(!diary_add(&app.diary, &entry) && !app.diary.count);
    rmdir(path);
    diary_open(&app.diary, app.today);
    CHECK(!app.diary.locked);
    /* A folder that is gone: the page says so and keeps what is on the card. */
    char gone[448];
    snprintf(gone, sizeof gone, "%s", app.diary.folder);
    snprintf(app.diary.folder, sizeof app.diary.folder, "%s/missing", folder);
    int count = app.diary.count;
    open_name(false), typed_new(), keys("2775"), app.focus = 0, centre(), centre();
    CHECK(app.failed && app.diary.count == count);
    picture("not-saved");
    snprintf(app.diary.folder, sizeof app.diary.folder, "%s", gone);
    app.failed = false;
    /* Whatever arrives */
    unsigned seed = 7;
    for (int i = 0; i < 60000; ++i) {
        char m[40];
        seed = seed * 1103515245 + 12345;
        int a = (int)(seed >> 16) % 400 - 10, b = (int)(seed >> 9) % 340 - 10;
        switch (seed >> 28) {
        case 0: snprintf(m, sizeof m, "k u 170"); break;
        case 1: case 2: snprintf(m, sizeof m, "k u 218"); break;
        case 3: case 4: case 5: snprintf(m, sizeof m, "w %d", a - 190); break;
        case 6: case 7: snprintf(m, sizeof m, "t m %d %d", a, b); break;
        default: snprintf(m, sizeof m, "t %c %d %d", seed >> 28 & 1 ? 'd' : 'u', a, b);
        }
        app_input(&app, m, now);
        app_tick(&app, now += (int)(seed >> 20) % 50);
        if (i % 50 == 0) picture(NULL);
        app.quit = false;
        CHECK(app.cal >= 0 && app.cal <= CAL_LIMIT && app.scroll >= 0);
        CHECK(app.focus >= 0 && app.focus < (app.screen == KIND ? 2 : app.screen == NAME ? (app.found_count < SUGGESTIONS ? app.found_count : SUGGESTIONS) + KEYS : app.screen == VALUE ? 1 : app.row_count));
    }
}

static void check_themes(void)
{
    static const char *const config[] = {
        "[IPOD]\nTHEME = 0\nLIGHT = 1\n", "[IPOD]\nTHEME = 1\nLIGHT = 1\n", "[IPOD]\nTHEME = 2\nACCENT = 4\n", "[IPOD]\nTHEME = 3\n"};
    while (app.screen != DAY) back();
    app.focus = 0, app.scroll = 0;
    for (int i = 0; i < 4; ++i) {
        char name[32];
        app_config(&app, config[i], "", 600);
        snprintf(name, sizeof name, "theme-%d-day", i), picture(name);
        open_name(false), typed_new(), keys("2442");
        snprintf(name, sizeof name, "theme-%d-name", i), picture(name);
        app.focus = 0, centre();
        snprintf(name, sizeof name, "theme-%d-value", i), picture(name);
        while (app.screen != DAY) back();
        app.focus = 0;
    }
}

int main(int argc, char **argv)
{
    CHECK(argc > 2);
    pictures = argc > 3 ? argv[3] : NULL;
    snprintf(folder, sizeof folder, "/tmp/q2-calories-check.XXXXXX");
    CHECK(mkdtemp(folder));
    char path[512];
    snprintf(path, sizeof path, "%s/userdata", folder), mkdir(path, 0755);
    snprintf(path, sizeof path, "%s/defaults", folder), mkdir(path, 0755);
    bool ok;
    char *foods = read_file(argv[1], &ok);
    CHECK(ok && *foods);
    put("defaults/foods.tsv", foods);
    free(foods);
    static const char *const packs[] = {"foods", "brands", "openfoodfacts"};
    for (int i = 0; i < 3; ++i) {
        char from[PATH_MAX + 32], whole[PATH_MAX];
        CHECK(realpath(argv[2], whole));
        snprintf(from, sizeof from, "%s/%s.fdb", whole, packs[i]);
        snprintf(path, sizeof path, "%s/defaults/%s.fdb", folder, packs[i]);
        CHECK(!symlink(from, path));
    }
    app_init(&app, folder, &today);
    CHECK(app.packs[0].count == 84 && app.packs[1].count == 2 && app.packs[2].count == 2);
    CHECK(app.foods.built_in_count > 300 && !app.foods.locked && app.day == 20261229);
    check_typing();
    check_flow();
    check_wheel();
    check_outtake();
    check_zero_and_scroll();
    check_packs(argv[2]);
    check_history();
    check_sync_page();
    check_transfer_page();
    check_themes();
    check_failures();
    /* Read again as at the next start */
    static struct foods again;
    snprintf(path, sizeof path, "%s/userdata/foods.tsv", folder);
    foods_load(&again, argv[1], path);
    CHECK(!again.locked && again.mine_count == app.foods.mine_count);
    snprintf(path, sizeof path, "rm -rf '%s'", folder);
    CHECK(!system(path));
    puts("check: ok");
    return 0;
}
