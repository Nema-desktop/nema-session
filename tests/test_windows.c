#include "app-manager.h"
#include "json.h"
#include "schedule.h"

static NemaWindow *W(GPtrArray *a, guint i) { return g_ptr_array_index(a, i); }

static void test_json(void)
{
    GError *e = NULL;
    NemaJson *j = nema_json_parse("{\"a\": [1, 2.5, -3e2, true, false, null], \"s\": \"x\\n\\\"y\\\" \\u00e9\\ud83d\\ude00\", \"o\": {}}", &e);
    g_assert_no_error(e);
    g_assert_nonnull(j);
    const NemaJson *a = nema_json_get(j, "a");
    g_assert_cmpuint(a->items->len, ==, 6);
    g_assert_cmpfloat(nema_json_num(g_ptr_array_index(a->items, 2), 0), ==, -300);
    g_assert_cmpstr(nema_json_str(nema_json_get(j, "s")), ==, "x\n\"y\" \xc3\xa9\xf0\x9f\x98\x80");
    g_assert_null(nema_json_get(j, "missing"));
    nema_json_free(j);

    const char *bad[] = { "", "{", "[1,]", "{\"a\" 1}", "nul", "[1] x", "\"abc", "{\"a\":1,}", NULL };
    for (int i = 0; bad[i]; i++) {
        GError *be = NULL;
        g_assert_null(nema_json_parse(bad[i], &be));
        g_assert_nonnull(be);
        g_clear_error(&be);
    }
    /* deeply nested input must fail cleanly, not overflow the stack */
    GString *deep = g_string_new(NULL);
    for (int i = 0; i < 5000; i++) g_string_append_c(deep, '[');
    GError *de = NULL;
    g_assert_null(nema_json_parse(deep->str, &de));
    g_clear_error(&de);
    g_string_free(deep, TRUE);
}

static void test_x11(void)
{
    GPtrArray *w = nema_windows_parse_x11(
        "0x03c00003  0 4001   gedit.Gedit          host Untitled Document 1 - gedit\n"
        "0x04000004 -1 4002   conky.conky          host conky (host)\n"
        "\n");
    g_assert_cmpuint(w->len, ==, 2);
    g_assert_cmpstr(W(w, 0)->id, ==, "0x03c00003");
    g_assert_cmpstr(W(w, 0)->cls, ==, "gedit.Gedit");
    g_assert_cmpstr(W(w, 0)->title, ==, "Untitled Document 1 - gedit");
    g_assert_cmpint(W(w, 0)->pid, ==, 4001);
    char *ign[] = { "conky", NULL };
    g_assert_false(nema_window_ignored(W(w, 0), ign));
    g_assert_true(nema_window_ignored(W(w, 1), ign));
    char *ign2[] = { "GEDIT", NULL };
    g_assert_true(nema_window_ignored(W(w, 0), ign2));
    g_assert_false(nema_window_ignored(W(w, 0), NULL));
    g_ptr_array_unref(w);
}

static void test_sway(void)
{
    GError *e = NULL;
    GPtrArray *w = nema_windows_parse_sway(
        "{\"id\":1,\"type\":\"root\",\"nodes\":[{\"id\":2,\"type\":\"output\",\"nodes\":["
        "{\"id\":4,\"type\":\"workspace\",\"name\":\"1\",\"nodes\":["
        "{\"id\":5,\"type\":\"con\",\"name\":\"Doc - editor\",\"pid\":4001,\"app_id\":\"org.gnome.gedit\","
        "\"window_properties\":null,\"nodes\":[],\"floating_nodes\":[]}],"
        "\"floating_nodes\":[{\"id\":6,\"type\":\"floating_con\",\"name\":\"conky\",\"pid\":4002,"
        "\"app_id\":null,\"window_properties\":{\"class\":\"conky\"},\"nodes\":[]}]}]}]}", &e);
    g_assert_no_error(e);
    g_assert_cmpuint(w->len, ==, 2);                   /* workspace and output are not windows */
    g_assert_cmpstr(W(w, 0)->id, ==, "5");
    g_assert_cmpstr(W(w, 0)->cls, ==, "org.gnome.gedit");
    g_assert_cmpint(W(w, 0)->pid, ==, 4001);
    g_assert_cmpstr(W(w, 1)->cls, ==, "conky");        /* Xwayland: class from window_properties */
    g_ptr_array_unref(w);
    g_assert_null(nema_windows_parse_sway("not json", &e));
    g_clear_error(&e);
}

