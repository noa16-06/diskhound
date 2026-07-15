#include "delete.h"
#include "scanner.h"

#include <dirent.h>
#include <string.h>
#include <unistd.h>
#include <sys/stat.h>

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

void delete_clicked(GtkButton *btn, gpointer data)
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
