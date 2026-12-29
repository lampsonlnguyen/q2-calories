/* SPDX-License-Identifier: GPL-3.0-only
 * sync_once FOLDER FOODS TODAY: sends the diary of a userdata folder to its servers, in a thread as the app does, and
 * puts what they had into it. */
#include "sync.h"
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

int main(int argc, char **argv)
{
    static struct servers servers;
    if (argc < 4)
        return 2;
    servers_load(&servers, argv[1]);
    if (!sync_start(&servers, argv[1], argv[2], atoi(argv[3])))
        return 1;
    while (sync_poll(&servers))
        nanosleep(&(struct timespec){.tv_nsec = 5000000}, NULL);
    const struct change *changes;
    static struct diary open;
    int count = sync_changes(&changes);
    snprintf(open.folder, sizeof open.folder, "%s", argv[1]);
    diary_open(&open, atoi(argv[3]));
    if (!diary_apply(&open, changes, count))
        return 1;
    fprintf(stderr, "%d changes\n", count);
    for (int i = 0; i < servers.count; ++i)
        printf("%s %d %d\n", servers.at[i].name, servers.at[i].status, servers.at[i].code);
    return 0;
}
