/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * New names for batch rename: each mode, how it treats extensions, the
 * template's fields, and the problems a set of new names has. The dialog is
 * tested in test-peregrine-batch-rename.c, renaming on disk in
 * test-peregrine-batch-rename-job.c.
 */

#include <config.h>

#include <glib.h>
#include <locale.h>

#include "peregrine/peregrine-batch-rename-names.h"

static PeregrineRenameParams
params_for (PeregrineRenameMode mode)
{
    PeregrineRenameParams params =
    {
        .mode = mode,
        .replace_whole_name = TRUE,
        .start_number = 1,
        .use_24_hour = TRUE,
        .template_name = "[N]",
        .template_extension = "[E]",
        .counter_start = 1,
        .counter_step = 1,
        .counter_digits = 1,
    };

    return params;
}

static char *
rename_one (const PeregrineRenameParams *params,
            const char                  *name,
            gboolean                     is_folder,
            guint                        index)
{
    PeregrineRenameItem item = { .name = name, .is_folder = is_folder, .parent_name = "Trip", .grandparent_name = "Pictures" };

    return peregrine_rename_new_name (params, &item, index, NULL);
}

static void
assert_new_name (const PeregrineRenameParams *params,
                 const char                  *name,
                 gboolean                     is_folder,
                 guint                        index,
                 const char                  *expected)
{
    g_autofree char *result = rename_one (params, name, is_folder, index);

    g_assert_cmpstr (result, ==, expected);
}

static void
test_extension_rule (void)
{
    g_assert_cmpstr (peregrine_rename_get_extension ("photo.jpeg", FALSE), ==, ".jpeg");
    g_assert_cmpstr (peregrine_rename_get_extension ("backup.tar.gz", FALSE), ==, ".tar.gz");
    g_assert_cmpstr (peregrine_rename_get_extension ("report.final.pdf", FALSE), ==, ".pdf");
    g_assert_cmpstr (peregrine_rename_get_extension ("README", FALSE), ==, "");
    g_assert_cmpstr (peregrine_rename_get_extension (".bashrc", FALSE), ==, "");
    g_assert_cmpstr (peregrine_rename_get_extension ("v1.2", TRUE), ==, "");
    g_assert_cmpstr (peregrine_rename_get_extension ("a. b", FALSE), ==, "");
}

/* Find and Replace: case aside, the whole name by default, so jpeg → jpg
 * reaches the extension. */
static void
test_replace (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_REPLACE);

    params.find = "jpeg";
    params.replace = "jpg";
    assert_new_name (&params, "photo.jpeg", FALSE, 0, "photo.jpg");
    assert_new_name (&params, "JPEG shots.JPEG", FALSE, 0, "jpg shots.jpg");
    assert_new_name (&params, "notes.txt", FALSE, 0, "notes.txt");

    params.match_case = TRUE;
    assert_new_name (&params, "JPEG shots.jpeg", FALSE, 0, "JPEG shots.jpg");

    /* Name only: the extension stays out of it. */
    params.match_case = FALSE;
    params.replace_whole_name = FALSE;
    assert_new_name (&params, "jpeg.jpeg", FALSE, 0, "jpg.jpeg");
    assert_new_name (&params, "backup.tar.gz", FALSE, 0, "backup.tar.gz");

    /* Folders have no extension. */
    params.find = ".";
    params.replace = "_";
    assert_new_name (&params, "v1.2", TRUE, 0, "v1_2");
    assert_new_name (&params, "v1.2.txt", FALSE, 0, "v1_2.txt");

    /* Every occurrence; regex characters are plain text. */
    params.replace_whole_name = TRUE;
    params.find = "a.";
    params.replace = "(x)";
    assert_new_name (&params, "a.a.ab", FALSE, 0, "(x)(x)ab");
    params.find = "(1)";
    params.replace = "";
    assert_new_name (&params, "photo (1).png", FALSE, 0, "photo .png");

    /* Nothing to find: nothing changes. */
    params.find = "";
    params.replace = "zz";
    assert_new_name (&params, "photo.png", FALSE, 0, "photo.png");
    params.find = NULL;
    assert_new_name (&params, "photo.png", FALSE, 0, "photo.png");
}

