// SPDX-License-Identifier: GPL-2.0-only
#include <gtk/gtk.h>
#include <gst/app/gstappsink.h>
#include <gst/video/video.h>
#include <glib/gstdio.h>
#include <unistd.h>
#include <math.h>
#include <signal.h>
#include <string.h>

static GtkWidget *view, *status;
static GstElement *pipeline;
static GstAppSink *sink;
static GstSample *sample;
static gboolean front, fresh, saving;
static gint64 since;
static unsigned frames;

static GtkWidget *record_button, *microphone, *switch_button, *light, *warmth, *protect, *shadows;
static GSubprocess *encoder;
static gboolean writing, finishing, failed, closing;
static char *filename;
static gint64 record_start;
static guint watchdog;
static unsigned written;

static void message(const char *text)
{
    gtk_label_set_text(GTK_LABEL(status), text);
    since = g_get_monotonic_time();
    frames = 0;
}

// libcamera still owns sensor exposure and automatic white balance.
// Apply display gain and red/blue trim to a private copy, never a camera buffer.
static GstSample *adjust(GstSample *src)
{
    double ev = gtk_range_get_value(GTK_RANGE(light));
    double tint = gtk_range_get_value(GTK_RANGE(warmth));
    gboolean lift = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(shadows));
    if (ev == 0 && tint == 0 && !lift)
        return src;
    GstVideoInfo info;
    GstCaps *caps = gst_sample_get_caps(src);
    if (!gst_video_info_from_caps(&info, caps))
        return src;
    GstBuffer *copy = gst_buffer_copy_deep(gst_sample_get_buffer(src));
    GstVideoFrame frame;
    if (!copy || !gst_video_frame_map(&frame, &info, copy, GST_MAP_READWRITE)) {
        gst_clear_buffer(&copy);
        return src;
    }
    guint8 lut[3][256];
    double gain = exp2(ev);
    gboolean soft = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(protect));
    for (int c = 0; c < 3; c++) {
        double multiplier = gain * (1 + (c - 1) * tint / 100.);
        for (int i = 0; i < 256; i++) {
            double value = i * multiplier;
            // Preserve the black and white endpoints while lifting shadows.
            if (soft && multiplier > 1.)
                value /= 1. + (multiplier - 1.) * i / 255.;
            lut[c][i] = MIN(255., value + .5);
        }
    }
    // Apply a shared RGB gain to preserve hue. Leave the noise floor and
    // highlights alone, with smooth transitions at both ends.
    unsigned lift_gain[256];
    if (lift) {
        for (int i = 0; i < 256; i++) {
            double t = CLAMP((i - 8.) / 24., 0., 1.);
            double u = CLAMP((160. - i) / 128., 0., 1.);
            lift_gain[i] = 256 + (unsigned)(192 * t*t*(3-2*t) * u*u*(3-2*u));
        }
    }
    for (int y = 0; y < info.height; y++) {
        guint8 *p = (guint8 *)GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)
                    + y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0);
        for (int x = 0; x < info.width; x++, p += 4) {
            p[0] = lut[0][p[0]];
            p[1] = lut[1][p[1]];
            p[2] = lut[2][p[2]];
            if (lift) {
                unsigned g = lift_gain[MAX(MAX(p[0], p[1]), p[2])];
                for (int c = 0; c < 3; c++)
                    p[c] = (p[c] * g + 128) >> 8;
            }
        }
    }
    gst_video_frame_unmap(&frame);
    GstSample *result = gst_sample_new(copy, caps, gst_sample_get_segment(src), NULL);
    gst_buffer_unref(copy);
    gst_sample_unref(src);
    return result;
}

static void reset_color(GtkButton *button, gpointer data)
{
    gtk_range_set_value(GTK_RANGE(light), 0);
    gtk_range_set_value(GTK_RANGE(warmth), 0);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(protect), FALSE);
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(shadows), FALSE);
}

