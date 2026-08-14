/* ui.c: GTK4 / Libadwaita live log, queue, and provider cards. */

#ifdef HAVE_CONFIG_H
#include "evedrop-autoconf.h"
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#if defined(HAVE_GTK4)
#include <gtk/gtk.h>
#ifdef HAVE_LIBADWAITA
#include <adwaita.h>
#endif
#endif

#include "audio_capture.h"
#include "batch.h"
#include "config.h"
#include "evedrop_ffmpeg.h"
#include "models.h"
#include "provider_manager.h"
#include "queue.h"
#include "session.h"
#include "ui.h"

enum {
    UI_POLL_MS     = 200,
    UI_MARGIN      = 16,
    UI_SPACING     = 12,
    UI_GAP         = 8,
    UI_WIN_W       = 880,
    UI_WIN_H       = 640,
    UI_WIN_MIN_W   = 480,
    UI_WIN_MIN_H   = 240,
    UI_COL_LABEL   = 0,
    UI_COL_FIELD   = 1,
    UI_ROW_KEY     = 0,
    UI_ROW_MODEL   = 1,
    UI_ROW_DROP    = 2,
    UI_ROW_URL     = 3,
    UI_ROW_ACTIVE  = 4
};

#define UI_APP_ID          "ca.coldcanuk.evedrop"
#define UI_TITLE           "evedrop"
#define UI_PAGE_LIVE       "live"
#define UI_PAGE_QUEUE      "queue"
#define UI_PAGE_PROVIDERS  "providers"
#define UI_LABEL_START     "Start"
#define UI_LABEL_PAUSE     "Pause"
#define UI_LABEL_RESUME    "Resume"
#define UI_DEFAULT_DEVICE  "(default monitor)"

#if defined(HAVE_GTK4)

typedef struct {
    cfg_t            cfg;
    audio_t         *audio;
    prov_t          *prov;
    session_t       *sess;
    ff_enc_t        *enc;
    q_list_t         queue;
    bool             record_only;
    GtkWidget       *window;
    GtkTextBuffer   *log;
    GtkDropDown     *devices;
    GtkStringList   *device_names;
    audio_device_t   device_rows[AUDIO_MAX_DEVICES];
    size_t           device_count;
    GtkWidget       *toggle;
    GtkWidget       *status;
    GtkCheckButton  *save_mp3;
    GtkWidget       *queue_box;
    GtkWidget       *capture_btn;
    GtkWidget       *key_entry[PROVIDER_COUNT];
    GtkWidget       *model_entry[PROVIDER_COUNT];
    GtkDropDown     *model_drop[PROVIDER_COUNT];
    GtkStringList   *model_names[PROVIDER_COUNT];
    GtkWidget       *url_entry[PROVIDER_COUNT];
    GtkCheckButton  *active_btn[PROVIDER_COUNT];
    GtkWidget       *provider_body[PROVIDER_COUNT];
    GtkWidget       *provider_toggle[PROVIDER_COUNT];
    GtkWidget       *provider_cards;
    char             last_mp3[CFG_PATH_MAX];
    guint            poll_id;
} ui_app_t;

typedef struct {
    ui_app_t      *app;
    prov_status_t  status;
    prov_result_t  result;
} ui_done_msg_t;

