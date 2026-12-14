/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Renaming many items on disk: swaps and rings, chains, a folder renamed
 * with items inside it, a change of case alone, names that are taken,
 * failures that leave the rest going; the undo step and its redo; and
 * random batches checked against what they should give. On upstream's
 * batch rename the nested case loses the items inside.
 */

#include <config.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-file-undo-manager.h>
#include <nautilus-file-utilities.h>
#include <nautilus-tag-manager.h>

#include "peregrine/peregrine-batch-rename-job.h"

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

static GFile *
file_of (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_new_for_path (path);
}

/* A file whose contents are its first name, to follow it. */
static void
make_file (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_true (g_file_set_contents (path, name, -1, NULL));
}

static void
make_folder (const char *name)
{
    g_autofree char *path = path_of (name);

    g_assert_cmpint (g_mkdir (path, 0755), ==, 0);
}

static void
assert_holds (const char *name,
              const char *contents)
{
    g_autofree char *path = path_of (name);
    g_autofree char *text = NULL;

    g_assert_true (g_file_get_contents (path, &text, NULL, NULL));
    g_assert_cmpstr (text, ==, contents);
}

static gboolean
exists (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_test (path, G_FILE_TEST_EXISTS);
}

/* No spare name left behind in @folder. */
static void
assert_no_spares (const char *folder)
{
    g_autofree char *path = path_of (folder);
    g_autoptr (GDir) dir = g_dir_open (path, 0, NULL);
    const char *name;

    g_assert_nonnull (dir);
    while ((name = g_dir_read_name (dir)) != NULL)
    {
        g_assert_false (g_str_has_prefix (name, ".peregrine-rename-"));
    }
}

static guint
count_entries (const char *folder)
{
    g_autofree char *path = path_of (folder);
    g_autoptr (GDir) dir = g_dir_open (path, 0, NULL);
    guint count = 0;

    while (g_dir_read_name (dir) != NULL)
    {
        count++;
    }

    return count;
}

static PeregrineRenameOutcome *
run (const char * const *old_names,
     const char * const *new_names)
{
    g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);

    for (guint i = 0; old_names[i] != NULL; i++)
    {
        g_ptr_array_add (files, file_of (old_names[i]));
    }

    return peregrine_batch_rename_run ((GFile **) files->pdata, new_names, files->len, NULL);
}

