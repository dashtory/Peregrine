/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Which page of the preview window shows a file of each type.
 */

#include <config.h>

#include <glib.h>

#include "peregrine/peregrine-preview-content.h"

static void
test_kind_for_content_type (void)
{
    static const struct
    {
        const char *content_type;
        PeregrinePreviewKind kind;
    } cases[] =
    {
        { "image/png", PEREGRINE_PREVIEW_IMAGE },
        { "image/svg+xml", PEREGRINE_PREVIEW_IMAGE },
        { "application/pdf", PEREGRINE_PREVIEW_PDF },
        { "text/plain", PEREGRINE_PREVIEW_TEXT },
        { "text/x-csrc", PEREGRINE_PREVIEW_TEXT },
        { "text/markdown", PEREGRINE_PREVIEW_TEXT },
        { "application/json", PEREGRINE_PREVIEW_TEXT },
        { "application/x-shellscript", PEREGRINE_PREVIEW_TEXT },
        { "video/mp4", PEREGRINE_PREVIEW_MEDIA },
        { "audio/ogg", PEREGRINE_PREVIEW_MEDIA },
        { "inode/directory", PEREGRINE_PREVIEW_INFO },
        { "application/zip", PEREGRINE_PREVIEW_INFO },
        { "application/octet-stream", PEREGRINE_PREVIEW_INFO },
        { NULL, PEREGRINE_PREVIEW_INFO },
    };

    for (guint i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        g_test_message ("%s", cases[i].content_type);
        g_assert_cmpint (peregrine_preview_kind_for_content_type (cases[i].content_type),
                         ==, cases[i].kind);
    }
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/preview/kind-for-content-type", test_kind_for_content_type);

    return g_test_run ();
}
