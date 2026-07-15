#include "ui.h"
#include "delete.h"

#include <string.h>

/* App-wide styling: slim rounded size bars (colored by share of the
 * folder total), hover-highlighted rows, delete buttons that fade in. */
static const char *APP_CSS =
    "listbox.content-list { background: transparent; }"
    "listbox.content-list > row { border-radius: 10px; margin: 1px 10px; }"
    "listbox.content-list > row:hover { background: alpha(currentColor, 0.06); }"
    ".delete-btn { opacity: 0.35; }"
    "row:hover .delete-btn, .delete-btn:focus { opacity: 1; }"
    "progressbar.size-bar trough { min-height: 8px; border-radius: 8px; }"
    "progressbar.size-bar trough progress { min-height: 8px; border-radius: 8px; }"
    "progressbar.size-mid trough progress { background-color: @warning_color; }"
    "progressbar.size-high trough progress { background-color: @error_color; }"
    ".pct-label { opacity: 0.55; font-size: 85%; }"
    ".size-label { font-feature-settings: 'tnum'; }";

/* Takes ownership of `path`; remembers the old path in the history. */
static void navigate_to(App *app, char *path)
{
    g_ptr_array_add(app->history, app->current_path);
    app->current_path = path;
    gtk_widget_set_sensitive(app->back_btn, TRUE);
    start_scan(app);
}

static void go_back(GtkButton *btn, gpointer data)
{
    App *app = data;
    if (app->history->len == 0)
        return;
    g_free(app->current_path);
    app->current_path = g_ptr_array_steal_index(app->history,
                                                app->history->len - 1);
    gtk_widget_set_sensitive(app->back_btn, app->history->len > 0);
    start_scan(app);
}

static void go_up(GtkButton *btn, gpointer data)
{
    App *app = data;
    if (strcmp(app->current_path, "/") == 0)
        return;
    navigate_to(app, g_path_get_dirname(app->current_path));
}

static void rescan(GtkButton *btn, gpointer data)
{
    start_scan(data);
}

static void row_activated(GtkListBox *list, GtkListBoxRow *row, gpointer data)
{
    App *app = data;
    if (!g_object_get_data(G_OBJECT(row), "is-dir"))
        return;
    const char *name = g_object_get_data(G_OBJECT(row), "entry-name");
    navigate_to(app, g_build_filename(app->current_path, name, NULL));
}

static GtkWidget *make_row(App *app, const Entry *e,
                           guint64 largest, guint64 total)
{
    double share = total ? (double)e->size / (double)total : 0.0;

    GtkWidget *row = gtk_list_box_row_new();
    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 12);
    gtk_widget_set_margin_start(box, 10);
    gtk_widget_set_margin_end(box, 10);
    gtk_widget_set_margin_top(box, 6);
    gtk_widget_set_margin_bottom(box, 6);

    GtkWidget *icon = gtk_image_new_from_icon_name(
        e->is_dir ? "folder-symbolic" : "text-x-generic-symbolic");

    GtkWidget *name = gtk_label_new(e->name);
    gtk_label_set_xalign(GTK_LABEL(name), 0.0);
    gtk_label_set_ellipsize(GTK_LABEL(name), PANGO_ELLIPSIZE_MIDDLE);
    gtk_widget_set_hexpand(name, TRUE);

    char *pct_str = g_strdup_printf("%.1f %%", share * 100.0);
    GtkWidget *pct = gtk_label_new(pct_str);
    g_free(pct_str);
    gtk_label_set_xalign(GTK_LABEL(pct), 1.0);
    gtk_label_set_width_chars(GTK_LABEL(pct), 7);
    gtk_widget_add_css_class(pct, "pct-label");

    GtkWidget *bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(bar, 160, -1);
    gtk_widget_set_valign(bar, GTK_ALIGN_CENTER);
    gtk_widget_add_css_class(bar, "size-bar");
    if (share >= 0.35)
        gtk_widget_add_css_class(bar, "size-high");
    else if (share >= 0.15)
        gtk_widget_add_css_class(bar, "size-mid");
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),
        largest ? (double)e->size / (double)largest : 0.0);

    char *size_str = g_format_size(e->size);
    GtkWidget *size = gtk_label_new(size_str);
    g_free(size_str);
    gtk_label_set_xalign(GTK_LABEL(size), 1.0);
    gtk_label_set_width_chars(GTK_LABEL(size), 10);
    gtk_widget_add_css_class(size, "size-label");

    GtkWidget *del = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_add_css_class(del, "flat");
    gtk_widget_add_css_class(del, "delete-btn");
    gtk_widget_set_valign(del, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(del, "Delete");
    g_object_set_data_full(G_OBJECT(del), "entry-name",
                           g_strdup(e->name), g_free);
    g_signal_connect(del, "clicked", G_CALLBACK(delete_clicked), app);

    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), name);
    gtk_box_append(GTK_BOX(box), pct);
    gtk_box_append(GTK_BOX(box), bar);
    gtk_box_append(GTK_BOX(box), size);
    gtk_box_append(GTK_BOX(box), del);
    gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), box);

    g_object_set_data_full(G_OBJECT(row), "entry-name",
                           g_strdup(e->name), g_free);
    g_object_set_data(G_OBJECT(row), "is-dir",
                      GINT_TO_POINTER(e->is_dir));
    if (!e->is_dir)
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
    return row;
}

