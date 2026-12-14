/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests of the conflict dialog without a display: Keep Both's names, what
 * the alert says and offers, and what copy and move jobs do with each
 * answer, given through the test answer function. The alert itself is
 * tested in test-peregrine-conflict-dialog.c.
 */

#include <config.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-file-operations.h>
#include <nautilus-file-undo-manager.h>
#include <nautilus-file-utilities.h>
#include <nautilus-tag-manager.h>

#include "peregrine/peregrine-conflict.h"
#include "nautilus-file-conflict-dialog.h"

/* Names */

static void
assert_keep_both_name (const char *name,
                       int         count,
                       gboolean    is_folder,
                       const char *expected)
{
    g_autofree char *made = peregrine_filename_for_keep_both (name, count, -1, is_folder);

    g_assert_cmpstr (made, ==, expected);
}

static void
test_names (void)
{
    assert_keep_both_name ("report.txt", 2, FALSE, "report 2.txt");
    assert_keep_both_name ("report.txt", 3, FALSE, "report 3.txt");
    assert_keep_both_name ("report", 2, FALSE, "report 2");
    assert_keep_both_name (".bashrc", 2, FALSE, ".bashrc 2");
    assert_keep_both_name ("a.tar.gz", 2, FALSE, "a 2.tar.gz");
    /* A folder's whole name is its base. */
    assert_keep_both_name ("my.dir", 2, TRUE, "my.dir 2");
    /* The incoming name is not read for a number. */
    assert_keep_both_name ("a 2.txt", 2, FALSE, "a 2 2.txt");
}

static void
test_names_shortened (void)
{
    g_autofree char *made = peregrine_filename_for_keep_both ("abcdefghij.txt", 2, 12, FALSE);

    g_assert_cmpstr (made, ==, "abcdef 2.txt");
}

/* The disk */

static char *tmp_dir;

static GFile *
path (const char *relative)
{
    return g_file_new_build_filename (tmp_dir, relative, NULL);
}

static void
write_file (const char *relative,
            const char *contents,
            gint64      mtime)
{
    g_autoptr (GFile) file = path (relative);
    g_autoptr (GFile) parent = g_file_get_parent (file);
    g_autofree char *filename = g_file_get_path (file);

    g_mkdir_with_parents (g_file_peek_path (parent), 0755);
    g_assert_true (g_file_set_contents (filename, contents, -1, NULL));
    if (mtime != 0)
    {
        g_autoptr (GFileInfo) info = g_file_info_new ();

        g_file_info_set_attribute_uint64 (info, G_FILE_ATTRIBUTE_TIME_MODIFIED, mtime);
        g_assert_true (g_file_set_attributes_from_info (file, info, G_FILE_QUERY_INFO_NONE, NULL, NULL));
    }
}

static void
make_dir (const char *relative)
{
    g_autoptr (GFile) dir = path (relative);

    g_assert_cmpint (g_mkdir_with_parents (g_file_peek_path (dir), 0755), ==, 0);
}

static char *
read_file (const char *relative)
{
    g_autoptr (GFile) file = path (relative);
    char *contents = NULL;

    if (!g_file_get_contents (g_file_peek_path (file), &contents, NULL, NULL))
    {
        return NULL;
    }

    return contents;
}

static gboolean
exists (const char *relative)
{
    g_autoptr (GFile) file = path (relative);

    return g_file_query_exists (file, NULL);
}

static void
setup (void)
{
    g_autoptr (GError) error = NULL;

    tmp_dir = g_dir_make_tmp ("peregrine-conflict-XXXXXX", &error);
    g_assert_no_error (error);
}

static void
teardown (void)
{
    g_autoptr (GFile) dir = g_file_new_for_path (tmp_dir);

    g_assert_true (peregrine_conflict_remove_destination (dir, NULL, NULL));
    g_clear_pointer (&tmp_dir, g_free);
    peregrine_conflict_set_answer_func_for_test (NULL, NULL);
}

/* What the alert says */

