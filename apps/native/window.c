// GTK owns all widgets. The Ruin loop consumes events on this same thread.
#include <gtk/gtk.h>
#include <inttypes.h>
#include <string.h>

static GtkWidget *window, *channels, *rows, *entry, *search, *heading, *status_line;
static unsigned event;
static char *app_title;

static void close_window(GtkWidget *widget, gpointer data) {
    (void)widget; (void)data;
    g_clear_pointer(&app_title, g_free);
    window = NULL;
}

static void action(GtkWidget *widget, gpointer id) {
    (void)widget;
    event = GPOINTER_TO_UINT(id);
}

static gboolean key(GtkWidget *widget, GdkEventKey *k, gpointer data) {
    (void)widget; (void)data;
    if (k->keyval == GDK_KEY_Escape) {
        gtk_entry_set_text(GTK_ENTRY(search), "");
        gtk_widget_grab_focus(entry);
    } else if (!(k->state & GDK_CONTROL_MASK)) return FALSE;
    else if (k->keyval == GDK_KEY_f) gtk_widget_grab_focus(search);
    else if (k->keyval == GDK_KEY_q) gtk_widget_destroy(window);
    else if (k->keyval >= GDK_KEY_1 && k->keyval <= GDK_KEY_3)
        event = 3 + k->keyval - GDK_KEY_1;
    else return FALSE;
    return TRUE;
}

static GtkWidget *pack(GtkWidget *parent, GtkWidget *child, const char *name, bool expand) {
    gtk_widget_set_name(child, name);
    gtk_box_pack_start(GTK_BOX(parent), child, expand, TRUE, 0);
    return child;
}

static GtkWidget *label(GtkWidget *parent, const char *text, const char *name) {
    GtkWidget *item = pack(parent, gtk_label_new(text), name, false);
    gtk_label_set_xalign(GTK_LABEL(item), 0);
    return item;
}

bool rj_native_open_window(const char *title) {
    if (window || !gtk_init_check(NULL, NULL)) return false;
    app_title = g_strdup(title);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), title);
    gtk_window_set_default_size(GTK_WINDOW(window), 920, 600);
    g_signal_connect(window, "destroy", G_CALLBACK(close_window), NULL);
    g_signal_connect(window, "key-press-event", G_CALLBACK(key), NULL);
    GtkCssProvider *style = gtk_css_provider_new();
    gtk_css_provider_load_from_data(style,
        "#desk {background:#15181e;color:#eef2fa;font:15px Sans;}"
        "#rail {background:#101216;padding:26px 18px;}"
        "#body {padding:24px;} #brand {color:#81dfc7;font:bold 25px Sans;}"
        "#caption,#status {color:#a5acbd;font-size:13px;} #caption {margin:20px 0 6px;}"
        "#heading {font:bold 23px Sans;} #row {background:#22262f;padding:14px;border-radius:9px;}"
        "#desk entry,#desk button {background:#242934;color:#eef2fa;border:1px solid #343946;"
        "border-radius:8px;box-shadow:none;text-shadow:none;padding:9px;}"
        "#desk entry:focus {border-color:#81dfc7;} #desk button:hover {background:#383e4b;}"
        "#desk #post {background:#81dfc7;color:#10241f;font-weight:bold;padding:10px 24px;}",
        -1, NULL);
    gtk_style_context_add_provider_for_screen(gtk_widget_get_screen(window),
        GTK_STYLE_PROVIDER(style), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(style);

    GtkWidget *desk = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 0);
    gtk_widget_set_name(desk, "desk");
    gtk_container_add(GTK_CONTAINER(window), desk);
    channels = pack(desk, gtk_box_new(GTK_ORIENTATION_VERTICAL, 8), "rail", false);
    gtk_widget_set_size_request(channels, 176, -1);
    label(channels, title, "brand");
    label(channels, "LOCAL CHANNELS", "caption");
    GtkWidget *body = pack(desk, gtk_box_new(GTK_ORIENTATION_VERTICAL, 14), "body", true);
    GtkWidget *bar = pack(body, gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12), "bar", false);
    heading = label(bar, "", "heading");
    gtk_widget_set_hexpand(heading, TRUE);
    search = pack(bar, gtk_search_entry_new(), "filter", false);
    gtk_entry_set_placeholder_text(GTK_ENTRY(search), "Search recent messages");
    gtk_entry_set_max_length(GTK_ENTRY(search), 128);
    g_signal_connect(search, "search-changed", G_CALLBACK(action), GUINT_TO_POINTER(2));
    GtkWidget *scroll = pack(body, gtk_scrolled_window_new(NULL, NULL), "scroll", true);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    rows = gtk_box_new(GTK_ORIENTATION_VERTICAL, 7);
    gtk_container_add(GTK_CONTAINER(scroll), rows);
    status_line = label(body, "", "status");
    GtkWidget *composer = pack(body, gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 10), "composer", false);
    entry = pack(composer, gtk_entry_new(), "input", true);
    gtk_entry_set_max_length(GTK_ENTRY(entry), 512);
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "Write a message…");
    g_signal_connect(entry, "activate", G_CALLBACK(action), GUINT_TO_POINTER(1));
    GtkWidget *post = pack(composer, gtk_button_new_with_label("Post"), "post", false);
    g_signal_connect(post, "clicked", G_CALLBACK(action), GUINT_TO_POINTER(1));
    gtk_widget_show_all(window);
    gtk_widget_grab_focus(entry);
    return true;
}

