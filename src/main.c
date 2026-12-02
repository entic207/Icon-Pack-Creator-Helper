#include <gtk/gtk.h>
#include <glib/gstdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>

typedef struct {
    char *name;
    char *category;
    char *custom_path;
    char *symlink_target;
    gboolean is_present;
} IconEntry;

typedef struct {
    GtkWidget *window;
    GtkWidget *project_name_entry;
    GtkWidget *tree_view;
    GtkWidget *icon_view;
    GtkListStore *icon_store;
    GtkWidget *preview_row_images[6]; // 8, 16, 22, 32, 48, 64
    GtkWidget *preview_128_image;     // 128 em destaque
    GtkWidget *meta_title_label;
    GtkWidget *meta_file_label;
    GtkWidget *meta_cat_label;
    GtkWidget *progress_bar;
    GtkWidget *status_bar_label;

    GString *session_log;
    GArray *icons; // Array dinâmico de IconEntry (sem limite fixo)

    char *project_name;
    char *project_zip_path;
    char *work_dir;
    char *opened_pack_dir;
    char fallback_theme[64]; // "Papirus" ou "Oxylite"
    char *index_theme_content;
    char current_category[64];
    int selected_icon_idx;
    gboolean syncing_project_entry;
} AppState;

static AppState app;
static const int ROW_SIZES[6]    = {8, 16, 22, 32, 48, 64};
static const int EXPORT_SIZES[9] = {8, 16, 22, 24, 32, 48, 64, 128, 256};

enum {
    COL_PIXBUF = 0,
    COL_NAME,
    COL_INDEX,
    NUM_COLS
};

void populate_icon_grid(void);
void update_preview_panel(int idx);
void replace_icon_dialog(int idx);
void export_single_icon_to_dir(const char *target_theme_dir, int idx);
void build_icon_pack_directory(const char *target_theme_dir);
static gboolean repack_work_dir_to_zip(const char *zip_path, GString *err_log);

static void set_str_field(char **dst, const char *val) {
    g_free(*dst);
    *dst = g_strdup(val ? val : "");
}

static const char *safe_str(const char *s) {
    return s ? s : "";
}

static int get_icon_count(void) {
    return app.icons ? (int)app.icons->len : 0;
}

static IconEntry *get_icon_at(int idx) {
    if (!app.icons || idx < 0 || idx >= (int)app.icons->len) return NULL;
    return &g_array_index(app.icons, IconEntry, idx);
}

static void clear_icon_entry_fields(IconEntry *entry) {
    if (!entry) return;
    g_free(entry->name);
    g_free(entry->category);
    g_free(entry->custom_path);
    g_free(entry->symlink_target);
    entry->name = NULL;
    entry->category = NULL;
    entry->custom_path = NULL;
    entry->symlink_target = NULL;
    entry->is_present = FALSE;
}

static void clear_all_icons(void) {
    if (!app.icons) {
        app.icons = g_array_new(FALSE, TRUE, sizeof(IconEntry));
        return;
    }
    for (guint i = 0; i < app.icons->len; i++) {
        IconEntry *e = &g_array_index(app.icons, IconEntry, i);
        clear_icon_entry_fields(e);
    }
    if (app.icons->len > 0) {
        g_array_remove_range(app.icons, 0, app.icons->len);
    }
}

static int append_new_icon_entry(const char *name, const char *category,
                                 const char *custom_path, const char *symlink_target,
                                 gboolean is_present) {
    if (!app.icons) {
        app.icons = g_array_new(FALSE, TRUE, sizeof(IconEntry));
    }
    IconEntry item;
    item.name = g_strdup(safe_str(name));
    item.category = g_strdup(safe_str(category));
    item.custom_path = g_strdup(safe_str(custom_path));
    item.symlink_target = g_strdup(safe_str(symlink_target));
    item.is_present = is_present;

    g_array_append_val(app.icons, item);
    return (int)app.icons->len - 1;
}

static void sync_project_name_ui(void) {
    if (!app.project_name_entry) return;
    const char *cur = gtk_entry_get_text(GTK_ENTRY(app.project_name_entry));
    const char *target = safe_str(app.project_name);
    if (g_strcmp0(cur, target) != 0) {
        app.syncing_project_entry = TRUE;
        gtk_entry_set_text(GTK_ENTRY(app.project_name_entry), target);
        app.syncing_project_entry = FALSE;
    }
}

static void flush_gtk_events(void) {
    while (gtk_events_pending()) {
        gtk_main_iteration_do(FALSE);
    }
}

static void set_status(const char *msg) {
    if (app.status_bar_label) {
        gtk_label_set_text(GTK_LABEL(app.status_bar_label), msg);
    }
}

static void set_progress(double fraction, const char *text) {
    if (app.progress_bar) {
        if (fraction < 0.0) fraction = 0.0;
        if (fraction > 1.0) fraction = 1.0;
        gtk_progress_bar_set_fraction(GTK_PROGRESS_BAR(app.progress_bar), fraction);
        if (text) {
            gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress_bar), text);
        }
        flush_gtk_events();
    }
}

static void append_log(const char *msg) {
    if (!msg) return;
    if (!app.session_log) {
        app.session_log = g_string_new("");
    }
    g_string_append(app.session_log, msg);
    g_string_append_c(app.session_log, '\n');
}

static void show_error_dialog(const char *title, const char *message) {
    GtkWidget *dlg = gtk_message_dialog_new(
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        GTK_MESSAGE_ERROR,
        GTK_BUTTONS_OK,
        "%s",
        message ? message : "Erro desconhecido.");
    if (title) {
        gtk_window_set_title(GTK_WINDOW(dlg), title);
    }
    gtk_dialog_run(GTK_DIALOG(dlg));
    gtk_widget_destroy(dlg);
}

static void remove_dir_recursive(const char *path) {
    if (!path || strlen(path) == 0 || strcmp(path, "/") == 0) return;
    if (!g_file_test(path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) return;

    if (g_file_test(path, G_FILE_TEST_IS_SYMLINK) || !g_file_test(path, G_FILE_TEST_IS_DIR)) {
        unlink(path);
        return;
    }

    GDir *dir = g_dir_open(path, 0, NULL);
    if (dir) {
        const gchar *entry;
        while ((entry = g_dir_read_name(dir)) != NULL) {
            if (strcmp(entry, ".") == 0 || strcmp(entry, "..") == 0) continue;
            char *child = g_build_filename(path, entry, NULL);
            remove_dir_recursive(child);
            g_free(child);
        }
        g_dir_close(dir);
    }
    g_rmdir(path);
}

static gboolean run_command_argv(const char *const argv[], GString *out_log) {
    gchar *std_out = NULL;
    gchar *std_err = NULL;
    gint exit_status = 0;
    GError *err = NULL;

    gboolean ok = g_spawn_sync(
        NULL,
        (gchar **)argv,
        NULL,
        G_SPAWN_SEARCH_PATH,
        NULL,
        NULL,
        &std_out,
        &std_err,
        &exit_status,
        &err);

    if (!ok) {
        if (out_log) {
            g_string_append_printf(out_log, "Falha ao executar '%s': %s\n",
                                   argv[0], err ? err->message : "erro desconhecido");
        }
        if (err) g_error_free(err);
        g_free(std_out);
        g_free(std_err);
        return FALSE;
    }

    if (std_out && *std_out && out_log) {
        g_string_append(out_log, std_out);
    }
    if (std_err && *std_err && out_log) {
        g_string_append(out_log, std_err);
    }

    g_free(std_out);
    g_free(std_err);

    if (!g_spawn_check_exit_status(exit_status, &err)) {
        if (out_log) {
            g_string_append_printf(out_log, "Comando '%s' falhou: %s\n",
                                   argv[0], err ? err->message : "código de saída diferente de zero");
        }
        if (err) g_error_free(err);
        return FALSE;
    }

    return TRUE;
}

static void reset_work_directory(const char *project_slug) {
    if (app.work_dir && strlen(app.work_dir) > 0) {
        remove_dir_recursive(app.work_dir);
        set_str_field(&app.work_dir, "");
    }

    char safe_slug[128];
    g_strlcpy(safe_slug, (project_slug && *project_slug) ? project_slug : "projeto", sizeof(safe_slug));
    for (size_t i = 0; safe_slug[i]; i++) {
        if (safe_slug[i] == '/' || safe_slug[i] == ' ') safe_slug[i] = '_';
    }

    char tmpl[256];
    g_snprintf(tmpl, sizeof(tmpl), "/tmp/ipch_%s_XXXXXX", safe_slug);
    char *created = g_mkdtemp(tmpl);
    if (created) {
        set_str_field(&app.work_dir, created);
        char *pack_path = g_build_filename(app.work_dir, safe_str(app.project_name), NULL);
        set_str_field(&app.opened_pack_dir, pack_path);
        g_free(pack_path);
        g_mkdir_with_parents(app.opened_pack_dir, 0755);
    }
}

static void show_console_popup(const char *title_text, const char *log_content) {
    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        title_text ? title_text : "Console de Conversão (GdkPixbuf)",
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL | GTK_DIALOG_DESTROY_WITH_PARENT,
        "_Fechar", GTK_RESPONSE_CLOSE,
        NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 640, 320);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 10);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll),
                                   GTK_POLICY_AUTOMATIC, GTK_POLICY_AUTOMATIC);

    GtkWidget *text_view = gtk_text_view_new();
    gtk_text_view_set_editable(GTK_TEXT_VIEW(text_view), FALSE);
    gtk_text_view_set_monospace(GTK_TEXT_VIEW(text_view), TRUE);
    gtk_text_view_set_wrap_mode(GTK_TEXT_VIEW(text_view), GTK_WRAP_WORD_CHAR);

    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text_view));
    gtk_text_buffer_set_text(buf, log_content ? log_content : "", -1);

    GtkTextIter end;
    gtk_text_buffer_get_end_iter(buf, &end);
    gtk_text_view_scroll_to_iter(GTK_TEXT_VIEW(text_view), &end, 0.0, FALSE, 0.0, 0.0);

    gtk_container_add(GTK_CONTAINER(scroll), text_view);
    gtk_box_pack_start(GTK_BOX(box), scroll, TRUE, TRUE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);

    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

