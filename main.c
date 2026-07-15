/* DiskHound — sniffs out what's eating your disk space.
 *
 * GTK4 UI: lists every entry in the current folder with its recursively
 * computed size, sorted largest-first. Click a folder to descend, use the
 * arrows in the header bar to go back or up. Scanning runs in a worker
 * thread so the UI stays responsive.
 */

#include <gtk/gtk.h>
#include <dirent.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

typedef struct {
    GtkWindow  *win;
    GtkListBox *list;
    GtkLabel   *path_label;
    GtkLabel   *status_label;
    GtkSpinner *spinner;
    GtkWidget  *up_btn;
    GtkWidget  *back_btn;
    GPtrArray  *history;      /* visited paths (char*), for Back */
    char       *current_path;
    gint        generation;   /* invalidates results of stale scans */
} App;

typedef struct {
    char    *name;
    guint64  size;
    gboolean is_dir;
} Entry;

typedef struct {
    App       *app;
    char      *path;
    gint       generation;
    GPtrArray *entries;   /* Entry* */
    guint64    total;
    guint64    fs_free;
} Scan;

static void start_scan(App *app);

static void entry_free(gpointer p)
{
    Entry *e = p;
    g_free(e->name);
    g_free(e);
}

/* Actual disk usage (st_blocks); symlinks are not followed. */
static guint64 dir_size(const char *path)
{
    guint64 total = 0;
    DIR *d = opendir(path);
    if (!d)
        return 0;

    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        char *child = g_build_filename(path, de->d_name, NULL);
        struct stat st;
        if (lstat(child, &st) == 0) {
            total += (guint64)st.st_blocks * 512;
            if (S_ISDIR(st.st_mode))
                total += dir_size(child);
        }
        g_free(child);
    }
    closedir(d);
    return total;
}

static gint cmp_size_desc(gconstpointer a, gconstpointer b)
{
    const Entry *ea = *(Entry *const *)a;
    const Entry *eb = *(Entry *const *)b;
    if (eb->size != ea->size)
        return (eb->size > ea->size) ? 1 : -1;
    return g_utf8_collate(ea->name, eb->name);
}

static void scan_free(Scan *s)
{
    g_ptr_array_unref(s->entries);
    g_free(s->path);
    g_free(s);
}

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

static void row_activated(GtkListBox *list, GtkListBoxRow *row, gpointer data)
{
    App *app = data;
    if (!g_object_get_data(G_OBJECT(row), "is-dir"))
        return;
    const char *name = g_object_get_data(G_OBJECT(row), "entry-name");
    navigate_to(app, g_build_filename(app->current_path, name, NULL));
}

/* ---- Deleting ---- */

typedef struct {
    App     *app;
    char    *path;
    gboolean ok;
} DeleteReq;

static gboolean remove_tree(const char *path)
{
    struct stat st;
    if (lstat(path, &st) != 0)
        return FALSE;
    if (!S_ISDIR(st.st_mode))
        return unlink(path) == 0;

    DIR *d = opendir(path);
    if (!d)
        return FALSE;
    gboolean ok = TRUE;
    struct dirent *de;
    while ((de = readdir(d))) {
        if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
            continue;
        char *child = g_build_filename(path, de->d_name, NULL);
        if (!remove_tree(child))
            ok = FALSE;
        g_free(child);
    }
    closedir(d);
    if (rmdir(path) != 0)
        ok = FALSE;
    return ok;
}

static gboolean delete_done(gpointer data)
{
    DeleteReq *req = data;
    if (!req->ok) {
        GtkAlertDialog *dlg = gtk_alert_dialog_new(
            "Could not (fully) delete “%s”.",
            req->path);
        gtk_alert_dialog_set_detail(dlg,
            "You probably lack permission for some of the files.");
        gtk_alert_dialog_show(dlg, req->app->win);
        g_object_unref(dlg);
    }
    start_scan(req->app);
    g_free(req->path);
    g_free(req);
    return G_SOURCE_REMOVE;
}

static gpointer delete_thread(gpointer data)
{
    DeleteReq *req = data;
    req->ok = remove_tree(req->path);
    g_idle_add(delete_done, req);
    return NULL;
}

