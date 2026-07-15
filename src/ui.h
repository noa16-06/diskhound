/* Window construction and presentation of scan results. */
#pragma once

#include "app.h"
#include "scanner.h"

/* Builds the window, header bar, list, and keyboard shortcuts. */
void ui_build(App *app, GtkApplication *gapp);

/* Replaces the list contents with a finished scan's entries and updates
 * the status bar. Called on the main loop; does not take ownership. */
void ui_show_scan(App *app, Scan *s);