static PeregrineConflict *
conflict_for (const char *src,
              const char *dest,
              gboolean    is_move,
              gboolean    several)
{
    g_autoptr (GFile) src_file = path (src);
    g_autoptr (GFile) dest_file = path (dest);

    return peregrine_conflict_new (src_file, dest_file, is_move, several, NULL);
}

static void
test_texts (void)
{
    setup ();
    write_file ("in/a.txt", "new", 2000000000);
    write_file ("out/a.txt", "old", 1000000000);
    write_file ("in/b.txt", "b", 1000000000);
    write_file ("out/b.txt", "b", 1000000000);
    write_file ("out/a 2.txt", "taken", 0);

    {
        g_autoptr (PeregrineConflict) older = conflict_for ("in/a.txt", "out/a.txt", FALSE, FALSE);
        g_autoptr (PeregrineConflict) newer = conflict_for ("out/a.txt", "in/a.txt", TRUE, FALSE);
        g_autoptr (PeregrineConflict) same = conflict_for ("in/b.txt", "out/b.txt", FALSE, TRUE);

        g_assert_cmpstr (older->heading, ==, "An older “a.txt” already exists in this folder.");
        g_assert_cmpstr (older->body, ==, "Replace it with the newer one being copied?");
        g_assert_cmpstr (newer->heading, ==, "A newer “a.txt” already exists in this folder.");
        g_assert_cmpstr (newer->body, ==, "Replace it with the older one being moved?");
        g_assert_cmpstr (same->heading, ==, "“b.txt” already exists in this folder.");
        g_assert_cmpstr (same->body, ==, "Replace it with the one being copied?");

        /* Files: Replace by default, no Merge, Apply to All only when more
         * may follow. */
        g_assert_false (older->can_merge);
        g_assert_false (older->replaces_folder);
        g_assert_false (older->several);
        g_assert_true (same->several);
        g_assert_cmpstr (peregrine_conflict_get_default (older), ==, "replace");

        /* "a 2.txt" is taken. */
        g_assert_cmpstr (older->keep_both_name, ==, "a 3.txt");
        g_assert_cmpstr (same->keep_both_name, ==, "b 2.txt");
    }

    teardown ();
}

static void
test_folders_offer (void)
{
    setup ();
    write_file ("in/d/x", "x", 0);
    write_file ("out/d/y", "y", 0);
    write_file ("in/f", "f", 0);
    make_dir ("out/f");

    {
        g_autoptr (PeregrineConflict) folders = conflict_for ("in/d", "out/d", FALSE, FALSE);
        g_autoptr (PeregrineConflict) file_on_folder = conflict_for ("in/f", "out/f", FALSE, FALSE);

        /* A folder on a folder: Merge, the default, and Apply to All for
         * what the merge meets inside. */
        g_assert_true (folders->can_merge);
        g_assert_true (folders->replaces_folder);
        g_assert_true (folders->several);
        g_assert_cmpstr (peregrine_conflict_get_default (folders), ==, "merge");
        g_assert_cmpstr (folders->keep_both_name, ==, "d 2");

        /* A file on a folder: no Merge, and Return keeps both. */
        g_assert_false (file_on_folder->can_merge);
        g_assert_true (file_on_folder->replaces_folder);
        g_assert_cmpstr (peregrine_conflict_get_default (file_on_folder), ==, "keep-both");
    }

    teardown ();
}