static int pixbuf_validate_dimensions(const char *src_path, int *out_w, int *out_h, GString *op_log) {
    int w = 0, h = 0;
    GdkPixbufFormat *fmt = gdk_pixbuf_get_file_info(src_path, &w, &h);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;

    char msg[512];
    if (!fmt) {
        g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Falha ao inspecionar imagem: %s", src_path);
        append_log(msg);
        if (op_log) g_string_append_printf(op_log, "%s\n", msg);
        return 0;
    }

    g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Dimensões de '%s': %dx%d", src_path, w, h);
    append_log(msg);
    if (op_log) g_string_append_printf(op_log, "%s\n", msg);

    if (w >= 256 && w <= 1024 && h >= 256 && h <= 1024) {
        return 1;
    }

    g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Resolução fora da faixa (256x256 a 1024x1024): %dx%d", w, h);
    append_log(msg);
    if (op_log) g_string_append_printf(op_log, "%s\n", msg);
    return 0;
}

static GdkPixbuf *pixbuf_scale_keeping_aspect(const char *src_path, int width, int height) {
    GError *err = NULL;
    GdkPixbuf *src = gdk_pixbuf_new_from_file(src_path, &err);
    if (!src) {
        char msg[600];
        g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Erro ao abrir '%s': %s",
                   src_path, err ? err->message : "erro desconhecido");
        if (err) g_error_free(err);
        append_log(msg);
        return NULL;
    }

    int src_w = gdk_pixbuf_get_width(src);
    int src_h = gdk_pixbuf_get_height(src);
    int dst_w = width;
    int dst_h = height;

    if (src_w > 0 && src_h > 0 && src_w != src_h) {
        double scale = ((double)width / (double)src_w < (double)height / (double)src_h)
                           ? (double)width / (double)src_w
                           : (double)height / (double)src_h;
        dst_w = (int)(src_w * scale);
        dst_h = (int)(src_h * scale);
        if (dst_w < 1) dst_w = 1;
        if (dst_h < 1) dst_h = 1;
    }

    GdkPixbuf *scaled = gdk_pixbuf_scale_simple(src, dst_w, dst_h, GDK_INTERP_HYPER);
    g_object_unref(src);
    return scaled;
}

static int pixbuf_resize_icon(const char *src_path, const char *dst_path, int width, int height, GString *op_log) {
    GdkPixbuf *scaled = pixbuf_scale_keeping_aspect(src_path, width, height);
    char msg[600];

    if (!scaled) {
        g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Falha ao redimensionar '%s' para %dx%d",
                   src_path, width, height);
        append_log(msg);
        if (op_log) g_string_append_printf(op_log, "%s\n", msg);
        return 0;
    }

    int dst_w = gdk_pixbuf_get_width(scaled);
    int dst_h = gdk_pixbuf_get_height(scaled);
    GError *err = NULL;
    gboolean saved = gdk_pixbuf_save(scaled, dst_path, "png", &err, NULL);
    g_object_unref(scaled);

    if (!saved) {
        g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Erro ao salvar PNG '%s': %s",
                   dst_path, err ? err->message : "erro desconhecido");
        if (err) g_error_free(err);
        append_log(msg);
        if (op_log) g_string_append_printf(op_log, "%s\n", msg);
        return 0;
    }

    g_snprintf(msg, sizeof(msg), "[GdkPixbuf] Gerado %dx%d -> %s", dst_w, dst_h, dst_path);
    append_log(msg);
    if (op_log) g_string_append_printf(op_log, "%s\n", msg);
    return 1;
}

static void normalize_reference_theme(const char *theme_in, char *out_buf, size_t out_sz) {
    if (theme_in && g_ascii_strcasecmp(theme_in, "Oxylite") == 0) {
        g_strlcpy(out_buf, "Oxylite", out_sz);
    } else {
        g_strlcpy(out_buf, "Papirus", out_sz);
    }
}

static int find_icon_index(const char *name, const char *category) {
    int count = get_icon_count();
    for (int i = 0; i < count; i++) {
        IconEntry *e = get_icon_at(i);
        if (!e) continue;
        if (g_strcmp0(e->name, name) == 0 &&
            (category == NULL || g_strcmp0(e->category, category) == 0)) {
            return i;
        }
    }
    return -1;
}

static void collect_reference_theme_dirs(const char *theme_name, GPtrArray *dirs) {
    const char *appdir = g_getenv("APPDIR");
    if (appdir && *appdir) {
        g_ptr_array_add(dirs, g_build_filename(appdir, theme_name, NULL));
        g_ptr_array_add(dirs, g_build_filename(appdir, "usr", "share", "ipch", theme_name, NULL));
    }

    char *exe_path = g_file_read_link("/proc/self/exe", NULL);
    if (exe_path) {
        char *exe_dir = g_path_get_dirname(exe_path);
        g_ptr_array_add(dirs, g_build_filename(exe_dir, theme_name, NULL));
        g_ptr_array_add(dirs, g_build_filename(exe_dir, "..", theme_name, NULL));
        g_ptr_array_add(dirs, g_build_filename(exe_dir, "..", "share", "ipch", theme_name, NULL));
        g_free(exe_dir);
        g_free(exe_path);
    }

    g_ptr_array_add(dirs, g_build_filename(".", theme_name, NULL));
    g_ptr_array_add(dirs, g_build_filename("..", theme_name, NULL));
    g_ptr_array_add(dirs, g_build_filename("..", "..", theme_name, NULL));
    g_ptr_array_add(dirs, g_build_filename("/usr/share/ipch", theme_name, NULL));
}

static void detect_category_from_rel_path(const char *rel, char *out_cat, size_t out_sz) {
    g_strlcpy(out_cat, "apps", out_sz);
    if (!rel) return;

    const char *cats[] = {"actions", "apps", "devices", "mimetypes", "places", "status"};
    for (int i = 0; i < 6; i++) {
        char needle[96];
        g_snprintf(needle, sizeof(needle), "/%s/", cats[i]);
        char prefix[96];
        g_snprintf(prefix, sizeof(prefix), "%s/", cats[i]);
        if (strstr(rel, needle) != NULL || g_str_has_prefix(rel, prefix) ||
            g_str_has_suffix(rel, cats[i])) {
            g_strlcpy(out_cat, cats[i], out_sz);
            return;
        }
    }
}

static void scan_icons_recursive(const char *root_dir, const char *curr_dir) {
    GDir *dir = g_dir_open(curr_dir, 0, NULL);
    if (!dir) return;

    const gchar *entry;
    while ((entry = g_dir_read_name(dir)) != NULL) {
        if (strcmp(entry, ".") == 0 || strcmp(entry, "..") == 0) continue;

        char *full_path = g_build_filename(curr_dir, entry, NULL);

        gboolean is_link = g_file_test(full_path, G_FILE_TEST_IS_SYMLINK);
        gboolean is_dir = g_file_test(full_path, G_FILE_TEST_IS_DIR);

        if (is_dir && !is_link) {
            scan_icons_recursive(root_dir, full_path);
            g_free(full_path);
            continue;
        }

        const char *ext_matched = NULL;
        const char *exts[] = {".png", ".svg"};
        for (int e = 0; e < 2; e++) {
            if (g_str_has_suffix(entry, exts[e])) {
                ext_matched = exts[e];
                break;
            }
        }
        if (!ext_matched) {
            g_free(full_path);
            continue;
        }

        char *icon_name = g_strdup(entry);
        size_t nlen = strlen(icon_name);
        size_t elen = strlen(ext_matched);
        if (nlen > elen) {
            icon_name[nlen - elen] = '\0';
        }

        char category[64];
        const char *rel = full_path + strlen(root_dir);
        if (*rel == '/') rel++;
        detect_category_from_rel_path(rel, category, sizeof(category));

        char *sym_target = g_strdup("");
        char *resolved_path = g_strdup(full_path);

        if (is_link) {
            gchar *raw_target = g_file_read_link(full_path, NULL);
            if (raw_target) {
                gchar *base_target = g_path_get_basename(raw_target);
                size_t tlen = strlen(base_target);
                for (int e = 0; e < 2; e++) {
                    size_t te = strlen(exts[e]);
                    if (tlen > te && g_str_has_suffix(base_target, exts[e])) {
                        base_target[tlen - te] = '\0';
                        break;
                    }
                }
                g_free(sym_target);
                sym_target = g_strdup(base_target);

                g_free(resolved_path);
                if (!g_path_is_absolute(raw_target)) {
                    gchar *parent_dir = g_path_get_dirname(full_path);
                    resolved_path = g_build_filename(parent_dir, raw_target, NULL);
                    g_free(parent_dir);
                } else {
                    resolved_path = g_strdup(raw_target);
                }

                g_free(base_target);
                g_free(raw_target);
            }
        }

        int existing = find_icon_index(icon_name, category);
        if (existing == -1) {
            append_new_icon_entry(icon_name, category, resolved_path, sym_target, TRUE);
        } else {
            IconEntry *e = get_icon_at(existing);
            set_str_field(&e->name, icon_name);
            set_str_field(&e->category, category);
            set_str_field(&e->custom_path, resolved_path);
            set_str_field(&e->symlink_target, sym_target);
            e->is_present = TRUE;
        }

        g_free(sym_target);
        g_free(resolved_path);
        g_free(icon_name);
        g_free(full_path);
    }
    g_dir_close(dir);
}

static void refresh_index_theme_default(void) {
    char *content = g_strdup_printf(
        "[Icon Theme]\n"
        "Name=%s\n"
        "Comment=Criado com Icon Pack Creator Helper (IPCH)\n"
        "Inherits=%s,hicolor\n"
        "Directories=8x8/apps,16x16/apps,22x22/apps,24x24/apps,32x32/apps,48x48/apps,64x64/apps,128x128/apps,256x256/apps,"
        "16x16/places,24x24/places,32x32/places,48x48/places,64x64/places,128x128/places,256x256/places,"
        "16x16/mimetypes,32x32/mimetypes,48x48/mimetypes,64x64/mimetypes,"
        "16x16/devices,32x32/devices,48x48/devices,"
        "16x16/actions,24x24/actions,32x32/actions,48x48/actions,64x64/actions,"
        "16x16/status,24x24/status,32x32/status\n\n"
        "[48x48/apps]\nSize=48\nContext=Applications\nType=Fixed\n\n"
        "[256x256/apps]\nSize=256\nContext=Applications\nType=Fixed\n",
        safe_str(app.project_name), app.fallback_theme);
    g_free(app.index_theme_content);
    app.index_theme_content = content;
}