static void
test_replace_wildcards (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_REPLACE);

    params.find = "IMG_*";
    params.replace = "Italy-*";
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "Italy-0012.JPG");

    params.replace = "Italy";
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "Italy");

    params.find = "IMG_????";
    params.replace = "?-?-?-?";
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "0-0-1-2.JPG");

    /* "*" alone matches the whole name once, not the empty end too. */
    params.find = "*";
    params.replace = "[*]";
    assert_new_name (&params, "abc", FALSE, 0, "[abc]");

    /* Case aside by default. */
    params.find = "img_*.jpg";
    params.replace = "*.jpeg";
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "0012.jpeg");

    /* Non-ASCII: "?" is one character. */
    params.find = "?é";
    params.replace = "e?";
    assert_new_name (&params, "café.txt", FALSE, 0, "caef.txt");
}

/* Insert Text: after the name is before the extension. */
static void
test_add (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_ADD);

    params.add_text = " (Italy)";
    params.add_whole_name = FALSE;
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "IMG_0012 (Italy).JPG");
    assert_new_name (&params, "backup.tar.gz", FALSE, 0, "backup (Italy).tar.gz");
    assert_new_name (&params, "v1.2", TRUE, 0, "v1.2 (Italy)");
    assert_new_name (&params, ".bashrc", FALSE, 0, ".bashrc (Italy)");

    params.add_whole_name = TRUE;
    params.add_text = ".bak";
    assert_new_name (&params, "notes.txt", FALSE, 0, "notes.txt.bak");

    params.add_before = TRUE;
    params.add_text = "2026 ";
    assert_new_name (&params, "notes.txt", FALSE, 0, "2026 notes.txt");
    params.add_whole_name = FALSE;
    assert_new_name (&params, "notes.txt", FALSE, 0, "2026 notes.txt");

    params.add_text = NULL;
    assert_new_name (&params, "notes.txt", FALSE, 0, "notes.txt");
}

/* Format: Photo1, Photo00001, "Photo 2026-12-13 at 21.41.07". */
static void
test_format (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_FORMAT);
    g_autoptr (GDateTime) now = g_date_time_new_local (2026, 12, 13, 21, 41, 7);

    params.custom_format = "Photo";
    params.format = PEREGRINE_RENAME_FORMAT_INDEX;
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "Photo1.JPG");
    assert_new_name (&params, "IMG_0013.JPG", FALSE, 9, "Photo10.JPG");
    assert_new_name (&params, "backup.tar.gz", FALSE, 1, "Photo2.tar.gz");
    assert_new_name (&params, "v1.2", TRUE, 2, "Photo3");

    params.start_number = 100;
    assert_new_name (&params, "a.txt", FALSE, 1, "Photo101.txt");

    params.format_before = TRUE;
    assert_new_name (&params, "a.txt", FALSE, 0, "100Photo.txt");

    params.format_before = FALSE;
    params.start_number = 1;
    params.format = PEREGRINE_RENAME_FORMAT_COUNTER;
    assert_new_name (&params, "a.txt", FALSE, 0, "Photo00001.txt");
    assert_new_name (&params, "a.txt", FALSE, 99999, "Photo100000.txt");

    params.format = PEREGRINE_RENAME_FORMAT_DATE;
    params.now = now;
    assert_new_name (&params, "a.txt", FALSE, 0, "Photo 2026-12-13 at 21.41.07.txt");
    params.format_before = TRUE;
    assert_new_name (&params, "a.txt", FALSE, 0, "2026-12-13 at 21.41.07 Photo.txt");

    /* A blank Custom Name keeps each name. */
    params.format_before = FALSE;
    params.custom_format = "";
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "IMG_0012 2026-12-13 at 21.41.07.JPG");
    params.format = PEREGRINE_RENAME_FORMAT_INDEX;
    params.custom_format = NULL;
    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "IMG_00121.JPG");
}

static void
test_date_12_hour (void)
{
    g_autoptr (GDateTime) evening = g_date_time_new_local (2026, 12, 13, 21, 41, 7);
    g_autoptr (GDateTime) morning = g_date_time_new_local (2026, 1, 2, 9, 5, 0);
    g_autofree char *pm = peregrine_rename_format_date (evening, FALSE);
    g_autofree char *am = peregrine_rename_format_date (morning, FALSE);

    g_assert_cmpstr (pm, ==, "2026-12-13 at 9.41.07 PM");
    g_assert_cmpstr (am, ==, "2026-01-02 at 9.05.00 AM");
}