static void
test_answers (void)
{
    PeregrineConflict files = { .several = TRUE, .keep_both_name = (char *) "a 2.txt" };
    PeregrineConflict folders = { .several = TRUE, .can_merge = TRUE, .replaces_folder = TRUE };
    PeregrineConflict single = { 0 };
    struct
    {
        PeregrineConflict *conflict;
        const char *response;
        gboolean alt;
        gboolean all;
        int id;
        gboolean apply_to_all;
    } cases[] =
    {
        { &files, "keep-both", FALSE, TRUE, CONFLICT_RESPONSE_RENAME, TRUE },
        { &files, "keep-both", TRUE, TRUE, CONFLICT_RESPONSE_SKIP, TRUE },
        { &files, "stop", FALSE, TRUE, CONFLICT_RESPONSE_CANCEL, FALSE },
        { &files, "replace", FALSE, FALSE, CONFLICT_RESPONSE_REPLACE, FALSE },
        { &files, "merge", FALSE, FALSE, CONFLICT_RESPONSE_CANCEL, FALSE },
        { &folders, "merge", FALSE, TRUE, CONFLICT_RESPONSE_REPLACE, TRUE },
        { &folders, "replace", FALSE, TRUE, PEREGRINE_CONFLICT_RESPONSE_REPLACE_WHOLE, TRUE },
        { &single, "replace", FALSE, TRUE, CONFLICT_RESPONSE_REPLACE, FALSE },
    };

    for (gsize i = 0; i < G_N_ELEMENTS (cases); i++)
    {
        FileConflictResponse *answer = peregrine_conflict_answer (cases[i].conflict, cases[i].response,
                                                                  cases[i].alt, cases[i].all);

        g_assert_cmpint (answer->id, ==, cases[i].id);
        g_assert_cmpint (answer->apply_to_all, ==, cases[i].apply_to_all);
        if (answer->id == CONFLICT_RESPONSE_RENAME)
        {
            g_assert_cmpstr (answer->new_name, ==, "a 2.txt");
        }
        file_conflict_response_free (answer);
    }
}

/* Jobs */

typedef struct
{
    /* Answers, in order; the last one repeats. */
    const char * const *responses;
    gboolean alt;
    gboolean apply_to_all;
    int asked;
} Answers;

static FileConflictResponse *
answer_from_list (const PeregrineConflict *conflict,
                  gpointer                 user_data)
{
    Answers *answers = user_data;
    guint last = g_strv_length ((GStrv) answers->responses) - 1;
    const char *response = answers->responses[MIN ((guint) answers->asked, last)];

    /* Called in the job's thread; read after the job is done. */
    answers->asked++;

    return peregrine_conflict_answer (conflict, response, answers->alt, answers->apply_to_all);
}

static void
on_done (GHashTable *debuting_uris,
         gboolean    success,
         gpointer    user_data)
{
    g_main_loop_quit (user_data);
}

static void
run_job (gboolean    move,
         const char *into,
         ...)
{
    g_autoptr (GMainLoop) loop = g_main_loop_new (NULL, FALSE);
    g_autoptr (GFile) target = path (into);
    g_autolist (GFile) files = NULL;
    va_list args;

    va_start (args, into);
    for (const char *name = va_arg (args, const char *); name != NULL; name = va_arg (args, const char *))
    {
        files = g_list_append (files, path (name));
    }
    va_end (args);

    if (move)
    {
        nautilus_file_operations_move_async (files, target, NULL, NULL, on_done, loop);
    }
    else
    {
        nautilus_file_operations_copy_async (files, target, NULL, NULL, on_done, loop);
    }
    g_main_loop_run (loop);
}

static void
answer_with (Answers            *answers,
             const char * const *responses)
{
    *answers = (Answers) {
        .responses = responses
    };
    peregrine_conflict_set_answer_func_for_test (answer_from_list, answers);
}

static void
test_keep_both_for_all (void)
{
    static const char * const keep_both[] = { "keep-both", NULL };
    Answers answers;
    g_autofree char *a2 = NULL;
    g_autofree char *a3 = NULL;
    g_autofree char *a = NULL;

    setup ();
    write_file ("in/a.txt", "new a", 0);
    write_file ("in/b", "new b", 0);
    write_file ("in/c.tar.gz", "new c", 0);
    write_file ("out/a.txt", "old a", 0);
    write_file ("out/b", "old b", 0);
    write_file ("out/c.tar.gz", "old c", 0);

    answer_with (&answers, keep_both);
    answers.apply_to_all = TRUE;
    run_job (FALSE, "out", "in/a.txt", "in/b", "in/c.tar.gz", NULL);

    /* Asked once, for all three. */
    g_assert_cmpint (answers.asked, ==, 1);
    a2 = read_file ("out/a 2.txt");
    g_assert_cmpstr (a2, ==, "new a");
    g_assert_true (exists ("out/b 2"));
    g_assert_true (exists ("out/c 2.tar.gz"));
    a = read_file ("out/a.txt");
    g_assert_cmpstr (a, ==, "old a");

    /* Again: the next free number. */
    answer_with (&answers, keep_both);
    run_job (FALSE, "out", "in/a.txt", NULL);
    a3 = read_file ("out/a 3.txt");
    g_assert_cmpstr (a3, ==, "new a");

    teardown ();
}

