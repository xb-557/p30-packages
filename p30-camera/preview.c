// SPDX-License-Identifier: GPL-2.0-only
#include <gtk/gtk.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <glib/gstdio.h>
#include <unistd.h>

static GtkWidget *view, *status;
static GstElement *pipeline;
static GstAppSink *sink;
static GstSample *sample;
static gboolean front, fresh;
static gint64 since;
static unsigned frames;

static void stop(void)
{
    g_clear_pointer(&sample, gst_sample_unref);
    fresh = FALSE;
    if (pipeline)
        gst_element_set_state(pipeline, GST_STATE_NULL);
    gst_clear_object(&sink);
    gst_clear_object(&pipeline);
}

static void start(void)
{
    stop();
    gtk_widget_queue_draw(view);
    const char *node = front ? "200e0000_camera_3d" : "200d0000_camera_36";
    g_autofree char *desc = g_strdup_printf(
        "pipewiresrc target-object=libcamera_input._base_soc_i2c_%s ! "
        "video/x-raw,format=BGRx,width=960,height=540 ! "
        "appsink name=preview max-buffers=1 drop=true sync=false enable-last-sample=false", node);
    GError *error = NULL;
    pipeline = gst_parse_launch(desc, &error);
    if (error) {
        gtk_label_set_text(GTK_LABEL(status), error->message);
        g_error_free(error);
        stop();
        return;
    }
    sink = GST_APP_SINK(gst_bin_get_by_name(GST_BIN(pipeline), "preview"));
    gtk_label_set_text(GTK_LABEL(status), front ? "前置" : "后置");
    gst_element_set_state(pipeline, GST_STATE_PLAYING);
    since = g_get_monotonic_time();
    frames = 0;
}

static void change_camera(GtkButton *button, gpointer data)
{
    front = !front;
    start();
}

static gboolean tick(GtkWidget *widget, GdkFrameClock *clock, gpointer data)
{
    if (!sink)
        return G_SOURCE_CONTINUE;
    GstBus *bus = gst_element_get_bus(pipeline);
    GstMessage *msg;
    while ((msg = gst_bus_pop(bus))) {
        gboolean failed = GST_MESSAGE_TYPE(msg) == GST_MESSAGE_ERROR ||
                          GST_MESSAGE_TYPE(msg) == GST_MESSAGE_EOS;
        gst_message_unref(msg);
        if (failed) {
            gtk_label_set_text(GTK_LABEL(status), "相机不可用，请切换重试");
            stop();
            gtk_widget_queue_draw(widget);
            break;
        }
    }
    gst_object_unref(bus);
    if (!sink)
        return G_SOURCE_CONTINUE;
    GstSample *next = gst_app_sink_try_pull_sample(sink, 0);
    if (next) {
        g_clear_pointer(&sample, gst_sample_unref);
        sample = next;
        fresh = TRUE;
        gtk_widget_queue_draw(widget);
    }
    return G_SOURCE_CONTINUE;
}

// Map only while drawing. Never queue a second frame behind the compositor.
static gboolean draw(GtkWidget *widget, cairo_t *cr, gpointer data)
{
    cairo_set_source_rgb(cr, 0, 0, 0);
    cairo_paint(cr);
    if (!sample)
        return TRUE;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (!gst_video_info_from_caps(&info, gst_sample_get_caps(sample)) ||
        !gst_video_frame_map(&frame, &info, gst_sample_get_buffer(sample), GST_MAP_READ))
        return TRUE;
    cairo_surface_t *surface = cairo_image_surface_create_for_data(
        GST_VIDEO_FRAME_PLANE_DATA(&frame, 0), CAIRO_FORMAT_RGB24,
        info.width, info.height, GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0));
    double w = gtk_widget_get_allocated_width(widget);
    double h = gtk_widget_get_allocated_height(widget);
    double scale = MIN(w / info.width, h / info.height);
    cairo_save(cr);
    cairo_translate(cr, (w - info.width * scale) / 2, (h - info.height * scale) / 2);
    cairo_scale(cr, scale, scale);
    cairo_set_source_surface(cr, surface, 0, 0);
    cairo_pattern_set_filter(cairo_get_source(cr), CAIRO_FILTER_NEAREST);
    cairo_paint(cr);
    cairo_restore(cr);
    cairo_surface_destroy(surface);
    gst_video_frame_unmap(&frame);
    if (fresh) {
        fresh = FALSE;
        frames++;
        gint64 now = g_get_monotonic_time();
        if (now - since >= 2000000) {
            g_autofree char *label = g_strdup_printf("%s  %.1f fps",
                front ? "前置" : "后置", frames * 1e6 / (now - since));
            gtk_label_set_text(GTK_LABEL(status), label);
            g_debug("%s", label);
            since = now;
            frames = 0;
        }
    }
    return TRUE;
}