void init_project_from_reference_theme(const char *name) {
    const char *final_name = (name && *name) ? name : "NovoTemaIcones";
    set_str_field(&app.project_name, final_name);
    set_str_field(&app.project_zip_path, "");
    clear_all_icons();
    app.selected_icon_idx = 0;
    reset_work_directory(app.project_name);
    refresh_index_theme_default();
    sync_project_name_ui();

    char ref_theme[64];
    normalize_reference_theme(app.fallback_theme, ref_theme, sizeof(ref_theme));

    GPtrArray *dirs = g_ptr_array_new_with_free_func(g_free);
    collect_reference_theme_dirs(ref_theme, dirs);

    gboolean found_any = FALSE;
    for (guint i = 0; i < dirs->len; i++) {
        const char *d = g_ptr_array_index(dirs, i);
        if (g_file_test(d, G_FILE_TEST_IS_DIR)) {
            scan_icons_recursive(d, d);
            found_any = TRUE;
        }
    }
    g_ptr_array_free(dirs, TRUE);

    if (!found_any) {
        char warn[512];
        g_snprintf(warn, sizeof(warn),
                   "[IPCH] Pasta de referência '%s' não encontrada ao lado do projeto/executável.",
                   ref_theme);
        append_log(warn);
    }
}

GdkPixbuf *apply_half_opacity(GdkPixbuf *src) {
    if (!src) return NULL;
    GdkPixbuf *dest = gdk_pixbuf_add_alpha(src, FALSE, 0, 0, 0);
    int width = gdk_pixbuf_get_width(dest);
    int height = gdk_pixbuf_get_height(dest);
    int rowstride = gdk_pixbuf_get_rowstride(dest);
    guchar *pixels = gdk_pixbuf_get_pixels(dest);

    for (int y = 0; y < height; y++) {
        guchar *row = pixels + y * rowstride;
        for (int x = 0; x < width; x++) {
            row[x * 4 + 3] = (guchar)(row[x * 4 + 3] * 0.5);
        }
    }
    return dest;
}

static GdkPixbuf *load_icon_from_local_ref_dir(const char *theme_name, const char *icon_name, int size) {
    GPtrArray *base_dirs = g_ptr_array_new_with_free_func(g_free);
    collect_reference_theme_dirs(theme_name, base_dirs);

    const char *exts[] = {"png", "svg", "xpm"};
    const int cand_sizes[] = {size, 48, 64, 32, 24, 22, 16, 128, 256, 8};

    for (guint b = 0; b < base_dirs->len; b++) {
        const char *bdir = g_ptr_array_index(base_dirs, b);
        if (!g_file_test(bdir, G_FILE_TEST_IS_DIR)) continue;

        for (int s = 0; s < (int)(sizeof(cand_sizes) / sizeof(cand_sizes[0])); s++) {
            int csz = cand_sizes[s];
            const char *cats[] = {"apps", "places", "mimetypes", "devices", "actions", "status", "panel"};
            for (int c = 0; c < 7; c++) {
                for (int e = 0; e < 3; e++) {
                    char sz_folder[32];
                    g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", csz, csz);
                    char file_with_ext[256];
                    g_snprintf(file_with_ext, sizeof(file_with_ext), "%s.%s", icon_name, exts[e]);

                    char *cand1 = g_build_filename(bdir, sz_folder, cats[c], file_with_ext, NULL);
                    if (g_file_test(cand1, G_FILE_TEST_EXISTS)) {
                        GdkPixbuf *p = gdk_pixbuf_new_from_file_at_scale(cand1, size, size, TRUE, NULL);
                        g_free(cand1);
                        if (p) {
                            g_ptr_array_free(base_dirs, TRUE);
                            return p;
                        }
                    }
                    g_free(cand1);

                    char *cand2 = g_build_filename(bdir, cats[c], sz_folder, file_with_ext, NULL);
                    if (g_file_test(cand2, G_FILE_TEST_EXISTS)) {
                        GdkPixbuf *p = gdk_pixbuf_new_from_file_at_scale(cand2, size, size, TRUE, NULL);
                        g_free(cand2);
                        if (p) {
                            g_ptr_array_free(base_dirs, TRUE);
                            return p;
                        }
                    }
                    g_free(cand2);
                }
            }
        }
    }

    g_ptr_array_free(base_dirs, TRUE);
    return NULL;
}

GdkPixbuf *load_placeholder_icon(const char *icon_name, int size) {
    char ref_theme[64];
    normalize_reference_theme(app.fallback_theme, ref_theme, sizeof(ref_theme));

    GdkPixbuf *raw = load_icon_from_local_ref_dir(ref_theme, icon_name, size);
    if (!raw) {
        GtkIconTheme *def_theme = gtk_icon_theme_get_default();
        raw = gtk_icon_theme_load_icon(def_theme, "image-missing", size, GTK_ICON_LOOKUP_FORCE_SIZE, NULL);
    }
    if (!raw) return NULL;

    GdkPixbuf *semi = apply_half_opacity(raw);
    g_object_unref(raw);
    return semi;
}

void populate_icon_grid(void) {
    gtk_list_store_clear(app.icon_store);
    int total_icons = get_icon_count();
    int visible_count = 0;

    for (int i = 0; i < total_icons; i++) {
        IconEntry *entry = get_icon_at(i);
        if (!entry) continue;

        if (strcmp(app.current_category, "all") != 0 &&
            strcmp(safe_str(entry->category), app.current_category) != 0) {
            continue;
        }

        GdkPixbuf *pix = NULL;
        char label[300];

        if (entry->is_present && strlen(safe_str(entry->custom_path)) > 0) {
            pix = gdk_pixbuf_new_from_file_at_scale(entry->custom_path, 48, 48, TRUE, NULL);
            if (!pix) {
                pix = load_placeholder_icon(entry->name, 48);
            }
            if (strlen(safe_str(entry->symlink_target)) > 0) {
                g_snprintf(label, sizeof(label), "%s.png\n(-> %s)", entry->name, entry->symlink_target);
            } else {
                g_snprintf(label, sizeof(label), "%s.png", entry->name);
            }
        } else {
            pix = load_placeholder_icon(entry->name, 48);
            g_snprintf(label, sizeof(label), "%s\n[Ausente]", entry->name);
        }

        GtkTreeIter iter;
        gtk_list_store_append(app.icon_store, &iter);
        gtk_list_store_set(app.icon_store, &iter,
                           COL_PIXBUF, pix,
                           COL_NAME, label,
                           COL_INDEX, i,
                           -1);
        if (pix) g_object_unref(pix);
        visible_count++;
    }

    char status[512];
    g_snprintf(status, sizeof(status), "Projeto: %s | Referência: %s | Categoria: %s | Exibidos: %d/%d",
               safe_str(app.project_name), app.fallback_theme, app.current_category, visible_count, total_icons);
    set_status(status);
}

void update_preview_panel(int idx) {
    int total_icons = get_icon_count();
    if (idx < 0 || idx >= total_icons) return;
    IconEntry *entry = get_icon_at(idx);
    if (!entry) return;

    app.selected_icon_idx = idx;

    char title_buf[300], file_buf[300], cat_buf[200];
    g_snprintf(title_buf, sizeof(title_buf), "<span size='large'><b>%s</b></span>", safe_str(entry->name));
    g_snprintf(file_buf, sizeof(file_buf), "Nome do arquivo: %s.png", safe_str(entry->name));
    g_snprintf(cat_buf, sizeof(cat_buf), "Categoria: %s\nEscalável: Não", safe_str(entry->category));

    gtk_label_set_markup(GTK_LABEL(app.meta_title_label), title_buf);
    gtk_label_set_text(GTK_LABEL(app.meta_file_label), file_buf);
    gtk_label_set_text(GTK_LABEL(app.meta_cat_label), cat_buf);

    if (entry->is_present && strlen(safe_str(entry->custom_path)) > 0) {
        set_progress(0.15, "Gerando pré-visualizações em memória...");
        for (int s = 0; s < 6; s++) {
            int size = ROW_SIZES[s];
            GdkPixbuf *pb = pixbuf_scale_keeping_aspect(entry->custom_path, size, size);
            if (pb) {
                gtk_image_set_from_pixbuf(GTK_IMAGE(app.preview_row_images[s]), pb);
                g_object_unref(pb);
            }
            set_progress(0.15 + 0.65 * ((double)(s + 1) / 6.0), NULL);
        }

        GdkPixbuf *pb128 = pixbuf_scale_keeping_aspect(entry->custom_path, 128, 128);
        if (pb128) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(app.preview_128_image), pb128);
            g_object_unref(pb128);
        }
        set_progress(1.0, "Pré-visualização concluída");
    } else {
        for (int s = 0; s < 6; s++) {
            int size = ROW_SIZES[s];
            GdkPixbuf *placeholder = load_placeholder_icon(entry->name, size);
            if (placeholder) {
                gtk_image_set_from_pixbuf(GTK_IMAGE(app.preview_row_images[s]), placeholder);
                g_object_unref(placeholder);
            }
        }
        GdkPixbuf *p128 = load_placeholder_icon(entry->name, 128);
        if (p128) {
            gtk_image_set_from_pixbuf(GTK_IMAGE(app.preview_128_image), p128);
            g_object_unref(p128);
        }
        set_progress(0.0, "Pronto (ícone ausente)");
    }
}

static char *choose_image_file_dialog(const char *title) {
    GtkWidget *dialog = gtk_file_chooser_dialog_new(
        title,
        GTK_WINDOW(app.window),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Abrir", GTK_RESPONSE_ACCEPT,
        NULL);

    GtkFileFilter *filter = gtk_file_filter_new();
    gtk_file_filter_set_name(filter, "Imagens PNG / SVG / WebP");
    gtk_file_filter_add_mime_type(filter, "image/png");
    gtk_file_filter_add_mime_type(filter, "image/svg+xml");
    gtk_file_filter_add_mime_type(filter, "image/webp");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(dialog), filter);

    char *chosen = NULL;
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
    }
    gtk_widget_destroy(dialog);
    return chosen;
}

