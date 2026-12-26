// Shared Netsix PC JSON reader. SPDX-License-Identifier: GPL-3.0-or-later
// Bounded, strict JSON traversal. Values are slices of the response, never copied wholesale.
typedef struct { const char *p, *end; } value;
typedef struct { char *body; value container; } document;
static const char *ws(const char *p, const char *end) { while (p < end && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; return p; }
static int hex(unsigned char c) { return c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : -1; }
static const char *string_end(const char *p, const char *end) {
    if (p == end || *p++ != '"') return NULL;
    while (p < end) {
        unsigned char c = (unsigned char)*p++;
        if (c == '"') return p;
        if (c < 32) return NULL;
        if (c == '\\') {
            if (p == end) return NULL;
            char e = *p++;
            if (e == 'u') { for (int i = 0; i < 4; ++i) if (p == end || hex((unsigned char)*p++) < 0) return NULL; }
            else if (!e || !strchr("\"\\/bfnrt", e)) return NULL;
        }
    }
    return NULL;
}
static const char *skip_value(const char *p, const char *end, int depth) {
    p = ws(p, end); if (p == end || depth > 32) return NULL;
    if (*p == '"') return string_end(p, end);
    if (*p == '{' || *p == '[') {
        char close = *p == '{' ? '}' : ']'; int object = *p++ == '{';
        p = ws(p, end); if (p < end && *p == close) return p + 1;
        for (;;) {
            if (object) { p = string_end(p, end); if (!p) return NULL; p = ws(p, end); if (p == end || *p++ != ':') return NULL; }
            p = skip_value(p, end, depth + 1); if (!p) return NULL;
            p = ws(p, end); if (p == end) return NULL;
            if (*p == close) return p + 1;
            if (*p++ != ',') return NULL;
            p = ws(p, end);
        }
    }
    const char *q = p;
    while (q < end && *q != ',' && *q != ']' && *q != '}' && *q != ' ' && *q != '\n' && *q != '\r' && *q != '\t') ++q;
    size_t n = (size_t)(q - p);
    if ((n == 4 && (!memcmp(p, "true", 4) || !memcmp(p, "null", 4))) || (n == 5 && !memcmp(p, "false", 5))) return q;
    const char *r = p;
    if (r < q && *r == '-') ++r;
    if (r == q || *r < '0' || *r > '9') return NULL;
    if (*r == '0') ++r; else while (r < q && *r >= '0' && *r <= '9') ++r;
    if (r < q && *r == '.') { ++r; if (r == q || *r < '0' || *r > '9') return NULL; while (r < q && *r >= '0' && *r <= '9') ++r; }
    if (r < q && (*r == 'e' || *r == 'E')) { ++r; if (r < q && (*r == '+' || *r == '-')) ++r; if (r == q || *r < '0' || *r > '9') return NULL; while (r < q && *r >= '0' && *r <= '9') ++r; }
    return r == q ? q : NULL;
}
static unsigned u4(const char *p) { unsigned u = 0; for (int i = 0; i < 4; ++i) u = u * 16 + (unsigned)hex((unsigned char)p[i]); return u; }
static int text(value v, char *out, size_t cap) {
    if (!cap) return -1; out[0] = 0;
    if (!v.p || v.p == v.end || *v.p != '"') return -1;
    size_t n = 0; int truncated = 0; const char *p = v.p + 1;
    while (p < v.end - 1) {
        unsigned c = (unsigned char)*p++; char utf[4]; size_t k = 1;
        if (c == '\\') {
            char e = *p++;
            if (e == 'u') {
                c = u4(p); p += 4;
                if (c >= 0xD800 && c <= 0xDBFF && (size_t)(v.end - 1 - p) >= 6 && p[0] == '\\' && p[1] == 'u') {
                    unsigned lo = u4(p + 2);
                    if (lo >= 0xDC00 && lo <= 0xDFFF) { c = 0x10000 + ((c - 0xD800) << 10) + lo - 0xDC00; p += 6; }
                    else c = '?';
                } else if (c >= 0xD800 && c <= 0xDFFF) c = '?';
            } else c = (e == 'b' || e == 'f' || e == 'n' || e == 'r' || e == 't') ? ' ' : (unsigned char)e;
        } else if (c >= 0x80) {
            // Keep only complete, canonical UTF-8 sequences in display names.
            if (c < 0xC2 || c > 0xF4) return -1;
            k = c < 0xE0 ? 2 : c < 0xF0 ? 3 : 4; utf[0] = (char)c;
            if ((size_t)(v.end - 1 - p) < k - 1) return -1;
            unsigned char first = (unsigned char)*p;
            if ((c == 0xE0 && first < 0xA0) || (c == 0xED && first >= 0xA0) ||
                (c == 0xF0 && first < 0x90) || (c == 0xF4 && first >= 0x90)) return -1;
            for (size_t i = 1; i < k; ++i) {
                unsigned char t = (unsigned char)*p++;
                if ((t & 0xC0) != 0x80) return -1;
                utf[i] = (char)t;
            }
            if (n + k < cap && !truncated) { memcpy(out + n, utf, k); n += k; } else truncated = 1;
            continue;
        }
        if (c < 0x80) { utf[0] = c >= 32 ? (char)c : ' '; k = 1; }
        else if (c < 0x800) { utf[0] = (char)(0xC0 | c >> 6); utf[1] = (char)(0x80 | (c & 63)); k = 2; }
        else if (c < 0x10000) { utf[0] = (char)(0xE0 | c >> 12); utf[1] = (char)(0x80 | ((c >> 6) & 63)); utf[2] = (char)(0x80 | (c & 63)); k = 3; }
        else { utf[0] = (char)(0xF0 | c >> 18); utf[1] = (char)(0x80 | ((c >> 12) & 63)); utf[2] = (char)(0x80 | ((c >> 6) & 63)); utf[3] = (char)(0x80 | (c & 63)); k = 4; }
        if (n + k < cap && !truncated) { memcpy(out + n, utf, k); n += k; } else truncated = 1;
    }
    out[n] = 0; return truncated ? 1 : 0;
}
static value field(value object, const char *name) {
    value none = {0};
    if (!object.p || *object.p != '{') return none;
    const char *p = ws(object.p + 1, object.end);
    while (p < object.end && *p != '}') {
        const char *e = string_end(p, object.end); if (!e) return none;
        char key[64]; value k = {p, e}; int match = text(k, key, sizeof key) == 0 && !strcmp(key, name);
        p = ws(e, object.end); if (p == object.end || *p++ != ':') return none;
        p = ws(p, object.end); e = skip_value(p, object.end, 0); if (!e) return none;
        if (match) { value r = {p, e}; return r; }
        p = ws(e, object.end); if (p < object.end && *p == ',') p = ws(p + 1, object.end);
    }
    return none;
}
static int number(value v, long long *n) {
    if (!v.p || v.end <= v.p || v.end - v.p >= 32) return -1;
    char b[32]; memcpy(b, v.p, (size_t)(v.end - v.p)); b[v.end - v.p] = 0;
    for (char *p = b; *p; ++p) if (*p < '0' || *p > '9') return -1;
    errno = 0; char *e; long long k = strtoll(b, &e, 10);
    if (errno || *e) return -1; *n = k; return 0;
}
static int string_field(value obj, const char *key, char *out, size_t n) { return text(field(obj, key), out, n); }
// On first call cursor must be NULL. 1 item, 0 end, -1 wrong shape.
static int next(value array, const char **cursor, value *out) {
    if (!array.p || *array.p != '[') return -1;
    const char *p = *cursor ? *cursor : array.p + 1;
    p = ws(p, array.end); if (p < array.end && *p == ',') p = ws(p + 1, array.end);
    if (p == array.end || *p == ']') return 0;
    const char *e = skip_value(p, array.end, 0); if (!e) return -1;
    out->p = p; out->end = e; *cursor = e; return 1;
}