static void ui_build(ui_app_t *app, GtkApplication *gapp);
static void ui_reload_devices(ui_app_t *app);
static void ui_append_line(ui_app_t *app, const char *line);
static void ui_set_status(ui_app_t *app, const char *text);
static void ui_collect_cfg(ui_app_t *app);
static void ui_spread_cfg(ui_app_t *app);
static void ui_toggle_capture(ui_app_t *app);
static gboolean ui_poll_chunks(gpointer user);
static void ui_prov_done(void *user, prov_status_t status, const prov_result_t *result);
static gboolean ui_on_transcript(gpointer user);
static const char *ui_selected_device(const ui_app_t *app);
static void ui_window_prepare(GtkWidget *win, GtkWidget *content);
static void ui_expand_fill(GtkWidget *widget);
static GtkWidget *ui_wrap_scroll(GtkWidget *child);
static GtkWidget *ui_make_live_page(ui_app_t *app);
static GtkWidget *ui_make_queue_page(ui_app_t *app);
static GtkWidget *ui_make_provider_page(ui_app_t *app);
static GtkWidget *ui_make_provider_card(ui_app_t *app, provider_id_t id);
static GtkWidget *ui_make_provider_grid(ui_app_t *app, provider_id_t id);
static void ui_set_card_open(ui_app_t *app, provider_id_t id, bool open);
static void ui_refresh_queue(ui_app_t *app);
static void ui_open_session(ui_app_t *app);
static void ui_close_session(ui_app_t *app);
static void ui_start_mp3(ui_app_t *app);
static void ui_stop_mp3(ui_app_t *app);
static void ui_pcm_tap(void *user, const int16_t *frame, size_t samples);
static size_t ui_shown_providers(const ui_app_t *app);
static void ui_on_activate(GtkApplication *gapp, gpointer user);
static void ui_on_toggle_clicked(GtkButton *btn, gpointer user);
static void ui_on_save_clicked(GtkButton *btn, gpointer user);
static void ui_on_card_toggle(GtkButton *btn, gpointer user);
static void ui_on_add_custom(GtkButton *btn, gpointer user);
static void ui_on_load_models(GtkButton *btn, gpointer user);
static void ui_on_model_pick(GtkDropDown *drop, GParamSpec *pspec, gpointer user);
static void ui_on_capture_clicked(GtkButton *btn, gpointer user);
static void ui_on_run_next(GtkButton *btn, gpointer user);
static void ui_on_retry(GtkButton *btn, gpointer user);
static gboolean ui_on_close(GtkWindow *win, gpointer user);
static void ui_on_map(GtkWidget *win, gpointer user);
#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_window_adw(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack);
#else
static GtkWidget *ui_make_window_gtk(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack);
#endif

int ui_run(int argc, char **argv)
{
    if (!ff_available()) {
        fprintf(stderr, "evedrop: ffmpeg is required. Install ffmpeg and retry.\n");
        return 1;
    }
#ifdef HAVE_LIBADWAITA
    AdwApplication *app = adw_application_new(UI_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(ui_on_activate), NULL);
    int rc = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return rc;
#else
    GtkApplication *app = gtk_application_new(UI_APP_ID, G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(app, "activate", G_CALLBACK(ui_on_activate), NULL);
    int rc = g_application_run(G_APPLICATION(app), argc, argv);
    g_object_unref(app);
    return rc;
#endif
}

static void ui_on_activate(GtkApplication *gapp, gpointer user)
{
    (void)user;
    ui_app_t *app = g_new0(ui_app_t, 1);
    if (cfg_load(&app->cfg) != CFG_OK)
        cfg_init(&app->cfg);
    (void)q_load(&app->queue);
    if (audio_create(&app->audio) != AUDIO_OK || prov_create(&app->prov) != PROV_OK) {
        g_printerr("evedrop: failed to allocate audio or provider workers\n");
        return;
    }
    ui_build(app, gapp);
}

static void ui_build(ui_app_t *app, GtkApplication *gapp)
{
    GtkWidget *live = ui_make_live_page(app);
    GtkWidget *queue = ui_make_queue_page(app);
    GtkWidget *prov = ui_make_provider_page(app);

#ifdef HAVE_LIBADWAITA
    AdwViewStack *stack = ADW_VIEW_STACK(adw_view_stack_new());
    adw_view_stack_add_titled_with_icon(stack, live, UI_PAGE_LIVE, "Live",
                                        "audio-input-microphone-symbolic");
    adw_view_stack_add_titled_with_icon(stack, queue, UI_PAGE_QUEUE, "Queue",
                                        "view-list-symbolic");
    adw_view_stack_add_titled_with_icon(stack, prov, UI_PAGE_PROVIDERS, "Providers",
                                        "network-server-symbolic");
    adw_view_stack_set_vhomogeneous(stack, FALSE);
    ui_expand_fill(GTK_WIDGET(stack));
    app->window = ui_make_window_adw(app, gapp, GTK_WIDGET(stack));
#else
    GtkWidget *nb = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), live, gtk_label_new("Live"));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), queue, gtk_label_new("Queue"));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), prov, gtk_label_new("Providers"));
    ui_expand_fill(nb);
    app->window = ui_make_window_gtk(app, gapp, nb);
#endif
    ui_spread_cfg(app);
    ui_reload_devices(app);
    ui_refresh_queue(app);
    ui_set_status(app, "Idle");
    gtk_window_present(GTK_WINDOW(app->window));
}