void rj_native_add_channel(const char *name, uint64_t id) {
    if (id > 2) return;
    GtkWidget *button = pack(channels, gtk_button_new_with_label(name), "room", false);
    g_signal_connect(button, "clicked", G_CALLBACK(action), GUINT_TO_POINTER((unsigned)id + 3));
    gtk_widget_show(button);
}

void rj_native_heading(const char *name, uint64_t count) {
    char *text = g_strdup_printf("%s    /    %s    /    %" PRIu64, app_title, name, count);
    gtk_window_set_title(GTK_WINDOW(window), text);
    gtk_label_set_text(GTK_LABEL(heading), name);
    g_free(text);
}

uint64_t rj_native_wait_event(void) {
    event = 0;
    while (window && !event) gtk_main_iteration_do(TRUE);
    if (window && event >= 3) gtk_widget_grab_focus(entry);
    return window ? event : 0;
}

uint64_t rj_native_input(bool filter, uint8_t *dst, uint64_t cap) {
    const char *s = gtk_entry_get_text(GTK_ENTRY(filter ? search : entry));
    size_t n = strlen(s);
    if (n > cap) return 0;
    memcpy(dst, s, n);
    return n;
}

void rj_native_reset_entry(void) {
    gtk_entry_set_text(GTK_ENTRY(entry), "");
    gtk_entry_set_text(GTK_ENTRY(search), "");
    gtk_widget_grab_focus(entry);
}

void rj_native_clear_rows(void) {
    GList *items = gtk_container_get_children(GTK_CONTAINER(rows));
    for (GList *p = items; p; p = p->next) gtk_widget_destroy(p->data);
    g_list_free(items);
}

bool rj_native_add_row(uint8_t *data, uint64_t cap, uint64_t n) {
    if (n > cap || n > 2048 || !g_utf8_validate((char *)data, (gssize)n, NULL)) return false;
    char text[2049];
    memcpy(text, data, (size_t)n);
    text[n] = 0;
    GtkWidget *item = label(rows, text, "row");
    gtk_label_set_line_wrap(GTK_LABEL(item), TRUE);
    gtk_label_set_line_wrap_mode(GTK_LABEL(item), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_max_width_chars(GTK_LABEL(item), 60);
    gtk_label_set_selectable(GTK_LABEL(item), TRUE);
    gtk_widget_show(item);
    return true;
}

void rj_native_status(const char *s) {
    gtk_label_set_text(GTK_LABEL(status_line), s);
}
