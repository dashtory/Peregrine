/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New names for batch rename.
 *
 * Where a name ends and its extension starts is upstream's rule
 * (nautilus_filename_get_extension: the last dot, ".tar.*" whole, none
 * after a leading dot or with a space in it); folders have none.
 *
 * - Find and Replace finds the text anywhere in the name, case aside
 *   unless asked; "*" stands for any text and "?" for one character, and
 *   in the replacement they put back what they matched, in order. Over the
 *   whole name by default; else the extension stays out of it.
 * - Insert Text goes before the name, or after it and before the
 *   extension; over the whole name, after the extension.
 * - Format: a blank Custom Name keeps each name; Name and Number as
 *   "Name1", Name and Padded Number as "Name00001", Name and Date as
 *   "Name 2026-12-13 at 9.41.07 PM" (the time the dialog opened). The
 *   extension stays.
 * - The template is a name mask and an extension mask with fields in
 *   brackets; "[[" and "]]" are a bracket.
 */

#define G_LOG_DOMAIN "peregrine"

#include <config.h>

#include "peregrine-batch-rename-names.h"

#include <string.h>

#include "peregrine.h"
#include "nautilus-filename-utilities.h"

const char *
peregrine_rename_get_extension (const char *name,
                                gboolean    is_folder)
{
    if (is_folder)
    {
        return name + strlen (name);
    }

    return nautilus_filename_get_extension (name);
}

/* "*" and "?" in a text to find. */
static gboolean
has_wildcards (const char *text)
{
    return text != NULL && strpbrk (text, "*?") != NULL;
}

typedef struct
{
    const char *replacement;
    gboolean wild;
} ReplaceData;

static gboolean
replace_match (const GMatchInfo *info,
               GString          *result,
               gpointer          user_data)
{
    ReplaceData *data = user_data;
    g_autofree char *whole = g_match_info_fetch (info, 0);
    guint group = 1;

    /* "*" matches nothing too; such a match is left alone, or "*" alone
     * would add the replacement between every two letters. */
    if (whole == NULL || *whole == '\0')
    {
        return FALSE;
    }

    if (!data->wild || !has_wildcards (data->replacement))
    {
        g_string_append (result, data->replacement);

        return FALSE;
    }

    for (const char *p = data->replacement; *p != '\0'; p++)
    {
        if (*p == '*' || *p == '?')
        {
            g_autofree char *part = g_match_info_fetch (info, group++);

            g_string_append (result, part != NULL ? part : "");
        }
        else
        {
            g_string_append_c (result, *p);
        }
    }

    return FALSE;
}

static char *
replace_text (const char *text,
              const char *find,
              const char *replacement,
              gboolean    match_case)
{
    g_autoptr (GString) pattern = g_string_new (NULL);
    g_autoptr (GRegex) regex = NULL;
    ReplaceData data = { replacement != NULL ? replacement : "", has_wildcards (find) };
    GRegexCompileFlags flags = G_REGEX_DOTALL;
    char *result;

    if (find == NULL || *find == '\0')
    {
        return g_strdup (text);
    }

    for (const char *p = find; *p != '\0'; p = g_utf8_next_char (p))
    {
        if (*p == '*')
        {
            g_string_append (pattern, "(.*)");
        }
        else if (*p == '?')
        {
            g_string_append (pattern, "(.)");
        }
        else
        {
            g_autofree char *escaped = g_regex_escape_string (p, g_utf8_next_char (p) - p);

            g_string_append (pattern, escaped);
        }
    }

    if (!match_case)
    {
        flags |= G_REGEX_CASELESS;
    }

    regex = g_regex_new (pattern->str, flags, 0, NULL);
    if (regex == NULL)
    {
        return g_strdup (text);
    }

    result = g_regex_replace_eval (regex, text, -1, 0, 0, replace_match, &data, NULL);

    return result != NULL ? result : g_strdup (text);
}

static gboolean
starts_word (gunichar previous)
{
    return previous == 0 || g_unichar_isspace (previous) ||
           (previous < 128 && strchr ("_-.([", (int) previous) != NULL);
}