#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_window_adw(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack)
{
    GtkWidget *win = gtk_application_window_new(gapp);
    GtkWidget *bar = adw_header_bar_new();
    GtkWidget *switcher = adw_view_switcher_new();

    adw_view_switcher_set_stack(ADW_VIEW_SWITCHER(switcher), ADW_VIEW_STACK(stack));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(bar), switcher);
    app->toggle = gtk_button_new_with_label(UI_LABEL_START);
    gtk_widget_add_css_class(app->toggle, "suggested-action");
    g_signal_connect(app->toggle, "clicked", G_CALLBACK(ui_on_toggle_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(bar), app->toggle);
    app->status = gtk_label_new("Idle");
    adw_header_bar_pack_end(ADW_HEADER_BAR(bar), app->status);
    gtk_window_set_titlebar(GTK_WINDOW(win), bar);
    gtk_window_set_child(GTK_WINDOW(win), stack);
    ui_window_prepare(win, stack);
    g_signal_connect(win, "close-request", G_CALLBACK(ui_on_close), app);
    g_signal_connect(win, "map", G_CALLBACK(ui_on_map), app);
    return win;
}
#endif

#ifndef HAVE_LIBADWAITA
static GtkWidget *ui_make_window_gtk(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack)
{
    GtkWidget *win = gtk_application_window_new(gapp);
    GtkWidget *bar = gtk_header_bar_new();
    gtk_window_set_titlebar(GTK_WINDOW(win), bar);
    app->toggle = gtk_button_new_with_label(UI_LABEL_START);
    g_signal_connect(app->toggle, "clicked", G_CALLBACK(ui_on_toggle_clicked), app);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(bar), app->toggle);
    app->status = gtk_label_new("Idle");
    gtk_header_bar_pack_end(GTK_HEADER_BAR(bar), app->status);
    gtk_window_set_child(GTK_WINDOW(win), stack);
    ui_window_prepare(win, stack);
    g_signal_connect(win, "close-request", G_CALLBACK(ui_on_close), app);
    g_signal_connect(win, "map", G_CALLBACK(ui_on_map), app);
    return win;
}
#endif

static void ui_window_prepare(GtkWidget *win, GtkWidget *content)
{
    gtk_window_set_title(GTK_WINDOW(win), UI_TITLE);
    gtk_window_set_default_size(GTK_WINDOW(win), UI_WIN_W, UI_WIN_H);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    ui_expand_fill(content);
}

static void ui_on_compute_size(GdkToplevel *top, GdkToplevelSize *size, gpointer user)
{
    (void)top;
    (void)user;
    gdk_toplevel_size_set_min_size(size, UI_WIN_MIN_W, UI_WIN_MIN_H);
}

static void ui_on_map(GtkWidget *win, gpointer user)
{
    (void)user;
    GdkSurface *s = gtk_native_get_surface(GTK_NATIVE(win));
    if (s != NULL && GDK_IS_TOPLEVEL(s))
        g_signal_connect(s, "compute-size", G_CALLBACK(ui_on_compute_size), NULL);
}

static void ui_expand_fill(GtkWidget *widget)
{
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_widget_set_vexpand(widget, TRUE);
    gtk_widget_set_halign(widget, GTK_ALIGN_FILL);
    gtk_widget_set_valign(widget, GTK_ALIGN_FILL);
}

static GtkWidget *ui_wrap_scroll(GtkWidget *child)
{
    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), FALSE);
    gtk_scrolled_window_set_propagate_natural_width(GTK_SCROLLED_WINDOW(scroll), FALSE);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 80);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), child);
    ui_expand_fill(scroll);
    return scroll;
}

static GtkWidget *ui_make_live_page(ui_app_t *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_SPACING);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, UI_GAP);
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *view = gtk_text_view_new();

    gtk_widget_set_margin_top(box, UI_MARGIN);
    gtk_widget_set_margin_bottom(box, UI_MARGIN);
    gtk_widget_set_margin_start(box, UI_MARGIN);
    gtk_widget_set_margin_end(box, UI_MARGIN);
    ui_expand_fill(box);
    gtk_box_append(GTK_BOX(row), gtk_label_new("Loopback device"));
    app->device_names = gtk_string_list_new(NULL);
    app->devices = GTK_DROP_DOWN(gtk_drop_down_new(G_LIST_MODEL(app->device_names), NULL));
    gtk_widget_set_hexpand(GTK_WIDGET(app->devices), TRUE);
    gtk_box_append(GTK_BOX(row), GTK_WIDGET(app->devices));
    gtk_box_append(GTK_BOX(box), row);
    app->save_mp3 = GTK_CHECK_BUTTON(gtk_check_button_new_with_label(
        "Save session MP3 (optional)"));
    gtk_box_append(GTK_BOX(box), GTK_WIDGET(app->save_mp3));
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_propagate_natural_height(GTK_SCROLLED_WINDOW(scroll), FALSE);
    ui_expand_fill(scroll);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    app->log = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_box_append(GTK_BOX(box), scroll);
    return box;
}