static void
test_template_name_fields (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);

    assert_new_name (&params, "IMG_0012.JPG", FALSE, 0, "IMG_0012.JPG");
    assert_new_name (&params, "backup.tar.gz", FALSE, 0, "backup.tar.gz");
    assert_new_name (&params, "README", FALSE, 0, "README");
    assert_new_name (&params, "v1.2", TRUE, 0, "v1.2");

    params.template_name = "[N1-3]|[N2,4]|[N5-]|[N-3-]|[N2--2]|[N3]|[N-1]";
    params.template_extension = "";
    assert_new_name (&params, "abcdefgh.txt", FALSE, 0, "abc|bcde|efgh|fgh|bcdefg|c|h");

    /* Out of range: what there is, or nothing. */
    params.template_name = "[N10-20]|[N2,100]|[N-50,2]|[N0]";
    assert_new_name (&params, "abc.txt", FALSE, 0, "|bc||");

    /* Characters, not bytes. */
    params.template_name = "[N2-3]";
    assert_new_name (&params, "żółw.txt", FALSE, 0, "ół");

    params.template_name = "[P] - [G] - [N]";
    params.template_extension = "[E]";
    assert_new_name (&params, "a.txt", FALSE, 0, "Trip - Pictures - a.txt");

    /* The extension mask: [E] keeps, text sets, empty removes; ranges too. */
    params.template_name = "[N]";
    params.template_extension = "jpg";
    assert_new_name (&params, "a.jpeg", FALSE, 0, "a.jpg");
    assert_new_name (&params, "README", FALSE, 0, "README.jpg");
    params.template_extension = "";
    assert_new_name (&params, "a.jpeg", FALSE, 0, "a");
    params.template_extension = "[E1-2]";
    assert_new_name (&params, "a.jpeg", FALSE, 0, "a.jp");
    assert_new_name (&params, "backup.tar.gz", FALSE, 0, "backup.ta");

    /* Folders take no extension. */
    params.template_extension = "txt";
    assert_new_name (&params, "v1.2", TRUE, 0, "v1.2");

    /* Brackets as text. */
    params.template_name = "[[[N]]]";
    params.template_extension = "[E]";
    assert_new_name (&params, "a.txt", FALSE, 0, "[a].txt");
}

static void
test_template_counter (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);

    params.template_name = "[N] [C]";
    assert_new_name (&params, "a.txt", FALSE, 0, "a 1.txt");
    assert_new_name (&params, "a.txt", FALSE, 4, "a 5.txt");

    params.counter_start = 7;
    params.counter_step = 3;
    params.counter_digits = 3;
    assert_new_name (&params, "a.txt", FALSE, 2, "a 013.txt");

    params.template_name = "[C10+5:3]";
    assert_new_name (&params, "a.txt", FALSE, 0, "010.txt");
    assert_new_name (&params, "a.txt", FALSE, 3, "025.txt");

    params.template_name = "[C:2]-[C5]";
    assert_new_name (&params, "a.txt", FALSE, 1, "10-008.txt");
}

