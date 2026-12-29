/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CALORIES_FOODS_H
#define CALORIES_FOODS_H
#include <stdbool.h>
#include <stddef.h>

enum { NAME_SIZE = 56, SERVING_SIZE = 28, BUILT_IN_LIMIT = 700, MINE_LIMIT = 500, PRESS_LIMIT = 96, CAL_LIMIT = 9999 };

struct food {
    bool out; /* an activity: burns calories */
    unsigned char source; /* of packs.h; 0 for the app's own list and the owner's */
    int cal;
    char name[NAME_SIZE], serving[SERVING_SIZE];
};
struct foods {
    struct food built_in[BUILT_IN_LIMIT], mine[MINE_LIMIT]; /* mine: the one used last first */
    int built_in_count, mine_count;
    char other[4096]; /* lines of the owner's file that are not foods, such as comments: written back as they are */
    bool locked;      /* the owner's file could not be read: it is not written either */
    char path[512];
};

/* The keypad's presses. The same ones are read in two ways: as multi-tap (a key again soon after for its next letter) and as
 * predictive text (one press a letter). Keys are '1' to '9' and ' ', or a digit itself with digit set. */
struct press { char key; bool digit, again; /* multi-tap: turns the letter before it on */ };
struct typing { struct press at[PRESS_LIMIT]; int count; };

struct match {
    const struct food *food;
    enum { BY_TEXT, BY_KEYS, BY_GUESS } how; /* BY_GUESS: with a mistake corrected */
    int from, length; /* BY_KEYS: the part of the plain name that was typed */
};

/* text in plain ASCII: accents dropped, what has no such form as "?". */
void plain_text(char *out, size_t size, const char *text);
bool same_name(const char *a, const char *b);

void foods_load(struct foods *f, const char *built_in, const char *mine);
bool foods_save(struct foods *f);
/* What is suggested for a name: the owner's own, else the built-in one, else NULL. */
const struct food *foods_find(const struct foods *f, const char *name, bool out);
const struct food *foods_built_in(const struct foods *f, const char *name, bool out);
/* Puts it first among the owner's, with these calories. */
void foods_use(struct foods *f, const char *name, bool out, int cal);
void foods_forget(struct foods *f, int index);

/* What was typed as multi-tap has it, with a capital for each word. */
void typing_text(const struct typing *t, char out[NAME_SIZE]);
/* The presses as predictive text reads them, a code each; how many. The code of a lower-case letter, a digit or a sign. */
int typing_keys(const struct typing *t, char out[PRESS_LIMIT + 2]);
char typing_key(char c);
/* The letters a key turns through. */
const char *typing_letters(char key);
/* How the presses can be read as this name; BY_GUESS when neither reading is in it. */
void foods_reading(const struct typing *t, const char *name, struct match *match);
int foods_match(const struct foods *f, const struct typing *t, bool out, struct match *found, int limit);
#endif
