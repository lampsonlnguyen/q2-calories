/* SPDX-License-Identifier: GPL-3.0-only
 * query FOLDER KEYS...: what the databases there answer to keys pressed as predictive text, 0 being the space. */
#include "packs.h"
#include <stdio.h>
#include <time.h>

int main(int argc, char **argv)
{
    static const char *const names[PACKS] = {"foods", "brands", "openfoodfacts"};
    struct pack packs[PACKS];
    for (int i = 0; i < PACKS; ++i) {
        char path[512];
        snprintf(path, sizeof path, "%s/%s.fdb", argc > 1 ? argv[1] : ".", names[i]);
        if (!pack_open(&packs[i], path)) {
            fprintf(stderr, "Can't open %s\n", path);
            return 1;
        }
    }
    for (int a = 2; a < argc; ++a) {
        struct typing typing = {.count = 0};
        for (const char *k = argv[a]; *k; ++k)
            typing.at[typing.count++] = (struct press){.key = *k == '0' ? ' ' : *k};
        for (int i = 0; i < PACKS; ++i)
            for (int corrected = 0; corrected <= !i; ++corrected) {
                static struct food found[60];
                struct timespec from, to;
                clock_gettime(CLOCK_MONOTONIC, &from);
                int count = pack_search(&packs[i], &typing, corrected, found, 60);
                clock_gettime(CLOCK_MONOTONIC, &to);
                printf("%s %s%s: %d in %.2f ms\n", argv[a], names[i], corrected ? ", corrected" : "", count,
                       (double)(to.tv_sec - from.tv_sec) * 1e3 + (double)(to.tv_nsec - from.tv_nsec) / 1e6);
                for (int j = 0; j < count && j < 5; ++j)
                    printf("    %s | %d | %s | %s\n", found[j].name, found[j].cal, found[j].serving, pack_source(found[j].source));
            }
    }
    return 0;
}
