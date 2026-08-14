/* ui.c: owns the GTK4 / Libadwaita configuration and transcript windows. */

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
#include "config.h"
#include "provider_manager.h"
#include "ui.h"

enum {
    UI_POLL_MS     = 200,
    UI_MARGIN      = 16,
    UI_SPACING     = 12,
    UI_GAP         = 8,
    UI_WIN_W       = 880,
    UI_WIN_H       = 640,
    UI_WIN_MIN_W   = 480,
    UI_WIN_MIN_H   = 360,
    UI_COL_LABEL   = 0,
    UI_COL_FIELD   = 1,
    UI_ROW_KEY     = 0,
    UI_ROW_MODEL   = 1,
    UI_ROW_URL     = 2,
    UI_ROW_ACTIVE  = 3
};

#define UI_APP_ID          "ca.coldcanuk.evedrop"
#define UI_TITLE           "evedrop"
#define UI_PAGE_LIVE       "live"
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
    GtkWidget       *window;
    GtkTextBuffer   *log;
    GtkDropDown     *devices;
    GtkStringList   *device_names;
    audio_device_t   device_rows[AUDIO_MAX_DEVICES];
    size_t           device_count;
    GtkWidget       *toggle;
    GtkWidget       *status;
    GtkWidget       *key_entry[PROVIDER_COUNT];
    GtkWidget       *model_entry[PROVIDER_COUNT];
    GtkWidget       *url_entry[PROVIDER_COUNT];
    GtkCheckButton  *active_btn[PROVIDER_COUNT];
    GtkWidget       *provider_exp[PROVIDER_COUNT];
    guint            poll_id;
} ui_app_t;

typedef struct {
    ui_app_t      *app;
    prov_status_t  status;
    prov_result_t  result;
} ui_done_msg_t;

/* Builds the window and pages. */
static void ui_build(ui_app_t *app, GtkApplication *gapp);

/* Fills the device dropdown from PipeWire / Pulse / WASAPI. */
static void ui_reload_devices(ui_app_t *app);

/* Appends a timestamped line to the log. */
static void ui_append_line(ui_app_t *app, const char *line);

/* Sets the header status label. */
static void ui_set_status(ui_app_t *app, const char *text);

/* Copies widget values into cfg. */
static void ui_collect_cfg(ui_app_t *app);

/* Writes cfg into the provider widgets. */
static void ui_spread_cfg(ui_app_t *app);

/* Starts or pauses capture. */
static void ui_toggle_capture(ui_app_t *app);

/* Polls the audio queue and submits WAV chunks. */
static gboolean ui_poll_chunks(gpointer user);

/* Worker-thread completion trampoline. */
static void ui_prov_done(void *user, prov_status_t status, const prov_result_t *result);

/* Idle handler that prints a transcript line. */
static gboolean ui_on_transcript(gpointer user);

/* Selected device name, or NULL for default. */
static const char *ui_selected_device(const ui_app_t *app);

#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_window_adw(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack);
static GtkWidget *ui_make_provider_expander_adw(ui_app_t *app, provider_id_t id);
static GtkWidget *ui_make_provider_page_adw(ui_app_t *app);
#else
static GtkWidget *ui_make_window_gtk(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack);
static GtkWidget *ui_make_provider_expander_gtk(ui_app_t *app, provider_id_t id);
static GtkWidget *ui_make_provider_page_gtk(ui_app_t *app);
#endif
static void ui_window_prepare(GtkWidget *win, GtkWidget *content);
static void ui_expand_fill(GtkWidget *widget);
static GtkWidget *ui_make_live_page(ui_app_t *app);
static GtkWidget *ui_make_provider_page(ui_app_t *app);
static GtkWidget *ui_make_provider_row(ui_app_t *app, provider_id_t id);
static void ui_apply_provider_chrome(ui_app_t *app, provider_id_t id);

/* Deviation: GApplication activate signature is frozen. */
static void ui_on_activate(GtkApplication *gapp, gpointer user);

/* Deviation: GtkButton clicked signature is frozen. */
static void ui_on_toggle_clicked(GtkButton *btn, gpointer user);

/* Deviation: GtkButton clicked signature is frozen. */
static void ui_on_save_clicked(GtkButton *btn, gpointer user);

/* Deviation: GtkWindow close-request signature is frozen. */
static gboolean ui_on_close(GtkWindow *win, gpointer user);