void replace_icon_dialog(int idx) {
    if (idx < 0 || idx >= get_icon_count()) return;
    IconEntry *entry = get_icon_at(idx);
    if (!entry) return;

    char *filename = choose_image_file_dialog("Selecionar Imagem (256x256 até 1024x1024)");
    if (!filename) return;

    GString *op_log = g_string_new("");
    set_progress(0.1, "Validando dimensões da imagem...");
    int w = 0, h = 0;

    if (pixbuf_validate_dimensions(filename, &w, &h, op_log)) {
        set_str_field(&entry->custom_path, filename);
        set_str_field(&entry->symlink_target, "");
        entry->is_present = TRUE;

        if (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0) {
            export_single_icon_to_dir(app.opened_pack_dir, idx);
            g_string_append_printf(op_log, "[IPCH] Ícone '%s' atualizado em %s\n",
                                   entry->name, app.opened_pack_dir);
        }

        populate_icon_grid();
        update_preview_panel(idx);
        show_console_popup("Substituição Concluída - Console GdkPixbuf", op_log->str);
    } else {
        set_progress(0.0, "Imagem rejeitada");
        char err_msg[256];
        g_snprintf(err_msg, sizeof(err_msg),
                   "Resolução inválida (%dx%d).\nA imagem deve ter entre 256x256 e 1024x1024 pixels.",
                   w, h);
        show_error_dialog("Imagem rejeitada", err_msg);
    }

    g_string_free(op_log, TRUE);
    g_free(filename);
}

void on_new_icon_activate(GtkMenuItem *menuitem, gpointer user_data) {
    (void)menuitem;
    (void)user_data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Novo Ícone",
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Criar e Selecionar Imagem", GTK_RESPONSE_ACCEPT,
        NULL);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);

    GtkWidget *name_lbl = gtk_label_new("Nome do novo ícone (sem extensão):");
    GtkWidget *name_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(name_entry), "ex: meu-icone-customizado");

    GtkWidget *cat_lbl = gtk_label_new("Categoria / Pasta:");
    GtkWidget *cat_combo = gtk_combo_box_text_new();
    const char *cats[] = {"apps", "places", "mimetypes", "devices", "actions", "status"};
    for (int i = 0; i < 6; i++) {
        gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(cat_combo), cats[i], cats[i]);
    }

    if (strcmp(app.current_category, "all") != 0) {
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(cat_combo), app.current_category);
    } else {
        gtk_combo_box_set_active_id(GTK_COMBO_BOX(cat_combo), "apps");
    }

    gtk_box_pack_start(GTK_BOX(box), name_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), name_entry, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), cat_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), cat_combo, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *raw_name = gtk_entry_get_text(GTK_ENTRY(name_entry));
        const char *chosen_cat = gtk_combo_box_get_active_id(GTK_COMBO_BOX(cat_combo));
        if (!chosen_cat || strlen(chosen_cat) == 0) chosen_cat = "apps";

        char *clean_name = g_strdup(raw_name ? raw_name : "");
        g_strstrip(clean_name);

        size_t len = strlen(clean_name);
        if (len > 4 && g_str_has_suffix(clean_name, ".png")) {
            clean_name[len - 4] = '\0';
        }

        if (strlen(clean_name) == 0) {
            show_error_dialog("Nome inválido", "Informe um nome válido para o novo ícone.");
            g_free(clean_name);
            gtk_widget_destroy(dialog);
            return;
        }

        if (find_icon_index(clean_name, chosen_cat) != -1) {
            char msg[256];
            g_snprintf(msg, sizeof(msg),
                       "Já existe um ícone chamado '%s' na categoria '%s'.",
                       clean_name, chosen_cat);
            show_error_dialog("Ícone duplicado", msg);
            g_free(clean_name);
            gtk_widget_destroy(dialog);
            return;
        }

        gtk_widget_destroy(dialog);
        dialog = NULL;

        char *img_path = choose_image_file_dialog("Selecionar Imagem do Novo Ícone (256x256 a 1024x1024)");
        if (img_path) {
            GString *op_log = g_string_new("");
            set_progress(0.1, "Validando dimensões do novo ícone...");
            int w = 0, h = 0;

            if (pixbuf_validate_dimensions(img_path, &w, &h, op_log)) {
                int new_idx = append_new_icon_entry(clean_name, chosen_cat, img_path, "", TRUE);
                IconEntry *new_entry = get_icon_at(new_idx);

                if (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0) {
                    export_single_icon_to_dir(app.opened_pack_dir, new_idx);
                    g_string_append_printf(op_log, "[IPCH] Novo ícone '%s' gravado em %s\n",
                                           new_entry->name, app.opened_pack_dir);
                }

                if (strcmp(app.current_category, "all") != 0 &&
                    strcmp(app.current_category, chosen_cat) != 0) {
                    g_strlcpy(app.current_category, chosen_cat, sizeof(app.current_category));
                }

                populate_icon_grid();
                update_preview_panel(new_idx);
                show_console_popup("Novo Ícone Criado - Console GdkPixbuf", op_log->str);
            } else {
                set_progress(0.0, "Imagem rejeitada");
                char err_msg[256];
                g_snprintf(err_msg, sizeof(err_msg),
                           "Imagem inválida ou fora da resolução permitida (%dx%d).\nUse uma imagem entre 256x256 e 1024x1024 pixels.",
                           w, h);
                show_error_dialog("Imagem rejeitada", err_msg);
            }
            g_string_free(op_log, TRUE);
            g_free(img_path);
        }
        g_free(clean_name);
    }

    if (dialog) {
        gtk_widget_destroy(dialog);
    }
}

void on_create_symlink_activate(GtkMenuItem *menuitem, gpointer user_data) {
    (void)menuitem;
    (void)user_data;

    int idx = app.selected_icon_idx;
    if (idx < 0 || idx >= get_icon_count()) return;
    IconEntry *src_entry = get_icon_at(idx);
    if (!src_entry || !src_entry->is_present) {
        show_error_dialog("Seleção necessária",
                          "Selecione primeiro um ícone presente para criar um link simbólico.");
        return;
    }

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Criar link para o ícone",
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Criar Symlink", GTK_RESPONSE_ACCEPT,
        NULL);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);

    char info[300];
    g_snprintf(info, sizeof(info), "Novo nome que apontará para '%s':", safe_str(src_entry->name));
    GtkWidget *lbl = gtk_label_new(info);
    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "ex: meu-atalho-icone");

    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        const char *link_name = gtk_entry_get_text(GTK_ENTRY(entry));
        if (link_name && strlen(link_name) > 0) {
            int new_idx = append_new_icon_entry(link_name, src_entry->category,
                                                src_entry->custom_path, src_entry->name, TRUE);
            if (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0) {
                export_single_icon_to_dir(app.opened_pack_dir, new_idx);
            }
            populate_icon_grid();
        }
    }
    gtk_widget_destroy(dialog);
}

static void remove_icon_files_from_pack_dir(const char *pack_dir, const IconEntry *entry) {
    if (!pack_dir || strlen(pack_dir) == 0 || !entry) return;

    for (int s = 0; s < 9; s++) {
        int sz = EXPORT_SIZES[s];
        char sz_folder[32];
        g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", sz, sz);
        char fname[256];
        g_snprintf(fname, sizeof(fname), "%s.png", safe_str(entry->name));
        char *file_path = g_build_filename(pack_dir, sz_folder, safe_str(entry->category), fname, NULL);

        if (g_file_test(file_path, G_FILE_TEST_EXISTS | G_FILE_TEST_IS_SYMLINK)) {
            unlink(file_path);
        }
        g_free(file_path);
    }
}

void on_delete_icon_activate(GtkMenuItem *menuitem, gpointer user_data) {
    (void)menuitem;
    (void)user_data;

    int idx = app.selected_icon_idx;
    int total = get_icon_count();
    if (idx < 0 || idx >= total) return;
    IconEntry *target = get_icon_at(idx);
    if (!target) return;

    gboolean deleting_from_open_folder = (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0);
    IconEntry removed_copy;
    removed_copy.name = g_strdup(safe_str(target->name));
    removed_copy.category = g_strdup(safe_str(target->category));
    removed_copy.custom_path = g_strdup(safe_str(target->custom_path));
    removed_copy.symlink_target = g_strdup(safe_str(target->symlink_target));
    removed_copy.is_present = target->is_present;

    const char *extra_msg = deleting_from_open_folder
        ? "\n\nAtenção: os arquivos correspondentes na pasta de trabalho do projeto também serão removidos."
        : "";

    GtkWidget *confirm = gtk_message_dialog_new(
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        GTK_MESSAGE_WARNING,
        GTK_BUTTONS_YES_NO,
        "Deseja realmente remover o ícone '%s' (%s) do projeto?%s",
        removed_copy.name,
        removed_copy.category,
        extra_msg);

    int resp = gtk_dialog_run(GTK_DIALOG(confirm));
    gtk_widget_destroy(confirm);

    if (resp != GTK_RESPONSE_YES) {
        clear_icon_entry_fields(&removed_copy);
        return;
    }

    if (deleting_from_open_folder) {
        remove_icon_files_from_pack_dir(app.opened_pack_dir, &removed_copy);
    }
    clear_icon_entry_fields(&removed_copy);

    clear_icon_entry_fields(target);
    g_array_remove_index(app.icons, idx);

    int new_count = get_icon_count();
    if (new_count == 0) {
        app.selected_icon_idx = -1;
    } else if (app.selected_icon_idx >= new_count) {
        app.selected_icon_idx = new_count - 1;
    }

    populate_icon_grid();
    if (app.selected_icon_idx >= 0) {
        update_preview_panel(app.selected_icon_idx);
    } else {
        set_progress(0.0, "Pronto");
    }
}

