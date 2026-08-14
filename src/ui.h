#ifndef UI_H
#define UI_H

/* Runs the GTK4 / Libadwaita main loop. Returns the application exit
 * status. argc/argv are borrowed for gtk_init / AdwApplication. */
int ui_run(int argc, char **argv);

#endif /* UI_H */
