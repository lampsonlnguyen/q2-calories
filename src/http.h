/* SPDX-License-Identifier: GPL-3.0-only */
#ifndef CALORIES_HTTP_H
#define CALORIES_HTTP_H
#include <stddef.h>

struct http {
    const char *method, *url, *type, *body; /* type: of the body; both NULL without one */
    const char *headers[4];                 /* until NULL; "Name: value" */
    const char *user, *password;            /* Basic authentication, or NULL */
    const char *ca;                         /* a file of certificates to trust, or NULL for the Q2's own */
    const int *cancelled;                   /* read atomically: ends the request when it is not 0 */
};
enum { REPLY_SIZE = 256 * 1024 };

/* The status of the answer, or 0 when there was none and why says what went wrong. */
int http_send(const struct http *request, char reply[REPLY_SIZE], char *why, size_t why_size);
#endif