static void
test_replace_folder (void)
{
    static const char * const replace[] = { "replace", NULL };
    Answers answers;
    g_autofree char *inner = NULL;

    setup ();
    write_file ("in/d/same", "new", 0);
    write_file ("in/d/new-only", "new", 0);
    write_file ("out/d/same", "old", 0);
    write_file ("out/d/old-only", "old", 0);
    write_file ("out/d/sub/deep", "old", 0);

    answer_with (&answers, replace);
    run_job (FALSE, "out", "in/d", NULL);

    /* Asked once: the old folder went whole, nothing inside was asked
     * about. */
    g_assert_cmpint (answers.asked, ==, 1);
    g_assert_false (exists ("out/d/old-only"));
    g_assert_false (exists ("out/d/sub"));
    g_assert_true (exists ("out/d/new-only"));
    inner = read_file ("out/d/same");
    g_assert_cmpstr (inner, ==, "new");
    g_assert_true (exists ("in/d/same"));

    teardown ();
}

static void
test_merge (void)
{
    static const char * const merge_then_replace[] = { "merge", "replace", NULL };
    Answers answers;
    g_autofree char *inner = NULL;

    setup ();
    write_file ("in/d/same", "new", 0);
    write_file ("in/d/new-only", "new", 0);
    write_file ("out/d/same", "old", 0);
    write_file ("out/d/old-only", "old", 0);

    answer_with (&answers, merge_then_replace);
    run_job (FALSE, "out", "in/d", NULL);

    /* Merge, then a question about the clashing file inside. */
    g_assert_cmpint (answers.asked, ==, 2);
    g_assert_true (exists ("out/d/old-only"));
    g_assert_true (exists ("out/d/new-only"));
    inner = read_file ("out/d/same");
    g_assert_cmpstr (inner, ==, "new");

    teardown ();
}

static void
test_file_onto_folder (void)
{
    static const char * const replace[] = { "replace", NULL };
    static const char * const keep_both[] = { "keep-both", NULL };
    Answers answers;
    g_autofree char *contents = NULL;
    g_autofree char *kept = NULL;

    setup ();
    write_file ("in/f", "file", 0);
    write_file ("out/f/inside", "old", 0);
    write_file ("other/f/inside", "old", 0);

    /* Upstream did not ask here, and failed. */
    answer_with (&answers, replace);
    run_job (FALSE, "out", "in/f", NULL);
    g_assert_cmpint (answers.asked, ==, 1);
    contents = read_file ("out/f");
    g_assert_cmpstr (contents, ==, "file");

    answer_with (&answers, keep_both);
    run_job (FALSE, "other", "in/f", NULL);
    g_assert_true (exists ("other/f/inside"));
    kept = read_file ("other/f 2");
    g_assert_cmpstr (kept, ==, "file");

    teardown ();
}

static void
test_skip_for_all (void)
{
    static const char * const keep_both[] = { "keep-both", NULL };
    Answers answers;
    g_autofree char *a = NULL;

    setup ();
    write_file ("in/a", "new", 0);
    write_file ("in/b", "new", 0);
    write_file ("in/c", "new", 0);
    write_file ("out/a", "old", 0);
    write_file ("out/b", "old", 0);

    /* Keep Both with Alt held is Skip. */
    answer_with (&answers, keep_both);
    answers.alt = TRUE;
    answers.apply_to_all = TRUE;
    run_job (FALSE, "out", "in/a", "in/b", "in/c", NULL);

    g_assert_cmpint (answers.asked, ==, 1);
    a = read_file ("out/a");
    g_assert_cmpstr (a, ==, "old");
    g_assert_false (exists ("out/a 2"));
    g_assert_true (exists ("out/c"));

    teardown ();
}

