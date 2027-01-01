// The UI and the bus watch run on GTK's main context. Streaming stays in GStreamer.
#include <gtk/gtk.h>
#include <gst/gst.h>
#include <inttypes.h>

static GstElement *pipeline;
static GtkWidget *window, *track, *counter;
static guint watch, event;

static gboolean on_message(GstBus *bus, GstMessage *msg, gpointer data) {
    (void)bus; (void)data;
    if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS) event = 4;
    if (GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR) event = 5;
    return G_SOURCE_CONTINUE;
}

static void clicked(GtkWidget *widget, gpointer id) {
    (void)widget;
    event = GPOINTER_TO_UINT(id);
}

static void volume(GtkRange *scale, gpointer data) {
    (void)data;
    g_object_set(pipeline, "volume", gtk_range_get_value(scale), NULL);
}

static gboolean key(GtkWidget *w, GdkEventKey *k, gpointer data) {
    (void)w; (void)data;
    switch (k->keyval) {
        case GDK_KEY_space: event = 1; break;
        case GDK_KEY_Left: event = 2; break;
        case GDK_KEY_Right: event = 3; break;
        case GDK_KEY_Escape: gtk_widget_destroy(window); break;
        default: return FALSE;
    }
    return TRUE;
}

void rj_native_shutdown_player(void) {
    if (watch) g_source_remove(watch);
    watch = 0;
    if (pipeline) {
        gst_element_set_state(pipeline, GST_STATE_NULL);
        gst_object_unref(pipeline);
        pipeline = NULL;
    }
    if (window) gtk_widget_destroy(window);
}

bool rj_native_init_player(void) {
    if (pipeline || !gtk_init_check(NULL, NULL) || !gst_init_check(NULL, NULL, NULL)) return false;
    pipeline = gst_element_factory_make("playbin", NULL);
    if (!pipeline) return false;
    gst_util_set_object_arg(G_OBJECT(pipeline), "flags", "audio+soft-volume");
    if (g_strcmp0(g_getenv("RUIN_TEST_SILENT"), "1") == 0) {
        GstElement *sink = gst_element_factory_make("fakesink", NULL);
        if (!sink) {
            rj_native_shutdown_player();
            return false;
        }
        gst_object_ref_sink(sink);
        g_object_set(sink, "sync", TRUE, NULL);
        g_object_set(pipeline, "audio-sink", sink, NULL);
        gst_object_unref(sink);
    }
    GstBus *bus = gst_element_get_bus(pipeline);
    watch = gst_bus_add_watch(bus, on_message, NULL);
    gst_object_unref(bus);
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Tempo");
    gtk_window_set_default_size(GTK_WINDOW(window), 480, 260);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_widget_destroyed), &window);
    g_signal_connect(window, "key-press-event", G_CALLBACK(key), NULL);
    GtkWidget *stack = gtk_box_new(GTK_ORIENTATION_VERTICAL, 16);
    gtk_container_set_border_width(GTK_CONTAINER(stack), 26);
    gtk_container_add(GTK_CONTAINER(window), stack);
    counter = gtk_label_new("");
    gtk_box_pack_start(GTK_BOX(stack), counter, FALSE, FALSE, 0);
    track = gtk_label_new("");
    gtk_label_set_ellipsize(GTK_LABEL(track), PANGO_ELLIPSIZE_MIDDLE);
    gtk_box_pack_start(GTK_BOX(stack), track, TRUE, TRUE, 0);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_set_homogeneous(GTK_BOX(bar), TRUE);
    gtk_box_pack_start(GTK_BOX(stack), bar, FALSE, FALSE, 0);
    static const char *names[] = {"Previous", "Play / Pause", "Next"};
    static const guint ids[] = {2, 1, 3};
    for (unsigned i = 0; i < 3; ++i) {
        GtkWidget *button = gtk_button_new_with_label(names[i]);
        g_signal_connect(button, "clicked", G_CALLBACK(clicked), GUINT_TO_POINTER(ids[i]));
        gtk_box_pack_start(GTK_BOX(bar), button, TRUE, TRUE, 0);
    }
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, 0, 1, 0.01);
    gtk_widget_set_tooltip_text(scale, "Volume");
    gtk_scale_set_draw_value(GTK_SCALE(scale), FALSE);
    gtk_box_pack_start(GTK_BOX(stack), scale, FALSE, FALSE, 0);
    g_signal_connect(scale, "value-changed", G_CALLBACK(volume), NULL);
    gtk_range_set_value(GTK_RANGE(scale), 0.6);
    gtk_widget_show_all(window);
    return true;
}

bool rj_native_playback(bool playing) {
    return pipeline && gst_element_set_state(pipeline, playing ? GST_STATE_PLAYING : GST_STATE_PAUSED)
                       != GST_STATE_CHANGE_FAILURE;
}

bool rj_native_change_track(const char *path) {
    if (!pipeline || gst_element_set_state(pipeline, GST_STATE_NULL) == GST_STATE_CHANGE_FAILURE)
        return false;
    if (!g_file_test(path, G_FILE_TEST_IS_REGULAR)) return false;
    gchar *uri = gst_filename_to_uri(path, NULL);
    if (!uri) return false;
    g_object_set(pipeline, "uri", uri, NULL);
    g_free(uri);
    return rj_native_playback(true);
}

void rj_native_display(uint64_t index, uint64_t count, const char *path, const char *mode) {
    gchar *name = g_filename_display_basename(path);
    gchar *title = g_strdup_printf("Tempo / %s / %" PRIu64 " of %" PRIu64, mode, index, count);
    gchar *escaped = g_markup_printf_escaped("<span size='xx-large' weight='bold'>%s</span>", name);
    gtk_window_set_title(GTK_WINDOW(window), title);
    gtk_label_set_text(GTK_LABEL(counter), title);
    gtk_label_set_markup(GTK_LABEL(track), escaped);
    g_free(escaped);
    g_free(title);
    g_free(name);
}

uint64_t rj_native_player_event(void) {
    event = 0;
    while (window && !event) gtk_main_iteration_do(TRUE);
    return window ? event : 0;
}
