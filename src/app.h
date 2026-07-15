/* Shared application state, passed to every module. */
#pragma once

#include <gtk/gtk.h>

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
