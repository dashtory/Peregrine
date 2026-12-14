/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * What the preview window shows for one file: the image, the PDF's pages,
 * the text, a player, or, for everything else, a large icon or thumbnail
 * beside the name, kind, size and date. Each file loads asynchronously; a
 * load that finishes after the file changed is dropped.
 */

#define G_LOG_DOMAIN "peregrine-preview"

#include <config.h>

#include "peregrine-preview-content.h"

#include <adwaita.h>
#include <glycin.h>
#include <glycin-gtk4.h>
#include <math.h>

#ifdef PEREGRINE_HAVE_POPPLER
#include <poppler.h>
#endif

#include "peregrine.h"
#include "nautilus-file.h"

/* Text past this is not shown: the preview is a glance, not an editor. */
#define TEXT_LIMIT (512 * 1024)
#define INFO_ICON_SIZE 256
#define AUDIO_ICON_SIZE 256
/* The spinner shows only for loads that take longer than this. */
#define SPINNER_DELAY_MS 300
/* PDF pages are drawn as wide as they show on screen, at most 6 pixels to
 * the point; their shape before that is twice their size in points. */
#define PDF_RENDER_SCALE 2.0
#define PDF_MAX_SCALE 6.0
#define PDF_RERENDER_DELAY_MS 250
/* Grey around each page; half of it above and below. */
#define PDF_PAGE_MARGIN 24

struct _PeregrinePreviewContent
{
    GtkWidget parent_instance;

    GtkStack *stack;
    GtkWidget *spinner;
    guint spinner_timeout_id;

    NautilusFile *file;
    /* Bumped whenever the file changes; a load carries the value it
     * started with and is dropped when it no longer matches. */
    guint generation;
    GCancellable *cancellable;

    GtkPicture *info_icon;
    GtkLabel *info_name;
    GtkLabel *info_kind;
    GtkLabel *info_modified;
    gulong file_changed_id;

    GtkPicture *image;
    GlyImage *gly_image;
    guint frame_timeout_id;

    GtkTextView *text_view;

    GtkListView *pdf_view;
    GListStore *pdf_pages;
    gpointer pdf_doc; /* PdfDoc */
    GThreadPool *pdf_pool;
    guint pdf_rerender_id;

    GtkVideo *video;
    GtkPicture *audio_icon;
    GtkLabel *audio_name;
    GtkMediaControls *audio_controls;
    GtkMediaStream *audio_stream;
};

G_DEFINE_FINAL_TYPE (PeregrinePreviewContent, peregrine_preview_content, GTK_TYPE_WIDGET)

enum
{
    PROP_0,
    PROP_PAGE,
    N_PROPS
};

static GParamSpec *properties[N_PROPS];

/**
 * peregrine_preview_kind_for_content_type:
 * @content_type: a content type, such as "image/png"
 *
 * Which of the preview window's pages shows a file of this type. Folders
 * and every type without a page of its own get the info page.
 *
 * Returns: the kind of page
 */
PeregrinePreviewKind
peregrine_preview_kind_for_content_type (const char *content_type)
{
    /* Types that are text but do not say so in shared-mime-info. */
    static const char * const text_types[] =
    {
        "text/plain",
        "application/json",
        "application/xml",
        "application/javascript",
        "application/x-shellscript",
        "application/x-yaml",
        "application/toml",
        "application/sql",
        "application/x-desktop",
    };

    if (content_type == NULL ||
        g_content_type_is_a (content_type, "inode/directory"))
    {
        return PEREGRINE_PREVIEW_INFO;
    }

    if (g_content_type_is_a (content_type, "application/pdf"))
    {
        return PEREGRINE_PREVIEW_PDF;
    }

    if (g_str_has_prefix (content_type, "image/"))
    {
        return PEREGRINE_PREVIEW_IMAGE;
    }

    if (g_str_has_prefix (content_type, "video/") ||
        g_str_has_prefix (content_type, "audio/"))
    {
        /* Playlists are text pointing elsewhere, not media. */
        if (g_content_type_is_a (content_type, "text/plain"))
        {
            return PEREGRINE_PREVIEW_TEXT;
        }

        return PEREGRINE_PREVIEW_MEDIA;
    }

    for (guint i = 0; i < G_N_ELEMENTS (text_types); i++)
    {
        if (g_content_type_is_a (content_type, text_types[i]))
        {
            return PEREGRINE_PREVIEW_TEXT;
        }
    }

    return PEREGRINE_PREVIEW_INFO;
}

/* Loads in flight. */

typedef struct
{
    GWeakRef self;
    guint generation;
} LoadData;

static LoadData *
load_data_new (PeregrinePreviewContent *self)
{
    LoadData *data = g_new0 (LoadData, 1);

    g_weak_ref_init (&data->self, self);
    data->generation = self->generation;

    return data;
}

static void
load_data_free (LoadData *data)
{
    g_weak_ref_clear (&data->self);
    g_free (data);
}

G_DEFINE_AUTOPTR_CLEANUP_FUNC (LoadData, load_data_free)

/* The widget, if the load is still the current one; NULL otherwise. */
static PeregrinePreviewContent *
load_data_get_self (LoadData *data)
{
    PeregrinePreviewContent *self = g_weak_ref_get (&data->self);

    if (self != NULL && self->generation != data->generation)
    {
        g_clear_object (&self);
    }

    return self;
}

static void
show_page (PeregrinePreviewContent *self,
           const char              *name)
{
    g_clear_handle_id (&self->spinner_timeout_id, g_source_remove);
    gtk_widget_set_visible (self->spinner, FALSE);
    gtk_stack_set_visible_child_name (self->stack, name);
}

/* Info page */