static char *
change_case (const char          *text,
             PeregrineRenameCase  case_mode)
{
    switch (case_mode)
    {
        case PEREGRINE_RENAME_CASE_LOWER:
        {
            return g_utf8_strdown (text, -1);
        }

        case PEREGRINE_RENAME_CASE_UPPER:
        {
            return g_utf8_strup (text, -1);
        }

        case PEREGRINE_RENAME_CASE_TITLE:
        {
            GString *result = g_string_new (NULL);
            gunichar previous = 0;

            for (const char *p = text; *p != '\0'; p = g_utf8_next_char (p))
            {
                gunichar c = g_utf8_get_char (p);

                g_string_append_unichar (result, starts_word (previous) ? g_unichar_totitle (c) : g_unichar_tolower (c));
                previous = c;
            }

            return g_string_free (result, FALSE);
        }

        case PEREGRINE_RENAME_CASE_KEEP:
        default:
        {
            return g_strdup (text);
        }
    }
}

char *
peregrine_rename_format_date (GDateTime *date,
                              gboolean   use_24_hour)
{
    /* TRANSLATORS: a date added to file names by Rename's Name and Date:
     * "2026-12-13 at 21.41.07". See g_date_time_format(). */
    const char *format_24 = P_ ("%Y-%m-%d at %H.%M.%S");
    /* TRANSLATORS: the same with a 12-hour clock: "2026-12-13 at 9.41.07 PM". */
    const char *format_12 = P_ ("%Y-%m-%d at %-l.%M.%S %p");

    return g_date_time_format (date, use_24_hour ? format_24 : format_12);
}

/* Characters of @text from @start for @length (both may be out of range). */
static char *
substring (const char *text,
           glong       start,
           glong       length)
{
    glong n = g_utf8_strlen (text, -1);

    if (start < 0)
    {
        length += start;
        start = 0;
    }
    if (start >= n || length <= 0)
    {
        return g_strdup ("");
    }

    return g_utf8_substring (text, start, MIN (n, start + length));
}

/* [N], [N3], [N2-5], [N2,5], [N5-], [N-3-], [N2--2]: positions count from
 * 1, negative ones from the end. */
static char *
field_range (const char *source,
             const char *spec)
{
    glong n = g_utf8_strlen (source, -1);
    char *end;
    gint64 first;
    glong start;

    if (*spec == '\0')
    {
        return g_strdup (source);
    }

    first = g_ascii_strtoll (spec, &end, 10);
    start = first > 0 ? first - 1 : n + first;

    if (*end == '\0')
    {
        return substring (source, start, 1);
    }

    if (*end == ',')
    {
        return substring (source, start, g_ascii_strtoll (end + 1, NULL, 10));
    }

    /* *end == '-' */
    if (end[1] == '\0')
    {
        return substring (source, start, n - start);
    }
    else
    {
        gint64 last = g_ascii_strtoll (end + 1, NULL, 10);
        glong stop = last > 0 ? last : n + last + 1;

        return substring (source, start, stop - start);
    }
}

static GRegex *
range_regex (void)
{
    static GRegex *regex = NULL;

    if (g_once_init_enter_pointer (&regex))
    {
        g_once_init_leave_pointer (&regex, g_regex_new ("^([NEPG])((-?[0-9]+)([-,](-?[0-9]+)?)?)?$", 0, 0, NULL));
    }

    return regex;
}

static GRegex *
counter_regex (void)
{
    static GRegex *regex = NULL;

    if (g_once_init_enter_pointer (&regex))
    {
        g_once_init_leave_pointer (&regex, g_regex_new ("^C(-?[0-9]+)?(\\+([0-9]+))?(:([0-9]))?$", 0, 0, NULL));
    }

    return regex;
}

/* A "[N2,]" ends in a comma with no length: not a field. */
static gboolean
is_range_field (const char *field)
{
    gsize length = strlen (field);

    return g_regex_match (range_regex (), field, 0, NULL) && field[length - 1] != ',';
}

static gboolean
is_date_field (const char *field)
{
    return strlen (field) == 1 && strchr ("YyMDhisdt", field[0]) != NULL;
}

static gboolean
is_case_field (const char *field)
{
    return strlen (field) == 1 && strchr ("ULFn", field[0]) != NULL;
}

