/* SPDX-License-Identifier: GPL-3.0-only
 * The food databases on the card (tools/fooddata.py says how they are laid out). They are searched where they are: nothing of
 * them is kept in memory. */
#ifndef CALORIES_PACKS_H
#define CALORIES_PACKS_H
#include "foods.h"
#include <stdint.h>

enum { PACKS = 3 };
struct pack { int fd; uint32_t count, words, texts, words_at, texts_at; };

/* False without the file, or with a damaged one. */
bool pack_open(struct pack *p, const char *path);
/* The foods with a word that begins as typed, the best first. With corrected, also after one mistake is mended. */
int pack_search(const struct pack *p, const struct typing *t, bool corrected, struct food *found, int limit);
const char *pack_source(int source);
#endif