gboolean on_icon_view_button_press(GtkWidget *widget, GdkEventButton *event, gpointer user_data) {
    (void)user_data;

    GtkTreePath *path = gtk_icon_view_get_path_at_pos(GTK_ICON_VIEW(widget), (gint)event->x, (gint)event->y);

    if (path) {
        gtk_icon_view_select_path(GTK_ICON_VIEW(widget), path);
        GtkTreeIter iter;
        if (gtk_tree_model_get_iter(GTK_TREE_MODEL(app.icon_store), &iter, path)) {
            int idx = -1;
            gtk_tree_model_get(GTK_TREE_MODEL(app.icon_store), &iter, COL_INDEX, &idx, -1);
            update_preview_panel(idx);

            if (event->type == GDK_2BUTTON_PRESS && event->button == 1) {
                replace_icon_dialog(idx);
                gtk_tree_path_free(path);
                return TRUE;
            }
        }
        gtk_tree_path_free(path);
    }

    if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
        GtkWidget *menu = gtk_menu_new();
        GtkWidget *new_item = gtk_menu_item_new_with_label("Novo ícone");
        g_signal_connect(new_item, "activate", G_CALLBACK(on_new_icon_activate), NULL);
        gtk_menu_shell_append(GTK_MENU_SHELL(menu), new_item);

        if (app.selected_icon_idx >= 0 && app.selected_icon_idx < get_icon_count()) {
            GtkWidget *sym_item = gtk_menu_item_new_with_label("Criar link para o ícone");
            g_signal_connect(sym_item, "activate", G_CALLBACK(on_create_symlink_activate), NULL);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), sym_item);

            GtkWidget *del_item = gtk_menu_item_new_with_label("Excluir ícone");
            g_signal_connect(del_item, "activate", G_CALLBACK(on_delete_icon_activate), NULL);
            gtk_menu_shell_append(GTK_MENU_SHELL(menu), del_item);
        }

        gtk_widget_show_all(menu);
        gtk_menu_popup_at_pointer(GTK_MENU(menu), (GdkEvent *)event);
        return TRUE;
    }

    return FALSE;
}

void on_tree_selection_changed(GtkTreeSelection *selection, gpointer user_data) {
    (void)user_data;

    GtkTreeIter iter;
    GtkTreeModel *model;
    if (gtk_tree_selection_get_selected(selection, &model, &iter)) {
        char *cat = NULL;
        gtk_tree_model_get(model, &iter, 1, &cat, -1);
        if (cat) {
            g_strlcpy(app.current_category, cat, sizeof(app.current_category));
            populate_icon_grid();
            g_free(cat);
        }
    }
}

void on_project_name_entry_changed(GtkEditable *editable, gpointer user_data) {
    (void)user_data;
    if (app.syncing_project_entry) return;

    const char *typed = gtk_entry_get_text(GTK_ENTRY(editable));
    char *clean = g_strdup(typed ? typed : "");
    g_strstrip(clean);

    if (strlen(clean) > 0 && g_strcmp0(clean, app.project_name) != 0) {
        set_str_field(&app.project_name, clean);

        int total_icons = get_icon_count();
        int visible_count = 0;
        for (int i = 0; i < total_icons; i++) {
            IconEntry *e = get_icon_at(i);
            if (!e) continue;
            if (strcmp(app.current_category, "all") == 0 ||
                strcmp(safe_str(e->category), app.current_category) == 0) {
                visible_count++;
            }
        }
        char status[512];
        g_snprintf(status, sizeof(status), "Projeto: %s | Referência: %s | Categoria: %s | Exibidos: %d/%d",
                   safe_str(app.project_name), app.fallback_theme, app.current_category, visible_count, total_icons);
        set_status(status);
    }
    g_free(clean);
}

void on_open_icon_folder_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *fc = gtk_file_chooser_dialog_new(
        "Abrir Pasta de Ícones",
        GTK_WINDOW(app.window),
        GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Abrir Pasta", GTK_RESPONSE_ACCEPT,
        NULL);

    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *folder = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        if (folder) {
            char *base = g_path_get_basename(folder);
            set_str_field(&app.project_name, base);
            set_str_field(&app.project_zip_path, "");
            clear_all_icons();
            set_str_field(&app.opened_pack_dir, folder);
            refresh_index_theme_default();
            sync_project_name_ui();

            char *idx_path = g_build_filename(folder, "index.theme", NULL);
            gchar *idx_txt = NULL;
            if (g_file_get_contents(idx_path, &idx_txt, NULL, NULL)) {
                set_str_field(&app.index_theme_content, idx_txt);
                g_free(idx_txt);
            }
            g_free(idx_path);

            set_progress(0.3, "Escaneando pasta de ícones...");
            scan_icons_recursive(folder, folder);
            populate_icon_grid();
            if (get_icon_count() > 0) update_preview_panel(0);
            set_progress(1.0, "Pasta carregada");

            g_free(base);
            g_free(folder);
        }
    }
    gtk_widget_destroy(fc);
}

void export_single_icon_to_dir(const char *target_theme_dir, int idx) {
    if (!target_theme_dir || strlen(target_theme_dir) == 0) return;
    if (idx < 0 || idx >= get_icon_count()) return;
    IconEntry *entry = get_icon_at(idx);
    if (!entry || !entry->is_present) return;

    g_mkdir_with_parents(target_theme_dir, 0755);

    char *index_path = g_build_filename(target_theme_dir, "index.theme", NULL);
    if (!g_file_test(index_path, G_FILE_TEST_EXISTS)) {
        g_file_set_contents(index_path, safe_str(app.index_theme_content), -1, NULL);
    }
    g_free(index_path);

    if (strlen(safe_str(entry->symlink_target)) > 0) {
        for (int s = 0; s < 9; s++) {
            int sz = EXPORT_SIZES[s];
            char sz_folder[32];
            g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", sz, sz);
            char *sub_dir = g_build_filename(target_theme_dir, sz_folder, safe_str(entry->category), NULL);
            g_mkdir_with_parents(sub_dir, 0755);

            char link_fname[256], target_rel[300];
            g_snprintf(link_fname, sizeof(link_fname), "%s.png", safe_str(entry->name));
            g_snprintf(target_rel, sizeof(target_rel), "%s.png", safe_str(entry->symlink_target));
            char *link_path = g_build_filename(sub_dir, link_fname, NULL);
            unlink(link_path);
            if (symlink(target_rel, link_path) != 0) {
                perror("Erro ao criar symlink");
            }
            g_free(link_path);
            g_free(sub_dir);
        }
        set_progress(1.0, "Link simbólico gravado");
        return;
    }

    int total_tasks = 9;
    for (int s = 0; s < total_tasks; s++) {
        int sz = EXPORT_SIZES[s];
        char sz_folder[32];
        g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", sz, sz);
        char *sub_dir = g_build_filename(target_theme_dir, sz_folder, safe_str(entry->category), NULL);
        g_mkdir_with_parents(sub_dir, 0755);

        char out_fname[256];
        g_snprintf(out_fname, sizeof(out_fname), "%s.png", safe_str(entry->name));
        char *out_file = g_build_filename(sub_dir, out_fname, NULL);
        pixbuf_resize_icon(entry->custom_path, out_file, sz, sz, NULL);
        g_free(out_file);
        g_free(sub_dir);

        char ptxt[256];
        g_snprintf(ptxt, sizeof(ptxt), "Convertendo %s (%dx%d)...", safe_str(entry->name), sz, sz);
        set_progress((double)(s + 1) / (double)total_tasks, ptxt);
    }

    set_progress(1.0, "Ícone atualizado");
}

void build_icon_pack_directory(const char *target_theme_dir) {
    g_mkdir_with_parents(target_theme_dir, 0755);

    char *index_path = g_build_filename(target_theme_dir, "index.theme", NULL);
    g_file_set_contents(index_path, safe_str(app.index_theme_content), -1, NULL);
    g_free(index_path);

    int total_icons = get_icon_count();
    int total_tasks = 0;
    for (int i = 0; i < total_icons; i++) {
        IconEntry *e = get_icon_at(i);
        if (e && e->is_present && strlen(safe_str(e->symlink_target)) == 0) {
            total_tasks += 9;
        }
    }
    int done_tasks = 0;

    for (int i = 0; i < total_icons; i++) {
        IconEntry *e = get_icon_at(i);
        if (!e || !e->is_present || strlen(safe_str(e->symlink_target)) > 0) continue;

        for (int s = 0; s < 9; s++) {
            int sz = EXPORT_SIZES[s];
            char sz_folder[32];
            g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", sz, sz);
            char *sub_dir = g_build_filename(target_theme_dir, sz_folder, safe_str(e->category), NULL);
            g_mkdir_with_parents(sub_dir, 0755);

            char out_fname[256];
            g_snprintf(out_fname, sizeof(out_fname), "%s.png", safe_str(e->name));
            char *out_file = g_build_filename(sub_dir, out_fname, NULL);
            pixbuf_resize_icon(e->custom_path, out_file, sz, sz, NULL);
            g_free(out_file);
            g_free(sub_dir);

            done_tasks++;
            if (total_tasks > 0) {
                char ptxt[256];
                g_snprintf(ptxt, sizeof(ptxt), "Exportando %s (%dx%d)...", safe_str(e->name), sz, sz);
                set_progress((double)done_tasks / (double)total_tasks, ptxt);
            }
        }
    }

    for (int i = 0; i < total_icons; i++) {
        IconEntry *e = get_icon_at(i);
        if (!e || !e->is_present || strlen(safe_str(e->symlink_target)) == 0) continue;

        for (int s = 0; s < 9; s++) {
            int sz = EXPORT_SIZES[s];
            char sz_folder[32];
            g_snprintf(sz_folder, sizeof(sz_folder), "%dx%d", sz, sz);
            char *sub_dir = g_build_filename(target_theme_dir, sz_folder, safe_str(e->category), NULL);
            g_mkdir_with_parents(sub_dir, 0755);

            char link_fname[256], target_rel[300];
            g_snprintf(link_fname, sizeof(link_fname), "%s.png", safe_str(e->name));
            g_snprintf(target_rel, sizeof(target_rel), "%s.png", safe_str(e->symlink_target));
            char *link_path = g_build_filename(sub_dir, link_fname, NULL);
            unlink(link_path);
            if (symlink(target_rel, link_path) != 0) {
                perror("Erro ao criar symlink");
            }
            g_free(link_path);
            g_free(sub_dir);
        }
    }

    set_progress(1.0, "Pacote gravado");
}