static gboolean
is_field (const char *field)
{
    return is_range_field (field) || is_date_field (field) || is_case_field (field) ||
           g_regex_match (counter_regex (), field, 0, NULL);
}

typedef gboolean (*FieldFunc) (const char *field,
                               gpointer    user_data);

/* Walks a mask: literal text goes to @literal, each field to @field.
 * Returns FALSE as soon as either does. */
static gboolean
walk_mask (const char *mask,
           gboolean  (*literal) (const char *text,
                                 gsize       length,
                                 gpointer    user_data),
           FieldFunc   field,
           gpointer    user_data)
{
    const char *p = mask;

    while (p != NULL && *p != '\0')
    {
        if ((p[0] == '[' && p[1] == '[') || (p[0] == ']' && p[1] == ']'))
        {
            if (!literal (p, 1, user_data))
            {
                return FALSE;
            }
            p += 2;
        }
        else if (p[0] == '[' && strchr (p, ']') != NULL)
        {
            const char *close = strchr (p, ']');
            g_autofree char *name = g_strndup (p + 1, close - p - 1);

            if (!field (name, user_data))
            {
                return FALSE;
            }
            p = close + 1;
        }
        else
        {
            const char *next = p + 1;

            while (*next != '\0' && *next != '[' && !(next[0] == ']' && next[1] == ']'))
            {
                next++;
            }
            if (!literal (p, next - p, user_data))
            {
                return FALSE;
            }
            p = next;
        }
    }

    return TRUE;
}

static gboolean
ignore_literal (const char *text,
                gsize       length,
                gpointer    user_data)
{
    return TRUE;
}

static gboolean
check_field (const char *field,
             gpointer    user_data)
{
    char **unknown = user_data;

    if (is_field (field))
    {
        return TRUE;
    }

    if (unknown != NULL)
    {
        *unknown = g_strdup_printf ("[%s]", field);
    }

    return FALSE;
}

/**
 * peregrine_rename_template_check:
 * @mask: a template's name or extension mask
 * @unknown_field: (out) (optional): the first field not understood, as
 *   typed with its brackets
 *
 * Returns: whether every field in brackets is one the template knows.
 */
gboolean
peregrine_rename_template_check (const char  *mask,
                                 char       **unknown_field)
{
    if (unknown_field != NULL)
    {
        *unknown_field = NULL;
    }

    return walk_mask (mask, ignore_literal, check_field, unknown_field);
}

static gboolean
stop_at_date (const char *field,
              gpointer    user_data)
{
    if (is_date_field (field))
    {
        *(gboolean *) user_data = TRUE;

        return FALSE;
    }

    return TRUE;
}

gboolean
peregrine_rename_template_uses_dates (const char *mask)
{
    gboolean uses = FALSE;

    walk_mask (mask, ignore_literal, stop_at_date, &uses);

    return uses;
}

/**
 * peregrine_rename_params_use_dates:
 *
 * Returns: whether the names depend on the items' own dates, so these
 *   must be known first.
 */
gboolean
peregrine_rename_params_use_dates (const PeregrineRenameParams *params)
{
    return params->mode == PEREGRINE_RENAME_TEMPLATE &&
           (peregrine_rename_template_uses_dates (params->template_name) ||
            peregrine_rename_template_uses_dates (params->template_extension));
}

typedef struct
{
    const PeregrineRenameParams *params;
    const PeregrineRenameItem *item;
    const char *base;
    const char *extension;
    guint index;
    PeregrineRenameCase case_mode;
    PeregrineRenameNotes *notes;
    GString *result;
} Expand;

static gboolean
emit (Expand     *expand,
      const char *text,
      gssize      length)
{
    g_autofree char *piece = length < 0 ? g_strdup (text) : g_strndup (text, length);
    g_autofree char *cased = change_case (piece, expand->case_mode);

    g_string_append (expand->result, cased);

    return TRUE;
}

static gboolean
expand_literal (const char *text,
                gsize       length,
                gpointer    user_data)
{
    return emit (user_data, text, length);
}