static GtkWidget *ui_make_queue_page(ui_app_t *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_SPACING);
    GtkWidget *row = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, UI_GAP);
    GtkWidget *run = gtk_button_new_with_label("Run next");
    GtkWidget *retry = gtk_button_new_with_label("Retry failed");
    GtkWidget *hint = gtk_label_new(
        "Capture playing audio to MP3, then transcribe from the queue.");

    gtk_widget_set_margin_top(box, UI_MARGIN);
    gtk_widget_set_margin_bottom(box, UI_MARGIN);
    gtk_widget_set_margin_start(box, UI_MARGIN);
    gtk_widget_set_margin_end(box, UI_MARGIN);
    gtk_widget_set_halign(hint, GTK_ALIGN_START);
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(box), hint);
    app->capture_btn = gtk_button_new_with_label("Capture playing audio");
    g_signal_connect(app->capture_btn, "clicked", G_CALLBACK(ui_on_capture_clicked), app);
    g_signal_connect(run, "clicked", G_CALLBACK(ui_on_run_next), app);
    g_signal_connect(retry, "clicked", G_CALLBACK(ui_on_retry), app);
    gtk_box_append(GTK_BOX(row), app->capture_btn);
    gtk_box_append(GTK_BOX(row), run);
    gtk_box_append(GTK_BOX(row), retry);
    gtk_box_append(GTK_BOX(box), row);
    app->queue_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_GAP);
    gtk_box_append(GTK_BOX(box), app->queue_box);
    return ui_wrap_scroll(box);
}

static GtkWidget *ui_make_provider_page(ui_app_t *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_SPACING);
    GtkWidget *hint = gtk_label_new("Click ▸ / ▾ to expand a provider card.");
    GtkWidget *add = gtk_button_new_with_label("Add custom provider");
    GtkWidget *save = gtk_button_new_with_label("Save keys");
    size_t i;
    size_t n;

    gtk_widget_set_margin_top(box, UI_MARGIN);
    gtk_widget_set_margin_bottom(box, UI_MARGIN);
    gtk_widget_set_margin_start(box, UI_MARGIN);
    gtk_widget_set_margin_end(box, UI_MARGIN);
    gtk_widget_set_halign(hint, GTK_ALIGN_START);
    gtk_widget_add_css_class(hint, "dim-label");
    gtk_box_append(GTK_BOX(box), hint);
    app->provider_cards = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_SPACING);
    n = ui_shown_providers(app);
    for (i = 0; i < n; i++)
        gtk_box_append(GTK_BOX(app->provider_cards),
                       ui_make_provider_card(app, (provider_id_t)i));
    gtk_box_append(GTK_BOX(box), app->provider_cards);
    g_signal_connect(add, "clicked", G_CALLBACK(ui_on_add_custom), app);
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect(save, "clicked", G_CALLBACK(ui_on_save_clicked), app);
    gtk_box_append(GTK_BOX(box), add);
    gtk_box_append(GTK_BOX(box), save);
    return ui_wrap_scroll(box);
}

static size_t ui_shown_providers(const ui_app_t *app)
{
    size_t extra = app->cfg.custom_count;
    if (extra < 1)
        extra = 1;
    if (extra > (size_t)PROVIDER_CUSTOM_SLOTS)
        extra = (size_t)PROVIDER_CUSTOM_SLOTS;
    return (size_t)PROVIDER_CUSTOM_BASE + extra;
}

static GtkWidget *ui_make_provider_card(ui_app_t *app, provider_id_t id)
{
    GtkWidget *card = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_GAP);
    GtkWidget *head = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, UI_GAP);
    GtkWidget *tog = gtk_button_new();

    gtk_widget_add_css_class(card, "card");
    gtk_widget_set_hexpand(card, TRUE);
    gtk_widget_set_hexpand(tog, TRUE);
    g_object_set_data(G_OBJECT(tog), "pid", GINT_TO_POINTER((int)id));
    g_signal_connect(tog, "clicked", G_CALLBACK(ui_on_card_toggle), app);
    app->provider_toggle[id] = tog;
    app->active_btn[id] = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Active"));
    gtk_box_append(GTK_BOX(head), tog);
    gtk_box_append(GTK_BOX(head), GTK_WIDGET(app->active_btn[id]));
    gtk_box_append(GTK_BOX(card), head);
    app->provider_body[id] = ui_make_provider_grid(app, id);
    gtk_box_append(GTK_BOX(card), app->provider_body[id]);
    ui_set_card_open(app, id, id == app->cfg.active);
    return card;
}