static gboolean abort_hung_encoder(gpointer data)
{
    watchdog = 0;
    failed = TRUE;
    g_subprocess_force_exit(encoder);
    return G_SOURCE_REMOVE;
}

static void completed(GObject *obj, GAsyncResult *res, gpointer data)
{
    gboolean ok = g_subprocess_wait_check_finish(G_SUBPROCESS(obj), res, NULL);
    if (watchdog) {
        g_source_remove(watchdog);
        watchdog = 0;
    }
    g_autofree char *target = g_strconcat(filename, ".mp4", NULL);
    if (ok && written && !failed && link(filename, target) == 0) {
        g_autofree char *name = g_path_get_basename(target);
        message(name);
    } else {
        message("录像失败，请检查收音、硬编码和存储");
    }
    g_unlink(filename);
    g_clear_pointer(&filename, g_free);
    g_clear_object(&encoder);
    finishing = FALSE;
    gtk_button_set_label(GTK_BUTTON(record_button), "录像");
    gtk_widget_set_sensitive(record_button, TRUE);
    gtk_widget_set_sensitive(switch_button, TRUE);
    gtk_widget_set_sensitive(microphone, TRUE);
    if (closing && !saving)
        gtk_main_quit();
}

static void close_input(void)
{
    GOutputStream *pipe = g_subprocess_get_stdin_pipe(encoder);
    g_output_stream_close(pipe, NULL, NULL);
    g_subprocess_wait_check_async(encoder, NULL, completed, NULL);
}

static void finish_record(void)
{
    if (!encoder || finishing)
        return;
    finishing = TRUE;
    gtk_widget_set_sensitive(record_button, FALSE);
    message("正在保存…");
    watchdog = g_timeout_add_seconds(12, abort_hung_encoder, NULL);
    if (!writing)
        close_input();
}

static void sent(GObject *obj, GAsyncResult *res, gpointer data)
{
    gboolean ok = g_output_stream_write_all_finish(G_OUTPUT_STREAM(obj), res, NULL, NULL);
    g_free(data);
    writing = FALSE;
    if (ok)
        written++;
    else
        failed = TRUE;
    if (finishing)
        close_input();
    else if (!ok)
        finish_record();
}

// At most one in-flight write. Slow storage cannot queue camera frames.
static void record_frame(GstSample *src)
{
    if (!encoder || writing || finishing)
        return;
    GstVideoInfo info;
    GstVideoFrame frame;
    if (!gst_video_info_from_caps(&info, gst_sample_get_caps(src)) ||
        info.width != 960 || info.height != 540 ||
        !gst_video_frame_map(&frame, &info, gst_sample_get_buffer(src), GST_MAP_READ))
        return;
    guint8 *buf = g_malloc(960 * 540 * 4);
    for (int y = 0; y < 540; y++)
        memcpy(buf + y * 3840, (guint8 *)GST_VIDEO_FRAME_PLANE_DATA(&frame, 0)
               + y * GST_VIDEO_FRAME_PLANE_STRIDE(&frame, 0), 3840);
    gst_video_frame_unmap(&frame);
    writing = TRUE;
    g_output_stream_write_all_async(g_subprocess_get_stdin_pipe(encoder), buf,
        960 * 540 * 4, G_PRIORITY_DEFAULT, NULL, sent, buf);
    unsigned sec = (g_get_monotonic_time() - record_start) / G_USEC_PER_SEC;
    g_autofree char *label = g_strdup_printf("停止 %02u:%02u", sec / 60, sec % 60);
    gtk_button_set_label(GTK_BUTTON(record_button), label);
}

