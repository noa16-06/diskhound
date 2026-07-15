/* Deleting entries (move to trash or delete permanently). */
#pragma once

#include "app.h"

/* "clicked" handler for a row's trash button; expects the entry's file
 * name as "entry-name" object data on the button and the App* as data.
 * Asks for confirmation before touching anything. */
void delete_clicked(GtkButton *btn, gpointer data);
