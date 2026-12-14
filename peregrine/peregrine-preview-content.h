/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#pragma once

#include <gtk/gtk.h>

#include "nautilus-types.h"

G_BEGIN_DECLS

typedef enum
{
    PEREGRINE_PREVIEW_INFO,
    PEREGRINE_PREVIEW_IMAGE,
    PEREGRINE_PREVIEW_PDF,
    PEREGRINE_PREVIEW_TEXT,
    PEREGRINE_PREVIEW_MEDIA,
} PeregrinePreviewKind;

PeregrinePreviewKind peregrine_preview_kind_for_content_type (const char *content_type);

#define PEREGRINE_TYPE_PREVIEW_CONTENT (peregrine_preview_content_get_type ())

G_DECLARE_FINAL_TYPE (PeregrinePreviewContent, peregrine_preview_content,
                      PEREGRINE, PREVIEW_CONTENT, GtkWidget)

GtkWidget    *peregrine_preview_content_new      (void);

void          peregrine_preview_content_set_file (PeregrinePreviewContent *self,
                                                  NautilusFile            *file);
NautilusFile *peregrine_preview_content_get_file (PeregrinePreviewContent *self);

const char   *peregrine_preview_content_get_page (PeregrinePreviewContent *self);

G_END_DECLS
