/* SPDX-License-Identifier: GPL-3.0-only
 * Sends the diary to the servers in userdata/servers.ini, one way. The card stays the only original: what each server has is
 * remembered beside it (sync-*.tsv), and only what differs is sent. */
#ifndef CALORIES_SYNC_H
#define CALORIES_SYNC_H
#include <stdbool.h>

enum { SERVER_LIMIT = 12 };
enum server_type { SPARKYFITNESS, SCHAUTRACK, NUTRITRACE, WGER, HOMEASSISTANT, INFLUXDB, INTERVALS, WEBHOOK, WEBDAV, SERVER_TYPES };
enum sync_status { SYNC_NEVER, SYNC_BUSY, SYNC_DONE, SYNC_OFFLINE, SYNC_REFUSED, SYNC_FAILED, SYNC_CARD, SYNC_SETTINGS };

struct server {
    enum server_type type;
    char name[40]; /* the section's */
    char url[256], key[512], user[96], password[128], org[64], bucket[64];
    enum sync_status status;
    int code; /* SYNC_FAILED: the HTTP status, or 0 */
};
struct servers { struct server at[SERVER_LIMIT]; int count; };

/* What a kind of server is called. */
const char *server_title(enum server_type type);
/* folder: userdata. Without the file there are none. */
void servers_load(struct servers *s, const char *folder);

/* One after the other, in a thread of its own. False when one runs already. */
bool sync_start(const struct servers *s, const char *folder, const char *built_in, int today);
/* True while it runs. When it has just ended, *s gets how each server went. */
bool sync_poll(struct servers *s);
/* Gives it half a second to end. */
void sync_stop(void);
#endif
