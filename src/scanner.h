/* Background directory scanning. */
#pragma once

#include "app.h"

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

/* Scans app->current_path on a worker thread; the result is handed to
 * ui_show_scan() on the main loop unless a newer scan started meanwhile. */
void start_scan(App *app);