static void on_delete_choice(GObject *src, GAsyncResult *res, gpointer data)
{
    DeleteReq *req = data;
    int choice = gtk_alert_dialog_choose_finish(GTK_ALERT_DIALOG(src),
                                                res, NULL);
    if (choice == 1) {                       /* move to trash */
        GFile *f = g_file_new_for_path(req->path);
        GError *err = NULL;
        if (!g_file_trash(f, NULL, &err)) {
            GtkAlertDialog *dlg = gtk_alert_dialog_new(
                "Could not move to trash.");
            gtk_alert_dialog_set_detail(dlg, err->message);
            gtk_alert_dialog_show(dlg, req->app->win);
            g_object_unref(dlg);
            g_error_free(err);
        }
        g_object_unref(f);
        start_scan(req->app);
    } else if (choice == 2) {                /* delete permanently */
        gtk_label_set_text(req->app->status_label, "Deleting…");
        gtk_spinner_start(req->app->spinner);
        g_thread_unref(g_thread_new("delete", delete_thread, req));
        return;                              /* req lives on in the thread */
    }
    g_free(req->path);
    g_free(req);
}

static void delete_clicked(GtkButton *btn, gpointer data)
{
    App *app = data;
    const char *name = g_object_get_data(G_OBJECT(btn), "entry-name");

    DeleteReq *req = g_new0(DeleteReq, 1);
    req->app  = app;
    req->path = g_build_filename(app->current_path, name, NULL);

    GtkAlertDialog *dlg = gtk_alert_dialog_new("Delete “%s”?", name);
    gtk_alert_dialog_set_detail(dlg,
        "“Delete permanently” removes the entry and all its contents "
        "irreversibly and frees the space immediately. Moving to trash "
        "does not free any space yet.");
    const char *buttons[] = { "Cancel", "Move to trash",
                              "Delete permanently", NULL };
    gtk_alert_dialog_set_buttons(dlg, buttons);
    gtk_alert_dialog_set_cancel_button(dlg, 0);
    gtk_alert_dialog_set_default_button(dlg, 0);
    gtk_alert_dialog_choose(dlg, app->win, NULL, on_delete_choice, req);
    g_object_unref(dlg);
}

static GtkWidget *make_row(App *app, const Entry *e, guint64 largest)
{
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

    GtkWidget *bar = gtk_progress_bar_new();
    gtk_widget_set_size_request(bar, 160, -1);
    gtk_widget_set_valign(bar, GTK_ALIGN_CENTER);
    gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(bar),
        largest ? (double)e->size / (double)largest : 0.0);

    char *size_str = g_format_size(e->size);
    GtkWidget *size = gtk_label_new(size_str);
    g_free(size_str);
    gtk_label_set_xalign(GTK_LABEL(size), 1.0);
    gtk_label_set_width_chars(GTK_LABEL(size), 10);

    GtkWidget *del = gtk_button_new_from_icon_name("user-trash-symbolic");
    gtk_widget_add_css_class(del, "flat");
    gtk_widget_set_valign(del, GTK_ALIGN_CENTER);
    gtk_widget_set_tooltip_text(del, "Delete");
    g_object_set_data_full(G_OBJECT(del), "entry-name",
                           g_strdup(e->name), g_free);
    g_signal_connect(del, "clicked", G_CALLBACK(delete_clicked), app);

    gtk_box_append(GTK_BOX(box), icon);
    gtk_box_append(GTK_BOX(box), name);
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

static gboolean scan_done(gpointer data)
{
    Scan *s = data;
    App *app = s->app;

    if (s->generation != g_atomic_int_get(&app->generation)) {
        scan_free(s);
        return G_SOURCE_REMOVE;
    }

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
            make_row(app, g_ptr_array_index(s->entries, i), largest));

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
    scan_free(s);
    return G_SOURCE_REMOVE;
}

