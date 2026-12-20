#define _GNU_SOURCE

#include "app_internal.h"

typedef struct {
    GtkLayoutManager parent;
    int width;
    int height;
} ChatPhotoLayout;

typedef struct {
    GtkLayoutManagerClass parent_class;
} ChatPhotoLayoutClass;

static void chat_photo_layout_measure(GtkLayoutManager *manager, GtkWidget *widget, GtkOrientation orientation,
                                      int for_size, int *minimum, int *natural, int *minimum_baseline,
                                      int *natural_baseline) {
    ChatPhotoLayout *self = (ChatPhotoLayout *)manager;
    (void)widget;
    (void)for_size;
    (void)minimum_baseline;
    (void)natural_baseline;
    if (orientation == GTK_ORIENTATION_HORIZONTAL) {
        *minimum = self->width;
        *natural = self->width;
        return;
    }
    *minimum = self->height;
    *natural = self->height;
}

static void chat_photo_layout_allocate(GtkLayoutManager *manager, GtkWidget *widget, int width, int height,
                                       int baseline) {
    GtkWidget *child = gtk_widget_get_first_child(widget);
    (void)manager;
    (void)baseline;
    if (child != NULL) {
        gtk_widget_allocate(child, width, height, -1, NULL);
    }
}

G_DEFINE_TYPE(ChatPhotoLayout, chat_photo_layout, GTK_TYPE_LAYOUT_MANAGER)

static void chat_photo_layout_class_init(ChatPhotoLayoutClass *klass) {
    GtkLayoutManagerClass *layout = GTK_LAYOUT_MANAGER_CLASS(klass);
    layout->measure = chat_photo_layout_measure;
    layout->allocate = chat_photo_layout_allocate;
}

static void chat_photo_layout_init(ChatPhotoLayout *self) {
    self->width = 1;
    self->height = 1;
}

static void on_picture_destroy(GtkWidget *widget, gpointer user) {
    Ui *ui = user;
    if (ui != NULL && ui->picture_window == widget) {
        ui->picture_window = NULL;
        ui->picture_view = NULL;
    }
}

static void present_picture_bytes(Ui *ui, int64_t id) {
    unsigned char *data = NULL;
    size_t n = 0;
    char err[80];
    GBytes *bytes;
    GdkTexture *tex;
    GError *load = NULL;
    if (ui == NULL || ui->client == NULL) {
        return;
    }
    if (messenger_read_blob(ui->client, id, &data, &n, err, sizeof err) != SIM_OK || data == NULL) {
        g_free(data);
        return;
    }
    bytes = g_bytes_new_take(data, n);
    tex = gdk_texture_new_from_bytes(bytes, &load);
    g_bytes_unref(bytes);
    g_clear_error(&load);
    if (tex == NULL) {
        return;
    }
    if (ui->picture_window == NULL) {
        ui->picture_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->picture_window), "Picture");
        gtk_window_set_default_size(GTK_WINDOW(ui->picture_window), 640, 480);
        if (ui->main_window != NULL) {
            gtk_window_set_transient_for(GTK_WINDOW(ui->picture_window), GTK_WINDOW(ui->main_window));
        }
        ui->picture_view = gtk_picture_new();
        gtk_picture_set_content_fit(GTK_PICTURE(ui->picture_view), GTK_CONTENT_FIT_CONTAIN);
        gtk_window_set_child(GTK_WINDOW(ui->picture_window), ui->picture_view);
        g_signal_connect(ui->picture_window, "destroy", G_CALLBACK(on_picture_destroy), ui);
    }
    gtk_picture_set_paintable(GTK_PICTURE(ui->picture_view), GDK_PAINTABLE(tex));
    g_object_unref(tex);
    gtk_widget_set_visible(ui->picture_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->picture_window));
}