static void record_click(GtkButton *button, gpointer data)
{
    if (encoder) {
        finish_record();
        return;
    }
    if (!sample) {
        message("请等待相机画面");
        return;
    }
    const char *dir = g_get_user_special_dir(G_USER_DIRECTORY_VIDEOS);
    if (!dir)
        dir = g_get_home_dir();
    filename = g_build_filename(dir, "P30-XXXXXX", NULL);
    int fd = g_mkdir_with_parents(dir, 0700) == 0 ? g_mkstemp(filename) : -1;
    if (fd < 0) {
        g_clear_pointer(&filename, g_free);
        message("无法创建视频文件");
        return;
    }
    close(fd);
    const gboolean audio = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(microphone));
    const char *video_in[] = {
        "/usr/bin/ffmpeg", "-nostdin", "-loglevel", "error", "-y",
        "-vaapi_device", "/dev/dri/renderD128", "-f", "rawvideo",
        "-pixel_format", "bgr0", "-video_size", "960x540", "-framerate", "30",
        "-use_wallclock_as_timestamps", "1", "-i", "pipe:0"
    };
    // Pulse timestamps and the video capture clock both use wall time.
    // Limit the live audio stream to the video input so closing stdin finalizes MP4.
    const char *audio_in[] = {
        "-f", "pulse", "-sample_rate", "48000",
        "-channels", "1", "-fragment_size", "1920", "-i", "default",
        "-map", "0:v:0", "-map", "1:a:0", "-c:a", "aac", "-b:a", "96k",
        "-af", "aresample=async=1000:first_pts=0", "-shortest"
    };
    const char *out[] = {
        "-vf", "format=nv12,hwupload", "-fps_mode", "vfr",
        "-c:v", "h264_vaapi", "-profile:v", "constrained_baseline",
        "-b:v", "3M", "-bf", "0", "-movflags", "+faststart", "-f", "mp4",
        filename, NULL
    };
    const char *args[G_N_ELEMENTS(video_in) + G_N_ELEMENTS(audio_in) + G_N_ELEMENTS(out)];
    memcpy(args, video_in, sizeof(video_in));
    size_t n = G_N_ELEMENTS(video_in);
    if (audio) {
        memcpy(args + n, audio_in, sizeof(audio_in));
        n += G_N_ELEMENTS(audio_in);
    }
    memcpy(args + n, out, sizeof(out));
    encoder = g_subprocess_newv(args, G_SUBPROCESS_FLAGS_STDIN_PIPE, NULL);
    if (!encoder) {
        g_unlink(filename);
        g_clear_pointer(&filename, g_free);
        message("无法启动 FFmpeg");
        return;
    }
    written = 0;
    failed = FALSE;
    record_start = g_get_monotonic_time();
    gtk_widget_set_sensitive(switch_button, FALSE);
    gtk_widget_set_sensitive(microphone, FALSE);
    record_frame(sample);
}

static gboolean request_close(GtkWidget *window, GdkEvent *event, gpointer data)
{
    if (!encoder && !saving)
        return FALSE;
    closing = TRUE;
    gtk_widget_set_sensitive(window, FALSE);
    finish_record();
    return TRUE;
}

static GtkWidget *slider(GtkWidget *row, const char *title, double limit, double step)
{
    gtk_box_pack_start(GTK_BOX(row), gtk_label_new(title), FALSE, FALSE, 4);
    GtkWidget *scale = gtk_scale_new_with_range(GTK_ORIENTATION_HORIZONTAL, -limit, limit, step);
    gtk_range_set_value(GTK_RANGE(scale), 0);
    gtk_scale_set_value_pos(GTK_SCALE(scale), GTK_POS_RIGHT);
    gtk_box_pack_start(GTK_BOX(row), scale, TRUE, TRUE, 4);
    return scale;
}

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
            finish_record();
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
        sample = adjust(next);
        record_frame(sample);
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

static void write_photo(GTask *task, gpointer source, gpointer data, GCancellable *cancel)
{
    GstSample *snapshot = data;
    GstCaps *rgb = gst_caps_from_string("video/x-raw,format=RGB");
    GstSample *photo = gst_video_convert_sample(snapshot, rgb, GST_SECOND, NULL);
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
    g_task_return_boolean(task, ok);
}

