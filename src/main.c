/* DiskHound — sniffs out what's eating your disk space.
 *
 * Entry point: sets up the GtkApplication and initial state; everything
 * else lives in ui.c (window & rows), scanner.c (size computation on a
 * worker thread), and delete.c (trash / permanent delete).
 */

#include "app.h"
#include "scanner.h"
#include "ui.h"

static void activate(GtkApplication *gapp, gpointer user_data)
{
    App *app = g_new0(App, 1);
    app->current_path = g_strdup(g_get_home_dir());
    app->history = g_ptr_array_new_with_free_func(g_free);

    ui_build(app, gapp);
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