static void
test_stop (void)
{
    static const char * const stop[] = { "stop", NULL };
    Answers answers;

    setup ();
    write_file ("in/a", "new", 0);
    write_file ("in/b", "new", 0);
    write_file ("in/c", "new", 0);
    write_file ("out/b", "old", 0);

    answer_with (&answers, stop);
    run_job (FALSE, "out", "in/a", "in/b", "in/c", NULL);

    /* What came before stays; nothing after. */
    g_assert_true (exists ("out/a"));
    g_assert_false (exists ("out/c"));

    teardown ();
}

static void
test_move_replace_folder (void)
{
    static const char * const replace[] = { "replace", NULL };
    Answers answers;

    setup ();
    write_file ("in/d/new-only", "new", 0);
    write_file ("out/d/old-only", "old", 0);

    answer_with (&answers, replace);
    run_job (TRUE, "out", "in/d", NULL);

    g_assert_cmpint (answers.asked, ==, 1);
    g_assert_false (exists ("in/d"));
    g_assert_false (exists ("out/d/old-only"));
    g_assert_true (exists ("out/d/new-only"));

    teardown ();
}

static void
test_replace_for_all (void)
{
    static const char * const replace[] = { "replace", NULL };
    Answers answers;
    g_autofree char *a = NULL;

    setup ();
    write_file ("in/a", "new", 0);
    write_file ("in/d/new-only", "new", 0);
    write_file ("out/a", "old", 0);
    write_file ("out/d/old-only", "old", 0);

    /* Replace for all, said about a file, replaces the folder after it
     * whole too. */
    answer_with (&answers, replace);
    answers.apply_to_all = TRUE;
    run_job (FALSE, "out", "in/a", "in/d", NULL);

    g_assert_cmpint (answers.asked, ==, 1);
    a = read_file ("out/a");
    g_assert_cmpstr (a, ==, "new");
    g_assert_false (exists ("out/d/old-only"));
    g_assert_true (exists ("out/d/new-only"));

    teardown ();
}

static void
test_remove_keeps_link_target (void)
{
    g_autoptr (GFile) dir = NULL;
    g_autoptr (GFile) link = NULL;
    g_autoptr (GFile) target = NULL;

    setup ();
    write_file ("kept/file", "kept", 0);
    make_dir ("gone/sub");
    link = path ("gone/sub/link");
    target = path ("kept");
    g_assert_true (g_file_make_symbolic_link (link, g_file_peek_path (target), NULL, NULL));

    dir = path ("gone");
    g_assert_true (peregrine_conflict_remove_destination (dir, NULL, NULL));
    g_assert_false (exists ("gone"));
    g_assert_true (exists ("kept/file"));

    teardown ();
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusFileUndoManager) undo_manager = NULL;
    g_autoptr (NautilusTagManager) tag_manager = NULL;

    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();
    undo_manager = nautilus_file_undo_manager_new ();
    /* Moves tell it about the moved files. */
    tag_manager = nautilus_tag_manager_new_dummy ();

    g_test_add_func ("/peregrine/conflict/names", test_names);
    g_test_add_func ("/peregrine/conflict/names-shortened", test_names_shortened);
    g_test_add_func ("/peregrine/conflict/texts", test_texts);
    g_test_add_func ("/peregrine/conflict/folders-offer", test_folders_offer);
    g_test_add_func ("/peregrine/conflict/answers", test_answers);
    g_test_add_func ("/peregrine/conflict/keep-both-for-all", test_keep_both_for_all);
    g_test_add_func ("/peregrine/conflict/replace-folder", test_replace_folder);
    g_test_add_func ("/peregrine/conflict/merge", test_merge);
    g_test_add_func ("/peregrine/conflict/file-onto-folder", test_file_onto_folder);
    g_test_add_func ("/peregrine/conflict/skip-for-all", test_skip_for_all);
    g_test_add_func ("/peregrine/conflict/stop", test_stop);
    g_test_add_func ("/peregrine/conflict/move-replace-folder", test_move_replace_folder);
    g_test_add_func ("/peregrine/conflict/replace-for-all", test_replace_for_all);
    g_test_add_func ("/peregrine/conflict/remove-keeps-link-target", test_remove_keeps_link_target);

    return g_test_run ();
}