static GDateTime *
item_date (Expand *expand)
{
    const PeregrineRenameItem *item = expand->item;
    GDateTime *date = NULL;

    switch (expand->params->date_source)
    {
        case PEREGRINE_RENAME_DATE_TAKEN:
        {
            date = item->taken;
        }
        break;

        case PEREGRINE_RENAME_DATE_CREATED:
        {
            date = item->created;
        }
        break;

        case PEREGRINE_RENAME_DATE_MODIFIED:
        default:
        {
            return item->modified;
        }
    }

    if (date == NULL)
    {
        *expand->notes |= PEREGRINE_RENAME_NOTE_DATE_FALLBACK;
        date = item->modified;
    }

    return date;
}

static gboolean
expand_field (const char *field,
              gpointer    user_data)
{
    Expand *expand = user_data;
    g_autoptr (GMatchInfo) info = NULL;

    if (is_range_field (field))
    {
        const char *source;
        g_autofree char *part = NULL;

        switch (field[0])
        {
            case 'N':
            {
                source = expand->base;
            }
            break;

            case 'E':
            {
                source = *expand->extension == '.' ? expand->extension + 1 : expand->extension;
            }
            break;

            case 'P':
            {
                source = expand->item->parent_name;
            }
            break;

            case 'G':
            default:
            {
                source = expand->item->grandparent_name;
            }
            break;
        }

        part = field_range (source != NULL ? source : "", field + 1);

        return emit (expand, part, -1);
    }

    if (is_case_field (field))
    {
        switch (field[0])
        {
            case 'U':
            {
                expand->case_mode = PEREGRINE_RENAME_CASE_UPPER;
            }
            break;

            case 'L':
            {
                expand->case_mode = PEREGRINE_RENAME_CASE_LOWER;
            }
            break;

            case 'F':
            {
                expand->case_mode = PEREGRINE_RENAME_CASE_TITLE;
            }
            break;

            default:
            {
                expand->case_mode = PEREGRINE_RENAME_CASE_KEEP;
            }
            break;
        }

        return TRUE;
    }

    if (is_date_field (field))
    {
        GDateTime *date = item_date (expand);
        const char *format;
        g_autofree char *text = NULL;

        if (date == NULL)
        {
            return TRUE;
        }

        switch (field[0])
        {
            case 'Y':
            {
                format = "%Y";
            }
            break;

            case 'y':
            {
                format = "%y";
            }
            break;

            case 'M':
            {
                format = "%m";
            }
            break;

            case 'D':
            {
                format = "%d";
            }
            break;

            case 'h':
            {
                format = "%H";
            }
            break;

            case 'i':
            {
                format = "%M";
            }
            break;

            case 's':
            {
                format = "%S";
            }
            break;

            case 'd':
            {
                format = "%Y-%m-%d";
            }
            break;

            case 't':
            default:
            {
                format = "%H.%M.%S";
            }
            break;
        }

        text = g_date_time_format (date, format);

        return emit (expand, text != NULL ? text : "", -1);
    }

    if (g_regex_match (counter_regex (), field, 0, &info))
    {
        g_autofree char *start_text = g_match_info_fetch (info, 1);
        g_autofree char *step_text = g_match_info_fetch (info, 3);
        g_autofree char *digits_text = g_match_info_fetch (info, 5);
        const PeregrineRenameParams *params = expand->params;
        gint64 start = (start_text != NULL && *start_text != '\0') ? g_ascii_strtoll (start_text, NULL, 10) : params->counter_start;
        gint64 step = (step_text != NULL && *step_text != '\0') ? g_ascii_strtoll (step_text, NULL, 10) : params->counter_step;
        guint digits = (digits_text != NULL && *digits_text != '\0') ? (guint) g_ascii_strtoull (digits_text, NULL, 10) : params->counter_digits;
        g_autofree char *text = g_strdup_printf ("%0*" G_GINT64_FORMAT, (int) CLAMP (digits, 1, 9),
                                                 start + (gint64) expand->index * step);

        return emit (expand, text, -1);
    }

    /* Unknown: kept as typed; the dialog says so and will not rename. */
    g_string_append_printf (expand->result, "[%s]", field);

    return TRUE;
}

