/* SPDX-License-Identifier: GPL-3.0-only
 * transfer_once import FILE USERDATA [0|1], or export USERDATA FOLDER: what the page does, for check_transfer.py. */
#include "transfer.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

int main(int argc, char **argv)
{
    if (argc < 4)
        return 2;
    if (!strcmp(argv[1], "export")) {
        printf("%d\n", export_diary(argv[2], argv[3]));
        return 0;
    }
    static struct diary open;
    struct import m;
    snprintf(open.folder, sizeof open.folder, "%s", argv[3]);
    diary_open(&open, 20261201);
    bool ok = import_read(&m, argv[2], argv[3], argc > 4 ? atoi(argv[4]) : -1);
    printf("%d %d %d %d %d %d %d %d %d %d\n", ok, m.count, m.foods, m.activities, m.first, m.last, m.here, m.unread, m.day_first, m.either);
    if (argc > 5) { /* there and back */
        if (!diary_apply(&open, m.changes, m.count))
            return 1;
        import_reverse(&m);
    }
    if (!diary_apply(&open, m.changes, m.count))
        return 1;
    import_free(&m);
    return 0;
}