static void
test_template_dates (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);
    g_autoptr (GDateTime) modified = g_date_time_new_local (2026, 8, 15, 9, 12, 44);
    g_autoptr (GDateTime) created = g_date_time_new_local (2026, 8, 1, 7, 0, 0);
    g_autoptr (GDateTime) taken = g_date_time_new_local (2026, 8, 14, 18, 22, 5);
    PeregrineRenameItem photo = { .name = "IMG_0012.JPG", .modified = modified, .created = created, .taken = taken };
    PeregrineRenameItem document = { .name = "notes.txt", .modified = modified };
    PeregrineRenameNotes notes;
    g_autofree char *taken_name = NULL;
    g_autofree char *fallback_name = NULL;
    g_autofree char *created_name = NULL;
    g_autofree char *modified_name = NULL;

    params.template_name = "[Y]-[M]-[D] [h].[i].[s] [y] [d] [t]";
    params.template_extension = "[E]";
    params.date_source = PEREGRINE_RENAME_DATE_TAKEN;
    taken_name = peregrine_rename_new_name (&params, &photo, 0, &notes);
    g_assert_cmpstr (taken_name, ==, "2026-08-14 18.22.05 26 2026-08-14 18.22.05.JPG");
    g_assert_cmpint (notes, ==, PEREGRINE_RENAME_NOTE_NONE);

    /* No date taken: Date Modified, and a note. */
    params.template_name = "[d]";
    fallback_name = peregrine_rename_new_name (&params, &document, 0, &notes);
    g_assert_cmpstr (fallback_name, ==, "2026-08-15.txt");
    g_assert_cmpint (notes, ==, PEREGRINE_RENAME_NOTE_DATE_FALLBACK);

    params.date_source = PEREGRINE_RENAME_DATE_CREATED;
    created_name = peregrine_rename_new_name (&params, &photo, 0, &notes);
    g_assert_cmpstr (created_name, ==, "2026-08-01.JPG");

    params.date_source = PEREGRINE_RENAME_DATE_MODIFIED;
    modified_name = peregrine_rename_new_name (&params, &photo, 0, &notes);
    g_assert_cmpstr (modified_name, ==, "2026-08-15.JPG");
    g_assert_cmpint (notes, ==, PEREGRINE_RENAME_NOTE_NONE);

    g_assert_true (peregrine_rename_template_uses_dates ("x [d]"));
    g_assert_false (peregrine_rename_template_uses_dates ("[N] [C] [[d]]"));
    g_assert_true (peregrine_rename_params_use_dates (&params));
    params.template_name = "[N]";
    g_assert_false (peregrine_rename_params_use_dates (&params));
    params.mode = PEREGRINE_RENAME_FORMAT;
    params.template_name = "[d]";
    g_assert_false (peregrine_rename_params_use_dates (&params));
}

static void
test_template_case (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);

    params.template_name = "[U][N] x [L][N] [n][N]";
    params.template_extension = "[L][E]";
    assert_new_name (&params, "Mixed.JPG", FALSE, 0, "MIXED X mixed Mixed.jpg");

    params.template_name = "[F][N]";
    params.template_extension = "[E]";
    assert_new_name (&params, "hello wORLD_one-two.txt", FALSE, 0, "Hello World_One-Two.txt");

    params.template_name = "[N]";
    params.case_mode = PEREGRINE_RENAME_CASE_UPPER;
    assert_new_name (&params, "ünïcode.txt", FALSE, 0, "ÜNÏCODE.TXT");
    params.case_mode = PEREGRINE_RENAME_CASE_LOWER;
    assert_new_name (&params, "ÜNÏCODE.TXT", FALSE, 0, "ünïcode.txt");
    params.case_mode = PEREGRINE_RENAME_CASE_TITLE;
    assert_new_name (&params, "big DAY out.txt", FALSE, 0, "Big Day Out.Txt");
}

static void
test_template_then_replace (void)
{
    PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);

    params.template_name = "[N] [C]";
    params.then_find = " ";
    params.then_replace = "_";
    assert_new_name (&params, "my photo.jpg", FALSE, 0, "my_photo_1.jpg");

    params.then_find = "*.jpg";
    params.then_replace = "*.jpeg";
    assert_new_name (&params, "a.jpg", FALSE, 0, "a 1.jpeg");
}

static void
test_template_check (void)
{
    g_autofree char *unknown = NULL;
    g_autofree char *unknown_2 = NULL;
    const char *good[] =
    {
        "", "plain", "[N]", "[N2]", "[N2-5]", "[N2,5]", "[N5-]", "[N-3-]", "[N2--2]", "[E]", "[E1-2]",
        "[P]", "[G]", "[C]", "[C10]", "[C+5]", "[C:3]", "[C10+5:3]", "[C-2]", "[Y][y][M][D][h][i][s][d][t]",
        "[U][L][F][n]", "[[", "]]", "a]", "[ unclosed",
    };
    const char *bad[] = { "[Q]", "[N2,]", "[C:12]", "[]", "[NN]", "[n2]", "[N-]", "[ C]" };

    for (guint i = 0; i < G_N_ELEMENTS (good); i++)
    {
        g_assert_true (peregrine_rename_template_check (good[i], NULL));
    }
    for (guint i = 0; i < G_N_ELEMENTS (bad); i++)
    {
        g_assert_false (peregrine_rename_template_check (bad[i], NULL));
    }

    g_assert_false (peregrine_rename_template_check ("[N] [Q] [Z]", &unknown));
    g_assert_cmpstr (unknown, ==, "[Q]");
    g_assert_true (peregrine_rename_template_check ("[N]", &unknown_2));
    g_assert_null (unknown_2);

    /* An unknown field stays as typed in the name. */
    {
        PeregrineRenameParams params = params_for (PEREGRINE_RENAME_TEMPLATE);

        params.template_name = "[N][Q]";
        assert_new_name (&params, "a.txt", FALSE, 0, "a[Q].txt");
    }
}