static char *
expand_mask (const char                  *mask,
             const PeregrineRenameParams *params,
             const PeregrineRenameItem   *item,
             const char                  *base,
             const char                  *extension,
             guint                        index,
             PeregrineRenameNotes        *notes)
{
    Expand expand =
    {
        .params = params,
        .item = item,
        .base = base,
        .extension = extension,
        .index = index,
        .case_mode = PEREGRINE_RENAME_CASE_KEEP,
        .notes = notes,
        .result = g_string_new (NULL),
    };

    walk_mask (mask != NULL ? mask : "", expand_literal, expand_field, &expand);

    return g_string_free (expand.result, FALSE);
}

/**
 * peregrine_rename_new_name:
 * @params: the dialog's fields
 * @item: the item
 * @index: its place among the items, from 0, in the window's order
 * @notes: (out) (optional): what the name had to make do with
 *
 * Returns: (transfer full): the item's new name, which may be unusable
 *   (see peregrine_rename_find_problems()).
 */
char *
peregrine_rename_new_name (const PeregrineRenameParams *params,
                           const PeregrineRenameItem   *item,
                           guint                        index,
                           PeregrineRenameNotes        *notes)
{
    PeregrineRenameNotes ignored;
    const char *extension = peregrine_rename_get_extension (item->name, item->is_folder);
    g_autofree char *base = g_strndup (item->name, extension - item->name);

    if (notes == NULL)
    {
        notes = &ignored;
    }
    *notes = PEREGRINE_RENAME_NOTE_NONE;

    switch (params->mode)
    {
        case PEREGRINE_RENAME_REPLACE:
        {
            if (params->replace_whole_name)
            {
                return replace_text (item->name, params->find, params->replace, params->match_case);
            }
            else
            {
                g_autofree char *new_base = replace_text (base, params->find, params->replace, params->match_case);

                return g_strconcat (new_base, extension, NULL);
            }
        }

        case PEREGRINE_RENAME_ADD:
        {
            const char *text = params->add_text != NULL ? params->add_text : "";

            if (params->add_before)
            {
                return g_strconcat (text, item->name, NULL);
            }
            if (params->add_whole_name)
            {
                return g_strconcat (item->name, text, NULL);
            }

            return g_strconcat (base, text, extension, NULL);
        }

        case PEREGRINE_RENAME_FORMAT:
        {
            const char *name = (params->custom_format != NULL && *params->custom_format != '\0') ? params->custom_format : base;
            g_autofree char *added = NULL;
            const char *space = "";

            switch (params->format)
            {
                case PEREGRINE_RENAME_FORMAT_COUNTER:
                {
                    added = g_strdup_printf ("%05" G_GINT64_FORMAT, params->start_number + (gint64) index);
                }
                break;

                case PEREGRINE_RENAME_FORMAT_DATE:
                {
                    added = params->now != NULL ? peregrine_rename_format_date (params->now, params->use_24_hour) : g_strdup ("");
                    space = " ";
                }
                break;

                case PEREGRINE_RENAME_FORMAT_INDEX:
                default:
                {
                    added = g_strdup_printf ("%" G_GINT64_FORMAT, params->start_number + (gint64) index);
                }
                break;
            }

            if (params->format_before)
            {
                return g_strconcat (added, space, name, extension, NULL);
            }

            return g_strconcat (name, space, added, extension, NULL);
        }

        case PEREGRINE_RENAME_TEMPLATE:
        default:
        {
            g_autofree char *new_base = expand_mask (params->template_name, params, item, base, extension, index, notes);
            g_autofree char *new_extension = NULL;
            g_autofree char *joined = NULL;
            g_autofree char *replaced = NULL;

            if (!item->is_folder)
            {
                new_extension = expand_mask (params->template_extension, params, item, base, extension, index, notes);
            }

            joined = (new_extension != NULL && *new_extension != '\0') ? g_strconcat (new_base, ".", new_extension, NULL) : g_strdup (new_base);
            replaced = replace_text (joined, params->then_find, params->then_replace, FALSE);

            return change_case (replaced, params->case_mode);
        }
    }
}

/**
 * peregrine_rename_extension_changes:
 *
 * Returns: whether going from @old_name to @new_name changes, adds or
 *   takes off a file's extension. Case alone does not count, as for a
 *   rename in place.
 */