int ui_run(int argc, char **argv)
{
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
    if (audio_create(&app->audio) != AUDIO_OK || prov_create(&app->prov) != PROV_OK) {
        g_printerr("evedrop: failed to allocate audio or provider workers\n");
        return;
    }
    ui_build(app, gapp);
}

static void ui_build(ui_app_t *app, GtkApplication *gapp)
{
    GtkWidget *live = ui_make_live_page(app);
    GtkWidget *prov = ui_make_provider_page(app);

#ifdef HAVE_LIBADWAITA
    AdwViewStack *stack = ADW_VIEW_STACK(adw_view_stack_new());
    adw_view_stack_add_titled_with_icon(stack, live, UI_PAGE_LIVE, "Live", "audio-input-microphone-symbolic");
    adw_view_stack_add_titled_with_icon(stack, prov, UI_PAGE_PROVIDERS, "Providers", "network-server-symbolic");
    ui_expand_fill(GTK_WIDGET(stack));
    app->window = ui_make_window_adw(app, gapp, GTK_WIDGET(stack));
#else
    GtkWidget *nb = gtk_notebook_new();
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), live, gtk_label_new("Live"));
    gtk_notebook_append_page(GTK_NOTEBOOK(nb), prov, gtk_label_new("Providers"));
    ui_expand_fill(nb);
    app->window = ui_make_window_gtk(app, gapp, nb);
#endif

    ui_spread_cfg(app);
    ui_reload_devices(app);
    ui_set_status(app, "Idle");
    gtk_window_present(GTK_WINDOW(app->window));
}

#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_window_adw(ui_app_t *app, GtkApplication *gapp, GtkWidget *stack)
{
    GtkWidget *win = adw_application_window_new(gapp);
    GtkWidget *bar = adw_header_bar_new();
    GtkWidget *switcher = adw_view_switcher_new();
    GtkWidget *tv = adw_toolbar_view_new();

    adw_view_switcher_set_stack(ADW_VIEW_SWITCHER(switcher), ADW_VIEW_STACK(stack));
    adw_header_bar_set_title_widget(ADW_HEADER_BAR(bar), switcher);

    app->toggle = gtk_button_new_with_label(UI_LABEL_START);
    gtk_widget_add_css_class(app->toggle, "suggested-action");
    g_signal_connect(app->toggle, "clicked", G_CALLBACK(ui_on_toggle_clicked), app);
    adw_header_bar_pack_start(ADW_HEADER_BAR(bar), app->toggle);

    app->status = gtk_label_new("Idle");
    adw_header_bar_pack_end(ADW_HEADER_BAR(bar), app->status);

    adw_toolbar_view_add_top_bar(ADW_TOOLBAR_VIEW(tv), bar);
    adw_toolbar_view_set_content(ADW_TOOLBAR_VIEW(tv), stack);
    ui_expand_fill(tv);
    adw_application_window_set_content(ADW_APPLICATION_WINDOW(win), tv);
    ui_window_prepare(win, tv);
    g_signal_connect(win, "close-request", G_CALLBACK(ui_on_close), app);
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
    return win;
}
#endif

static void ui_window_prepare(GtkWidget *win, GtkWidget *content)
{
    gtk_window_set_title(GTK_WINDOW(win), UI_TITLE);
    gtk_window_set_default_size(GTK_WINDOW(win), UI_WIN_W, UI_WIN_H);
    gtk_window_set_resizable(GTK_WINDOW(win), TRUE);
    gtk_widget_set_size_request(win, UI_WIN_MIN_W, UI_WIN_MIN_H);
    ui_expand_fill(content);
}

static void ui_expand_fill(GtkWidget *widget)
{
    gtk_widget_set_hexpand(widget, TRUE);
    gtk_widget_set_vexpand(widget, TRUE);
    gtk_widget_set_halign(widget, GTK_ALIGN_FILL);
    gtk_widget_set_valign(widget, GTK_ALIGN_FILL);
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

    ui_expand_fill(scroll);
    gtk_text_view_set_editable(GTK_TEXT_VIEW(view), FALSE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(view), GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(view), TRUE);
    app->log = gtk_text_view_get_buffer(GTK_TEXT_VIEW(view));
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), view);
    gtk_scrolled_window_set_min_content_height(GTK_SCROLLED_WINDOW(scroll), 120);
    gtk_box_append(GTK_BOX(box), scroll);
    return box;
}

