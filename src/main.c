/*
 * Copyright © 2009-2018 Siyan Panayotov <contact@siyanpanayotov.com>
 *
 * This file is part of Viewnior.
 *
 * Viewnior is free software: you can redistribute it and/or modify
 * it under the terms of the GNU General Public License as published by
 * the Free Software Foundation, either version 3 of the License, or
 * (at your option) any later version.
 *
 * Viewnior is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the
 * GNU General Public License for more details.
 *
 * You should have received a copy of the GNU General Public License
 * along with Viewnior.  If not, see <http://www.gnu.org/licenses/>.
 */

#include <config.h>
#include <glib/gi18n.h>
#include <locale.h>

#include "vnr-prefs.h"
#include "vnr-window.h"

/* The first file on the command line. It is decoded on another thread while GTK
 * is starting up, which takes about as long. */
static char *first_path;
static VnrImage *first_image;

static const GOptionEntry options[] = {
    { "version", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Show version information and exit"), NULL },
    { "slideshow", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Show in slideshow mode"), NULL },
    { "fullscreen", 0, 0, G_OPTION_ARG_NONE, NULL, N_("Show in fullscreen mode"), NULL },
    { G_OPTION_REMAINING, 0, 0, G_OPTION_ARG_FILENAME_ARRAY, NULL, NULL, N_("[FILE]") },
    { NULL }
};

static const struct {
    const char *action;
    const char *accels[4];
} shortcuts[] = {
    { "win.open", { "<Control>o" } },
    { "win.open-dir", { "<Control>f" } },
    { "win.save", { "<Control>s" } },
    { "win.close", { "<Control>w" } },
    { "win.properties", { "<Alt>Return" } },
    { "win.zoom-in", { "<Control>plus", "<Control>equal", "<Control>KP_Add" } },
    { "win.zoom-out", { "<Control>minus", "<Control>KP_Subtract" } },
    { "win.zoom-normal", { "<Control>0", "<Control>KP_0" } },
    { "win.fullscreen", { "F11" } },
    { "win.slideshow", { "F5" } },
    { "win.rotate-cw", { "<Control>r" } },
    { "win.rotate-ccw", { "<Control><Shift>r" } },
    { "win.previous", { "<Alt>Left" } },
    { "win.next", { "<Alt>Right" } },
    { "win.first", { "<Alt>Home" } },
    { "win.last", { "<Alt>End" } },
};

typedef GtkApplication VnrApplication;
typedef GtkApplicationClass VnrApplicationClass;
static GType vnr_application_get_type (void);
G_DEFINE_TYPE (VnrApplication, vnr_application, GTK_TYPE_APPLICATION)

/* GTK draws with OpenGL or Vulkan by default. An animated zoom needs that to be
 * fluent, but setting it up takes longer than opening an image. Without the
 * animation, drawing on the CPU is preferred, as it is fast enough for monitors
 * with up to this many pixels. */
#define MAX_PIXELS_FOR_CPU (2560 * 1600)

/* The environment variables GSK_RENDERER and LANGUAGE as they were */
static char *system_renderer;
static char *system_language;
static gboolean choose_renderer;

/* These two must run while there is only one thread, since they change the
 * environment. */

static void
select_renderer (void)
{
    const char *renderer = g_getenv ("VIEWNIOR_RENDERER");

    system_renderer = g_strdup (g_getenv ("GSK_RENDERER"));
    choose_renderer = !renderer && !vnr_prefs_get ()->smooth_zoom;
    if (choose_renderer)
        renderer = "cairo";
    if (renderer)
        g_setenv ("GSK_RENDERER", renderer, TRUE);
}

/* Gettext looks at LANGUAGE for every text, so it has to stay set. The other
 * settings of the locale, such as the format of dates, aren't affected. */
static void
select_language (void)
{
    const char *language = vnr_prefs_get ()->language;
    const char *locale;

    system_language = g_strdup (g_getenv ("LANGUAGE"));
    if (*language)
        g_setenv ("LANGUAGE", language, TRUE);

    setlocale (LC_ALL, "");
    /* LANGUAGE has no effect in the "C" and "C.UTF-8" locales */
    locale = setlocale (LC_MESSAGES, NULL);
    if (*language && locale[0] == 'C' && (!locale[1] || locale[1] == '.'))
        setlocale (LC_MESSAGES, "en_US.UTF-8");
    /* GTK would set it once more */
    gtk_disable_setlocale ();
}

static void
check_monitors (void)
{
    GListModel *monitors = gdk_display_get_monitors (gdk_display_get_default ());
    double largest = 0;

    for (guint i = 0; i < g_list_model_get_n_items (monitors); i++)
    {
        GdkMonitor *monitor = g_list_model_get_item (monitors, i);
        GdkRectangle area;
#if GTK_CHECK_VERSION (4, 14, 0)
        double scale = gdk_monitor_get_scale (monitor);
#else
        double scale = gdk_monitor_get_scale_factor (monitor);
#endif

        gdk_monitor_get_geometry (monitor, &area);
        largest = MAX (largest, area.width * scale * area.height * scale);
        g_object_unref (monitor);
    }

    if (largest <= MAX_PIXELS_FOR_CPU)
        return;
    if (system_renderer)
        g_setenv ("GSK_RENDERER", system_renderer, TRUE);
    else
        g_unsetenv ("GSK_RENDERER");
}

/* Only runs in the first process. Later ones hand over their files to it. */
static void
vnr_application_startup (GApplication *application)
{
    GtkApplication *app = GTK_APPLICATION (application);
    GtkCssProvider *provider;
    const char *language = vnr_prefs_get ()->language;

    if (first_path && !g_file_test (first_path, G_FILE_TEST_IS_DIR))
        first_image = vnr_image_load (first_path);

    /* This is where GTK gets initialized */
    G_APPLICATION_CLASS (vnr_application_parent_class)->startup (application);

    if (choose_renderer)
        check_monitors ();
    /* GTK goes by the locale, not by LANGUAGE */
    if (*language)
        gtk_widget_set_default_direction (g_str_equal (language, "ar")
                                          || g_str_equal (language, "he")
                                          ? GTK_TEXT_DIR_RTL : GTK_TEXT_DIR_LTR);
    /* For programs that are started from here, which this must not affect */
    g_object_set_data (G_OBJECT (app), "system-renderer", system_renderer);
    g_object_set_data (G_OBJECT (app), "system-language", system_language);

    provider = gtk_css_provider_new ();
    gtk_css_provider_load_from_resource (provider, RESOURCE_PATH "/style.css");
    gtk_style_context_add_provider_for_display (gdk_display_get_default (),
                                                GTK_STYLE_PROVIDER (provider),
                                                GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
    g_object_unref (provider);

    for (guint i = 0; i < G_N_ELEMENTS (shortcuts); i++)
        gtk_application_set_accels_for_action (app, shortcuts[i].action, shortcuts[i].accels);
}

static int
local_options_cb (GApplication *app, GVariantDict *dict, gpointer data)
{
    if (g_variant_dict_contains (dict, "version"))
    {
        g_print ("%s\n", PACKAGE_STRING);
        return 0;
    }

    return -1;
}

static int
command_line_cb (GApplication *app, GApplicationCommandLine *command_line, gpointer data)
{
    GVariantDict *dict = g_application_command_line_get_options_dict (command_line);
    GtkWidget *window = vnr_window_new (GTK_APPLICATION (app));
    GStrvBuilder *builder = g_strv_builder_new ();
    char **files = NULL;
    GStrv paths;

    if (g_variant_dict_lookup (dict, G_OPTION_REMAINING, "^a&ay", &files))
    {
        for (char **it = files; *it; it++)
        {
            GFile *file = g_application_command_line_create_file_for_arg (command_line, *it);
            char *path = g_file_get_path (file);

            if (path)
                g_strv_builder_add (builder, path);
            g_free (path);
            g_object_unref (file);
        }
        g_free (files);
    }
    paths = g_strv_builder_end (builder);
    g_strv_builder_unref (builder);

    /* A process that handed over its files should still run until its window is
     * closed, because scripts rely on that. */
    g_object_set_data_full (G_OBJECT (window), "command-line",
                            g_object_ref (command_line), g_object_unref);

    vnr_window_start (VNR_WINDOW (window), paths, first_image,
                      g_variant_dict_contains (dict, "fullscreen"),
                      g_variant_dict_contains (dict, "slideshow"));
    g_clear_object (&first_image);
    g_strfreev (paths);
    return 0;
}

static void
vnr_application_class_init (VnrApplicationClass *klass)
{
    G_APPLICATION_CLASS (klass)->startup = vnr_application_startup;
}

static void
vnr_application_init (VnrApplication *app)
{
}

int
main (int argc, char *argv[])
{
    GtkApplication *app;
    int status;

    select_language ();
    select_renderer ();
    bindtextdomain (GETTEXT_PACKAGE, PACKAGE_LOCALE_DIR);
    bind_textdomain_codeset (GETTEXT_PACKAGE, "UTF-8");
    textdomain (GETTEXT_PACKAGE);

    for (int i = 1; i < argc && !first_path; i++)
        if (argv[i][0] != '-')
        {
            GFile *file = g_file_new_for_commandline_arg (argv[i]);

            first_path = g_file_get_path (file);
            g_object_unref (file);
        }

    app = g_object_new (vnr_application_get_type (),
                        "application-id", APP_ID,
                        "flags", G_APPLICATION_HANDLES_COMMAND_LINE,
                        NULL);
    g_application_add_main_option_entries (G_APPLICATION (app), options);
    g_application_set_option_context_parameter_string (G_APPLICATION (app),
                                                       "- Elegant Image Viewer");
    g_signal_connect (app, "handle-local-options", G_CALLBACK (local_options_cb), NULL);
    g_signal_connect (app, "command-line", G_CALLBACK (command_line_cb), NULL);

    status = g_application_run (G_APPLICATION (app), argc, argv);

    g_clear_object (&first_image);
    g_free (first_path);
    g_object_unref (app);
    return status;
}
