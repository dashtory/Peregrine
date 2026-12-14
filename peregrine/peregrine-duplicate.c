/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Duplicate and Copy Path.
 *
 * Upstream names a copy made in its own folder "name (Copy).ext", then
 * "name (Copy 2).ext"; Peregrine names it "name copy.ext", then
 * "name copy 2.ext", and a copy of "name copy.ext" is "name copy 2.ext".
 * The copy job asks for a name through get_unique_target_file, which
 * Peregrine points here; the count goes up by one until a free name is
 * found.
 */

#define G_LOG_DOMAIN "peregrine-duplicate"

#include <config.h>

#include "peregrine-duplicate.h"

#include <string.h>

#include "peregrine.h"
#include "nautilus-file.h"
#include "nautilus-filename-utilities.h"

static const char *
copy_word (void)
{
    /* Translators: added to a file name when it is duplicated:
     * "report copy.txt". Lower case in English. */
    return P_ ("copy");
}

static char *
copy_appendix (size_t count)
{
    if (count <= 1)
    {
        return g_strdup (copy_word ());
    }

    /* Translators: added to a file name when it is duplicated again:
     * "report copy 2.txt". %zu is the number of the copy, 2 or more. */
    return g_strdup_printf (P_ ("copy %zu"), count);
}

/* Whether @appendix is one this module makes, and which copy it names. */
static gboolean
parse_appendix (const char *appendix,
                size_t     *count)
{
    if (g_str_equal (appendix, copy_word ()))
    {
        *count = 1;
        return TRUE;
    }

    /* The number may stand anywhere in a translation: try each run of
     * digits, and keep it if it makes the very same appendix (so "copy 02"
     * and "copy 1" are no copies). */
    for (const char *digit = appendix; *digit != '\0'; digit++)
    {
        guint64 number;
        g_autofree char *made = NULL;

        if (!g_ascii_isdigit (*digit) ||
            (digit > appendix && g_ascii_isdigit (digit[-1])))
        {
            continue;
        }

        number = g_ascii_strtoull (digit, NULL, 10);
        if (number < 2 || number > G_MAXUINT32)
        {
            continue;
        }

        made = copy_appendix (number);
        if (g_str_equal (made, appendix))
        {
            *count = number;
            return TRUE;
        }
    }

    return FALSE;
}

/* Splits "name copy 2" into the length of "name" and the count 2; a name
 * that is no copy keeps its whole length and the count 0. */
static void
parse_previous_name (const char *name,
                     size_t      length,
                     size_t     *base_length,
                     size_t     *count)
{
    *base_length = length;
    *count = 0;

    for (size_t space = length; space > 1; space--)
    {
        g_autofree char *appendix = NULL;

        if (name[space - 1] != ' ')
        {
            continue;
        }

        appendix = g_strndup (name + space, length - space);
        if (parse_appendix (appendix, count))
        {
            *base_length = space - 1;
            return;
        }
    }
}

/**
 * peregrine_filename_for_copy:
 * @name: name of the original file
 * @count_increment: how many copies above @name's own the new one is
 * @max_length: the longest name allowed, in bytes, or -1
 * @ignore_extension: whether the whole name counts (for folders)
 *
 * The name for a copy of @name in the same folder: "name copy.ext"
 * for the first, "name copy N.ext" after it. The extension is upstream's
 * (nautilus_filename_get_extension, so ".tar.gz" stays whole). Takes the
 * place of nautilus_filename_for_copy for the copy job.
 *
 * Returns: (transfer full): the new name.
 */
char *
peregrine_filename_for_copy (const char *name,
                             int         count_increment,
                             int         max_length,
                             gboolean    ignore_extension)
{
    g_return_val_if_fail (name != NULL && name[0] != '\0', NULL);
    g_return_val_if_fail (count_increment > 0, NULL);

    const char *extension = ignore_extension ? "" : nautilus_filename_get_extension (name);
    size_t length = ignore_extension ? strlen (name) : (size_t) (extension - name);
    size_t base_length;
    size_t count;

    parse_previous_name (name, length, &base_length, &count);

    g_autofree char *base = g_strndup (name, base_length);
    g_autofree char *appendix = copy_appendix (count + count_increment);
    char *result = g_strdup_printf ("%s %s%s", base, appendix, extension);

    nautilus_filename_shorten_base (&result, base, max_length);

    return result;
}

/**
 * peregrine_pathnames:
 * @files: (element-type NautilusFile): the files
 *
 * The text that Copy Path copies: each file's path, or its URI when it
 * has no local path, one per line, with no line break after the last.
 *
 * Returns: (transfer full): the text.
 */
char *
peregrine_pathnames (GList *files)
{
    g_autoptr (GString) text = g_string_new (NULL);

    for (GList *l = files; l != NULL; l = l->next)
    {
        g_autoptr (GFile) location = nautilus_file_get_location (l->data);
        g_autofree char *path = g_file_get_path (location);

        if (text->len > 0)
        {
            g_string_append_c (text, '\n');
        }
        if (path != NULL)
        {
            g_string_append (text, path);
        }
        else
        {
            g_autofree char *uri = g_file_get_uri (location);

            g_string_append (text, uri);
        }
    }

    return g_string_free_and_steal (g_steal_pointer (&text));
}

/**
 * peregrine_copy_pathnames:
 * @widget: a widget on the display whose clipboard is used
 * @files: (element-type NautilusFile): the files
 *
 * Puts the paths of @files on the clipboard as plain text only, so that
 * pasting them into a folder pastes no files.
 */
void
peregrine_copy_pathnames (GtkWidget *widget,
                          GList     *files)
{
    g_autofree char *text = NULL;

    if (files == NULL)
    {
        return;
    }

    text = peregrine_pathnames (files);
    gdk_clipboard_set_text (gtk_widget_get_clipboard (widget), text);
}