static GtkWidget *ui_make_provider_page(ui_app_t *app)
{
#ifdef HAVE_LIBADWAITA
    return ui_make_provider_page_adw(app);
#else
    return ui_make_provider_page_gtk(app);
#endif
}

#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_provider_page_adw(ui_app_t *app)
{
    GtkWidget *page = adw_preferences_page_new();
    AdwPreferencesGroup *group = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    AdwPreferencesGroup *actions = ADW_PREFERENCES_GROUP(adw_preferences_group_new());
    GtkWidget *save = gtk_button_new_with_label("Save keys");
    AdwActionRow *save_row = ADW_ACTION_ROW(adw_action_row_new());
    size_t i;

    adw_preferences_group_set_title(group, "Providers");
    adw_preferences_group_set_description(group,
        "Expand a card to edit its key, model, and endpoint.");
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++)
        adw_preferences_group_add(group, ui_make_provider_row(app, (provider_id_t)i));
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect(save, "clicked", G_CALLBACK(ui_on_save_clicked), app);
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(save_row), "Write keys to disk");
    adw_action_row_add_suffix(save_row, save);
    adw_action_row_set_activatable_widget(save_row, save);
    adw_preferences_group_add(actions, GTK_WIDGET(save_row));
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), group);
    adw_preferences_page_add(ADW_PREFERENCES_PAGE(page), actions);
    ui_expand_fill(page);
    return page;
}
#endif

#ifndef HAVE_LIBADWAITA
static GtkWidget *ui_make_provider_page_gtk(ui_app_t *app)
{
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, UI_SPACING);
    GtkWidget *scroll = gtk_scrolled_window_new();
    GtkWidget *save = gtk_button_new_with_label("Save keys");
    size_t i;

    gtk_widget_set_margin_top(box, UI_MARGIN);
    gtk_widget_set_margin_bottom(box, UI_MARGIN);
    gtk_widget_set_margin_start(box, UI_MARGIN);
    gtk_widget_set_margin_end(box, UI_MARGIN);
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++)
        gtk_box_append(GTK_BOX(box), ui_make_provider_row(app, (provider_id_t)i));
    gtk_widget_add_css_class(save, "suggested-action");
    g_signal_connect(save, "clicked", G_CALLBACK(ui_on_save_clicked), app);
    gtk_box_append(GTK_BOX(box), save);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll), box);
    ui_expand_fill(scroll);
    return scroll;
}
#endif

static GtkWidget *ui_make_provider_row(ui_app_t *app, provider_id_t id)
{
#ifdef HAVE_LIBADWAITA
    return ui_make_provider_expander_adw(app, id);
#else
    return ui_make_provider_expander_gtk(app, id);
#endif
}

#ifdef HAVE_LIBADWAITA
static GtkWidget *ui_make_provider_expander_adw(ui_app_t *app, provider_id_t id)
{
    GtkWidget *exp = adw_expander_row_new();

    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(exp), cfg_provider_label(id));
    adw_expander_row_set_expanded(ADW_EXPANDER_ROW(exp), id == app->cfg.active);

    app->key_entry[id] = adw_password_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->key_entry[id]), "API key");
    adw_expander_row_add_row(ADW_EXPANDER_ROW(exp), app->key_entry[id]);

    app->model_entry[id] = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->model_entry[id]), "Model");
    adw_expander_row_add_row(ADW_EXPANDER_ROW(exp), app->model_entry[id]);

    app->url_entry[id] = adw_entry_row_new();
    adw_preferences_row_set_title(ADW_PREFERENCES_ROW(app->url_entry[id]), "Base URL");
    adw_expander_row_add_row(ADW_EXPANDER_ROW(exp), app->url_entry[id]);

    app->active_btn[id] = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Active"));
    adw_expander_row_add_suffix(ADW_EXPANDER_ROW(exp), GTK_WIDGET(app->active_btn[id]));
    app->provider_exp[id] = exp;
    return exp;
}
#endif