static void
test_simple (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;
    g_autoptr (GFile) expected_new = file_of ("x.txt");
    g_autoptr (GFile) expected_old = file_of ("a.txt");

    make_file ("a.txt");
    make_file ("b.txt");
    make_file ("same.txt");

    outcome = run ((const char *[]) { "a.txt", "b.txt", "same.txt", NULL },
                   (const char *[]) { "x.txt", "y.txt", "same.txt", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 0);
    g_assert_cmpuint (outcome->old_locations->len, ==, 2);
    assert_holds ("x.txt", "a.txt");
    assert_holds ("y.txt", "b.txt");
    assert_holds ("same.txt", "same.txt");
    g_assert_false (exists ("a.txt"));
    g_assert_true (g_file_equal (g_ptr_array_index (outcome->old_locations, 0), expected_old));
    g_assert_true (g_file_equal (g_ptr_array_index (outcome->new_locations, 0), expected_new));
    g_assert_cmpstr (g_ptr_array_index (outcome->old_names, 0), ==, "a.txt");
    g_assert_cmpstr (g_ptr_array_index (outcome->new_names, 0), ==, "x.txt");

    test_clear_tmp_dir ();
}

static void
test_swap_and_ring (void)
{
    g_autoptr (PeregrineRenameOutcome) swap = NULL;
    g_autoptr (PeregrineRenameOutcome) ring = NULL;

    make_file ("a");
    make_file ("b");
    make_file ("c");
    make_file ("d");
    make_file ("e");

    swap = run ((const char *[]) { "a", "b", NULL }, (const char *[]) { "b", "a", NULL });
    g_assert_cmpuint (swap->failures->len, ==, 0);
    assert_holds ("a", "b");
    assert_holds ("b", "a");

    ring = run ((const char *[]) { "c", "d", "e", NULL }, (const char *[]) { "d", "e", "c", NULL });
    g_assert_cmpuint (ring->failures->len, ==, 0);
    assert_holds ("d", "c");
    assert_holds ("e", "d");
    assert_holds ("c", "e");

    assert_no_spares ("");
    g_assert_cmpuint (count_entries (""), ==, 5);

    test_clear_tmp_dir ();
}

/* a → b while b → c and c → d (free): b and c must move first. */
static void
test_chain (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;

    make_file ("a");
    make_file ("b");
    make_file ("c");

    outcome = run ((const char *[]) { "a", "b", "c", NULL }, (const char *[]) { "b", "c", "d", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 0);
    assert_holds ("b", "a");
    assert_holds ("c", "b");
    assert_holds ("d", "c");
    g_assert_false (exists ("a"));
    assert_no_spares ("");

    test_clear_tmp_dir ();
}

/* A name taken by an item outside the batch is never overwritten. */
static void
test_never_overwrites (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;
    PeregrineRenameFailure *failure;

    make_file ("a");
    make_file ("b");
    make_file ("other");

    outcome = run ((const char *[]) { "a", "b", NULL }, (const char *[]) { "other", "b2", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 1);
    failure = g_ptr_array_index (outcome->failures, 0);
    g_assert_cmpstr (failure->name, ==, "a");
    assert_holds ("a", "a");
    assert_holds ("other", "other");
    /* The rest went ahead. */
    assert_holds ("b2", "b");
    g_assert_cmpuint (outcome->old_locations->len, ==, 1);

    test_clear_tmp_dir ();
}

/* Two items for one name: the first gets it, the second keeps its own. */
static void
test_same_new_name (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;

    make_file ("a");
    make_file ("b");

    outcome = run ((const char *[]) { "a", "b", NULL }, (const char *[]) { "x", "x", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 1);
    g_assert_cmpuint (count_entries (""), ==, 2);
    g_assert_true (exists ("x"));
    g_assert_true (exists ("a") != exists ("b"));

    test_clear_tmp_dir ();
}

/* A ring whose way out is taken by a failure: the rest keep their names,
 * nothing is lost, no spare is left. */
static void
test_blocked_ring (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;

    make_file ("a");
    make_file ("b");
    make_file ("c");
    make_file ("other");

    /* c cannot become "other"; b waits for c's name; a for b's. */
    outcome = run ((const char *[]) { "a", "b", "c", NULL }, (const char *[]) { "b", "c", "other", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 3);
    assert_holds ("a", "a");
    assert_holds ("b", "b");
    assert_holds ("c", "c");
    assert_holds ("other", "other");
    assert_no_spares ("");

    test_clear_tmp_dir ();
}

static void
test_bad_names (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;

    make_file ("a");
    make_file ("b");
    make_file ("c");

    outcome = run ((const char *[]) { "a", "b", "c", "missing", NULL },
                   (const char *[]) { "x/y", "", "..", "m", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 4);
    g_assert_cmpuint (outcome->old_locations->len, ==, 0);
    assert_holds ("a", "a");
    assert_holds ("b", "b");
    assert_holds ("c", "c");

    test_clear_tmp_dir ();
}

/* Case alone goes through a spare name, which file systems that ignore
 * case need; here it must simply work and leave nothing behind. */
static void
test_case_only (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;
    g_autoptr (GFile) expected = file_of ("photo.jpg");

    make_file ("Photo.JPG");

    outcome = run ((const char *[]) { "Photo.JPG", NULL }, (const char *[]) { "photo.jpg", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 0);
    assert_holds ("photo.jpg", "Photo.JPG");
    g_assert_false (exists ("Photo.JPG"));
    g_assert_true (g_file_equal (g_ptr_array_index (outcome->new_locations, 0), expected));
    assert_no_spares ("");
    g_assert_cmpuint (count_entries (""), ==, 1);

    test_clear_tmp_dir ();
}

/* A folder and the items in it, the folder given first: the items are
 * renamed first, and their places at the end are inside the renamed
 * folder. */
static void
test_nested (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;
    g_autoptr (GFile) inner_final = file_of ("G/g1.txt");
    g_autoptr (GFile) deep_final = file_of ("G/H2/h.txt");
    g_autoptr (NautilusFileUndoInfo) undo = NULL;

    make_folder ("F");
    make_folder ("F/H");
    make_file ("F/f1.txt");
    make_file ("F/f2.txt");
    make_file ("F/H/h1.txt");

    outcome = run ((const char *[]) { "F", "F/f1.txt", "F/H", "F/f2.txt", "F/H/h1.txt", NULL },
                   (const char *[]) { "G", "g1.txt", "H2", "g2.txt", "h.txt", NULL });

    g_assert_cmpuint (outcome->failures->len, ==, 0);
    assert_holds ("G/g1.txt", "F/f1.txt");
    assert_holds ("G/g2.txt", "F/f2.txt");
    assert_holds ("G/H2/h.txt", "F/H/h1.txt");
    g_assert_false (exists ("F"));

    for (guint i = 0; i < outcome->new_locations->len; i++)
    {
        GFile *location = g_ptr_array_index (outcome->new_locations, i);

        g_assert_true (g_file_query_exists (location, NULL));
    }
    g_assert_true (g_file_equal (g_ptr_array_index (outcome->new_locations, 1), inner_final));
    g_assert_true (g_file_equal (g_ptr_array_index (outcome->new_locations, 4), deep_final));

    /* Undo and redo through the undo step. */
    undo = peregrine_batch_rename_undo_new (outcome);
    nautilus_file_undo_manager_set_action (undo);
    test_operation_undo ();
    assert_holds ("F/f1.txt", "F/f1.txt");
    assert_holds ("F/H/h1.txt", "F/H/h1.txt");
    g_assert_false (exists ("G"));

    test_operation_redo ();
    assert_holds ("G/g1.txt", "F/f1.txt");
    assert_holds ("G/H2/h.txt", "F/H/h1.txt");
    g_assert_false (exists ("F"));

    nautilus_file_undo_manager_set_action (NULL);
    test_clear_tmp_dir ();
}

static void
on_run_done (GObject      *source,
             GAsyncResult *result,
             gpointer      user_data)
{
    PeregrineRenameOutcome **outcome = user_data;

    *outcome = peregrine_batch_rename_run_finish (result);
}

/* The async run records one undo step for the batch; undo puts every
 * name back, redo renames again. */
static void
test_async_undo_redo (void)
{
    g_autoptr (PeregrineRenameOutcome) outcome = NULL;
    g_autoptr (GFile) a = NULL;
    g_autoptr (GFile) b = NULL;
    GFile *files[2];
    const char *names[] = { "b", "a" };
    g_autofree char *undo_label = NULL;
    g_autofree char *undo_description = NULL;
    g_autofree char *redo_label = NULL;
    g_autofree char *redo_description = NULL;

    make_file ("a");
    make_file ("b");
    a = file_of ("a");
    b = file_of ("b");
    files[0] = a;
    files[1] = b;

    nautilus_file_undo_manager_set_action (NULL);
    peregrine_batch_rename_run_async (files, names, 2, TRUE, NULL, on_run_done, &outcome);
    ITER_CONTEXT_WHILE (outcome == NULL);

    g_assert_cmpuint (outcome->failures->len, ==, 0);
    assert_holds ("a", "b");
    g_assert_cmpuint (nautilus_file_undo_manager_get_state (), ==, NAUTILUS_FILE_UNDO_MANAGER_STATE_UNDO);
    nautilus_file_undo_info_get_strings (nautilus_file_undo_manager_get_action (),
                                         &undo_label, &undo_description, &redo_label, &redo_description);
    g_assert_cmpstr (undo_description, ==, "Rename 2 items");

    test_operation_undo ();
    assert_holds ("a", "a");
    assert_holds ("b", "b");

    test_operation_redo ();
    assert_holds ("a", "b");
    assert_holds ("b", "a");
    assert_no_spares ("");

    nautilus_file_undo_manager_set_action (NULL);
    test_clear_tmp_dir ();
}

/* Random batches in one folder: rings, chains, new names and names kept,
 * checked against the mapping they should give, then undone. */
static void
test_random_batches (void)
{
    g_autoptr (GRand) rand = g_rand_new_with_seed (13122026);

    for (guint round = 0; round < 60; round++)
    {
        guint n = g_rand_int_range (rand, 2, 14);
        g_autoptr (GPtrArray) old_names = g_ptr_array_new_with_free_func (g_free);
        g_autoptr (GPtrArray) new_names = g_ptr_array_new_with_free_func (g_free);
        g_autoptr (GPtrArray) files = g_ptr_array_new_with_free_func (g_object_unref);
        g_autoptr (PeregrineRenameOutcome) outcome = NULL;
        g_autoptr (NautilusFileUndoInfo) undo = NULL;
        guint *order = g_new (guint, n);

        for (guint i = 0; i < n; i++)
        {
            g_autofree char *name = g_strdup_printf ("f%u", i);

            make_file (name);
            g_ptr_array_add (old_names, g_steal_pointer (&name));
            order[i] = i;
        }

        /* A random permutation of the old names, some swapped for fresh
         * names, so rings, chains and plain renames mix. */
        for (guint i = n - 1; i > 0; i--)
        {
            guint j = g_rand_int_range (rand, 0, i + 1);
            guint swap = order[i];

            order[i] = order[j];
            order[j] = swap;
        }
        for (guint i = 0; i < n; i++)
        {
            if (g_rand_int_range (rand, 0, 4) == 0)
            {
                g_ptr_array_add (new_names, g_strdup_printf ("new%u", i));
            }
            else
            {
                g_ptr_array_add (new_names, g_strdup_printf ("f%u", order[i]));
            }
            g_ptr_array_add (files, file_of (g_ptr_array_index (old_names, i)));
        }

        /* Fresh names may leave a permutation target with two items:
         * only a true permutation of the rest is valid input. Make it one
         * by giving duplicates fresh names too. */
        for (guint i = 0; i < n; i++)
        {
            for (guint j = 0; j < i; j++)
            {
                if (g_str_equal (g_ptr_array_index (new_names, i), g_ptr_array_index (new_names, j)))
                {
                    g_free (new_names->pdata[i]);
                    new_names->pdata[i] = g_strdup_printf ("dup%u", i);
                }
            }
        }
        /* A name left by an item that kept it is taken: avoid targeting it
         * unless that item moves. */
        for (guint i = 0; i < n; i++)
        {
            for (guint k = 0; k < n; k++)
            {
                if (k != i &&
                    g_str_equal (g_ptr_array_index (new_names, i), g_ptr_array_index (old_names, k)) &&
                    g_str_equal (g_ptr_array_index (new_names, k), g_ptr_array_index (old_names, k)))
                {
                    g_free (new_names->pdata[i]);
                    new_names->pdata[i] = g_strdup_printf ("kept%u", i);
                }
            }
        }

        outcome = peregrine_batch_rename_run ((GFile **) files->pdata,
                                              (const char * const *) new_names->pdata, n, NULL);

        g_assert_cmpuint (outcome->failures->len, ==, 0);
        for (guint i = 0; i < n; i++)
        {
            assert_holds (g_ptr_array_index (new_names, i), g_ptr_array_index (old_names, i));
        }
        g_assert_cmpuint (count_entries (""), ==, n);
        assert_no_spares ("");

        if (outcome->old_locations->len > 0)
        {
            undo = peregrine_batch_rename_undo_new (outcome);
            nautilus_file_undo_manager_set_action (undo);
            test_operation_undo ();
            for (guint i = 0; i < n; i++)
            {
                assert_holds (g_ptr_array_index (old_names, i), g_ptr_array_index (old_names, i));
            }
            g_assert_cmpuint (count_entries (""), ==, n);
            nautilus_file_undo_manager_set_action (NULL);
        }

        g_free (order);
        test_clear_tmp_dir ();
    }
}

int
main (int   argc,
      char *argv[])
{
    g_autoptr (NautilusFileUndoManager) undo_manager = NULL;
    g_autoptr (NautilusTagManager) tag_manager = NULL;
    int ret;

    test_isolate_user_dirs ();
    undo_manager = nautilus_file_undo_manager_new ();
    tag_manager = nautilus_tag_manager_new_dummy ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();

    g_test_add_func ("/peregrine/batch-rename/job/simple", test_simple);
    g_test_add_func ("/peregrine/batch-rename/job/swap-and-ring", test_swap_and_ring);
    g_test_add_func ("/peregrine/batch-rename/job/chain", test_chain);
    g_test_add_func ("/peregrine/batch-rename/job/never-overwrites", test_never_overwrites);
    g_test_add_func ("/peregrine/batch-rename/job/same-new-name", test_same_new_name);
    g_test_add_func ("/peregrine/batch-rename/job/blocked-ring", test_blocked_ring);
    g_test_add_func ("/peregrine/batch-rename/job/bad-names", test_bad_names);
    g_test_add_func ("/peregrine/batch-rename/job/case-only", test_case_only);
    g_test_add_func ("/peregrine/batch-rename/job/nested", test_nested);
    g_test_add_func ("/peregrine/batch-rename/job/async-undo-redo", test_async_undo_redo);
    g_test_add_func ("/peregrine/batch-rename/job/random-batches", test_random_batches);

    ret = g_test_run ();

    test_clear_tmp_dir ();

    return ret;
}
