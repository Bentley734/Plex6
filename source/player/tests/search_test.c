// Offline search against synthetic Plex responses. SPDX-License-Identifier: GPL-3.0-or-later
#include "plex_video.h"
#include "net.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const struct pv_config cfg = {
    .base = "https://search.test:32400", .headers = "X-Plex-Token: synthetic-only\r\n"
};
static const char *body;
static int calls, status;
static char url_seen[640];

int net_get(const char *url, const char *headers, uint8_t **out, size_t *n, size_t max, volatile uint32_t *got) {
    (void)got;
    ++calls;
    assert(strstr(headers, cfg.headers) && strstr(headers, "Accept: application/json"));
    assert(!strstr(url, "synthetic-only") && strlen(url) < sizeof url_seen);
    strcpy(url_seen, url);
    if (status) return status;
    *n = strlen(body);
    assert(*n <= max);
    *out = malloc(*n + 1);
    assert(*out);
    memcpy(*out, body, *n + 1);
    return 0;
}
int net_open(const char *url, const char *headers, net_stream **s) {
    (void)url; (void)headers; (void)s; abort();
}
void net_close(net_stream *s) { (void)s; abort(); }

int main(void) {
    struct pv_page p;
    const char *query = "Caf\xc3\xa9 & a+b?#%";
    body = "{\"MediaContainer\":{\"Hub\":["
           "{\"Directory\":[{\"type\":\"show\",\"ratingKey\":\"7\",\"title\":\"Run\"}]},"
           "{\"Metadata\":[{\"type\":\"movie\",\"ratingKey\":1,\"viewOffset\":12345},"
           "{\"type\":\"episode\",\"ratingKey\":2},{\"type\":\"movie\",\"ratingKey\":3},"
           "{\"type\":\"movie\",\"ratingKey\":1},{\"type\":\"show\",\"ratingKey\":4},"
           "{\"type\":\"movie\",\"ratingKey\":\"unsafe/id\"},{\"type\":\"movie\",\"ratingKey\":5}]}]}}";
    assert(pv_search(&cfg, query, 0, &p) == PV_OK && p.count == 4 && p.total == 5);
    assert(!strcmp(url_seen, "https://search.test:32400/hubs/search?query=Caf%C3%A9%20%26%20a%2Bb%3F%23%25&limit=24"));
    assert(p.items[0].kind == PV_SHOW && !strcmp(p.items[0].title, "Run"));
    assert(p.items[1].kind == PV_MOVIE && p.items[1].resume_seconds == 12);
    assert(pv_search(&cfg, query, 4, &p) == PV_OK && p.count == 1 && !strcmp(p.items[0].id, "5"));
    assert(pv_search(&cfg, query, 8, &p) == PV_OK && !p.count && p.total == 5);
    const char *bad[] = {NULL, "", "    ", "a\n", "\xc0\x80", "\xe2\x82", "\xed\xa0\x80",
                         "\xf4\x90\x80\x80", "1234567890123456789012345678901234567890123456789"};
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; ++i)
        assert(pv_search(&cfg, bad[i], 0, &p) == PV_RESPONSE && !p.count && !p.total);
    assert(pv_search(&cfg, query, -1, &p) == PV_RESPONSE && calls == 3);
    body = "{\"MediaContainer\":{\"size\":0}}";
    assert(pv_search(&cfg, "123456789012345678901234567890123456789012345678", 0, &p) == PV_OK && !p.total);
    body = "{\"MediaContainer\":{\"Hub\":[{\"Metadata\":{}}]}}";
    assert(pv_search(&cfg, query, 0, &p) == PV_RESPONSE && !p.total);
    status = 401;
    assert(pv_search(&cfg, query, 0, &p) == PV_AUTH && !p.total);
    puts("search_test passed");
    return 0;
}