#ifndef HAVE_LIBADWAITA
static GtkWidget *ui_make_provider_expander_gtk(ui_app_t *app, provider_id_t id)
{
    GtkWidget *exp = gtk_expander_new(cfg_provider_label(id));
    GtkWidget *grid = gtk_grid_new();

    gtk_expander_set_expanded(GTK_EXPANDER(exp), id == app->cfg.active);
    gtk_grid_set_row_spacing(GTK_GRID(grid), UI_GAP);
    gtk_grid_set_column_spacing(GTK_GRID(grid), UI_GAP);
    gtk_widget_set_margin_top(grid, UI_GAP);
    gtk_widget_set_margin_bottom(grid, UI_GAP);
    gtk_widget_set_margin_start(grid, UI_GAP);
    gtk_widget_set_margin_end(grid, UI_GAP);

    app->key_entry[id] = gtk_password_entry_new();
    gtk_password_entry_set_show_peek_icon(GTK_PASSWORD_ENTRY(app->key_entry[id]), TRUE);
    app->model_entry[id] = gtk_entry_new();
    app->url_entry[id] = gtk_entry_new();
    app->active_btn[id] = GTK_CHECK_BUTTON(gtk_check_button_new_with_label("Active"));

    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("API key"), UI_COL_LABEL, UI_ROW_KEY, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->key_entry[id], UI_COL_FIELD, UI_ROW_KEY, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Model"), UI_COL_LABEL, UI_ROW_MODEL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->model_entry[id], UI_COL_FIELD, UI_ROW_MODEL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), gtk_label_new("Base URL"), UI_COL_LABEL, UI_ROW_URL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), app->url_entry[id], UI_COL_FIELD, UI_ROW_URL, 1, 1);
    gtk_grid_attach(GTK_GRID(grid), GTK_WIDGET(app->active_btn[id]),
                    UI_COL_FIELD, UI_ROW_ACTIVE, 1, 1);
    gtk_widget_set_hexpand(app->key_entry[id], TRUE);
    gtk_expander_set_child(GTK_EXPANDER(exp), grid);
    app->provider_exp[id] = exp;
    return exp;
}
#endif

static void ui_apply_provider_chrome(ui_app_t *app, provider_id_t id)
{
    GtkWidget *exp = app->provider_exp[id];
    bool open = (id == app->cfg.active);

#ifdef HAVE_LIBADWAITA
    adw_expander_row_set_expanded(ADW_EXPANDER_ROW(exp), open);
    adw_expander_row_set_subtitle(ADW_EXPANDER_ROW(exp),
                                  app->cfg.providers[id].model);
#else
    gtk_expander_set_expanded(GTK_EXPANDER(exp), open);
#endif
}

static void ui_spread_cfg(ui_app_t *app)
{
    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
        const cfg_provider_t *row = &app->cfg.providers[i];
        gtk_editable_set_text(GTK_EDITABLE(app->key_entry[i]), row->api_key);
        gtk_editable_set_text(GTK_EDITABLE(app->model_entry[i]), row->model);
        gtk_editable_set_text(GTK_EDITABLE(app->url_entry[i]), row->base_url);
        gtk_check_button_set_active(app->active_btn[i], (provider_id_t)i == app->cfg.active);
        ui_apply_provider_chrome(app, (provider_id_t)i);
    }
}

static void ui_collect_cfg(ui_app_t *app)
{
    size_t i;
    for (i = 0; i < (size_t)PROVIDER_COUNT; i++) {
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
    gtk_text_buffer_insert(app->log, &end, "\n", -1);
}

static void ui_set_status(ui_app_t *app, const char *text)
{
    gtk_label_set_text(GTK_LABEL(app->status), text);
}

static void ui_on_toggle_clicked(GtkButton *btn, gpointer user)
{
    (void)btn;
    ui_toggle_capture((ui_app_t *)user);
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
        app->poll_id = g_timeout_add(UI_POLL_MS, ui_poll_chunks, app);
        gtk_button_set_label(GTK_BUTTON(app->toggle), UI_LABEL_PAUSE);
        ui_set_status(app, "Capturing");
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
    if (msg->status == PROV_OK && msg->result.text[0] != '\0')
        ui_append_line(msg->app, msg->result.text);
    else if (msg->result.errmsg[0] != '\0')
        ui_append_line(msg->app, msg->result.errmsg);
    else
        ui_append_line(msg->app, "error: transcription failed");
    g_free(msg);
    return G_SOURCE_REMOVE;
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
    ui_set_status(app, "Saved");
}

static gboolean ui_on_close(GtkWindow *win, gpointer user)
{
    (void)win;
    ui_app_t *app = user;
    if (app->poll_id != 0)
        g_source_remove(app->poll_id);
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