static GtkWidget *ui_make_provider_grid(ui_app_t *app, provider_id_t id)
{
    GtkWidget *grid = gtk_grid_new();
    GtkWidget *load = gtk_button_new_with_label("Load models");

    gtk_grid_set_row_spacing(GTK_GRID(grid), UI_GAP);
    gtk_grid_set_column_spacing(GTK_GRID(grid), UI_GAP);
    gtk_widget_set_margin_top(grid, UI_GAP);
    gtk_widget_set_margin_start(grid, UI_GAP);
    gtk_widget_set_margin_end(grid, UI_GAP);
    gtk_widget_set_margin_bottom(grid, UI_GAP);
    app->key_entry[id] = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(app->key_entry[id]), TRUE);
    app->model_entry[id] = gtk_entry_new();
    app->model_names[id] = gtk_string_list_new(NULL);
    app->model_drop[id] = GTK_DROP_DOWN(gtk_drop_down_new(
        G_LIST_MODEL(app->model_names[id]), NULL));
    app->url_entry[id] = gtk_entry_new();
    g_object_set_data(G_OBJECT(load), "pid", GINT_TO_POINTER((int)id));
    g_object_set_data(G_OBJECT(app->model_drop[id]), "pid", GINT_TO_POINTER((int)id));
    g_signal_connect(load, "clicked", G_CALLBACK(ui_on_load_models), app);
    g_signal_connect(app->model_drop[id], "notify::selected",
                     G_CALLBACK(ui_on_model_pick), app);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("API key"), UI_COL_LABEL, UI_ROW_KEY, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->key_entry[id], UI_COL_FIELD, UI_ROW_KEY, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Model"), UI_COL_LABEL, UI_ROW_MODEL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->model_entry[id], UI_COL_FIELD, UI_ROW_MODEL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), load, UI_COL_LABEL, UI_ROW_DROP, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GTK_WIDGET(app->model_drop[id]),
                    UI_COL_FIELD, UI_ROW_DROP, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Base URL"), UI_COL_LABEL, UI_ROW_URL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->url_entry[id], UI_COL_FIELD, UI_ROW_URL, 1, 1);
    gtk_widget_set_hexpand(app->key_entry[id], TRUE);
    gtk_widget_set_hexpand(app->model_entry[id], TRUE);
    gtk_widget_set_hexpand(app->url_entry[id], TRUE);
    return grid;
}

static void ui_set_card_open(ui_app_t *app, provider_id_t id, bool open)
{
    char label[64];
    gtk_widget_set_visible(app->provider_body[id], open);
    snprintf(label, sizeof(label), "%s  %s", open ? "▾" : "▸",
             cfg_provider_label(id));
    gtk_button_set_label(GTK_BUTTON(app->provider_toggle[id]), label);
}

static void ui_on_card_toggle(GtkButton *btn, gpointer user)
{
    ui_app_t *app = user;
    provider_id_t id = (provider_id_t)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "pid"));
    bool open = !gtk_widget_get_visible(app->provider_body[id]);
    ui_set_card_open(app, id, open);
}

static void ui_spread_cfg(ui_app_t *app)
{
    size_t i;
    size_t n = ui_shown_providers(app);
    gtk_check_button_set_active(app->save_mp3, app->cfg.save_mp3);
    for (i = 0; i < n; i++) {
        const cfg_provider_t *row = &app->cfg.providers[i];
        gtk_editable_set_text(GTK_EDITABLE(app->key_entry[i]), row->api_key);
        gtk_editable_set_text(GTK_EDITABLE(app->model_entry[i]), row->model);
        gtk_editable_set_text(GTK_EDITABLE(app->url_entry[i]), row->base_url);
        gtk_check_button_set_active(app->active_btn[i], (provider_id_t)i == app->cfg.active);
        ui_set_card_open(app, (provider_id_t)i, (provider_id_t)i == app->cfg.active);
    }
}

static void ui_collect_cfg(ui_app_t *app)
{
    size_t i;
    size_t n = ui_shown_providers(app);
    app->cfg.save_mp3 = gtk_check_button_get_active(app->save_mp3);
    for (i = 0; i < n; i++) {
        cfg_provider_t *row = &app->cfg.providers[i];
        strncpy(row->api_key, gtk_editable_get_text(GTK_EDITABLE(app->key_entry[i])),
                sizeof(row->api_key) - 1);
        strncpy(row->model, gtk_editable_get_text(GTK_EDITABLE(app->model_entry[i])),
                sizeof(row->model) - 1);
        strncpy(row->base_url, gtk_editable_get_text(GTK_EDITABLE(app->url_entry[i])),
                sizeof(row->base_url) - 1);
        row->api_key[sizeof(row->api_key) - 1] = '\0';
        row->model[sizeof(row->model) - 1] = '\0';
        row->base_url[sizeof(row->base_url) - 1] = '\0';
        if (gtk_check_button_get_active(app->active_btn[i]))
            app->cfg.active = (provider_id_t)i;
    }
}