static void
test_extension_changes (void)
{
    g_assert_true (peregrine_rename_extension_changes ("a.jpeg", "a.jpg", FALSE));
    g_assert_true (peregrine_rename_extension_changes ("a", "a.jpg", FALSE));
    g_assert_true (peregrine_rename_extension_changes ("a.jpg", "a", FALSE));
    g_assert_true (peregrine_rename_extension_changes ("a.tar.gz", "a.gz", FALSE));
    g_assert_false (peregrine_rename_extension_changes ("a.JPG", "b.jpg", FALSE));
    g_assert_false (peregrine_rename_extension_changes ("v1.2", "v1.3", TRUE));
    g_assert_false (peregrine_rename_extension_changes (".bashrc", ".profile", FALSE));
}

static GHashTable *
names_set (const char *first,
           ...)
{
    GHashTable *set = g_hash_table_new_full (g_str_hash, g_str_equal, g_free, NULL);
    va_list args;

    va_start (args, first);
    for (const char *name = first; name != NULL; name = va_arg (args, const char *))
    {
        g_hash_table_add (set, g_strdup (name));
    }
    va_end (args);

    return set;
}

static void
test_problems (void)
{
    g_autoptr (GHashTable) existing = g_hash_table_new_full (g_str_hash, g_str_equal, NULL,
                                                             (GDestroyNotify) g_hash_table_unref);
    const char *old_names[] = { "a", "b", "c", "d", "e", "f", "g", "h", "i", "j" };
    const char *new_names[] = { "x", "x", "keep.txt", "", "s/t", "..", "d", "j", "i", "free" };
    const char *folders[] = { "/f", "/f", "/f", "/f", "/f", "/f", "/f", "/f", "/f", "/f" };
    PeregrineRenameProblem problems[G_N_ELEMENTS (old_names)];

    g_hash_table_insert (existing, "/f", names_set ("a", "b", "c", "d", "e", "f", "g", "h", "i", "j", "keep.txt", NULL));

    peregrine_rename_find_problems (G_N_ELEMENTS (old_names), old_names, new_names, folders, existing, problems);

    g_assert_cmpint (problems[0], ==, PEREGRINE_RENAME_PROBLEM_DUPLICATE);
    g_assert_cmpint (problems[1], ==, PEREGRINE_RENAME_PROBLEM_DUPLICATE);
    /* Another file's name, not in the batch. */
    g_assert_cmpint (problems[2], ==, PEREGRINE_RENAME_PROBLEM_EXISTS);
    g_assert_cmpint (problems[3], ==, PEREGRINE_RENAME_PROBLEM_EMPTY);
    g_assert_cmpint (problems[4], ==, PEREGRINE_RENAME_PROBLEM_SLASH);
    g_assert_cmpint (problems[5], ==, PEREGRINE_RENAME_PROBLEM_DOTS);
    /* d's name: d cannot take "" and keeps it. */
    g_assert_cmpint (problems[6], ==, PEREGRINE_RENAME_PROBLEM_EXISTS);
    /* j's name, and j becomes "free": fine. */
    g_assert_cmpint (problems[7], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    /* Unchanged. */
    g_assert_cmpint (problems[8], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[9], ==, PEREGRINE_RENAME_PROBLEM_NONE);
}

static void
test_problems_unchanged_holder (void)
{
    /* b keeps its name; a may not take it. */
    const char *old_names[] = { "a", "b" };
    const char *new_names[] = { "b", "b" };
    const char *folders[] = { "/f", "/f" };
    PeregrineRenameProblem problems[2];

    peregrine_rename_find_problems (2, old_names, new_names, folders, NULL, problems);
    g_assert_cmpint (problems[0], ==, PEREGRINE_RENAME_PROBLEM_DUPLICATE);
    g_assert_cmpint (problems[1], ==, PEREGRINE_RENAME_PROBLEM_NONE);
}

static void
test_problems_swap_and_folders (void)
{
    g_autoptr (GHashTable) existing = g_hash_table_new_full (g_str_hash, g_str_equal, NULL,
                                                             (GDestroyNotify) g_hash_table_unref);
    /* A swap in /f; the same new name in two folders; a name taken in /g
     * only. */
    const char *old_names[] = { "a", "b", "c", "c", "d" };
    const char *new_names[] = { "b", "a", "same", "same", "a" };
    const char *folders[] = { "/f", "/f", "/f", "/g", "/g" };
    PeregrineRenameProblem problems[5];

    g_hash_table_insert (existing, "/f", names_set ("a", "b", "c", NULL));
    g_hash_table_insert (existing, "/g", names_set ("a", "c", "d", NULL));

    peregrine_rename_find_problems (5, old_names, new_names, folders, existing, problems);
    g_assert_cmpint (problems[0], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[1], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[2], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[3], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[4], ==, PEREGRINE_RENAME_PROBLEM_EXISTS);
}

static void
test_problems_too_long (void)
{
    g_autofree char *long_name = g_strnfill (PEREGRINE_RENAME_MAX_NAME_BYTES + 1, 'x');
    g_autofree char *longest = g_strnfill (PEREGRINE_RENAME_MAX_NAME_BYTES, 'x');
    const char *old_names[] = { "a", "b", "c" };
    const char *new_names[] = { long_name, longest, "   " };
    const char *folders[] = { "/f", "/f", "/f" };
    PeregrineRenameProblem problems[3];

    peregrine_rename_find_problems (3, old_names, new_names, folders, NULL, problems);
    g_assert_cmpint (problems[0], ==, PEREGRINE_RENAME_PROBLEM_TOO_LONG);
    g_assert_cmpint (problems[1], ==, PEREGRINE_RENAME_PROBLEM_NONE);
    g_assert_cmpint (problems[2], ==, PEREGRINE_RENAME_PROBLEM_EMPTY);
}

int
main (int   argc,
      char *argv[])
{
    /* The 12-hour date is English here: the strings are not translated. */
    setlocale (LC_ALL, "C.UTF-8");
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/batch-rename/names/extension-rule", test_extension_rule);
    g_test_add_func ("/peregrine/batch-rename/names/replace", test_replace);
    g_test_add_func ("/peregrine/batch-rename/names/replace-wildcards", test_replace_wildcards);
    g_test_add_func ("/peregrine/batch-rename/names/add", test_add);
    g_test_add_func ("/peregrine/batch-rename/names/format", test_format);
    g_test_add_func ("/peregrine/batch-rename/names/date-12-hour", test_date_12_hour);
    g_test_add_func ("/peregrine/batch-rename/names/template-name-fields", test_template_name_fields);
    g_test_add_func ("/peregrine/batch-rename/names/template-counter", test_template_counter);
    g_test_add_func ("/peregrine/batch-rename/names/template-dates", test_template_dates);
    g_test_add_func ("/peregrine/batch-rename/names/template-case", test_template_case);
    g_test_add_func ("/peregrine/batch-rename/names/template-then-replace", test_template_then_replace);
    g_test_add_func ("/peregrine/batch-rename/names/template-check", test_template_check);
    g_test_add_func ("/peregrine/batch-rename/names/extension-changes", test_extension_changes);
    g_test_add_func ("/peregrine/batch-rename/names/problems", test_problems);
    g_test_add_func ("/peregrine/batch-rename/names/problems-unchanged-holder", test_problems_unchanged_holder);
    g_test_add_func ("/peregrine/batch-rename/names/problems-swap-and-folders", test_problems_swap_and_folders);
    g_test_add_func ("/peregrine/batch-rename/names/problems-too-long", test_problems_too_long);

    return g_test_run ();
}