static void present_picture(Ui *ui, const char *path) {
    if (ui == NULL || path == NULL || path[0] == '\0') {
        return;
    }
    if (ui->picture_window == NULL) {
        ui->picture_window = gtk_window_new();
        gtk_window_set_title(GTK_WINDOW(ui->picture_window), "Picture");
        gtk_window_set_default_size(GTK_WINDOW(ui->picture_window), 640, 480);
        if (ui->main_window != NULL) {
            gtk_window_set_transient_for(GTK_WINDOW(ui->picture_window), GTK_WINDOW(ui->main_window));
        }
        ui->picture_view = gtk_picture_new();
        gtk_picture_set_content_fit(GTK_PICTURE(ui->picture_view), GTK_CONTENT_FIT_CONTAIN);
        gtk_window_set_child(GTK_WINDOW(ui->picture_window), ui->picture_view);
        g_signal_connect(ui->picture_window, "destroy", G_CALLBACK(on_picture_destroy), ui);
    }
    gtk_picture_set_filename(GTK_PICTURE(ui->picture_view), path);
    gtk_widget_set_visible(ui->picture_window, TRUE);
    gtk_window_present(GTK_WINDOW(ui->picture_window));
}

static void on_photo_clicked(GtkGestureClick *gesture, int n_press, double x, double y, gpointer user) {
    GtkWidget *pic = gtk_event_controller_get_widget(GTK_EVENT_CONTROLLER(gesture));
    const char *path = pic != NULL ? g_object_get_data(G_OBJECT(pic), "path") : NULL;
    int64_t *blob = pic != NULL ? g_object_get_data(G_OBJECT(pic), "blob") : NULL;
    (void)n_press;
    (void)x;
    (void)y;
    if (blob != NULL) {
        present_picture_bytes(user, *blob);
        return;
    }
    present_picture(user, path);
}