static void
update_info (PeregrinePreviewContent *self)
{
    NautilusFile *file = self->file;
    int scale = gtk_widget_get_scale_factor (GTK_WIDGET (self));
    g_autoptr (GdkPaintable) icon = NULL;
    g_autofree char *type = NULL;
    g_autofree char *size = NULL;
    g_autofree char *kind = NULL;
    g_autofree char *date = NULL;
    g_autofree char *modified = NULL;

    if (file == NULL)
    {
        return;
    }

    icon = nautilus_file_get_icon_paintable (file, INFO_ICON_SIZE, scale,
                                             NAUTILUS_FILE_ICON_FLAGS_USE_THUMBNAILS);
    gtk_picture_set_paintable (self->info_icon, icon);
    gtk_label_set_text (self->info_name, nautilus_file_get_display_name (file));

    type = nautilus_file_get_string_attribute (file, "type");
    size = nautilus_file_get_string_attribute (file, "size");
    if (type != NULL && size != NULL)
    {
        /* TRANSLATORS: the preview window, under a file's name: its kind,
         * then its size or number of items, as "ZIP archive — 12.3 kB". */
        kind = g_strdup_printf (P_ ("%s — %s"), type, size);
    }
    else
    {
        kind = g_strdup (type != NULL ? type : size);
    }
    gtk_label_set_text (self->info_kind, kind != NULL ? kind : "");
    gtk_widget_set_visible (GTK_WIDGET (self->info_kind), kind != NULL);

    date = nautilus_file_get_string_attribute (file, "date_modified_full");
    if (date != NULL)
    {
        /* TRANSLATORS: the preview window, under a file's name. */
        modified = g_strdup_printf (P_ ("Modified: %s"), date);
    }
    gtk_label_set_text (self->info_modified, modified != NULL ? modified : "");
    gtk_widget_set_visible (GTK_WIDGET (self->info_modified), modified != NULL);

    gtk_label_set_text (self->audio_name, nautilus_file_get_display_name (file));
    gtk_picture_set_paintable (self->audio_icon, icon);
}

static void
show_info (PeregrinePreviewContent *self)
{
    update_info (self);
    show_page (self, "info");
}

/* Image page */

static void image_next_frame (PeregrinePreviewContent *self);

static gboolean
on_frame_timeout (gpointer user_data)
{
    PeregrinePreviewContent *self = user_data;

    self->frame_timeout_id = 0;
    image_next_frame (self);

    return G_SOURCE_REMOVE;
}

static void
on_image_frame (GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    g_autoptr (LoadData) data = user_data;
    g_autoptr (GError) error = NULL;
    g_autoptr (GlyFrame) frame = gly_image_next_frame_finish (GLY_IMAGE (source), result, &error);
    g_autoptr (PeregrinePreviewContent) self = load_data_get_self (data);
    gboolean first;
    gint64 delay;

    if (self == NULL)
    {
        return;
    }

    first = g_strcmp0 (gtk_stack_get_visible_child_name (self->stack), "image") != 0;

    if (frame == NULL)
    {
        g_debug ("Image frame failed: %s", error->message);
        if (first)
        {
            show_info (self);
        }
        return;
    }

    g_autoptr (GdkTexture) texture = gly_gtk_frame_get_texture (frame);

    gtk_picture_set_paintable (self->image, GDK_PAINTABLE (texture));
    if (first)
    {
        show_page (self, "image");
    }

    /* Animated images have a delay on each frame. */
    delay = gly_frame_get_delay (frame);
    if (delay > 0)
    {
        self->frame_timeout_id = g_timeout_add (MAX (delay / 1000, 20), on_frame_timeout, self);
    }
}

static void
image_next_frame (PeregrinePreviewContent *self)
{
    gly_image_next_frame_async (self->gly_image, self->cancellable,
                                on_image_frame, load_data_new (self));
}

static void
on_image_loaded (GObject      *source,
                 GAsyncResult *result,
                 gpointer      user_data)
{
    g_autoptr (LoadData) data = user_data;
    g_autoptr (GError) error = NULL;
    g_autoptr (GlyImage) image = gly_loader_load_finish (GLY_LOADER (source), result, &error);
    g_autoptr (PeregrinePreviewContent) self = load_data_get_self (data);

    if (self == NULL)
    {
        return;
    }

    if (image == NULL)
    {
        g_debug ("Image failed: %s", error->message);
        show_info (self);
        return;
    }

    g_set_object (&self->gly_image, image);
    image_next_frame (self);
}

static void
load_image (PeregrinePreviewContent *self,
            GFile                   *location)
{
    g_autoptr (GlyLoader) loader = gly_loader_new (location);

    gly_loader_load_async (loader, self->cancellable, on_image_loaded, load_data_new (self));
}

/* Text page */

static gboolean
text_read_more (const char *contents,
                goffset     size,
                gpointer    user_data)
{
    return size < TEXT_LIMIT;
}

static void
on_text_loaded (GObject      *source,
                GAsyncResult *result,
                gpointer      user_data)
{
    g_autoptr (LoadData) data = user_data;
    g_autoptr (GError) error = NULL;
    g_autofree char *contents = NULL;
    gsize length = 0;
    g_autoptr (PeregrinePreviewContent) self = NULL;
    gboolean ok;
    gsize shown;
    const char *end;
    GtkTextBuffer *buffer;
    GtkTextIter start;

    ok = g_file_load_partial_contents_finish (G_FILE (source), result, &contents, &length, NULL, &error);
    self = load_data_get_self (data);
    if (self == NULL)
    {
        return;
    }

    if (!ok)
    {
        g_debug ("Text failed: %s", error->message);
        show_info (self);
        return;
    }

    shown = MIN (length, TEXT_LIMIT);
    if (!g_utf8_validate_len (contents, shown, &end))
    {
        /* Only a character cut at the limit is allowed; anything else, a
         * NUL byte included, means the file is not text. */
        if (shown == length || shown - (gsize) (end - contents) > 3)
        {
            show_info (self);
            return;
        }
        shown = end - contents;
    }

    buffer = gtk_text_view_get_buffer (self->text_view);
    gtk_text_buffer_set_text (buffer, contents, shown);
    gtk_text_buffer_get_start_iter (buffer, &start);
    gtk_text_buffer_place_cursor (buffer, &start);
    show_page (self, "text");
}

static void
load_text (PeregrinePreviewContent *self,
           GFile                   *location)
{
    g_file_load_partial_contents_async (location, self->cancellable, text_read_more,
                                        on_text_loaded, load_data_new (self));
}

