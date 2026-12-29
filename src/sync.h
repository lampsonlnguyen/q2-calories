/* SPDX-License-Identifier: GPL-3.0-only
 * Sends the diary to the servers in userdata/servers.ini. What each of them has is remembered beside it (sync-*.tsv), and only
 * what differs is sent. From some it also gets what was logged there. An entry has one home: one that was added here is the
 * card's, whatever a server does to it, and one that was added there is that server's, and is never changed or deleted there. */
#ifndef CALORIES_SYNC_H
#define CALORIES_SYNC_H
#include "diary.h"

enum { SERVER_LIMIT = 12 };
enum server_type { SPARKYFITNESS, SCHAUTRACK, NUTRITRACE, WGER, HOMEASSISTANT, INFLUXDB, INTERVALS, WEBHOOK, WEBDAV, SERVER_TYPES };
enum sync_status { SYNC_NEVER, SYNC_BUSY, SYNC_DONE, SYNC_OFFLINE, SYNC_REFUSED, SYNC_FAILED, SYNC_CARD, SYNC_SETTINGS };

struct server {
    enum server_type type;
    char name[40]; /* the section's */
    char url[256], key[512], user[96], password[128], org[64], bucket[64];
    enum sync_mode { MODE_SEND, MODE_BOTH, MODE_OFF } mode;
    enum sync_status status;
    int code; /* SYNC_FAILED: the HTTP status, or 0 */
};
struct servers { struct server at[SERVER_LIMIT]; int count; };

/* What a kind of server is called. */
const char *server_title(enum server_type type);
/* Whether MODE_BOTH is for it. */
bool server_gives(enum server_type type);
/* The modes are kept apart from servers.ini, which is the owner's. */
bool servers_save_modes(const struct servers *s, const char *folder);
/* folder: userdata. Without the file there are none. */
void servers_load(struct servers *s, const char *folder);

/* One after the other, in a thread of its own. False when one runs already. */
bool sync_start(const struct servers *s, const char *folder, const char *built_in, int today);
/* True while it runs. When it has just ended, *s gets how each server went. */
bool sync_poll(struct servers *s);
/* What the last one got, for diary_apply(); until the next starts. That one then finds them there and remembers them. */
int sync_changes(const struct change **changes);
/* Gives it half a second to end. */
void sync_stop(void);
#endif