static void photo_done(GObject *button, GAsyncResult *result, gpointer data)
{
    gboolean ok = g_task_propagate_boolean(G_TASK(result), NULL);
    saving = FALSE;
    gtk_widget_set_sensitive(GTK_WIDGET(button), TRUE);
    if (!closing)
        message(ok ? "照片已保存" : "保存失败");
    else if (!encoder)
        gtk_main_quit();
}

static void save_photo(GtkButton *button, gpointer data)
{
    if (!sample || saving || closing)
        return;
    // Copy before returning to PipeWire. The worker must not pin a camera
    // buffer during conversion, JPEG compression or filesystem operations.
    GstBuffer *copy = gst_buffer_copy_deep(gst_sample_get_buffer(sample));
    if (!copy) {
        message("无法复制照片");
        return;
    }
    GstSample *snapshot = gst_sample_new(copy, gst_sample_get_caps(sample),
                                         gst_sample_get_segment(sample), NULL);
    gst_buffer_unref(copy);
    saving = TRUE;
    gtk_widget_set_sensitive(GTK_WIDGET(button), FALSE);
    message("正在保存照片…");
    GTask *task = g_task_new(button, NULL, photo_done, NULL);
    g_task_set_task_data(task, snapshot, (GDestroyNotify)gst_sample_unref);
    g_task_run_in_thread(task, write_photo);
    g_object_unref(task);
}

int main(int argc, char **argv)
{
    signal(SIGPIPE, SIG_IGN);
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
    GtkWidget *colors = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 4);
    gtk_box_pack_start(GTK_BOX(box), colors, FALSE, FALSE, 2);
    light = slider(colors, "亮度", 1.5, 0.1);
    warmth = slider(colors, "冷暖", 30, 1);
    protect = gtk_check_button_new_with_label("保高光");
    gtk_widget_set_tooltip_text(protect, "提亮时保留亮部层次，适用于预览、拍照与录像");
    gtk_box_pack_start(GTK_BOX(colors), protect, FALSE, FALSE, 2);
    shadows = gtk_check_button_new_with_label("提暗部");
    gtk_widget_set_tooltip_text(shadows, "仅提亮暗部，保留黑位和高光。预览、拍照和录像均生效");
    gtk_box_pack_start(GTK_BOX(colors), shadows, FALSE, FALSE, 2);
    GtkWidget *reset = gtk_button_new_with_label("还原");
    gtk_container_add(GTK_CONTAINER(colors), reset);
    g_signal_connect(reset, "clicked", G_CALLBACK(reset_color), NULL);
    GtkWidget *bar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 8);
    gtk_box_pack_start(GTK_BOX(box), bar, FALSE, FALSE, 6);
    GtkWidget *toggle = gtk_button_new_with_label("切换前后摄");
    switch_button = toggle;
    record_button = gtk_button_new_with_label("录像");
    gtk_widget_set_tooltip_text(record_button, "960×540 H.264 MP4");
    microphone = gtk_check_button_new_with_label("收音");
    gtk_widget_set_tooltip_text(microphone, "使用系统默认输入设备，录制单声道 AAC");
    gtk_box_pack_end(GTK_BOX(colors), microphone, FALSE, FALSE, 4);
    g_signal_connect(record_button, "clicked", G_CALLBACK(record_click), NULL);
    g_signal_connect(window, "delete-event", G_CALLBACK(request_close), NULL);
    GtkWidget *save = gtk_button_new_with_label("拍照");
    status = gtk_label_new("");
    gtk_box_set_homogeneous(GTK_BOX(bar), TRUE);
    gtk_container_add(GTK_CONTAINER(bar), toggle);
    gtk_container_add(GTK_CONTAINER(bar), status);
    gtk_container_add(GTK_CONTAINER(bar), save);
    gtk_container_add(GTK_CONTAINER(bar), record_button);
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