/* PDF page */

#define PEREGRINE_TYPE_PDF_PAGE (peregrine_pdf_page_get_type ())
G_DECLARE_FINAL_TYPE (PeregrinePdfPage, peregrine_pdf_page, PEREGRINE, PDF_PAGE, GObject)

struct _PeregrinePdfPage
{
    GObject parent_instance;

    int index;
    double width;
    double height;
    GdkPaintable *paintable;
    gboolean has_texture;
    gboolean requested;
    int bound; /* atomic: read by the render thread */
};

G_DEFINE_FINAL_TYPE (PeregrinePdfPage, peregrine_pdf_page, G_TYPE_OBJECT)

enum
{
    PAGE_PROP_0,
    PAGE_PROP_PAINTABLE,
    PAGE_N_PROPS
};

static GParamSpec *page_properties[PAGE_N_PROPS];

static void
pdf_page_set_placeholder (PeregrinePdfPage *self)
{
    /* Empty, but with the page's shape, so the row has its height before
     * the page is drawn. */
    g_clear_object (&self->paintable);
    self->paintable = gdk_paintable_new_empty (ceil (self->width * PDF_RENDER_SCALE),
                                               ceil (self->height * PDF_RENDER_SCALE));
    self->has_texture = FALSE;
    self->requested = FALSE;
    g_object_notify_by_pspec (G_OBJECT (self), page_properties[PAGE_PROP_PAINTABLE]);
}