static void ui_on_save_clicked(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    ui_collect_cfg(app);
    if (cfg_save(&app->cfg) != CFG_OK) {
        ui_set_status(app, "Save failed");
        return;
    }
    ui_spread_cfg(app);
    ui_set_status(app, "Saved to keychain");
}

static void ui_on_add_custom(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    if (app->cfg.custom_count >= (uint32_t)PROVIDER_CUSTOM_SLOTS) {
        ui_set_status(app, "Custom provider limit reached");
        return;
    }
    ui_collect_cfg(app);
    app->cfg.custom_count++;
    provider_id_t id = (provider_id_t)(PROVIDER_CUSTOM_BASE +
                                       (int)app->cfg.custom_count - 1);
    gtk_box_append(GTK_BOX(app->provider_cards), ui_make_provider_card(app, id));
    ui_spread_cfg(app);
    ui_set_card_open(app, id, true);
    ui_set_status(app, "Custom provider added");
}

static void ui_on_load_models(GtkButton *btn, gpointer user)
{
    ui_app_t *app = user;
    provider_id_t id = (provider_id_t)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(btn), "pid"));
    ui_collect_cfg(app);
    if (app->cfg.providers[id].api_key[0] == '\0') {
        ui_set_status(app, "Enter an API key first");
        return;
    }
    mod_list_t list = {0};
    if (mod_fetch(&list, &app->cfg.providers[id]) != MOD_OK) {
        ui_set_status(app, "Could not load models");
        return;
    }
    guint n = g_list_model_get_n_items(G_LIST_MODEL(app->model_names[id]));
    while (n > 0) {
        gtk_string_list_remove(app->model_names[id], 0);
        n--;
    }
    size_t i;
    for (i = 0; i < list.count; i++)
        gtk_string_list_append(app->model_names[id], list.names[i]);
    ui_set_status(app, "Models loaded");
}

static void ui_on_model_pick(GtkDropDown *drop, GParamSpec *pspec, gpointer user)
{
    (void)pspec;
    ui_app_t *app = user;
    provider_id_t id = (provider_id_t)GPOINTER_TO_INT(g_object_get_data(G_OBJECT(drop), "pid"));
    guint idx = gtk_drop_down_get_selected(drop);
    const char *name = gtk_string_list_get_string(app->model_names[id], idx);
    if (name != NULL)
        gtk_editable_set_text(GTK_EDITABLE(app->model_entry[id]), name);
}

static void ui_refresh_queue(ui_app_t *app)
{
    GtkWidget *child = gtk_widget_get_first_child(app->queue_box);
    while (child != NULL) {
        GtkWidget *next = gtk_widget_get_next_sibling(child);
        gtk_box_remove(GTK_BOX(app->queue_box), child);
        child = next;
    }
    size_t i;
    for (i = 0; i < app->queue.count; i++) {
        const q_job_t *job = &app->queue.jobs[i];
        char line[512];
        snprintf(line, sizeof(line), "[%s] %s", q_state_label(job->state), job->label);
        gtk_box_append(GTK_BOX(app->queue_box), gtk_label_new(line));
    }
    if (app->queue.count == 0)
        gtk_box_append(GTK_BOX(app->queue_box), gtk_label_new("(empty queue)"));
}

static void ui_open_session(ui_app_t *app)
{
    char path[CFG_PATH_MAX];
    ui_close_session(app);
    if (sess_new_path(path, sizeof(path)) != SESS_OK)
        return;
    (void)sess_open(&app->sess, path);
}

static void ui_close_session(ui_app_t *app)
{
    if (app->sess != NULL) {
        sess_close(app->sess);
        app->sess = NULL;
    }
}

static void ui_pcm_tap(void *user, const int16_t *frame, size_t samples)
{
    ui_app_t *app = user;
    if (app->enc != NULL)
        (void)ff_enc_write(app->enc, frame, samples);
}