static void test_i3(void)
{
    GError *e = NULL;
    GPtrArray *w = nema_windows_parse_i3(
        "{\"id\":1,\"window\":null,\"nodes\":[{\"id\":2,\"window\":null,\"nodes\":["
        "{\"id\":3,\"window\":29360130,\"name\":\"xterm\",\"window_properties\":{\"class\":\"XTerm\"},"
        "\"nodes\":[],\"floating_nodes\":[]}],\"floating_nodes\":[]}]}", &e);
    g_assert_no_error(e);
    g_assert_cmpuint(w->len, ==, 1);
    g_assert_cmpstr(W(w, 0)->id, ==, "29360130");      /* X window id, used by [id=...] */
    g_assert_cmpstr(W(w, 0)->cls, ==, "XTerm");
    g_ptr_array_unref(w);
}

static void test_hypr_and_helper(void)
{
    GError *e = NULL;
    GPtrArray *w = nema_windows_parse_hypr(
        "[{\"address\":\"0x5581\",\"mapped\":true,\"class\":\"firefox\",\"title\":\"Mozilla Firefox\",\"pid\":4100},"
        "{\"address\":\"0x5582\",\"mapped\":false,\"class\":\"ghost\",\"pid\":1},"
        "{\"address\":\"0x5583\",\"class\":\"kitty\",\"title\":\"~\",\"pid\":4101}]", &e);
    g_assert_no_error(e);
    g_assert_cmpuint(w->len, ==, 2);                   /* unmapped window skipped */
    g_assert_cmpstr(W(w, 0)->id, ==, "0x5581");
    g_assert_cmpstr(W(w, 1)->cls, ==, "kitty");
    g_ptr_array_unref(w);

    w = nema_windows_parse_helper("w1\tfoo\tTitle A\t100\nw2\tbar\tTitle B\n\nbroken-line\n");
    g_assert_cmpuint(w->len, ==, 2);
    g_assert_cmpstr(W(w, 0)->title, ==, "Title A");
    g_assert_cmpint(W(w, 0)->pid, ==, 100);
    g_assert_cmpint(W(w, 1)->pid, ==, 0);
    g_ptr_array_unref(w);
}

static void test_duration(void)
{
    guint s = 0;
    g_assert_true(nema_parse_duration("90", &s));      g_assert_cmpuint(s, ==, 90);
    g_assert_true(nema_parse_duration("90s", &s));     g_assert_cmpuint(s, ==, 90);
    g_assert_true(nema_parse_duration("10m", &s));     g_assert_cmpuint(s, ==, 600);
    g_assert_true(nema_parse_duration("1h30m", &s));   g_assert_cmpuint(s, ==, 5400);
    g_assert_true(nema_parse_duration("2h15m30s", &s));g_assert_cmpuint(s, ==, 8130);
    const char *bad[] = { "", "m", "10x", "1h 5", "0", "1m5", "-5", "99999999", "745h", "1.5h", NULL };
    for (int i = 0; bad[i]; i++) g_assert_false(nema_parse_duration(bad[i], &s));
    g_assert_false(nema_parse_duration(NULL, &s));

    char *d = nema_format_duration(270);  g_assert_cmpstr(d, ==, "4m 30s"); g_free(d);
    d = nema_format_duration(3600);       g_assert_cmpstr(d, ==, "1h");     g_free(d);
    d = nema_format_duration(3725);       g_assert_cmpstr(d, ==, "1h 2m 5s"); g_free(d);
    d = nema_format_duration(5);          g_assert_cmpstr(d, ==, "5s");     g_free(d);
}

int main(int argc, char **argv)
{
    g_test_init(&argc, &argv, NULL);
    g_test_add_func("/json/parse", test_json);
    g_test_add_func("/windows/x11", test_x11);
    g_test_add_func("/windows/sway", test_sway);
    g_test_add_func("/windows/i3", test_i3);
    g_test_add_func("/windows/hypr-helper", test_hypr_and_helper);
    g_test_add_func("/util/duration", test_duration);
    return g_test_run();
}
