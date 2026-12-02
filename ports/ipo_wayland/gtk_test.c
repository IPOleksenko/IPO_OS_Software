#include <gtk/gtk.h>
#include <stdio.h>

static gboolean on_draw(GtkWidget *w, cairo_t *cr, gpointer data) {
    (void)data;
    int width = gtk_widget_get_allocated_width(w);
    int height = gtk_widget_get_allocated_height(w);
    cairo_set_source_rgb(cr, 0.12, 0.14, 0.18);
    cairo_paint(cr);

    cairo_set_source_rgb(cr, 0.20, 0.55, 0.95);
    cairo_rectangle(cr, 20, 20, width - 40, height - 40);
    cairo_fill(cr);

    cairo_set_source_rgb(cr, 1.0, 1.0, 1.0);
    cairo_select_font_face(cr, "sans-serif", CAIRO_FONT_SLANT_NORMAL, CAIRO_FONT_WEIGHT_BOLD);
    cairo_set_font_size(cr, 24.0);
    cairo_move_to(cr, 40, 80);
    cairo_show_text(cr, "GTK3 + Wayland on IPO_OS!");
    return FALSE;
}

int main(int argc, char **argv) {
    printf("[gtk_test] starting gtk_init...\n");
    fflush(stdout);
    gtk_init(&argc, &argv);
    GtkWidget *win = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(win), "GTK3 on IPO_OS");
    gtk_window_set_default_size(GTK_WINDOW(win), 640, 400);
    g_signal_connect(win, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_add(GTK_CONTAINER(win), box);

    GtkWidget *area = gtk_drawing_area_new();
    gtk_widget_set_size_request(area, 640, 320);
    g_signal_connect(area, "draw", G_CALLBACK(on_draw), NULL);
    gtk_box_pack_start(GTK_BOX(box), area, TRUE, TRUE, 0);

    GtkWidget *btn = gtk_button_new_with_label("Hello IPO_OS GTK3 Button");
    gtk_box_pack_start(GTK_BOX(box), btn, FALSE, FALSE, 8);

    gtk_widget_show_all(win);
    printf("[gtk_test] entering gtk_main...\n");
    fflush(stdout);
    gtk_main();
    return 0;
}