static gboolean repack_work_dir_to_zip(const char *zip_path, GString *err_log) {
    if (!zip_path || strlen(zip_path) == 0) return FALSE;

    char *pack_root = NULL;
    if (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0 &&
        g_file_test(app.opened_pack_dir, G_FILE_TEST_IS_DIR)) {
        pack_root = g_strdup(app.opened_pack_dir);
    } else if (app.work_dir && strlen(app.work_dir) > 0) {
        pack_root = g_build_filename(app.work_dir, safe_str(app.project_name), NULL);
    } else {
        reset_work_directory(app.project_name);
        pack_root = g_build_filename(app.work_dir, safe_str(app.project_name), NULL);
    }

    build_icon_pack_directory(pack_root);

    gchar *zip_parent = g_path_get_dirname(zip_path);
    g_mkdir_with_parents(zip_parent, 0755);
    g_free(zip_parent);

    if (g_file_test(zip_path, G_FILE_TEST_EXISTS)) {
        unlink(zip_path);
    }

    gchar *parent_dir = g_path_get_dirname(pack_root);
    gchar *entry_name = g_path_get_basename(pack_root);

    gchar *std_out = NULL;
    gchar *std_err = NULL;
    gint exit_status = 0;
    GError *err = NULL;

    const char *argv[] = {"zip", "-ry", zip_path, entry_name, NULL};
    gboolean ok = g_spawn_sync(
        parent_dir,
        (gchar **)argv,
        NULL,
        G_SPAWN_SEARCH_PATH,
        NULL,
        NULL,
        &std_out,
        &std_err,
        &exit_status,
        &err);

    if (std_out && *std_out && err_log) g_string_append(err_log, std_out);
    if (std_err && *std_err && err_log) g_string_append(err_log, std_err);
    g_free(std_out);
    g_free(std_err);
    g_free(entry_name);
    g_free(parent_dir);
    g_free(pack_root);

    if (!ok || !g_spawn_check_exit_status(exit_status, &err)) {
        if (err_log) {
            g_string_append_printf(err_log, "Erro ao compactar ZIP '%s': %s\n",
                                   zip_path, err ? err->message : "verifique se 'zip' está instalado");
        }
        if (err) g_error_free(err);
        return FALSE;
    }

    set_str_field(&app.project_zip_path, zip_path);
    return TRUE;
}

void on_save_project_zip_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    char *target_zip = NULL;
    if (app.project_zip_path && strlen(app.project_zip_path) > 0) {
        target_zip = g_strdup(app.project_zip_path);
    } else {
        GtkWidget *fc = gtk_file_chooser_dialog_new(
            "Salvar Projeto (.zip)",
            GTK_WINDOW(app.window),
            GTK_FILE_CHOOSER_ACTION_SAVE,
            "_Cancelar", GTK_RESPONSE_CANCEL,
            "_Salvar", GTK_RESPONSE_ACCEPT,
            NULL);
        char def_zip[256];
        g_snprintf(def_zip, sizeof(def_zip), "%s.zip", safe_str(app.project_name));
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def_zip);

        if (gtk_dialog_run(GTK_DIALOG(fc)) != GTK_RESPONSE_ACCEPT) {
            gtk_widget_destroy(fc);
            return;
        }
        char *chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        gtk_widget_destroy(fc);
        if (!chosen) return;

        if (!g_str_has_suffix(chosen, ".zip")) {
            target_zip = g_strdup_printf("%s.zip", chosen);
        } else {
            target_zip = g_strdup(chosen);
        }
        g_free(chosen);
    }

    GString *log = g_string_new("");
    set_progress(0.85, "Recompactando projeto em .ZIP...");
    if (!repack_work_dir_to_zip(target_zip, log)) {
        set_progress(0.0, "Falha ao salvar .ZIP");
        show_error_dialog("Erro ao salvar projeto", log->str);
        g_string_free(log, TRUE);
        g_free(target_zip);
        return;
    }

    set_progress(1.0, "Projeto .ZIP salvo");
    GtkWidget *ok = gtk_message_dialog_new(
        GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
        "Projeto recompactado e salvo em:\n%s", target_zip);
    gtk_dialog_run(GTK_DIALOG(ok));
    gtk_widget_destroy(ok);
    g_string_free(log, TRUE);
    g_free(target_zip);
}

void on_save_as_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Salvar / Exportar Pacote de Ícones",
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "Instalar em ~/.icons", 1,
        "Salvar / Exportar como .ZIP", 2,
        NULL);

    GtkWidget *lbl = gtk_label_new("\nEscolha como deseja salvar ou exportar o pacote de ícones:\n");
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), lbl);
    gtk_widget_show_all(dialog);

    int resp = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);

    if (resp == 1) {
        const char *home = g_get_home_dir();
        char *dest_theme_dir = g_build_filename(home, ".icons", safe_str(app.project_name), NULL);
        build_icon_pack_directory(dest_theme_dir);

        GtkWidget *ok = gtk_message_dialog_new(
            GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
            "Pacote salvo em:\n%s", dest_theme_dir);
        gtk_dialog_run(GTK_DIALOG(ok));
        gtk_widget_destroy(ok);
        g_free(dest_theme_dir);
    } else if (resp == 2) {
        GtkWidget *fc = gtk_file_chooser_dialog_new(
            "Salvar Pacote ZIP", GTK_WINDOW(app.window), GTK_FILE_CHOOSER_ACTION_SAVE,
            "_Cancelar", GTK_RESPONSE_CANCEL, "_Salvar", GTK_RESPONSE_ACCEPT, NULL);
        char def_zip[256];
        g_snprintf(def_zip, sizeof(def_zip), "%s.zip", safe_str(app.project_name));
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(fc), def_zip);

        if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
            char *zip_chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
            char *zip_dest = NULL;
            if (!g_str_has_suffix(zip_chosen, ".zip")) {
                zip_dest = g_strdup_printf("%s.zip", zip_chosen);
            } else {
                zip_dest = g_strdup(zip_chosen);
            }
            g_free(zip_chosen);

            GString *log = g_string_new("");
            set_progress(0.9, "Compactando arquivo .ZIP...");
            if (!repack_work_dir_to_zip(zip_dest, log)) {
                set_progress(0.0, "Falha ao exportar .ZIP");
                show_error_dialog("Erro ao exportar .ZIP", log->str);
                g_string_free(log, TRUE);
                g_free(zip_dest);
                gtk_widget_destroy(fc);
                return;
            }
            g_string_free(log, TRUE);
            g_free(zip_dest);
            set_progress(1.0, "Arquivo .ZIP exportado");
        }
        gtk_widget_destroy(fc);
    }
}

void on_open_project_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *fc = gtk_file_chooser_dialog_new(
        "Abrir Projeto (.zip)",
        GTK_WINDOW(app.window),
        GTK_FILE_CHOOSER_ACTION_OPEN,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Abrir", GTK_RESPONSE_ACCEPT,
        NULL);

    GtkFileFilter *zip_filter = gtk_file_filter_new();
    gtk_file_filter_set_name(zip_filter, "Projetos de Ícones (.zip)");
    gtk_file_filter_add_pattern(zip_filter, "*.zip");
    gtk_file_chooser_add_filter(GTK_FILE_CHOOSER(fc), zip_filter);

    if (gtk_dialog_run(GTK_DIALOG(fc)) == GTK_RESPONSE_ACCEPT) {
        char *zip_path = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(fc));
        if (zip_path) {
            gchar *base_file = g_path_get_basename(zip_path);
            size_t blen = strlen(base_file);
            if (blen > 4 && g_ascii_strcasecmp(base_file + blen - 4, ".zip") == 0) {
                base_file[blen - 4] = '\0';
            }

            set_str_field(&app.project_name, base_file);
            set_str_field(&app.project_zip_path, zip_path);
            clear_all_icons();
            reset_work_directory(app.project_name);
            sync_project_name_ui();

            set_progress(0.2, "Descompactando projeto .ZIP...");
            GString *log = g_string_new("");
            const char *extract_dir = (app.work_dir && strlen(app.work_dir) > 0) ? app.work_dir : "/tmp";
            const char *argv[] = {"unzip", "-o", zip_path, "-d", extract_dir, NULL};

            if (!run_command_argv(argv, log)) {
                set_progress(0.0, "Falha ao descompactar .ZIP");
                show_error_dialog("Erro ao abrir projeto .ZIP", log->str);
                g_string_free(log, TRUE);
                g_free(base_file);
                g_free(zip_path);
                gtk_widget_destroy(fc);
                return;
            }
            g_string_free(log, TRUE);

            char *candidate_pack = g_build_filename(extract_dir, safe_str(app.project_name), NULL);
            if (g_file_test(candidate_pack, G_FILE_TEST_IS_DIR)) {
                set_str_field(&app.opened_pack_dir, candidate_pack);
            } else {
                set_str_field(&app.opened_pack_dir, extract_dir);
            }
            g_free(candidate_pack);

            refresh_index_theme_default();
            char *idx_path = g_build_filename(app.opened_pack_dir, "index.theme", NULL);
            gchar *idx_txt = NULL;
            if (g_file_get_contents(idx_path, &idx_txt, NULL, NULL)) {
                set_str_field(&app.index_theme_content, idx_txt);
                g_free(idx_txt);
            }
            g_free(idx_path);

            set_progress(0.6, "Escaneando ícones descompactados...");
            scan_icons_recursive(app.opened_pack_dir, app.opened_pack_dir);
            populate_icon_grid();
            if (get_icon_count() > 0) {
                update_preview_panel(0);
            }
            set_progress(1.0, "Projeto .ZIP carregado");

            g_free(base_file);
            g_free(zip_path);
        }
    }
    gtk_widget_destroy(fc);
}

void on_new_project_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Novo Projeto / Pacote",
        GTK_WINDOW(app.window),
        GTK_DIALOG_MODAL,
        "_Cancelar", GTK_RESPONSE_CANCEL,
        "_Criar", GTK_RESPONSE_ACCEPT,
        NULL);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(box), 12);

    GtkWidget *lbl = gtk_label_new("Nome do novo projeto / pacote de ícones:");
    gtk_widget_set_halign(lbl, GTK_ALIGN_START);

    GtkWidget *entry = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(entry), "NovoTemaIcones");
    gtk_entry_set_activates_default(GTK_ENTRY(entry), TRUE);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);

    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), entry, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char *chosen = g_strdup(gtk_entry_get_text(GTK_ENTRY(entry)));
        g_strstrip(chosen);
        if (strlen(chosen) == 0) {
            g_free(chosen);
            chosen = g_strdup("NovoTemaIcones");
        }

        init_project_from_reference_theme(chosen);
        populate_icon_grid();
        if (get_icon_count() > 0) {
            update_preview_panel(0);
        } else {
            set_progress(0.0, "Pronto");
        }
        g_free(chosen);
    }

    gtk_widget_destroy(dialog);
}