void ui_show_scan(App *app, Scan *s)
{
    GtkWidget *child;
    while ((child = gtk_widget_get_first_child(GTK_WIDGET(app->list))))
        gtk_list_box_remove(app->list, child);

    guint64 largest = 0;
    for (guint i = 0; i < s->entries->len; i++) {
        Entry *e = g_ptr_array_index(s->entries, i);
        if (e->size > largest)
            largest = e->size;
    }
    for (guint i = 0; i < s->entries->len; i++)
        gtk_list_box_append(app->list,
            make_row(app, g_ptr_array_index(s->entries, i),
                     largest, s->total));

    if (s->entries->len == 0) {
        GtkWidget *row = gtk_list_box_row_new();
        gtk_list_box_row_set_activatable(GTK_LIST_BOX_ROW(row), FALSE);
        GtkWidget *lbl = gtk_label_new("This folder is empty");
        gtk_widget_add_css_class(lbl, "dim-label");
        gtk_widget_set_margin_top(lbl, 36);
        gtk_widget_set_margin_bottom(lbl, 36);
        gtk_list_box_row_set_child(GTK_LIST_BOX_ROW(row), lbl);
        gtk_list_box_append(app->list, row);
    }

    char *total_str = g_format_size(s->total);
    char *free_str  = g_format_size(s->fs_free);
    char *status = g_strdup_printf("%u items · total %s · free on disk: %s",
                                   s->entries->len, total_str, free_str);
    gtk_label_set_text(app->status_label, status);
    g_free(status);
    g_free(total_str);
    g_free(free_str);

    gtk_spinner_stop(app->spinner);
    gtk_widget_set_sensitive(app->up_btn,
                             strcmp(app->current_path, "/") != 0);
}

/* Keyboard shortcuts (Alt+Left, Alt+Up, F5/Ctrl+R, Ctrl+Q) */

static void act_back(GSimpleAction *a, GVariant *p, gpointer data)
{
    go_back(NULL, data);
}

static void act_up(GSimpleAction *a, GVariant *p, gpointer data)
{
    go_up(NULL, data);
}

static void act_refresh(GSimpleAction *a, GVariant *p, gpointer data)
{
    start_scan(data);
}

static void act_quit(GSimpleAction *a, GVariant *p, gpointer data)
{
    App *app = data;
    gtk_window_destroy(app->win);
}