static void ui_start_mp3(ui_app_t *app)
{
    char path[CFG_PATH_MAX];
    char stamp[32];
    if (cfg_ensure_data("audio") != CFG_OK)
        return;
    if (sess_file_stamp(stamp, sizeof(stamp)) != SESS_OK)
        return;
    if (cfg_data_subpath(path, sizeof(path), "audio") != CFG_OK)
        return;
    char file[CFG_PATH_MAX + 40];
    if (snprintf(file, sizeof(file), "%s/%s.mp3", path, stamp) >= (int)sizeof(file))
        return;
    if (ff_enc_open(&app->enc, file) != FF_OK) {
        ui_append_line(app, "error: ffmpeg could not start MP3 encoder");
        return;
    }
    {
        size_t n = strlen(file);
        if (n >= sizeof(app->last_mp3))
            return;
        memcpy(app->last_mp3, file, n + 1);
    }
    (void)audio_set_tap(app->audio, ui_pcm_tap, app);
    ui_append_line(app, file);
}

static void ui_stop_mp3(ui_app_t *app)
{
    (void)audio_set_tap(app->audio, NULL, NULL);
    if (app->enc != NULL) {
        (void)ff_enc_close(app->enc);
        app->enc = NULL;
    }
}

static void ui_on_toggle_clicked(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    app->record_only = false;
    ui_toggle_capture(app);
}

static void ui_toggle_capture(ui_app_t *app)
{
    if (!audio_is_running(app->audio)) {
        ui_collect_cfg(app);
        const char *dev = ui_selected_device(app);
        if (dev != NULL)
            strncpy(app->cfg.device, dev, sizeof(app->cfg.device) - 1);
        audio_start_t spec = {
            .device = (dev != NULL) ? dev : "",
            .chunk_ms = app->cfg.chunk_ms,
            .vad_rms = app->cfg.vad_rms
        };
        if (audio_start(app->audio, &spec) != AUDIO_OK) {
            ui_set_status(app, "Capture failed");
            ui_append_line(app, "error: could not open loopback device");
            return;
        }
        ui_open_session(app);
        if (app->cfg.save_mp3 || app->record_only)
            ui_start_mp3(app);
        app->poll_id = g_timeout_add(UI_POLL_MS, ui_poll_chunks, app);
        gtk_button_set_label(GTK_BUTTON(app->toggle), UI_LABEL_PAUSE);
        ui_set_status(app, app->record_only ? "Recording MP3" : "Capturing");
        return;
    }
    bool pause = !audio_is_paused(app->audio);
    (void)audio_set_paused(app->audio, pause);
    gtk_button_set_label(GTK_BUTTON(app->toggle), pause ? UI_LABEL_RESUME : UI_LABEL_PAUSE);
    ui_set_status(app, pause ? "Paused" : "Capturing");
}

static gboolean ui_poll_chunks(gpointer user)
{
    ui_app_t *app = user;
    wav_blob_t wav = {0};
    if (audio_take_chunk(app->audio, &wav) != AUDIO_OK)
        return G_SOURCE_CONTINUE;
    if (app->record_only) {
        wav_blob_deinit(&wav);
        return G_SOURCE_CONTINUE;
    }
    prov_request_t req = {
        .cfg = &app->cfg,
        .wav = &wav,
        .done = ui_prov_done,
        .user = app
    };
    if (prov_submit(app->prov, &req) != PROV_OK)
        ui_append_line(app, "error: provider queue full");
    wav_blob_deinit(&wav);
    return G_SOURCE_CONTINUE;
}

static void ui_prov_done(void *user, prov_status_t status, const prov_result_t *result)
{
    ui_done_msg_t *msg = g_new0(ui_done_msg_t, 1);
    msg->app = user;
    msg->status = status;
    if (result != NULL)
        msg->result = *result;
    g_idle_add(ui_on_transcript, msg);
}

static gboolean ui_on_transcript(gpointer user)
{
    ui_done_msg_t *msg = user;
    const char *text = msg->result.text;
    if (msg->status == PROV_OK && text[0] != '\0')
        ui_append_line(msg->app, text);
    else if (msg->result.errmsg[0] != '\0')
        ui_append_line(msg->app, msg->result.errmsg);
    else
        ui_append_line(msg->app, "error: transcription failed");
    if (msg->app->sess != NULL && msg->status == PROV_OK && text[0] != '\0') {
        sess_line_t line = {.text = text, .kind = "live"};
        (void)sess_now_ts(line.ts, sizeof(line.ts));
        strncpy(line.provider, cfg_provider_label(msg->app->cfg.active),
                sizeof(line.provider) - 1);
        (void)sess_append(msg->app->sess, &line);
    }
    g_free(msg);
    return G_SOURCE_REMOVE;
}