void on_edit_index_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Editar index.theme", GTK_WINDOW(app.window), GTK_DIALOG_MODAL,
        "_Cancelar", GTK_RESPONSE_CANCEL, "_Salvar Alterações", GTK_RESPONSE_ACCEPT, NULL);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 500, 400);

    GtkWidget *scroll = gtk_scrolled_window_new(NULL, NULL);
    GtkWidget *text_view = gtk_text_view_new();
    GtkTextBuffer *buf = gtk_text_view_get_buffer(GTK_TEXT_VIEW(text_view));
    gtk_text_buffer_set_text(buf, safe_str(app.index_theme_content), -1);

    gtk_container_add(GTK_CONTAINER(scroll), text_view);
    gtk_box_pack_start(GTK_BOX(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), scroll, TRUE, TRUE, 5);
    gtk_widget_show_all(dialog);

    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        GtkTextIter start, end;
        gtk_text_buffer_get_bounds(buf, &start, &end);
        char *txt = gtk_text_buffer_get_text(buf, &start, &end, FALSE);
        set_str_field(&app.index_theme_content, txt);
        g_free(txt);
        if (app.opened_pack_dir && strlen(app.opened_pack_dir) > 0) {
            char *idx_path = g_build_filename(app.opened_pack_dir, "index.theme", NULL);
            g_file_set_contents(idx_path, safe_str(app.index_theme_content), -1, NULL);
            g_free(idx_path);
        }
    }
    gtk_widget_destroy(dialog);
}

void on_preferences_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *dialog = gtk_dialog_new_with_buttons(
        "Preferências do IPCH", GTK_WINDOW(app.window), GTK_DIALOG_MODAL,
        "_Fechar", GTK_RESPONSE_ACCEPT, NULL);

    GtkWidget *box = gtk_box_new(GTK_ORIENTATION_VERTICAL, 10);
    gtk_container_set_border_width(GTK_CONTAINER(box), 15);

    GtkWidget *lbl = gtk_label_new("Tema de referência (Papirus ou Oxylite):");
    GtkWidget *combo = gtk_combo_box_text_new();
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "Papirus", "Papirus");
    gtk_combo_box_text_append(GTK_COMBO_BOX_TEXT(combo), "Oxylite", "Oxylite");
    gtk_combo_box_set_active_id(GTK_COMBO_BOX(combo), app.fallback_theme);

    gtk_box_pack_start(GTK_BOX(box), lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(box), combo, FALSE, FALSE, 0);
    gtk_container_add(GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))), box);
    gtk_widget_show_all(dialog);

    gtk_dialog_run(GTK_DIALOG(dialog));
    const char *chosen = gtk_combo_box_get_active_id(GTK_COMBO_BOX(combo));
    if (chosen) {
        char prev_theme[64];
        g_strlcpy(prev_theme, app.fallback_theme, sizeof(prev_theme));
        normalize_reference_theme(chosen, app.fallback_theme, sizeof(app.fallback_theme));

        if (strcmp(prev_theme, app.fallback_theme) != 0 &&
            (!app.project_zip_path || strlen(app.project_zip_path) == 0)) {
            init_project_from_reference_theme(app.project_name);
        }
        populate_icon_grid();
        if (get_icon_count() > 0) {
            update_preview_panel(app.selected_icon_idx >= 0 ? app.selected_icon_idx : 0);
        }
    }
    gtk_widget_destroy(dialog);
}

void on_launch_external_editor(GtkMenuItem *item, gpointer user_data) {
    (void)item;

    const char *editor_bin = (const char *)user_data;
    IconEntry *sel = get_icon_at(app.selected_icon_idx);
    if (sel && sel->is_present && strlen(safe_str(sel->custom_path)) > 0) {
        char *argv[] = {(char *)editor_bin, sel->custom_path, NULL};
        g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    } else {
        char *argv[] = {(char *)editor_bin, NULL};
        g_spawn_async(NULL, argv, NULL, G_SPAWN_SEARCH_PATH, NULL, NULL, NULL, NULL);
    }
}

void on_about_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GdkPixbuf *logo = gdk_pixbuf_new_from_file_at_scale("ipch.png", 128, 128, TRUE, NULL);
    if (!logo && g_getenv("APPDIR")) {
        char *appdir_logo = g_build_filename(g_getenv("APPDIR"), "usr", "share", "icons", "hicolor", "256x256", "apps", "ipch.png", NULL);
        logo = gdk_pixbuf_new_from_file_at_scale(appdir_logo, 128, 128, TRUE, NULL);
        g_free(appdir_logo);
    }
    if (!logo) {
        logo = gdk_pixbuf_new_from_file_at_scale("/usr/share/icons/hicolor/256x256/apps/ipch.png", 128, 128, TRUE, NULL);
    }

    gtk_show_about_dialog(
        GTK_WINDOW(app.window),
        "program-name", "Icon Pack Creator Helper (IPCH)",
        "version", "1.5.0",
        "comments", "Criador e editor de pacotes de ícones Linux com projetos em .ZIP e pré-visualização GdkPixbuf.",
        "license-type", GTK_LICENSE_GPL_3_0,
        "logo", logo,
        NULL);

    if (logo) {
        g_object_unref(logo);
    }
}

void on_help_content_activate(GtkMenuItem *item, gpointer user_data) {
    (void)item;
    (void)user_data;

    GtkWidget *msg = gtk_message_dialog_new(
        GTK_WINDOW(app.window), GTK_DIALOG_MODAL, GTK_MESSAGE_INFO, GTK_BUTTONS_OK,
        "Guia Rápido IPCH:\n\n"
        "• Arquivo -> Abrir projeto: descompacta um projeto .ZIP para edição.\n"
        "• Arquivo -> Salvar projeto (.zip): recompacta as alterações de volta no .ZIP.\n"
        "• Arquivo -> Abrir pasta de ícones: escaneia uma pasta existente para edição direta.\n"
        "• Clique duplo em um ícone: substitui a imagem (256x256 a 1024x1024).\n"
        "• Clique direito na grade: cria 'Novo ícone', 'Criar link para o ícone' ou 'Excluir ícone'.\n"
        "• Temas de referência: Papirus ou Oxylite.\n"
        "• Idealizado por: Entic(u/Helliot_37842 on Reddit)\n"
        "• Vibe_Coded by Google Gemini");
    gtk_dialog_run(GTK_DIALOG(msg));
    gtk_widget_destroy(msg);
}

void on_replace_btn_clicked(GtkButton *btn, gpointer user_data) {
    (void)btn;
    (void)user_data;

    replace_icon_dialog(app.selected_icon_idx);
}

GtkWidget *create_menu_bar(void) {
    GtkWidget *menubar = gtk_menu_bar_new();

    GtkWidget *file_menu = gtk_menu_new();
    GtkWidget *file_mi = gtk_menu_item_new_with_label("Arquivo");
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(file_mi), file_menu);

    GtkWidget *open_folder_mi = gtk_menu_item_new_with_label("Abrir pasta de ícones");
    GtkWidget *open_mi = gtk_menu_item_new_with_label("Abrir projeto (.zip)");
    GtkWidget *new_mi = gtk_menu_item_new_with_label("Novo projeto");
    GtkWidget *save_zip_mi = gtk_menu_item_new_with_label("Salvar projeto (.zip)");
    GtkWidget *save_as_mi = gtk_menu_item_new_with_label("Exportar como...");
    GtkWidget *index_mi = gtk_menu_item_new_with_label("Editar index");
    GtkWidget *pref_mi = gtk_menu_item_new_with_label("Preferências");

    g_signal_connect(open_folder_mi, "activate", G_CALLBACK(on_open_icon_folder_activate), NULL);
    g_signal_connect(open_mi, "activate", G_CALLBACK(on_open_project_activate), NULL);
    g_signal_connect(new_mi, "activate", G_CALLBACK(on_new_project_activate), NULL);
    g_signal_connect(save_zip_mi, "activate", G_CALLBACK(on_save_project_zip_activate), NULL);
    g_signal_connect(save_as_mi, "activate", G_CALLBACK(on_save_as_activate), NULL);
    g_signal_connect(index_mi, "activate", G_CALLBACK(on_edit_index_activate), NULL);
    g_signal_connect(pref_mi, "activate", G_CALLBACK(on_preferences_activate), NULL);

    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), open_folder_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), open_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), new_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), save_zip_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), save_as_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), gtk_separator_menu_item_new());
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), index_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(file_menu), pref_mi);

    GtkWidget *edit_menu = gtk_menu_new();
    GtkWidget *edit_mi = gtk_menu_item_new_with_label("Editar");
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(edit_mi), edit_menu);

    const char *editors[][2] = {
        {"Abrir no GIMP", "gimp"},
        {"Abrir no FireAlpaca", "firealpaca"},
        {"Abrir no Krita", "krita"},
        {"Abrir no Inkscape", "inkscape"}
    };
    int found_editors = 0;
    for (int i = 0; i < 4; i++) {
        gchar *bin_path = g_find_program_in_path(editors[i][1]);
        if (bin_path) {
            GtkWidget *ed_item = gtk_menu_item_new_with_label(editors[i][0]);
            g_signal_connect(ed_item, "activate", G_CALLBACK(on_launch_external_editor), (gpointer)editors[i][1]);
            gtk_menu_shell_append(GTK_MENU_SHELL(edit_menu), ed_item);
            found_editors++;
            g_free(bin_path);
        }
    }
    if (found_editors == 0) {
        GtkWidget *none_item = gtk_menu_item_new_with_label("Nenhum editor (GIMP/FireAlpaca) encontrado");
        gtk_widget_set_sensitive(none_item, FALSE);
        gtk_menu_shell_append(GTK_MENU_SHELL(edit_menu), none_item);
    }

    GtkWidget *help_menu = gtk_menu_new();
    GtkWidget *help_mi = gtk_menu_item_new_with_label("Ajuda");
    gtk_menu_item_set_submenu(GTK_MENU_ITEM(help_mi), help_menu);

    GtkWidget *content_mi = gtk_menu_item_new_with_label("Conteúdo");
    GtkWidget *about_mi = gtk_menu_item_new_with_label("Sobre o IPCH");
    g_signal_connect(content_mi, "activate", G_CALLBACK(on_help_content_activate), NULL);
    g_signal_connect(about_mi, "activate", G_CALLBACK(on_about_activate), NULL);

    gtk_menu_shell_append(GTK_MENU_SHELL(help_menu), content_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(help_menu), about_mi);

    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), file_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), edit_mi);
    gtk_menu_shell_append(GTK_MENU_SHELL(menubar), help_mi);

    return menubar;
}

