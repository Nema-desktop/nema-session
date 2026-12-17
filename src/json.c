/* json.c - small recursive-descent JSON reader */
#include "json.h"

#include <string.h>

typedef struct { const char *p, *end; int depth; GError **err; } P;

static NemaJson *fail(P *s, const char *msg)
{
    if (s->err && !*s->err)
        g_set_error(s->err, NEMA_ERROR, NEMA_ERROR_FAILED, "JSON: %s", msg);
    return NULL;
}

void nema_json_free(gpointer p)
{
    NemaJson *j = p;
    if (!j) return;
    g_free(j->str);
    if (j->items) g_ptr_array_unref(j->items);
    if (j->keys) g_ptr_array_unref(j->keys);
    g_free(j);
}

static void ws(P *s) { while (s->p < s->end && g_ascii_isspace(*s->p)) s->p++; }

static NemaJson *node(NemaJsonType t)
{
    NemaJson *j = g_new0(NemaJson, 1);
    j->type = t;
    return j;
}

static int hex4(const char *p)
{
    int v = 0;
    for (int i = 0; i < 4; i++) {
        if (!g_ascii_isxdigit(p[i])) return -1;
        v = v * 16 + g_ascii_xdigit_value(p[i]);
    }
    return v;
}

static char *parse_string(P *s)
{
    s->p++;                                   /* opening quote */
    GString *o = g_string_new(NULL);
    while (s->p < s->end && *s->p != '"') {
        char c = *s->p++;
        if (c != '\\') { g_string_append_c(o, c); continue; }
        if (s->p >= s->end) break;
        c = *s->p++;
        switch (c) {
        case 'n': g_string_append_c(o, '\n'); break;
        case 't': g_string_append_c(o, '\t'); break;
        case 'r': g_string_append_c(o, '\r'); break;
        case 'b': g_string_append_c(o, '\b'); break;
        case 'f': g_string_append_c(o, '\f'); break;
        case '"': case '\\': case '/': g_string_append_c(o, c); break;
        case 'u': {
            if (s->end - s->p < 4) goto bad;
            int cp = hex4(s->p);
            if (cp < 0) goto bad;
            s->p += 4;
            if (cp >= 0xD800 && cp < 0xDC00 && s->end - s->p >= 6 && s->p[0] == '\\' && s->p[1] == 'u') {
                int lo = hex4(s->p + 2);
                if (lo >= 0xDC00 && lo < 0xE000) {
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                    s->p += 6;
                }
            }
            if (cp >= 0xD800 && cp < 0xE000) cp = 0xFFFD;   /* lone surrogate */
            g_string_append_unichar(o, (gunichar)cp);
            break;
        }
        default: goto bad;
        }
    }
    if (s->p >= s->end) goto bad;
    s->p++;                                   /* closing quote */
    return g_string_free(o, FALSE);
bad:
    g_string_free(o, TRUE);
    return NULL;
}

static NemaJson *parse_value(P *s)
{
    ws(s);
    if (s->p >= s->end) return fail(s, "unexpected end");
    if (++s->depth > 64) return fail(s, "nesting too deep");
    NemaJson *r = NULL;
    char c = *s->p;

    if (c == '{') {
        s->p++;
        r = node(NJ_OBJ);
        r->items = g_ptr_array_new_with_free_func(nema_json_free);
        r->keys = g_ptr_array_new_with_free_func(g_free);
        ws(s);
        if (s->p < s->end && *s->p == '}') { s->p++; goto done; }
        for (;;) {
            ws(s);
            if (s->p >= s->end || *s->p != '"') { fail(s, "object key expected"); goto err; }
            char *k = parse_string(s);
            if (!k) { fail(s, "bad string"); goto err; }
            ws(s);
            if (s->p >= s->end || *s->p != ':') { g_free(k); fail(s, "':' expected"); goto err; }
            s->p++;
            NemaJson *v = parse_value(s);
            if (!v) { g_free(k); goto err; }
            g_ptr_array_add(r->keys, k);
            g_ptr_array_add(r->items, v);
            ws(s);
            if (s->p < s->end && *s->p == ',') { s->p++; continue; }
            if (s->p < s->end && *s->p == '}') { s->p++; break; }
            fail(s, "',' or '}' expected");
            goto err;
        }
    } else if (c == '[') {
        s->p++;
        r = node(NJ_ARR);
        r->items = g_ptr_array_new_with_free_func(nema_json_free);
        ws(s);
        if (s->p < s->end && *s->p == ']') { s->p++; goto done; }
        for (;;) {
            NemaJson *v = parse_value(s);
            if (!v) goto err;
            g_ptr_array_add(r->items, v);
            ws(s);
            if (s->p < s->end && *s->p == ',') { s->p++; continue; }
            if (s->p < s->end && *s->p == ']') { s->p++; break; }
            fail(s, "',' or ']' expected");
            goto err;
        }
    } else if (c == '"') {
        char *str = parse_string(s);
        if (!str) { fail(s, "bad string"); return NULL; }
        r = node(NJ_STR);
        r->str = str;
    } else if (s->end - s->p >= 4 && !strncmp(s->p, "true", 4)) {
        s->p += 4; r = node(NJ_BOOL); r->b = TRUE;
    } else if (s->end - s->p >= 5 && !strncmp(s->p, "false", 5)) {
        s->p += 5; r = node(NJ_BOOL);
    } else if (s->end - s->p >= 4 && !strncmp(s->p, "null", 4)) {
        s->p += 4; r = node(NJ_NULL);
    } else if (c == '-' || g_ascii_isdigit(c)) {
        char *end = NULL;
        double d = g_ascii_strtod(s->p, &end);
        if (end == s->p) { fail(s, "bad number"); return NULL; }
        s->p = end;
        r = node(NJ_NUM);
        r->num = d;
    } else {
        fail(s, "unexpected character");
        return NULL;
    }
done:
    s->depth--;
    return r;
err:
    nema_json_free(r);
    return NULL;
}

NemaJson *nema_json_parse(const char *text, GError **err)
{
    if (!text) { g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "JSON: no input"); return NULL; }
    P s = { text, text + strlen(text), 0, err };
    NemaJson *j = parse_value(&s);
    if (!j) return NULL;
    ws(&s);
    if (s.p != s.end) {
        nema_json_free(j);
        g_set_error(err, NEMA_ERROR, NEMA_ERROR_FAILED, "JSON: trailing data");
        return NULL;
    }
    return j;
}

const NemaJson *nema_json_get(const NemaJson *o, const char *key)
{
    if (!o || o->type != NJ_OBJ) return NULL;
    for (guint i = 0; i < o->keys->len; i++)
        if (!strcmp(g_ptr_array_index(o->keys, i), key)) return g_ptr_array_index(o->items, i);
    return NULL;
}

const char *nema_json_str(const NemaJson *j) { return j && j->type == NJ_STR ? j->str : NULL; }
double nema_json_num(const NemaJson *j, double fb) { return j && j->type == NJ_NUM ? j->num : fb; }