static void
peregrine_pdf_page_get_property (GObject    *object,
                                 guint       prop_id,
                                 GValue     *value,
                                 GParamSpec *pspec)
{
    PeregrinePdfPage *self = PEREGRINE_PDF_PAGE (object);

    switch (prop_id)
    {
        case PAGE_PROP_PAINTABLE:
        {
            g_value_set_object (value, self->paintable);
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_pdf_page_finalize (GObject *object)
{
    PeregrinePdfPage *self = PEREGRINE_PDF_PAGE (object);

    g_clear_object (&self->paintable);

    G_OBJECT_CLASS (peregrine_pdf_page_parent_class)->finalize (object);
}

static void
peregrine_pdf_page_class_init (PeregrinePdfPageClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);

    object_class->get_property = peregrine_pdf_page_get_property;
    object_class->finalize = peregrine_pdf_page_finalize;

    page_properties[PAGE_PROP_PAINTABLE] =
        g_param_spec_object ("paintable", NULL, NULL, GDK_TYPE_PAINTABLE,
                             G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties (object_class, PAGE_N_PROPS, page_properties);
}

static void
peregrine_pdf_page_init (PeregrinePdfPage *self)
{
}

/* The width a PDF page gets on screen, from any widget inside the page's
 * scrolled window: the list view measures rows with no width given. */
static double
pdf_page_width (GtkWidget *inside,
                double     fallback)
{
    GtkWidget *scrolled = gtk_widget_get_ancestor (inside, GTK_TYPE_SCROLLED_WINDOW);
    int width = scrolled != NULL ? gtk_widget_get_width (scrolled) - 2 * PDF_PAGE_MARGIN : 0;

    return width > 0 ? width : fallback;
}

#ifdef PEREGRINE_HAVE_POPPLER

/* The document, touched only by the render thread once loaded. */
typedef struct
{
    gatomicrefcount ref_count;
    PopplerDocument *document;
    GCancellable *cancellable;
} PdfDoc;

static PdfDoc *
pdf_doc_ref (PdfDoc *doc)
{
    g_atomic_ref_count_inc (&doc->ref_count);
    return doc;
}

static void
pdf_doc_unref (PdfDoc *doc)
{
    if (g_atomic_ref_count_dec (&doc->ref_count))
    {
        g_clear_object (&doc->document);
        g_clear_object (&doc->cancellable);
        g_free (doc);
    }
}

typedef struct
{
    PdfDoc *doc;
    PeregrinePdfPage *page;
    double scale;
    GBytes *bytes;
    int width;
    int height;
    gsize stride;
} PdfJob;

static void
pdf_job_free (PdfJob *job)
{
    pdf_doc_unref (job->doc);
    g_clear_object (&job->page);
    g_clear_pointer (&job->bytes, g_bytes_unref);
    g_free (job);
}

/* Back on the main thread. */
static gboolean
pdf_render_done (gpointer user_data)
{
    PdfJob *job = user_data;
    PeregrinePdfPage *page = job->page;

    page->requested = FALSE;
    if (job->bytes != NULL && g_atomic_int_get (&page->bound) &&
        !g_cancellable_is_cancelled (job->doc->cancellable))
    {
        g_clear_object (&page->paintable);
        page->paintable = GDK_PAINTABLE (gdk_memory_texture_new (job->width, job->height,
                                                                 GDK_MEMORY_DEFAULT,
                                                                 job->bytes, job->stride));
        page->has_texture = TRUE;
        g_object_notify_by_pspec (G_OBJECT (page), page_properties[PAGE_PROP_PAINTABLE]);
    }

    pdf_job_free (job);

    return G_SOURCE_REMOVE;
}

/* In the render thread. */
static void
pdf_render (gpointer job_data,
            gpointer pool_data)
{
    PdfJob *job = job_data;
    PeregrinePdfPage *page = job->page;
    g_autoptr (PopplerPage) poppler_page = NULL;
    cairo_surface_t *surface;
    cairo_t *cr;

    if (g_cancellable_is_cancelled (job->doc->cancellable) ||
        !g_atomic_int_get (&page->bound))
    {
        g_idle_add (pdf_render_done, job);
        return;
    }

    poppler_page = poppler_document_get_page (job->doc->document, page->index);
    job->width = ceil (page->width * job->scale);
    job->height = ceil (page->height * job->scale);

    surface = cairo_image_surface_create (CAIRO_FORMAT_ARGB32, job->width, job->height);
    cr = cairo_create (surface);
    cairo_set_source_rgb (cr, 1, 1, 1);
    cairo_paint (cr);
    cairo_scale (cr, job->scale, job->scale);
    if (poppler_page != NULL)
    {
        poppler_page_render (poppler_page, cr);
    }
    cairo_destroy (cr);
    cairo_surface_flush (surface);

    if (cairo_surface_status (surface) == CAIRO_STATUS_SUCCESS)
    {
        job->stride = cairo_image_surface_get_stride (surface);
        job->bytes = g_bytes_new (cairo_image_surface_get_data (surface),
                                  job->stride * job->height);
    }
    cairo_surface_destroy (surface);

    g_idle_add (pdf_render_done, job);
}

static void
pdf_request_render (PeregrinePreviewContent *self,
                    PeregrinePdfPage        *page)
{
    GtkWidget *view = GTK_WIDGET (self->pdf_view);
    PdfJob *job;
    /* As many pixels as the page covers on screen. */
    double pixels = pdf_page_width (view, page->width * PDF_RENDER_SCALE) *
                    gtk_widget_get_scale_factor (view);

    if (self->pdf_pool == NULL || page->has_texture || page->requested)
    {
        return;
    }

    job = g_new0 (PdfJob, 1);
    job->doc = pdf_doc_ref (self->pdf_doc);
    job->page = g_object_ref (page);
    job->scale = CLAMP (pixels / page->width, 1, PDF_MAX_SCALE);
    page->requested = TRUE;
    g_thread_pool_push (self->pdf_pool, job, NULL);
}

typedef struct
{
    PopplerDocument *document;
    GArray *sizes; /* double pairs */
} PdfLoad;

static void
pdf_load_free (PdfLoad *load)
{
    g_clear_object (&load->document);
    g_clear_pointer (&load->sizes, g_array_unref);
    g_free (load);
}

static void
pdf_load_thread (GTask        *task,
                 gpointer      source_object,
                 gpointer      task_data,
                 GCancellable *cancellable)
{
    GFile *location = task_data;
    g_autoptr (GError) error = NULL;
    PdfLoad *load;
    int n_pages;

    PopplerDocument *document = poppler_document_new_from_gfile (location, NULL, cancellable, &error);

    if (document == NULL)
    {
        g_task_return_error (task, g_steal_pointer (&error));
        return;
    }

    load = g_new0 (PdfLoad, 1);
    load->document = document;
    load->sizes = g_array_new (FALSE, FALSE, sizeof (double));
    n_pages = poppler_document_get_n_pages (document);
    for (int i = 0; i < n_pages; i++)
    {
        g_autoptr (PopplerPage) page = poppler_document_get_page (document, i);
        double width = 1;
        double height = 1;

        if (page != NULL)
        {
            poppler_page_get_size (page, &width, &height);
        }
        g_array_append_val (load->sizes, width);
        g_array_append_val (load->sizes, height);
    }

    g_task_return_pointer (task, load, (GDestroyNotify) pdf_load_free);
}

static void
on_pdf_loaded (GObject      *source,
               GAsyncResult *result,
               gpointer      user_data)
{
    g_autoptr (LoadData) data = user_data;
    g_autoptr (GError) error = NULL;
    PdfLoad *load = g_task_propagate_pointer (G_TASK (result), &error);
    g_autoptr (PeregrinePreviewContent) self = load_data_get_self (data);
    PdfDoc *doc;

    if (self == NULL || load == NULL)
    {
        if (self != NULL)
        {
            g_debug ("PDF failed: %s", error->message);
            show_info (self);
        }
        g_clear_pointer (&load, pdf_load_free);
        return;
    }

    doc = g_new0 (PdfDoc, 1);
    g_atomic_ref_count_init (&doc->ref_count);
    doc->document = g_steal_pointer (&load->document);
    doc->cancellable = g_cancellable_new ();
    self->pdf_doc = doc;
    /* One thread, so the document is never used by two at once. */
    self->pdf_pool = g_thread_pool_new_full (pdf_render, NULL, (GDestroyNotify) pdf_job_free,
                                             1, FALSE, NULL);

    for (guint i = 0; i + 1 < load->sizes->len; i += 2)
    {
        PeregrinePdfPage *page = g_object_new (PEREGRINE_TYPE_PDF_PAGE, NULL);

        page->index = i / 2;
        page->width = g_array_index (load->sizes, double, i);
        page->height = g_array_index (load->sizes, double, i + 1);
        pdf_page_set_placeholder (page);
        g_list_store_append (self->pdf_pages, page);
        g_object_unref (page);
    }
    pdf_load_free (load);

    show_page (self, "pdf");
}

static void
load_pdf (PeregrinePreviewContent *self,
          GFile                   *location)
{
    g_autoptr (GTask) task = g_task_new (self, self->cancellable, on_pdf_loaded, load_data_new (self));

    g_task_set_task_data (task, g_object_ref (location), g_object_unref);
    g_task_run_in_thread (task, pdf_load_thread);
}

static void
clear_pdf (PeregrinePreviewContent *self)
{
    g_clear_handle_id (&self->pdf_rerender_id, g_source_remove);
    if (self->pdf_doc != NULL)
    {
        PdfDoc *doc = self->pdf_doc;

        g_cancellable_cancel (doc->cancellable);
        /* Queued jobs are freed here; a running one ends on its own. */
        g_thread_pool_free (g_steal_pointer (&self->pdf_pool), TRUE, FALSE);
        pdf_doc_unref (g_steal_pointer (&self->pdf_doc));
    }
    g_list_store_remove_all (self->pdf_pages);
}

#else

static void
clear_pdf (PeregrinePreviewContent *self)
{
    g_list_store_remove_all (self->pdf_pages);
}

#endif

/* A page in the list: as wide as the list and as high as its shape needs.
 * GtkPicture cannot be used here: shrinkable, its minimum height is 0, and
 * the list view gives each row its minimum. */

#define PEREGRINE_TYPE_PDF_SHEET (peregrine_pdf_sheet_get_type ())
G_DECLARE_FINAL_TYPE (PeregrinePdfSheet, peregrine_pdf_sheet, PEREGRINE, PDF_SHEET, GtkWidget)

struct _PeregrinePdfSheet
{
    GtkWidget parent_instance;

    GdkPaintable *paintable;
};

G_DEFINE_FINAL_TYPE (PeregrinePdfSheet, peregrine_pdf_sheet, GTK_TYPE_WIDGET)

enum
{
    SHEET_PROP_0,
    SHEET_PROP_PAINTABLE,
    SHEET_N_PROPS
};

static GParamSpec *sheet_properties[SHEET_N_PROPS];

static void
peregrine_pdf_sheet_measure (GtkWidget      *widget,
                             GtkOrientation  orientation,
                             int             for_size,
                             int            *minimum,
                             int            *natural,
                             int            *minimum_baseline,
                             int            *natural_baseline)
{
    PeregrinePdfSheet *self = PEREGRINE_PDF_SHEET (widget);
    double width = 1;
    double height = 1;
    double for_width;

    if (self->paintable != NULL)
    {
        width = MAX (1, gdk_paintable_get_intrinsic_width (self->paintable));
        height = MAX (1, gdk_paintable_get_intrinsic_height (self->paintable));
    }

    if (orientation == GTK_ORIENTATION_HORIZONTAL)
    {
        *minimum = 0;
        *natural = ceil (pdf_page_width (widget, width / PDF_RENDER_SCALE));
    }
    else
    {
        for_width = for_size >= 0 ? for_size :
                                    pdf_page_width (widget, width / PDF_RENDER_SCALE);
        *minimum = *natural = ceil (for_width * height / width);
    }
}

static void
peregrine_pdf_sheet_snapshot (GtkWidget   *widget,
                              GtkSnapshot *snapshot)
{
    PeregrinePdfSheet *self = PEREGRINE_PDF_SHEET (widget);

    if (self->paintable != NULL)
    {
        gdk_paintable_snapshot (self->paintable, snapshot,
                                gtk_widget_get_width (widget),
                                gtk_widget_get_height (widget));
    }
}

static void
pdf_sheet_set_paintable (PeregrinePdfSheet *self,
                         GdkPaintable      *paintable)
{
    gboolean resize = self->paintable == NULL || paintable == NULL ||
                      gdk_paintable_get_intrinsic_aspect_ratio (self->paintable) !=
                      gdk_paintable_get_intrinsic_aspect_ratio (paintable);

    if (!g_set_object (&self->paintable, paintable))
    {
        return;
    }

    if (resize)
    {
        gtk_widget_queue_resize (GTK_WIDGET (self));
    }
    gtk_widget_queue_draw (GTK_WIDGET (self));
}

static void
peregrine_pdf_sheet_set_property (GObject      *object,
                                  guint         prop_id,
                                  const GValue *value,
                                  GParamSpec   *pspec)
{
    PeregrinePdfSheet *self = PEREGRINE_PDF_SHEET (object);

    switch (prop_id)
    {
        case SHEET_PROP_PAINTABLE:
        {
            pdf_sheet_set_paintable (self, g_value_get_object (value));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_pdf_sheet_get_property (GObject    *object,
                                  guint       prop_id,
                                  GValue     *value,
                                  GParamSpec *pspec)
{
    PeregrinePdfSheet *self = PEREGRINE_PDF_SHEET (object);

    switch (prop_id)
    {
        case SHEET_PROP_PAINTABLE:
        {
            g_value_set_object (value, self->paintable);
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
peregrine_pdf_sheet_finalize (GObject *object)
{
    PeregrinePdfSheet *self = PEREGRINE_PDF_SHEET (object);

    g_clear_object (&self->paintable);

    G_OBJECT_CLASS (peregrine_pdf_sheet_parent_class)->finalize (object);
}

static void
peregrine_pdf_sheet_class_init (PeregrinePdfSheetClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->set_property = peregrine_pdf_sheet_set_property;
    object_class->get_property = peregrine_pdf_sheet_get_property;
    object_class->finalize = peregrine_pdf_sheet_finalize;
    widget_class->measure = peregrine_pdf_sheet_measure;
    widget_class->snapshot = peregrine_pdf_sheet_snapshot;

    sheet_properties[SHEET_PROP_PAINTABLE] =
        g_param_spec_object ("paintable", NULL, NULL, GDK_TYPE_PAINTABLE,
                             G_PARAM_READWRITE | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties (object_class, SHEET_N_PROPS, sheet_properties);

    gtk_widget_class_set_css_name (widget_class, "peregrine-pdf-sheet");
}

static void
peregrine_pdf_sheet_init (PeregrinePdfSheet *self)
{
    gtk_widget_set_overflow (GTK_WIDGET (self), GTK_OVERFLOW_HIDDEN);
}

static void
pdf_setup (GtkSignalListItemFactory *factory,
           GtkListItem              *item,
           gpointer                  user_data)
{
    GtkWidget *sheet = g_object_new (PEREGRINE_TYPE_PDF_SHEET, NULL);

    gtk_widget_set_margin_start (sheet, PDF_PAGE_MARGIN);
    gtk_widget_set_margin_end (sheet, PDF_PAGE_MARGIN);
    gtk_widget_set_margin_top (sheet, PDF_PAGE_MARGIN / 2);
    gtk_widget_set_margin_bottom (sheet, PDF_PAGE_MARGIN / 2);
    gtk_widget_add_css_class (sheet, "peregrine-preview-pdf-page");
    gtk_list_item_set_child (item, sheet);
    gtk_list_item_set_activatable (item, FALSE);
    gtk_list_item_set_selectable (item, FALSE);
    gtk_list_item_set_focusable (item, FALSE);
}

static void
pdf_bind (GtkSignalListItemFactory *factory,
          GtkListItem              *item,
          gpointer                  user_data)
{
    PeregrinePreviewContent *self = user_data;
    PeregrinePdfPage *page = gtk_list_item_get_item (item);
    GtkWidget *sheet = gtk_list_item_get_child (item);
    GBinding *binding;

    g_atomic_int_set (&page->bound, TRUE);
    binding = g_object_bind_property (page, "paintable", sheet, "paintable", G_BINDING_SYNC_CREATE);
    g_object_set_data (G_OBJECT (item), "peregrine-binding", binding);

#ifdef PEREGRINE_HAVE_POPPLER
    pdf_request_render (self, page);
#else
    (void) self;
#endif
}

static void
pdf_unbind (GtkSignalListItemFactory *factory,
            GtkListItem              *item,
            gpointer                  user_data)
{
    PeregrinePdfPage *page = gtk_list_item_get_item (item);
    GBinding *binding = g_object_get_data (G_OBJECT (item), "peregrine-binding");

    if (binding != NULL)
    {
        g_binding_unbind (binding);
        g_object_set_data (G_OBJECT (item), "peregrine-binding", NULL);
    }

    /* Only pages on screen keep their image, so a long document does not
     * fill the memory. */
    g_atomic_int_set (&page->bound, FALSE);
    if (page->has_texture)
    {
        pdf_page_set_placeholder (page);
    }
}

/* Media pages */

static void
on_audio_prepared (GtkMediaStream *stream,
                   GParamSpec     *pspec,
                   gpointer        user_data)
{
    if (gtk_media_stream_is_prepared (stream))
    {
        gtk_media_stream_play (stream);
    }
}

static void
clear_media (PeregrinePreviewContent *self)
{
    gtk_video_set_media_stream (self->video, NULL);

    if (self->audio_stream != NULL)
    {
        g_signal_handlers_disconnect_by_func (self->audio_stream, on_audio_prepared, NULL);
        gtk_media_stream_pause (self->audio_stream);
        gtk_media_controls_set_media_stream (self->audio_controls, NULL);
        g_clear_object (&self->audio_stream);
    }
}

static void
load_media (PeregrinePreviewContent *self,
            GFile                   *location)
{
    const char *mime_type = nautilus_file_get_mime_type (self->file);

    if (g_str_has_prefix (mime_type, "audio/"))
    {
        update_info (self);
        self->audio_stream = gtk_media_file_new_for_file (location);
        g_signal_connect (self->audio_stream, "notify::prepared", G_CALLBACK (on_audio_prepared), NULL);
        gtk_media_controls_set_media_stream (self->audio_controls, self->audio_stream);
        show_page (self, "audio");
    }
    else
    {
        gtk_video_set_file (self->video, location);
        show_page (self, "video");
    }
}

/* The file */

static void
on_file_changed (NautilusFile *file,
                 gpointer      user_data)
{
    PeregrinePreviewContent *self = user_data;

    update_info (self);
}

static gboolean
on_spinner_timeout (gpointer user_data)
{
    PeregrinePreviewContent *self = user_data;

    self->spinner_timeout_id = 0;
    gtk_widget_set_visible (self->spinner, TRUE);

    return G_SOURCE_REMOVE;
}

static void
clear_file (PeregrinePreviewContent *self)
{
    self->generation++;
    g_cancellable_cancel (self->cancellable);
    g_clear_object (&self->cancellable);
    g_clear_handle_id (&self->spinner_timeout_id, g_source_remove);
    g_clear_handle_id (&self->frame_timeout_id, g_source_remove);

    clear_media (self);
    clear_pdf (self);
    g_clear_object (&self->gly_image);
    gtk_picture_set_paintable (self->image, NULL);
    gtk_text_buffer_set_text (gtk_text_view_get_buffer (self->text_view), "", 0);

    if (self->file != NULL)
    {
        g_clear_signal_handler (&self->file_changed_id, self->file);
        nautilus_file_monitor_remove (self->file, self);
        g_clear_pointer (&self->file, nautilus_file_unref);
    }
}

/**
 * peregrine_preview_content_set_file:
 * @file: (nullable): the file to show, or %NULL to show nothing and stop
 *   any playback
 */
void
peregrine_preview_content_set_file (PeregrinePreviewContent *self,
                                    NautilusFile            *file)
{
    g_autoptr (GFile) location = NULL;
    PeregrinePreviewKind kind;

    g_return_if_fail (PEREGRINE_IS_PREVIEW_CONTENT (self));

    if (file != NULL && file == self->file)
    {
        return;
    }

    clear_file (self);
    show_page (self, "loading");

    if (file == NULL)
    {
        return;
    }

    self->file = nautilus_file_ref (file);
    self->cancellable = g_cancellable_new ();
    nautilus_file_monitor_add (file, self,
                               NAUTILUS_ATTRIBUTE_INFO |
                               NAUTILUS_ATTRIBUTE_THUMBNAIL_BUFFER |
                               NAUTILUS_ATTRIBUTE_DIRECTORY_ITEM_COUNT);
    self->file_changed_id = g_signal_connect (file, "changed", G_CALLBACK (on_file_changed), self);

    location = nautilus_file_get_location (file);
    kind = peregrine_preview_kind_for_content_type (nautilus_file_get_mime_type (file));

    switch (kind)
    {
        case PEREGRINE_PREVIEW_IMAGE:
        {
            load_image (self, location);
        }
        break;

        case PEREGRINE_PREVIEW_PDF:
        {
#ifdef PEREGRINE_HAVE_POPPLER
            load_pdf (self, location);
#else
            show_info (self);
#endif
        }
        break;

        case PEREGRINE_PREVIEW_TEXT:
        {
            load_text (self, location);
        }
        break;

        case PEREGRINE_PREVIEW_MEDIA:
        {
            load_media (self, location);
        }
        break;

        case PEREGRINE_PREVIEW_INFO:
        default:
        {
            show_info (self);
        }
        break;
    }

    if (g_strcmp0 (gtk_stack_get_visible_child_name (self->stack), "loading") == 0)
    {
        self->spinner_timeout_id = g_timeout_add (SPINNER_DELAY_MS, on_spinner_timeout, self);
    }
}

NautilusFile *
peregrine_preview_content_get_file (PeregrinePreviewContent *self)
{
    g_return_val_if_fail (PEREGRINE_IS_PREVIEW_CONTENT (self), NULL);

    return self->file;
}

/**
 * peregrine_preview_content_get_page:
 *
 * Returns: the page on show: "loading", "info", "image", "pdf", "text",
 *   "video" or "audio"
 */
const char *
peregrine_preview_content_get_page (PeregrinePreviewContent *self)
{
    g_return_val_if_fail (PEREGRINE_IS_PREVIEW_CONTENT (self), NULL);

    return gtk_stack_get_visible_child_name (self->stack);
}

GtkWidget *
peregrine_preview_content_new (void)
{
    return g_object_new (PEREGRINE_TYPE_PREVIEW_CONTENT, NULL);
}

/* Building the pages */

static GtkWidget *
scrolled (GtkWidget *child)
{
    GtkWidget *window = gtk_scrolled_window_new ();

    gtk_scrolled_window_set_child (GTK_SCROLLED_WINDOW (window), child);

    return window;
}

static GtkWidget *
build_info_page (PeregrinePreviewContent *self)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_HORIZONTAL, 24);
    GtkWidget *text = gtk_box_new (GTK_ORIENTATION_VERTICAL, 6);

    gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (box, GTK_ALIGN_CENTER);
    gtk_widget_set_margin_start (box, 24);
    gtk_widget_set_margin_end (box, 24);
    gtk_widget_add_css_class (box, "peregrine-preview-info");

    self->info_icon = GTK_PICTURE (gtk_picture_new ());
    gtk_picture_set_content_fit (self->info_icon, GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_widget_set_size_request (GTK_WIDGET (self->info_icon), INFO_ICON_SIZE, INFO_ICON_SIZE);
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->info_icon));

    gtk_widget_set_valign (text, GTK_ALIGN_CENTER);
    self->info_name = GTK_LABEL (gtk_label_new (NULL));
    self->info_kind = GTK_LABEL (gtk_label_new (NULL));
    self->info_modified = GTK_LABEL (gtk_label_new (NULL));
    gtk_widget_add_css_class (GTK_WIDGET (self->info_name), "title-2");
    gtk_widget_add_css_class (GTK_WIDGET (self->info_kind), "dim-label");
    gtk_widget_add_css_class (GTK_WIDGET (self->info_modified), "dim-label");
    GtkLabel *labels[] = { self->info_name, self->info_kind, self->info_modified };

    for (guint i = 0; i < G_N_ELEMENTS (labels); i++)
    {
        GtkLabel *label = labels[i];

        gtk_label_set_xalign (label, 0);
        gtk_label_set_wrap (label, TRUE);
        gtk_label_set_wrap_mode (label, PANGO_WRAP_WORD_CHAR);
        gtk_label_set_max_width_chars (label, 40);
        gtk_label_set_selectable (label, FALSE);
        gtk_box_append (GTK_BOX (text), GTK_WIDGET (label));
    }
    gtk_box_append (GTK_BOX (box), text);

    return box;
}

static GtkWidget *
build_audio_page (PeregrinePreviewContent *self)
{
    GtkWidget *box = gtk_box_new (GTK_ORIENTATION_VERTICAL, 18);

    gtk_widget_set_halign (box, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (box, GTK_ALIGN_CENTER);

    self->audio_icon = GTK_PICTURE (gtk_picture_new ());
    gtk_picture_set_content_fit (self->audio_icon, GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_widget_set_size_request (GTK_WIDGET (self->audio_icon), AUDIO_ICON_SIZE, AUDIO_ICON_SIZE);
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->audio_icon));

    self->audio_name = GTK_LABEL (gtk_label_new (NULL));
    gtk_label_set_ellipsize (self->audio_name, PANGO_ELLIPSIZE_MIDDLE);
    gtk_label_set_max_width_chars (self->audio_name, 40);
    gtk_widget_add_css_class (GTK_WIDGET (self->audio_name), "title-3");
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->audio_name));

    self->audio_controls = GTK_MEDIA_CONTROLS (gtk_media_controls_new (NULL));
    gtk_widget_set_size_request (GTK_WIDGET (self->audio_controls), 360, -1);
    gtk_box_append (GTK_BOX (box), GTK_WIDGET (self->audio_controls));

    return box;
}

#ifdef PEREGRINE_HAVE_POPPLER
static gboolean
on_pdf_rerender_timeout (gpointer user_data)
{
    PeregrinePreviewContent *self = user_data;
    guint n_pages = g_list_model_get_n_items (G_LIST_MODEL (self->pdf_pages));

    self->pdf_rerender_id = 0;
    for (guint i = 0; i < n_pages; i++)
    {
        g_autoptr (PeregrinePdfPage) page = g_list_model_get_item (G_LIST_MODEL (self->pdf_pages), i);

        if (g_atomic_int_get (&page->bound) && page->has_texture)
        {
            /* The old image stays until the new one is drawn. */
            page->has_texture = FALSE;
            pdf_request_render (self, page);
        }
    }

    return G_SOURCE_REMOVE;
}
#endif

/* Rows take their height from the width (see pdf_page_width), so a new
 * width measures them again; once it settles, pages are drawn again for
 * it. */
static void
on_pdf_width_changed (PeregrinePreviewContent *self)
{
    for (GtkWidget *row = gtk_widget_get_first_child (GTK_WIDGET (self->pdf_view));
         row != NULL;
         row = gtk_widget_get_next_sibling (row))
    {
        GtkWidget *sheet = gtk_widget_get_first_child (row);

        if (sheet != NULL)
        {
            gtk_widget_queue_resize (sheet);
        }
    }

#ifdef PEREGRINE_HAVE_POPPLER
    g_clear_handle_id (&self->pdf_rerender_id, g_source_remove);
    self->pdf_rerender_id = g_timeout_add (PDF_RERENDER_DELAY_MS, on_pdf_rerender_timeout, self);
#endif
}

static GtkWidget *
build_pdf_page (PeregrinePreviewContent *self)
{
    GtkListItemFactory *factory = gtk_signal_list_item_factory_new ();
    GtkNoSelection *selection;
    GtkWidget *window;

    g_signal_connect (factory, "setup", G_CALLBACK (pdf_setup), self);
    g_signal_connect (factory, "bind", G_CALLBACK (pdf_bind), self);
    g_signal_connect (factory, "unbind", G_CALLBACK (pdf_unbind), self);

    self->pdf_pages = g_list_store_new (PEREGRINE_TYPE_PDF_PAGE);
    selection = gtk_no_selection_new (g_object_ref (G_LIST_MODEL (self->pdf_pages)));
    self->pdf_view = GTK_LIST_VIEW (gtk_list_view_new (GTK_SELECTION_MODEL (selection), factory));
    gtk_widget_add_css_class (GTK_WIDGET (self->pdf_view), "peregrine-preview-pdf");

    window = scrolled (GTK_WIDGET (self->pdf_view));
    gtk_scrolled_window_set_policy (GTK_SCROLLED_WINDOW (window), GTK_POLICY_NEVER, GTK_POLICY_AUTOMATIC);
    g_signal_connect_object (gtk_scrolled_window_get_hadjustment (GTK_SCROLLED_WINDOW (window)),
                             "notify::page-size", G_CALLBACK (on_pdf_width_changed), self,
                             G_CONNECT_SWAPPED);

    return window;
}

static void
peregrine_preview_content_dispose (GObject *object)
{
    PeregrinePreviewContent *self = PEREGRINE_PREVIEW_CONTENT (object);

    if (self->stack != NULL)
    {
        clear_file (self);
    }
    g_clear_pointer ((GtkWidget **) &self->stack, gtk_widget_unparent);

    G_OBJECT_CLASS (peregrine_preview_content_parent_class)->dispose (object);
}

static void
peregrine_preview_content_finalize (GObject *object)
{
    PeregrinePreviewContent *self = PEREGRINE_PREVIEW_CONTENT (object);

    g_clear_object (&self->pdf_pages);

    G_OBJECT_CLASS (peregrine_preview_content_parent_class)->finalize (object);
}

static void
peregrine_preview_content_get_property (GObject    *object,
                                        guint       prop_id,
                                        GValue     *value,
                                        GParamSpec *pspec)
{
    PeregrinePreviewContent *self = PEREGRINE_PREVIEW_CONTENT (object);

    switch (prop_id)
    {
        case PROP_PAGE:
        {
            g_value_set_string (value, peregrine_preview_content_get_page (self));
        }
        break;

        default:
        {
            G_OBJECT_WARN_INVALID_PROPERTY_ID (object, prop_id, pspec);
        }
    }
}

static void
on_visible_child_changed (PeregrinePreviewContent *self)
{
    g_object_notify_by_pspec (G_OBJECT (self), properties[PROP_PAGE]);
}

static void
peregrine_preview_content_init (PeregrinePreviewContent *self)
{
    GtkWidget *loading = gtk_box_new (GTK_ORIENTATION_VERTICAL, 0);
    GtkWidget *text_view;

    self->stack = GTK_STACK (gtk_stack_new ());
    gtk_widget_set_parent (GTK_WIDGET (self->stack), GTK_WIDGET (self));

    self->spinner = adw_spinner_new ();
    gtk_widget_set_size_request (self->spinner, 32, 32);
    gtk_widget_set_halign (self->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_valign (self->spinner, GTK_ALIGN_CENTER);
    gtk_widget_set_vexpand (self->spinner, TRUE);
    gtk_widget_set_visible (self->spinner, FALSE);
    gtk_box_append (GTK_BOX (loading), self->spinner);
    gtk_stack_add_named (self->stack, loading, "loading");

    gtk_stack_add_named (self->stack, build_info_page (self), "info");

    self->image = GTK_PICTURE (gtk_picture_new ());
    gtk_picture_set_content_fit (self->image, GTK_CONTENT_FIT_SCALE_DOWN);
    gtk_picture_set_can_shrink (self->image, TRUE);
    gtk_widget_add_css_class (GTK_WIDGET (self->image), "peregrine-preview-image");
    gtk_stack_add_named (self->stack, GTK_WIDGET (self->image), "image");

    text_view = gtk_text_view_new ();
    self->text_view = GTK_TEXT_VIEW (text_view);
    gtk_text_view_set_editable (self->text_view, FALSE);
    gtk_text_view_set_cursor_visible (self->text_view, FALSE);
    gtk_text_view_set_monospace (self->text_view, TRUE);
    gtk_text_view_set_wrap_mode (self->text_view, GTK_WRAP_WORD_CHAR);
    gtk_text_view_set_top_margin (self->text_view, 12);
    gtk_text_view_set_bottom_margin (self->text_view, 12);
    gtk_text_view_set_left_margin (self->text_view, 12);
    gtk_text_view_set_right_margin (self->text_view, 12);
    gtk_widget_add_css_class (text_view, "peregrine-preview-text");
    gtk_stack_add_named (self->stack, scrolled (text_view), "text");

    gtk_stack_add_named (self->stack, build_pdf_page (self), "pdf");

    self->video = GTK_VIDEO (gtk_video_new ());
    gtk_video_set_autoplay (self->video, TRUE);
    gtk_stack_add_named (self->stack, GTK_WIDGET (self->video), "video");

    gtk_stack_add_named (self->stack, build_audio_page (self), "audio");

    gtk_stack_set_visible_child_name (self->stack, "loading");
    g_signal_connect_swapped (self->stack, "notify::visible-child-name",
                              G_CALLBACK (on_visible_child_changed), self);
}

static void
peregrine_preview_content_class_init (PeregrinePreviewContentClass *klass)
{
    GObjectClass *object_class = G_OBJECT_CLASS (klass);
    GtkWidgetClass *widget_class = GTK_WIDGET_CLASS (klass);

    object_class->dispose = peregrine_preview_content_dispose;
    object_class->finalize = peregrine_preview_content_finalize;
    object_class->get_property = peregrine_preview_content_get_property;

    properties[PROP_PAGE] = g_param_spec_string ("page", NULL, NULL, NULL,
                                                 G_PARAM_READABLE | G_PARAM_STATIC_STRINGS);
    g_object_class_install_properties (object_class, N_PROPS, properties);

    gtk_widget_class_set_layout_manager_type (widget_class, GTK_TYPE_BIN_LAYOUT);
    gtk_widget_class_set_css_name (widget_class, "peregrine-preview-content");
}