int main(int argc, char *argv[]) {
    gtk_init(&argc, &argv);

    app.session_log = g_string_new("");
    app.icons = g_array_new(FALSE, TRUE, sizeof(IconEntry));
    g_strlcpy(app.fallback_theme, "Papirus", sizeof(app.fallback_theme));
    g_strlcpy(app.current_category, "all", sizeof(app.current_category));
    app.selected_icon_idx = 0;

    app.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(app.window), "Icon Pack Creator Helper (IPCH)");
    gtk_window_set_default_size(GTK_WINDOW(app.window), 1200, 720);
    g_signal_connect(app.window, "destroy", G_CALLBACK(gtk_main_quit), NULL);

    GtkWidget *main_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 0);
    gtk_container_add(GTK_CONTAINER(app.window), main_vbox);

    gtk_box_pack_start(GTK_BOX(main_vbox), create_menu_bar(), FALSE, FALSE, 0);

    GtkWidget *hpaned_outer = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    GtkWidget *hpaned_inner = gtk_paned_new(GTK_ORIENTATION_HORIZONTAL);
    gtk_box_pack_start(GTK_BOX(main_vbox), hpaned_outer, TRUE, TRUE, 0);

    /* Coluna esquerda: caixa do nome do projeto/pacote + árvore de pastas */
    GtkWidget *left_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 6);
    gtk_container_set_border_width(GTK_CONTAINER(left_vbox), 8);
    gtk_widget_set_size_request(left_vbox, 220, -1);

    GtkWidget *proj_lbl = gtk_label_new("Nome do projeto / pacote:");
    gtk_widget_set_halign(proj_lbl, GTK_ALIGN_START);

    app.project_name_entry = gtk_entry_new();
    gtk_entry_set_placeholder_text(GTK_ENTRY(app.project_name_entry), "Nome do pacote");
    g_signal_connect(app.project_name_entry, "changed", G_CALLBACK(on_project_name_entry_changed), NULL);

    gtk_box_pack_start(GTK_BOX(left_vbox), proj_lbl, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(left_vbox), app.project_name_entry, FALSE, FALSE, 0);

    GtkTreeStore *tree_store = gtk_tree_store_new(2, G_TYPE_STRING, G_TYPE_STRING);
    GtkTreeIter root_iter, child_iter;
    gtk_tree_store_append(tree_store, &root_iter, NULL);
    gtk_tree_store_set(tree_store, &root_iter, 0, "Tema / Pacote (Todas)", 1, "all", -1);

    const char *folders[][2] = {
        {"actions", "actions"},
        {"apps", "apps"},
        {"devices", "devices"},
        {"mimetypes", "mimetypes"},
        {"places", "places"},
        {"status", "status"}
    };
    for (int i = 0; i < 6; i++) {
        gtk_tree_store_append(tree_store, &child_iter, &root_iter);
        gtk_tree_store_set(tree_store, &child_iter, 0, folders[i][0], 1, folders[i][1], -1);
    }

    app.tree_view = gtk_tree_view_new_with_model(GTK_TREE_MODEL(tree_store));
    GtkCellRenderer *renderer = gtk_cell_renderer_text_new();
    GtkTreeViewColumn *col = gtk_tree_view_column_new_with_attributes("Pastas", renderer, "text", 0, NULL);
    gtk_tree_view_append_column(GTK_TREE_VIEW(app.tree_view), col);
    gtk_tree_view_expand_all(GTK_TREE_VIEW(app.tree_view));

    GtkTreeSelection *sel = gtk_tree_view_get_selection(GTK_TREE_VIEW(app.tree_view));
    g_signal_connect(sel, "changed", G_CALLBACK(on_tree_selection_changed), NULL);

    GtkWidget *left_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_container_add(GTK_CONTAINER(left_scroll), app.tree_view);
    gtk_box_pack_start(GTK_BOX(left_vbox), left_scroll, TRUE, TRUE, 0);

    gtk_paned_pack1(GTK_PANED(hpaned_outer), left_vbox, FALSE, FALSE);
    gtk_paned_pack2(GTK_PANED(hpaned_outer), hpaned_inner, TRUE, FALSE);

    app.icon_store = gtk_list_store_new(NUM_COLS, GDK_TYPE_PIXBUF, G_TYPE_STRING, G_TYPE_INT);
    app.icon_view = gtk_icon_view_new_with_model(GTK_TREE_MODEL(app.icon_store));
    gtk_icon_view_set_pixbuf_column(GTK_ICON_VIEW(app.icon_view), COL_PIXBUF);
    gtk_icon_view_set_text_column(GTK_ICON_VIEW(app.icon_view), COL_NAME);
    gtk_icon_view_set_item_width(GTK_ICON_VIEW(app.icon_view), 115);
    g_signal_connect(app.icon_view, "button-press-event", G_CALLBACK(on_icon_view_button_press), NULL);

    GtkWidget *center_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(center_scroll, 620, -1);
    gtk_container_add(GTK_CONTAINER(center_scroll), app.icon_view);
    gtk_paned_pack1(GTK_PANED(hpaned_inner), center_scroll, TRUE, FALSE);

    GtkWidget *right_scroll = gtk_scrolled_window_new(NULL, NULL);
    gtk_widget_set_size_request(right_scroll, 330, -1);
    GtkWidget *right_vbox = gtk_box_new(GTK_ORIENTATION_VERTICAL, 8);
    gtk_container_set_border_width(GTK_CONTAINER(right_vbox), 14);

    app.meta_title_label = gtk_label_new("");
    app.meta_file_label = gtk_label_new("");
    app.meta_cat_label = gtk_label_new("");
    gtk_widget_set_halign(app.meta_title_label, GTK_ALIGN_CENTER);
    gtk_widget_set_halign(app.meta_file_label, GTK_ALIGN_START);
    gtk_widget_set_halign(app.meta_cat_label, GTK_ALIGN_START);

    gtk_box_pack_start(GTK_BOX(right_vbox), app.meta_title_label, FALSE, FALSE, 4);
    gtk_box_pack_start(GTK_BOX(right_vbox), app.meta_file_label, FALSE, FALSE, 0);
    gtk_box_pack_start(GTK_BOX(right_vbox), app.meta_cat_label, FALSE, FALSE, 4);

    GtkWidget *sizes_grid = gtk_grid_new();
    gtk_grid_set_column_spacing(GTK_GRID(sizes_grid), 8);
    gtk_grid_set_row_spacing(GTK_GRID(sizes_grid), 4);
    gtk_widget_set_halign(sizes_grid, GTK_ALIGN_CENTER);

    for (int s = 0; s < 6; s++) {
        app.preview_row_images[s] = gtk_image_new();
        char lbl_txt[16];
        g_snprintf(lbl_txt, sizeof(lbl_txt), "%d", ROW_SIZES[s]);
        GtkWidget *s_lbl = gtk_label_new(lbl_txt);

        gtk_grid_attach(GTK_GRID(sizes_grid), app.preview_row_images[s], s, 0, 1, 1);
        gtk_grid_attach(GTK_GRID(sizes_grid), s_lbl, s, 1, 1, 1);
    }
    gtk_box_pack_start(GTK_BOX(right_vbox), sizes_grid, FALSE, FALSE, 8);

    app.preview_128_image = gtk_image_new();
    GtkWidget *lbl_128 = gtk_label_new("128");
    gtk_box_pack_start(GTK_BOX(right_vbox), app.preview_128_image, FALSE, FALSE, 2);
    gtk_box_pack_start(GTK_BOX(right_vbox), lbl_128, FALSE, FALSE, 6);

    GtkWidget *replace_btn = gtk_button_new_with_label("Selecionar ícone");
    g_signal_connect(replace_btn, "clicked", G_CALLBACK(on_replace_btn_clicked), NULL);
    gtk_box_pack_start(GTK_BOX(right_vbox), replace_btn, FALSE, FALSE, 6);

    gtk_container_add(GTK_CONTAINER(right_scroll), right_vbox);
    gtk_paned_pack2(GTK_PANED(hpaned_inner), right_scroll, FALSE, FALSE);

    app.progress_bar = gtk_progress_bar_new();
    gtk_progress_bar_set_show_text(GTK_PROGRESS_BAR(app.progress_bar), TRUE);
    gtk_progress_bar_set_text(GTK_PROGRESS_BAR(app.progress_bar), "Pronto");
    gtk_box_pack_start(GTK_BOX(main_vbox), app.progress_bar, FALSE, FALSE, 2);

    app.status_bar_label = gtk_label_new("");
    gtk_widget_set_halign(app.status_bar_label, GTK_ALIGN_START);
    gtk_widget_set_margin_start(app.status_bar_label, 8);
    gtk_widget_set_margin_end(app.status_bar_label, 8);
    gtk_widget_set_margin_top(app.status_bar_label, 4);
    gtk_widget_set_margin_bottom(app.status_bar_label, 4);
    gtk_box_pack_start(GTK_BOX(main_vbox), app.status_bar_label, FALSE, FALSE, 0);

    init_project_from_reference_theme("MeuPacoteIcones");
    populate_icon_grid();
    if (get_icon_count() > 0) {
        update_preview_panel(0);
    }

    gtk_widget_show_all(app.window);
    gtk_main();

    if (app.work_dir && strlen(app.work_dir) > 0) {
        remove_dir_recursive(app.work_dir);
    }
    clear_all_icons();
    if (app.icons) {
        g_array_free(app.icons, TRUE);
    }
    g_free(app.project_name);
    g_free(app.project_zip_path);
    g_free(app.work_dir);
    g_free(app.opened_pack_dir);
    g_free(app.index_theme_content);
    if (app.session_log) {
        g_string_free(app.session_log, TRUE);
    }
    return 0;
}