gboolean
peregrine_rename_extension_changes (const char *old_name,
                                    const char *new_name,
                                    gboolean    is_folder)
{
    g_autofree char *old_extension = NULL;
    g_autofree char *new_extension = NULL;

    if (is_folder)
    {
        return FALSE;
    }

    old_extension = g_utf8_casefold (nautilus_filename_get_extension (old_name), -1);
    new_extension = g_utf8_casefold (nautilus_filename_get_extension (new_name), -1);

    return g_strcmp0 (old_extension, new_extension) != 0;
}

static PeregrineRenameProblem
name_problem (const char *name)
{
    gboolean blank = TRUE;

    for (const char *p = name; p != NULL && *p != '\0'; p = g_utf8_next_char (p))
    {
        blank = blank && g_unichar_isspace (g_utf8_get_char (p));
    }
    if (blank)
    {
        return PEREGRINE_RENAME_PROBLEM_EMPTY;
    }
    if (strchr (name, '/') != NULL)
    {
        return PEREGRINE_RENAME_PROBLEM_SLASH;
    }
    if (g_str_equal (name, ".") || g_str_equal (name, ".."))
    {
        return PEREGRINE_RENAME_PROBLEM_DOTS;
    }
    if (strlen (name) > PEREGRINE_RENAME_MAX_NAME_BYTES)
    {
        return PEREGRINE_RENAME_PROBLEM_TOO_LONG;
    }

    return PEREGRINE_RENAME_PROBLEM_NONE;
}

/* A key for a name in a folder. */
static char *
place (const char *folder,
       const char *name)
{
    return g_strconcat (folder, "/", name, NULL);
}

/**
 * peregrine_rename_find_problems:
 * @n_items: how many items are renamed
 * @old_names: their names now
 * @new_names: their new names
 * @folders: a key for each one's folder, the same for items side by side
 * @existing: (element-type utf8 GHashTable): for each folder key, the set
 *   of names in it now, the items' own included; a folder missing here
 *   has nothing else in it
 * @problems: (out caller-allocates) (array length=n_items): why each new
 *   name cannot be used, or NONE
 *
 * An item keeping its name has no problem. A new name may be one of the
 * items' old names when that item gets another one: the rename works out
 * the order (or goes through a spare name for a swap).
 */
void
peregrine_rename_find_problems (guint                   n_items,
                                const char * const     *old_names,
                                const char * const     *new_names,
                                const char * const     *folders,
                                GHashTable             *existing,
                                PeregrineRenameProblem *problems)
{
    g_autoptr (GHashTable) new_count = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    g_autoptr (GHashTable) freed = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);

    for (guint i = 0; i < n_items; i++)
    {
        g_autofree char *key = place (folders[i], new_names[i]);
        guint count = GPOINTER_TO_UINT (g_hash_table_lookup (new_count, key));

        g_hash_table_insert (new_count, g_steal_pointer (&key), GUINT_TO_POINTER (count + 1));

        /* An item whose new name cannot be used keeps its old one. */
        if (!g_str_equal (old_names[i], new_names[i]) &&
            name_problem (new_names[i]) == PEREGRINE_RENAME_PROBLEM_NONE)
        {
            g_hash_table_add (freed, place (folders[i], old_names[i]));
        }
    }

    for (guint i = 0; i < n_items; i++)
    {
        g_autofree char *key = NULL;
        GHashTable *names;

        if (g_str_equal (old_names[i], new_names[i]))
        {
            problems[i] = PEREGRINE_RENAME_PROBLEM_NONE;
            continue;
        }

        problems[i] = name_problem (new_names[i]);
        if (problems[i] != PEREGRINE_RENAME_PROBLEM_NONE)
        {
            continue;
        }

        key = place (folders[i], new_names[i]);
        if (GPOINTER_TO_UINT (g_hash_table_lookup (new_count, key)) > 1)
        {
            problems[i] = PEREGRINE_RENAME_PROBLEM_DUPLICATE;
            continue;
        }

        names = existing != NULL ? g_hash_table_lookup (existing, folders[i]) : NULL;
        if (names != NULL && g_hash_table_contains (names, new_names[i]) &&
            !g_hash_table_contains (freed, key))
        {
            problems[i] = PEREGRINE_RENAME_PROBLEM_EXISTS;
        }
    }
}