static void ui_on_capture_clicked(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    if (audio_is_running(app->audio) && app->record_only) {
        ui_stop_mp3(app);
        (void)audio_stop(app->audio);
        if (app->poll_id != 0) {
            g_source_remove(app->poll_id);
            app->poll_id = 0;
        }
        if (app->last_mp3[0] != '\0')
            (void)q_add(&app->queue, app->last_mp3, "captured audio");
        (void)q_save(&app->queue);
        ui_refresh_queue(app);
        gtk_button_set_label(GTK_BUTTON(app->capture_btn), "Capture playing audio");
        gtk_button_set_label(GTK_BUTTON(app->toggle), UI_LABEL_START);
        app->record_only = false;
        ui_set_status(app, "Capture queued");
        return;
    }
    app->record_only = true;
    app->cfg.save_mp3 = true;
    ui_toggle_capture(app);
    gtk_button_set_label(GTK_BUTTON(app->capture_btn), "Stop capture");
}

static void ui_on_run_next(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    size_t idx = 0;
    if (q_next_pending(&app->queue, &idx) != Q_OK) {
        ui_set_status(app, "Queue empty");
        return;
    }
    ui_collect_cfg(app);
    ui_open_session(app);
    (void)q_set_state(&app->queue.jobs[idx], Q_RUNNING, NULL);
    ui_refresh_queue(app);
    batch_status_t st = batch_run_job(&app->cfg, &app->queue.jobs[idx], app->sess);
    if (st == BATCH_OK)
        (void)q_set_state(&app->queue.jobs[idx], Q_DONE, NULL);
    else
        (void)q_set_state(&app->queue.jobs[idx], Q_FAILED, "batch failed");
    (void)q_save(&app->queue);
    ui_refresh_queue(app);
    ui_set_status(app, st == BATCH_OK ? "Batch done" : "Batch failed");
}

static void ui_on_retry(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_app_t *app = user;
    size_t i;
    for (i = 0; i < app->queue.count; i++) {
        if (app->queue.jobs[i].state == Q_FAILED)
            (void)q_set_state(&app->queue.jobs[i], Q_PENDING, NULL);
    }
    (void)q_save(&app->queue);
    ui_refresh_queue(app);
    ui_on_run_next(NULL, app);
}

static void ui_reload_devices(ui_app_t *app)
{
    guint n = g_list_model_get_n_items(G_LIST_MODEL(app->device_names));
    while (n > 0) {
        gtk_string_list_remove(app->device_names, 0);
        n--;
    }
    gtk_string_list_append(app->device_names, UI_DEFAULT_DEVICE);
    audio_list_t spec = {
        .out = app->device_rows,
        .cap = AUDIO_MAX_DEVICES,
        .out_count = &app->device_count
    };
    if (audio_list_devices(app->audio, &spec) != AUDIO_OK)
        return;
    size_t i;
    guint select = 0;
    for (i = 0; i < app->device_count; i++) {
        const audio_device_t *row = &app->device_rows[i];
        char line[AUDIO_NAME_MAX + AUDIO_DESC_MAX];
        snprintf(line, sizeof(line), "%s%s — %s",
                 row->is_monitor ? "[monitor] " : "",
                 row->description[0] ? row->description : row->name,
                 row->name);
        gtk_string_list_append(app->device_names, line);
        if (app->cfg.device[0] != '\0' && strcmp(app->cfg.device, row->name) == 0)
            select = (guint)(i + 1);
    }
    gtk_drop_down_set_selected(app->devices, select);
}

static const char *ui_selected_device(const ui_app_t *app)
{
    guint idx = gtk_drop_down_get_selected(app->devices);
    if (idx == 0 || idx > app->device_count)
        return NULL;
    return app->device_rows[idx - 1].name;
}

static void ui_append_line(ui_app_t *app, const char *line)
{
    GtkTextIter end;
    gtk_text_buffer_get_end_iter(app->log, &end);
    gtk_text_buffer_insert(app->log, &end, line, -1);
    gtk_text_buffer_insert(app->log, &end, "\n", 1);
}

static void ui_set_status(ui_app_t *app, const char *text)
{
    gtk_label_set_text(GTK_LABEL(app->status), text);
}

static gboolean ui_on_close(GtkWindow *win, gpointer user)
{
    (void)win;
    ui_app_t *app = user;
    if (app->poll_id != 0)
        g_source_remove(app->poll_id);
    ui_stop_mp3(app);
    ui_close_session(app);
    audio_destroy(app->audio);
    prov_destroy(app->prov);
    return FALSE;
}

#else /* !HAVE_GTK4 */

int ui_run(int argc, char **argv)
{
    (void)argc;
    (void)argv;
    fprintf(stderr, "evedrop: built without GTK4; use --list-devices or rebuild with libgtk-4\n");
    return 1;
}

#endif /* HAVE_GTK4 */