static gpointer scan_thread(gpointer data)
{
    Scan *s = data;

    DIR *d = opendir(s->path);
    if (d) {
        struct dirent *de;
        while ((de = readdir(d))) {
            if (!strcmp(de->d_name, ".") || !strcmp(de->d_name, ".."))
                continue;
            if (s->generation != g_atomic_int_get(&s->app->generation))
                break;   /* user already navigated elsewhere — bail out */

            char *child = g_build_filename(s->path, de->d_name, NULL);
            struct stat st;
            if (lstat(child, &st) == 0) {
                Entry *e = g_new0(Entry, 1);
                e->name   = g_strdup(de->d_name);
                e->is_dir = S_ISDIR(st.st_mode);
                e->size   = (guint64)st.st_blocks * 512;
                if (e->is_dir)
                    e->size += dir_size(child);
                s->total += e->size;
                g_ptr_array_add(s->entries, e);
            }
            g_free(child);
        }
        closedir(d);
    }
    g_ptr_array_sort(s->entries, cmp_size_desc);

    struct statvfs vfs;
    if (statvfs(s->path, &vfs) == 0)
        s->fs_free = (guint64)vfs.f_bavail * vfs.f_frsize;

    g_idle_add(scan_done, s);
    return NULL;
}

static void start_scan(App *app)
{
    g_atomic_int_inc(&app->generation);

    Scan *s = g_new0(Scan, 1);
    s->app        = app;
    s->path       = g_strdup(app->current_path);
    s->generation = g_atomic_int_get(&app->generation);
    s->entries    = g_ptr_array_new_with_free_func(entry_free);

    gtk_label_set_text(app->path_label, app->current_path);
    gtk_label_set_text(app->status_label, "Scanning…");
    gtk_spinner_start(app->spinner);

    GThread *t = g_thread_new("scan", scan_thread, s);
    g_thread_unref(t);
}

static void go_up(GtkButton *btn, gpointer data)
{
    App *app = data;
    navigate_to(app, g_path_get_dirname(app->current_path));
}

static void rescan(GtkButton *btn, gpointer data)
{
    start_scan(data);
}

static void activate(GtkApplication *gapp, gpointer user_data)
{
    App *app = g_new0(App, 1);
    app->current_path = g_strdup(g_get_home_dir());
    app->history = g_ptr_array_new_with_free_func(g_free);

    GtkWidget *win = gtk_application_window_new(gapp);
    app->win = GTK_WINDOW(win);
    gtk_window_set_title(app->win, "DiskHound");
    gtk_window_set_default_size(app->win, 720, 560);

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

    app->path_label = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_ellipsize(app->path_label, PANGO_ELLIPSIZE_START);
    gtk_header_bar_set_title_widget(GTK_HEADER_BAR(header),
                                    GTK_WIDGET(app->path_label));

    GtkWidget *vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);

    app->list = GTK_LIST_BOX(gtk_list_box_new());
    gtk_list_box_set_selection_mode(app->list, GTK_SELECTION_NONE);
    g_signal_connect(app->list, "row-activated",
                     G_CALLBACK(row_activated), app);

    GtkWidget *scroll = gtk_scrolled_window_new();
    gtk_widget_set_vexpand(scroll, TRUE);
    gtk_scrolled_window_set_child(GTK_SCROLLED_WINDOW(scroll),
                                  GTK_WIDGET(app->list));
    gtk_box_append(GTK_BOX(vbox), scroll);

    app->status_label = GTK_LABEL(gtk_label_new(""));
    gtk_label_set_xalign(app->status_label, 0.0);
    gtk_widget_set_margin_start(GTK_WIDGET(app->status_label), 10);
    gtk_widget_set_margin_top(GTK_WIDGET(app->status_label), 6);
    gtk_widget_set_margin_bottom(GTK_WIDGET(app->status_label), 6);
    gtk_box_append(GTK_BOX(vbox), GTK_WIDGET(app->status_label));

    gtk_window_set_child(app->win, vbox);
    gtk_window_present(app->win);
    start_scan(app);
}

int main(int argc, char **argv)
{
    GtkApplication *gapp = gtk_application_new("io.github.diskhound",
                                               G_APPLICATION_DEFAULT_FLAGS);
    g_signal_connect(gapp, "activate", G_CALLBACK(activate), NULL);
    int status = g_application_run(G_APPLICATION(gapp), argc, argv);
    g_object_unref(gapp);
    return status;
}
