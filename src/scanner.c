#include "scanner.h"
#include "ui.h"

#include <dirent.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/statvfs.h>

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

static gboolean scan_done(gpointer data)
{
    Scan *s = data;
    if (s->generation == g_atomic_int_get(&s->app->generation))
        ui_show_scan(s->app, s);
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

void start_scan(App *app)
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