void ui_build(App *app, GtkApplication *gapp)
{
    GtkCssProvider *css = gtk_css_provider_new();
    gtk_css_provider_load_from_string(css, APP_CSS);
    gtk_style_context_add_provider_for_display(gdk_display_get_default(),
        GTK_STYLE_PROVIDER(css), GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref(css);

    GtkWidget *win = gtk_application_window_new(gapp);
    app->win = GTK_WINDOW(win);
    gtk_window_set_title(app->win, "DiskHound");
    gtk_window_set_default_size(app->win, 760, 580);

    static const GActionEntry actions[] = {
        { .name = "back",    .activate = act_back    },
        { .name = "up",      .activate = act_up      },
        { .name = "refresh", .activate = act_refresh },
        { .name = "quit",    .activate = act_quit    },
    };
    g_action_map_add_action_entries(G_ACTION_MAP(gapp), actions,
                                    G_N_ELEMENTS(actions), app);
    gtk_application_set_accels_for_action(gapp, "app.back",
        (const char *[]){ "<Alt>Left", NULL });
    gtk_application_set_accels_for_action(gapp, "app.up",
        (const char *[]){ "<Alt>Up", NULL });
    gtk_application_set_accels_for_action(gapp, "app.refresh",
        (const char *[]){ "F5", "<Control>r", NULL });
    gtk_application_set_accels_for_action(gapp, "app.quit",
        (const char *[]){ "<Control>q", NULL });

    GtkWidget *header = gtk_header_bar_new();
    gtk_window_set_titlebar(app->win, header);

    app->back_btn = gtk_button_new_from_icon_name("go-previous-symbolic");
    gtk_widget_set_tooltip_text(app->back_btn, "Back");
    gtk_widget_set_sensitive(app->back_btn, FALSE);
    g_signal_connect(app->back_btn, "clicked", G_CALLBACK(go_back), app);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), app->back_btn);

    app->up_btn = gtk_button_new_from_icon_name("go-up-symbolic");
    gtk_widget_set_tooltip_text(app->up_btn, "Parent folder");
    g_signal_connect(app->up_btn, "clicked", G_CALLBACK(go_up), app);
    gtk_header_bar_pack_start(GTK_HEADER_BAR(header), app->up_btn);

    GtkWidget *refresh = gtk_button_new_from_icon_name("view-refresh-symbolic");
    gtk_widget_set_tooltip_text(refresh, "Rescan");
    g_signal_connect(refresh, "clicked", G_CALLBACK(rescan), app);
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), refresh);

    app->spinner = GTK_SPINNER(gtk_spinner_new());
    gtk_header_bar_pack_end(GTK_HEADER_BAR(header), GTK_WIDGET(app->spinner));

    GtkWidget *title_box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_widget_set_valign(title_box, GTK_ALIGN_CENTER);
    GtkWidget *title = gtk_label_new("DiskHound");
    gtk_widget_add_css_class(title, "title");
    app->path_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(app->path_label), "subtitle");
    gtk_label_set_ellipsize(app->path_label, PANGO_ELLIPSIZE_START);
    gtk_box_append(GTK_BOX(title_box), title);
    gtk_box_append(GTK_BOX(title_box), GTK_WIDGET(app->path_label));
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header), title_box);

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    app->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_widget_add_css_class(GTK_WIDGET(app->list), "content-list");
    gtk_list_box_set_selection_mode(app->list, GTK_SELECTION_NONE);
    g_signal_connect(app->list, "row-activated",
                     G_CALLBACK(row_activated), app);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  GTK_WIDGET(app->list));
    gtk_box_append(GTK_BOX(vbox), scroll);

    app->status_label = GTK_LABEL(gtk_label_new(""));
    gtk_widget_add_css_class(GTK_WIDGET(app->status_label), "dim-label");
    gtk_label_set_xalign(app->status_label, 0.0);
    gtk_widget_set_margin_start(GTK_WIDGET(app->status_label), 10);
    gtk_widget_set_margin_top(GTK_WIDGET(app->status_label), 6);
    gtk_widget_set_margin_bottom(GTK_WIDGET(app->status_label), 6);
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(app->status_label));

    gtk_window_set_child(app->win, vbox);
    gtk_window_present(app->win);
}
