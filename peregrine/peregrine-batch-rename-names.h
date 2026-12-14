/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New names for batch rename: Find and Replace, Insert Text, Format and a
 * template with fields, and the problems a set of new names has. No widgets
 * and no disk here.
 */

#pragma once

#include <glib.h>

G_BEGIN_DECLS

typedef enum
{
    PEREGRINE_RENAME_REPLACE,
    PEREGRINE_RENAME_ADD,
    PEREGRINE_RENAME_FORMAT,
    PEREGRINE_RENAME_TEMPLATE,
} PeregrineRenameMode;

typedef enum
{
    PEREGRINE_RENAME_FORMAT_INDEX,
    PEREGRINE_RENAME_FORMAT_COUNTER,
    PEREGRINE_RENAME_FORMAT_DATE,
} PeregrineRenameFormat;

typedef enum
{
    PEREGRINE_RENAME_DATE_MODIFIED,
    PEREGRINE_RENAME_DATE_CREATED,
    PEREGRINE_RENAME_DATE_TAKEN,
} PeregrineRenameDateSource;

typedef enum
{
    PEREGRINE_RENAME_CASE_KEEP,
    PEREGRINE_RENAME_CASE_LOWER,
    PEREGRINE_RENAME_CASE_UPPER,
    PEREGRINE_RENAME_CASE_TITLE,
} PeregrineRenameCase;

/* What the dialog's fields say. Strings may be NULL for empty. */
typedef struct
{
    PeregrineRenameMode mode;

    /* Find and Replace */
    const char *find;
    const char *replace;
    gboolean match_case;
    gboolean replace_whole_name;

    /* Insert Text */
    const char *add_text;
    gboolean add_before;
    gboolean add_whole_name;

    /* Format */
    PeregrineRenameFormat format;
    gboolean format_before;
    const char *custom_format;
    gint64 start_number;
    GDateTime *now;
    gboolean use_24_hour;

    /* Template */
    const char *template_name;
    const char *template_extension;
    gint64 counter_start;
    gint64 counter_step;
    guint counter_digits;
    PeregrineRenameDateSource date_source;
    PeregrineRenameCase case_mode;
    const char *then_find;
    const char *then_replace;
} PeregrineRenameParams;

/* One item to rename. Dates may be NULL when unknown. */
typedef struct
{
    const char *name;
    gboolean is_folder;
    const char *parent_name;
    const char *grandparent_name;
    GDateTime *modified;
    GDateTime *created;
    GDateTime *taken;
} PeregrineRenameItem;

typedef enum
{
    PEREGRINE_RENAME_NOTE_NONE = 0,
    /* A date the template asked for was missing: Date Modified was used. */
    PEREGRINE_RENAME_NOTE_DATE_FALLBACK = 1 << 0,
} PeregrineRenameNotes;

typedef enum
{
    PEREGRINE_RENAME_PROBLEM_NONE,
    PEREGRINE_RENAME_PROBLEM_EMPTY,
    PEREGRINE_RENAME_PROBLEM_SLASH,
    PEREGRINE_RENAME_PROBLEM_DOTS,
    PEREGRINE_RENAME_PROBLEM_TOO_LONG,
    PEREGRINE_RENAME_PROBLEM_DUPLICATE,
    PEREGRINE_RENAME_PROBLEM_EXISTS,
} PeregrineRenameProblem;

/* The longest name, in bytes, most file systems take. */
#define PEREGRINE_RENAME_MAX_NAME_BYTES 255

const char *peregrine_rename_get_extension (const char *name,
                                            gboolean    is_folder);

char *peregrine_rename_new_name (const PeregrineRenameParams *params,
                                 const PeregrineRenameItem   *item,
                                 guint                        index,
                                 PeregrineRenameNotes        *notes);

gboolean peregrine_rename_template_check (const char  *mask,
                                          char       **unknown_field);

gboolean peregrine_rename_template_uses_dates (const char *mask);

gboolean peregrine_rename_params_use_dates (const PeregrineRenameParams *params);

char *peregrine_rename_format_date (GDateTime *date,
                                    gboolean   use_24_hour);

gboolean peregrine_rename_extension_changes (const char *old_name,
                                             const char *new_name,
                                             gboolean    is_folder);

void peregrine_rename_find_problems (guint                   n_items,
                                     const char * const     *old_names,
                                     const char * const     *new_names,
                                     const char * const     *folders,
                                     GHashTable             *existing,
                                     PeregrineRenameProblem *problems);

G_END_DECLS