static void style_photo(GtkWidget *pic) {
    static int loaded = 0;
    if (!loaded) {
        GtkCssProvider *css = gtk_css_provider_new();
        GdkDisplay *display = gdk_display_get_default();
        G_GNUC_BEGIN_IGNORE_DEPRECATIONS
        gtk_css_provider_load_from_data(css, "picture.chat-photo { border-radius: 12px; }", -1);
        G_GNUC_END_IGNORE_DEPRECATIONS
        if (display != NULL) {
            gtk_style_context_add_provider_for_display(display, GTK_STYLE_PROVIDER(css),
                                                       GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
            loaded = 1;
        }
        g_object_unref(css);
    }
    gtk_widget_add_css_class(pic, "chat-photo");
    gtk_widget_set_overflow(pic, GTK_OVERFLOW_HIDDEN);
}

static void photo_fit(GdkTexture *tex, int *width, int *height) {
    int tw = gdk_texture_get_width(tex);
    int th = gdk_texture_get_height(tex);
    if (tw < 1) {
        tw = 1;
    }
    if (th < 1) {
        th = 1;
    }
    if (tw > 280) {
        th = (int)(((long long)th * 280) / tw);
        tw = 280;
        if (th < 1) {
            th = 1;
        }
    }
    *width = tw;
    *height = th;
}

static GtkWidget *chat_photo_host(GtkWidget *pic, int width, int height) {
    ChatPhotoLayout *layout = g_object_new(chat_photo_layout_get_type(), NULL);
    GtkWidget *host = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    layout->width = width;
    layout->height = height;
    gtk_widget_set_layout_manager(host, GTK_LAYOUT_MANAGER(layout));
    gtk_widget_set_hexpand(host, FALSE);
    gtk_widget_set_vexpand(host, FALSE);
    gtk_box_append(GTK_BOX(host), pic);
    return host;
}

static int caption_chars(GtkWidget *widget, int px) {
    PangoFontMetrics *metrics = pango_context_get_metrics(gtk_widget_get_pango_context(widget), NULL, NULL);
    int cw = pango_font_metrics_get_approximate_char_width(metrics) / PANGO_SCALE;
    pango_font_metrics_unref(metrics);
    if (cw < 1) {
        cw = 1;
    }
    if (px < cw) {
        return 1;
    }
    return px / cw;
}

static GtkWidget *photo_label(GtkWidget *context, const char *text, int width) {
    GtkWidget *lab = gtk_label_new(text != NULL ? text : "");
    gtk_label_set_wrap(GTK_LABEL(lab), TRUE);
    gtk_label_set_wrap_mode(GTK_LABEL(lab), PANGO_WRAP_WORD_CHAR);
    gtk_label_set_xalign(GTK_LABEL(lab), 0);
    gtk_label_set_max_width_chars(GTK_LABEL(lab), caption_chars(context, width));
    gtk_widget_set_size_request(lab, width, -1);
    gtk_widget_set_hexpand(lab, FALSE);
    gtk_widget_set_halign(lab, GTK_ALIGN_START);
    return lab;
}

void append_photo_row(Ui *ui, GtkWidget *view, const store_message *msg, GdkTexture *tex, const char *when,
                             const char *status) {
    int width = 1;
    int height = 1;
    int out = sim_eq(msg->direction, "out");
    GtkWidget *col = gtk_box_new(GTK_ORIENTATION_VERTICAL, 4);
    GtkWidget *pic = gtk_picture_new_for_paintable(GDK_PAINTABLE(tex));
    GtkGesture *click = gtk_gesture_click_new();
    char meta[96];
    photo_fit(tex, &width, &height);
    gtk_picture_set_content_fit(GTK_PICTURE(pic), GTK_CONTENT_FIT_CONTAIN);
    gtk_widget_set_size_request(pic, width, height);
    gtk_widget_set_hexpand(pic, TRUE);
    gtk_widget_set_vexpand(pic, TRUE);
    style_photo(pic);
    g_object_set_data_full(G_OBJECT(pic), "path", g_strdup(msg->image), g_free);
    if (ui != NULL && ui->client != NULL && messenger_client_is_remote(ui->client)) {
        int64_t *id = g_new(int64_t, 1);
        *id = msg->id;
        g_object_set_data_full(G_OBJECT(pic), "blob", id, g_free);
    }
    gtk_gesture_single_set_button(GTK_GESTURE_SINGLE(click), 1);
    g_signal_connect(click, "released", G_CALLBACK(on_photo_clicked), ui);
    gtk_widget_add_controller(pic, GTK_EVENT_CONTROLLER(click));
    gtk_widget_set_hexpand(col, FALSE);
    gtk_widget_set_halign(col, out ? GTK_ALIGN_END : GTK_ALIGN_START);
    gtk_box_append(GTK_BOX(col), chat_photo_host(pic, width, height));
    if (msg->body[0] != '\0' && !sim_eq(msg->body, "Picture")) {
        GtkWidget *cap = photo_label(view, msg->body, width);
        gtk_label_set_selectable(GTK_LABEL(cap), TRUE);
        gtk_box_append(GTK_BOX(col), cap);
    }
    if (out) {
        sim_fmt(meta, sizeof meta, "%s  %s", when, status);
    } else {
        sim_copy(meta, sizeof meta, when);
    }
    gtk_box_append(GTK_BOX(col), photo_label(view, meta, width));
    gtk_box_append(GTK_BOX(view), col);
}

int app_realize_outgoing_photo_row(void) {
    store_message msg;
    GdkTexture *tex;
    GtkWidget *log;
    GtkWidget *window;
    GBytes *bytes;
    unsigned char pixels[64 * 64 * 4];

    gtk_init();
    memset(&msg, 0, sizeof msg);
    sim_copy(msg.direction, sizeof msg.direction, "out");
    sim_copy(msg.body, sizeof msg.body, "Picture");
    memset(pixels, 0x7f, sizeof pixels);
    bytes = g_bytes_new(pixels, sizeof pixels);
    tex = gdk_memory_texture_new(64, 64, GDK_MEMORY_R8G8B8A8, bytes, (gsize)64 * 4);
    g_bytes_unref(bytes);
    if (tex == NULL) {
        return 1;
    }
    log = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    append_photo_row(NULL, log, &msg, tex, "", "");
    g_object_unref(tex);
    window = gtk_window_new();
    gtk_window_set_child(GTK_WINDOW(window), log);
    gtk_widget_realize(window);
    gtk_window_destroy(GTK_WINDOW(window));
    return 0;
}

/* gtk_init leaves fontconfig and dbus caches; LeakSanitizer reports them. */
const char *__lsan_default_suppressions(void) {
    return "leak:libfontconfig\n"
           "leak:libdbus\n";
}
