// Plex Media Server title search. SPDX-License-Identifier: GPL-3.0-or-later
// Included by plex_video.c to share the authorized request and item parsers.
enum { SEARCH_BYTES = 48, SEARCH_PER_HUB = 24, SEARCH_CAP = 2 * SEARCH_PER_HUB };

static int search_encode(const char *query, char encoded[3 * SEARCH_BYTES + 1]) {
    static const char digits[] = "0123456789ABCDEF";
    const unsigned char *q = (const unsigned char *)query;
    if (!q) return 0;
    int n = 0, visible = 0;
    for (int i = 0; q[i]; ) {
        unsigned c = q[i];
        if (i >= SEARCH_BYTES || c < 32 || c == 127) return 0;
        visible |= c != ' ';
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || strchr("-_.~", c)) {
            encoded[n++] = (char)q[i++];
            continue;
        }
        // Reject truncated sequences, overlong forms, surrogates and values above U+10FFFF.
        int len = c < 128 ? 1 : c < 0xe0 ? 2 : c < 0xf0 ? 3 : 4;
        if ((c >= 128 && c < 0xc2) || c > 0xf4 || i + len > SEARCH_BYTES) return 0;
        if ((c == 0xe0 && q[i+1] < 0xa0) || (c == 0xed && q[i+1] >= 0xa0) ||
            (c == 0xf0 && q[i+1] < 0x90) || (c == 0xf4 && q[i+1] >= 0x90)) return 0;
        for (int j = 0; j < len; ++j) {
            unsigned b = q[i++];
            if (j && (b & 0xc0) != 0x80) return 0;
            encoded[n++] = '%';
            encoded[n++] = digits[b >> 4];
            encoded[n++] = digits[b & 15];
        }
    }
    encoded[n] = 0;
    return visible;
}

// Preserve the server's ranked hub order. Some PMS versions put shows in Directory.
static int search_page(value container, int offset, struct pv_page *page) {
    char seen[SEARCH_CAP][40];
    value hubs = field(container, "Hub"), hub, row;
    if (!hubs.p) {
        long long size;
        return !page_number(field(container, "size"), &size) && size == 0 ? PV_OK : PV_RESPONSE;
    }
    const char *cursor = NULL;
    int step;
    while ((step = next(hubs, &cursor, &hub)) > 0) {
        if (*hub.p != '{') return PV_RESPONSE;
        const char *keys[] = {"Metadata", "Directory"};
        for (int k = 0; k < 2; ++k) {
            value rows = field(hub, keys[k]);
            if (!rows.p) continue;
            const char *entries = NULL;
            int item_step;
            while ((item_step = next(rows, &entries, &row)) > 0) {
                char type[24];
                struct pv_item item;
                if (string_field(row, "type", type, sizeof type)) continue;
                if (strcmp(type, "movie") && strcmp(type, "show")) continue;
                if (read_item(row, !strcmp(type, "show") ? PV_SHOW : PV_MOVIE, &item)) continue;
                int i = 0;
                while (i < page->total && strcmp(seen[i], item.id)) ++i;
                if (i < page->total) continue;
                strcpy(seen[i], item.id);
                if (i >= offset && page->count < PV_PAGE_SIZE) page->items[page->count++] = item;
                if (++page->total == SEARCH_CAP) return PV_OK;
            }
            if (item_step < 0) return PV_RESPONSE;
        }
    }
    return step < 0 ? PV_RESPONSE : PV_OK;
}

int pv_search(const struct pv_config *cfg, const char *query, int offset, struct pv_page *out) {
    if (!out) return PV_RESPONSE;
    *out = (struct pv_page){0};
    if (!pv_usable_config(cfg)) return PV_CONFIG;
    char encoded[3 * SEARCH_BYTES + 1], url[640];
    if (offset < 0 || !search_encode(query, encoded)) return PV_RESPONSE;
    int n = snprintf(url, sizeof url, "%s/hubs/search?query=%s&limit=%d",
                     cfg->base, encoded, SEARCH_PER_HUB);
    if (n < 0 || (size_t)n >= sizeof url) return PV_CONFIG;
    document doc;
    int rc = get_document(url, cfg->headers, &doc);
    if (rc) return rc;
    struct pv_page page = {0};
    rc = search_page(doc.container, offset, &page);
    free(doc.body);
    if (!rc) *out = page;
    return rc;
}
