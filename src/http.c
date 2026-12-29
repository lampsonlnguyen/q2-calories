/* SPDX-License-Identifier: GPL-3.0-only */
#include "http.h"

#include <curl/curl.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

struct reply { char *text; size_t size; };

/* What does not fit is dropped: the answers that are read are small. */
static size_t receive(char *data, size_t size, size_t count, void *user)
{
    struct reply *r = user;
    size_t n = size * count, room = REPLY_SIZE - 1 - r->size, some = n < room ? n : room;
    memcpy(r->text + r->size, data, some);
    r->text[r->size += some] = '\0';
    return n;
}

static int progress(void *user, curl_off_t a, curl_off_t b, curl_off_t c, curl_off_t d)
{
    const int *cancelled = user;
    (void)a, (void)b, (void)c, (void)d;
    return cancelled && __atomic_load_n(cancelled, __ATOMIC_ACQUIRE);
}

int http_send(const struct http *q, char reply[REPLY_SIZE], char *why, size_t why_size)
{
    struct reply r = {reply, 0};
    struct curl_slist *headers = NULL;
    char type[96];
    long status = 0;
    CURL *c = curl_easy_init();
    reply[0] = '\0';
    if (!c) {
        snprintf(why, why_size, "curl did not start");
        return 0;
    }
    for (int i = 0; i < 4 && q->headers[i]; ++i)
        headers = curl_slist_append(headers, q->headers[i]);
    if (q->type) {
        snprintf(type, sizeof type, "Content-Type: %s", q->type);
        headers = curl_slist_append(headers, type);
    }
    headers = curl_slist_append(headers, "Expect:");
    curl_easy_setopt(c, CURLOPT_URL, q->url);
    curl_easy_setopt(c, CURLOPT_PROTOCOLS_STR, "http,https");
    curl_easy_setopt(c, CURLOPT_USERAGENT, "Q2Calories/1 (+https://github.com/lampsonlnguyen/q2-calories)");
    curl_easy_setopt(c, CURLOPT_HTTPHEADER, headers);
    if (q->body) { /* before the method, which it would set too */
        curl_easy_setopt(c, CURLOPT_POSTFIELDS, q->body);
        curl_easy_setopt(c, CURLOPT_POSTFIELDSIZE, (long)strlen(q->body));
    }
    curl_easy_setopt(c, CURLOPT_CUSTOMREQUEST, q->method);
    if (q->user) {
        curl_easy_setopt(c, CURLOPT_HTTPAUTH, (long)CURLAUTH_BASIC);
        curl_easy_setopt(c, CURLOPT_USERNAME, q->user);
        curl_easy_setopt(c, CURLOPT_PASSWORD, q->password ? q->password : "");
    }
    const char *ca = q->ca && !access(q->ca, R_OK) ? q->ca : "/etc/scrobble-ca.pem"; /* the player's libcurl has no list of its own */
    if (!access(ca, R_OK))
        curl_easy_setopt(c, CURLOPT_CAINFO, ca);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYPEER, 1L);
    curl_easy_setopt(c, CURLOPT_SSL_VERIFYHOST, 2L);
    curl_easy_setopt(c, CURLOPT_SSLVERSION, (long)CURL_SSLVERSION_TLSv1_2);
    curl_easy_setopt(c, CURLOPT_FOLLOWLOCATION, 0L); /* the key is for this address alone */
    curl_easy_setopt(c, CURLOPT_CONNECTTIMEOUT, 6L);
    curl_easy_setopt(c, CURLOPT_TIMEOUT, 20L);
    curl_easy_setopt(c, CURLOPT_NOSIGNAL, 1L);
    curl_easy_setopt(c, CURLOPT_NOPROGRESS, 0L);
    curl_easy_setopt(c, CURLOPT_XFERINFOFUNCTION, progress);
    curl_easy_setopt(c, CURLOPT_XFERINFODATA, (void *)q->cancelled);
    curl_easy_setopt(c, CURLOPT_WRITEFUNCTION, receive);
    curl_easy_setopt(c, CURLOPT_WRITEDATA, &r);
    CURLcode error = curl_easy_perform(c);
    curl_easy_getinfo(c, CURLINFO_RESPONSE_CODE, &status);
    if (error != CURLE_OK) {
        snprintf(why, why_size, "%s", curl_easy_strerror(error));
        status = 0;
    }
    curl_easy_cleanup(c);
    curl_slist_free_all(headers);
    return (int)status;
}