static void save_photo(GtkButton *button, gpointer data)
{
    if (!sample)
        return;
    GstCaps *rgb = gst_caps_from_string("video/x-raw,format=RGB");
    GstSample *photo = gst_video_convert_sample(sample, rgb, GST_SECOND, NULL);
    gst_caps_unref(rgb);
    gboolean ok = FALSE;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (photo && gst_video_info_from_caps(&info, gst_sample_get_caps(photo)) &&
        gst_video_frame_map(&frame, &info, gst_sample_get_buffer(photo), GST_MAP_READ)) {
        GdkPixbuf *pix = gdk_pixbuf_new_from_data(GST_VIDEO_FRAME_PLANE_DATA(&frame, 0),
            GDK_COLORSPACE_RGB, FALSE, 8, info.width, info.height,
            GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0), NULL, NULL);
        const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_PICTURES);
        if (!dir)
            dir = g_get_home_dir();
        g_autofree char *path = g_build_filename(dir, "P30-XXXXXX", NULL);
        if (g_mkdir_with_parents(dir, 0700) == 0) {
            int fd = g_mkstemp(path);
            if (fd >= 0) {
                close(fd);
                g_autofree char *target = g_strconcat(path, ".jpg", NULL);
                ok = gdk_pixbuf_save(pix, path, "jpeg", NULL, "quality", "95", NULL)
                    && link(path, target) == 0;
                g_unlink(path);
            }
        }
        g_object_unref(pix);
        gst_video_frame_unmap(&frame);
    }
    g_clear_pointer(&photo, gst_sample_unref);
    gtk_label_set_text(GTK_LABEL(status), ok ? "照片已保存" : "保存失败");
    since = g_get_monotonic_time();
    frames = 0;
}

int main(int argc, char **argv)
{
    gtk_init(&argc, &argv);
    gst_init(&argc, &argv);
    front = argc > 1 && g_str_equal(argv[1], "--front");
    GtkWidget *window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "P30 流畅相机");
    gtk_window_set_default_size(GTK_WINDOW(window), 800, 500);
    gtk_window_maximize(GTK_WINDOW(window));
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(window), box);
    view = gtk_drawing_area_new();
    gtk_box_pack_start(GTK_BOX(box), view, TRUE, TRUE, 0);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 6);
    GtkWidget *toggle = gtk_button_new_with_label("切换前后摄");
    GtkWidget *save = gtk_button_new_with_label("拍照");
    status = gtk_label_new("");
    gtk_box_set_homogeneous(GTK_BOX(bar), TRUE);
    gtk_container_add(GTK_CONTAINER(bar), toggle);
    gtk_container_add(GTK_CONTAINER(bar), status);
    gtk_container_add(GTK_CONTAINER(bar), save);
    g_signal_connect(toggle, "clicked", G_CALLBACK(change_camera), NULL);
    g_signal_connect(save, "clicked", G_CALLBACK(save_photo), NULL);
    g_signal_connect(view, "draw", G_CALLBACK(draw), NULL);
    gtk_widget_add_tick_callback(view, tick, NULL, NULL);
    g_signal_connect(window, "destroy", G_CALLBACK(gtk_main_quit), NULL);
    gtk_widget_show_all(window);
    start();
    gtk_main();
    stop();
    return 0;
}
