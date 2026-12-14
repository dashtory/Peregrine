/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Compress and extract without asking for a name, tested without a
 * display: the archive's name and menu label, free names, a double click
 * extracting every archive, and "name 2" for what an extraction brings out
 * beside an item of the same name. The view's action is tested in
 * test-peregrine-compress-view.c.
 */

#include <config.h>

#include <glib.h>
#include <glib/gstdio.h>

#include <test-utilities.h>

#include <nautilus-file.h>
#include <nautilus-file-operations.h>
#include <nautilus-file-undo-manager.h>
#include <nautilus-file-utilities.h>
#include <nautilus-mime-actions.h>
#include <nautilus-tag-manager.h>

#include "peregrine/peregrine-compress.h"

static char *
path_of (const char *name)
{
    return g_build_filename (test_get_tmp_dir (), name, NULL);
}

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

static gboolean
exists (const char *name)
{
    g_autofree char *path = path_of (name);

    return g_file_test (path, G_FILE_TEST_EXISTS);
}

static NautilusFile *
get_file (const char *name)
{
    g_autofree char *path = path_of (name);
    g_autoptr (GFile) location = g_file_new_for_path (path);

    return nautilus_file_get (location);
}

static void
on_ready (NautilusFile *file,
          gpointer      user_data)
{
    *(gboolean *) user_data = TRUE;
}

/* The file with its type known. */
static NautilusFile *
get_ready_file (const char *name)
{
    NautilusFile *file = get_file (name);
    gboolean ready = FALSE;

    nautilus_file_call_when_ready (file, NAUTILUS_ATTRIBUTE_INFO, on_ready, &ready);
    ITER_CONTEXT_WHILE (!ready);

    return file;
}

static GList *
files_of (const char **names)
{
    GList *files = NULL;

    for (guint i = 0; names[i] != NULL; i++)
    {
        files = g_list_append (files, get_file (names[i]));
    }

    return files;
}

static void
assert_archive_name (const char **names,
                     const char  *expected)
{
    g_autolist (NautilusFile) files = files_of (names);
    g_autofree char *name = peregrine_compress_archive_name (files);

    g_assert_cmpstr (name, ==, expected);
}

/* One item keeps its whole name, extension too; several make Archive.zip. */
static void
test_archive_names (void)
{
    make_file ("photo.psd");
    make_file ("backup.tar.gz");
    make_folder ("Report");

    assert_archive_name ((const char *[]) { "photo.psd", NULL }, "photo.psd.zip");
    assert_archive_name ((const char *[]) { "backup.tar.gz", NULL }, "backup.tar.gz.zip");
    assert_archive_name ((const char *[]) { "Report", NULL }, "Report.zip");
    assert_archive_name ((const char *[]) { "photo.psd", "Report", NULL }, "Archive.zip");

    test_clear_tmp_dir ();
}

static void
assert_target (const char *name,
               const char *expected)
{
    g_autoptr (GFile) parent = g_file_new_for_path (test_get_tmp_dir ());
    g_autoptr (GFile) target = peregrine_compress_target (parent, name);
    g_autofree char *basename = g_file_get_basename (target);
    g_autoptr (GFile) expected_parent = g_file_get_parent (target);

    g_assert_cmpstr (basename, ==, expected);
    g_assert_true (g_file_equal (expected_parent, parent));
}

/* A taken name gets " 2" before ".zip", then " 3". */
static void
test_free_targets (void)
{
    assert_target ("Archive.zip", "Archive.zip");
    make_file ("Archive.zip");
    assert_target ("Archive.zip", "Archive 2.zip");
    make_file ("Archive 2.zip");
    assert_target ("Archive.zip", "Archive 3.zip");

    make_file ("photo.psd.zip");
    assert_target ("photo.psd.zip", "photo.psd 2.zip");

    test_clear_tmp_dir ();
}

/* The archive goes beside its items, also when they are in a subfolder. */
static void
test_target_beside_items (void)
{
    g_autofree char *backing_uri = NULL;
    g_autoptr (GFile) top = g_file_new_for_path (test_get_tmp_dir ());
    g_autolist (NautilusFile) inside = NULL;
    g_autolist (NautilusFile) apart = NULL;
    g_autoptr (GFile) target = NULL;
    g_autofree char *target_path = NULL;
    g_autofree char *expected = NULL;

    make_folder ("sub");
    make_file ("sub/a.txt");
    make_file ("sub/b.txt");
    make_file ("c.txt");
    backing_uri = g_file_get_uri (top);

    inside = files_of ((const char *[]) { "sub/a.txt", "sub/b.txt", NULL });
    target = peregrine_compress_target_for (inside, backing_uri);
    target_path = g_file_get_path (target);
    expected = path_of ("sub/Archive.zip");
    g_assert_cmpstr (target_path, ==, expected);

    /* Items from two folders: the window's folder. */
    g_clear_object (&target);
    g_clear_pointer (&target_path, g_free);
    g_clear_pointer (&expected, g_free);
    apart = files_of ((const char *[]) { "sub/a.txt", "c.txt", NULL });
    target = peregrine_compress_target_for (apart, backing_uri);
    target_path = g_file_get_path (target);
    expected = path_of ("Archive.zip");
    g_assert_cmpstr (target_path, ==, expected);

    test_clear_tmp_dir ();
}

static void
test_labels (void)
{
    g_autolist (NautilusFile) one = NULL;
    g_autolist (NautilusFile) underscore = NULL;
    g_autolist (NautilusFile) three = NULL;
    g_autofree char *label_one = NULL;
    g_autofree char *label_underscore = NULL;
    g_autofree char *label_three = NULL;

    make_file ("a.txt");
    make_file ("my_notes.txt");
    make_folder ("F");

    one = files_of ((const char *[]) { "a.txt", NULL });
    label_one = peregrine_compress_label (one);
    g_assert_cmpstr (label_one, ==, "Compress “a.txt”");

    /* Menu labels take "_" for a mnemonic: it is doubled to stay. */
    underscore = files_of ((const char *[]) { "my_notes.txt", NULL });
    label_underscore = peregrine_compress_label (underscore);
    g_assert_cmpstr (label_underscore, ==, "Compress “my__notes.txt”");

    three = files_of ((const char *[]) { "a.txt", "my_notes.txt", "F", NULL });
    label_three = peregrine_compress_label (three);
    g_assert_cmpstr (label_three, ==, "Compress 3 Items");

    test_clear_tmp_dir ();
}

static void
on_compressed (GFile    *new_file,
               gboolean  success,
               gpointer  user_data)
{
    *(int *) user_data = success ? 1 : -1;
}

static void
compress (const char **names,
          const char  *archive)
{
    g_autolist (GFile) locations = NULL;
    g_autofree char *archive_path = path_of (archive);
    g_autoptr (GFile) output = g_file_new_for_path (archive_path);
    int done = 0;

    for (guint i = 0; names[i] != NULL; i++)
    {
        g_autofree char *path = path_of (names[i]);

        locations = g_list_append (locations, g_file_new_for_path (path));
    }

    nautilus_file_operations_compress (locations, output, AUTOAR_FORMAT_ZIP, AUTOAR_FILTER_NONE, NULL,
                                       NULL, NULL, on_compressed, &done);
    ITER_CONTEXT_WHILE (done == 0);
    g_assert_cmpint (done, ==, 1);
}

/* A double click extracts every archive, whatever the default application
 * for its type: upstream extracted only when it was that application. */
static void
test_archives_extract (void)
{
    g_autoptr (NautilusFile) zip = NULL;
    g_autoptr (NautilusFile) text = NULL;

    make_file ("a.txt");
    compress ((const char *[]) { "a.txt", NULL }, "a.zip");

    zip = get_ready_file ("a.zip");
    text = get_ready_file ("a.txt");
    g_assert_true (nautilus_file_is_archive (zip));
    /* Only a test where another application, or none, opens .zip files
     * shows the change; in the flatpak's build the app itself does. */
    if (nautilus_mime_file_defaults_to_nautilus (zip))
    {
        g_test_message ("The app is the default for .zip here: upstream extracted too.");
    }
    g_assert_true (nautilus_mime_file_extracts (zip));
    g_assert_false (nautilus_mime_file_extracts (text));

    test_clear_tmp_dir ();
}

static void
on_extracted (GList    *outputs,
              gpointer  user_data)
{
    *(gboolean *) user_data = TRUE;
}

static void
extract (const char *archive)
{
    g_autofree char *path = path_of (archive);
    g_autoptr (GFile) location = g_file_new_for_path (path);
    g_autoptr (GFile) destination = g_file_new_for_path (test_get_tmp_dir ());
    gboolean done = FALSE;

    nautilus_file_operations_extract_files (&(GList){ .data = location }, destination, NULL, NULL,
                                            on_extracted, &done);
    ITER_CONTEXT_WHILE (!done);
}

/* What comes out beside an item of the same name is "name 2", as Archive
 * Utility names it, not "name (2)". */
static void
test_extract_names (void)
{
    make_folder ("Report");
    make_file ("Report/r1.txt");
    make_file ("a.txt");
    compress ((const char *[]) { "Report", NULL }, "Report.zip");
    compress ((const char *[]) { "a.txt", NULL }, "a.txt.zip");

    extract ("Report.zip");
    g_assert_true (exists ("Report 2/r1.txt"));

    extract ("a.txt.zip");
    g_assert_true (exists ("a 2.txt"));

    /* Several items go into a folder named after the archive. */
    compress ((const char *[]) { "a.txt", "Report", NULL }, "Archive.zip");
    extract ("Archive.zip");
    g_assert_true (exists ("Archive/a.txt"));
    g_assert_true (exists ("Archive/Report/r1.txt"));

    test_clear_tmp_dir ();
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
    tag_manager = nautilus_tag_manager_new_dummy ();

    g_test_add_func ("/peregrine/compress/archive-names", test_archive_names);
    g_test_add_func ("/peregrine/compress/free-targets", test_free_targets);
    g_test_add_func ("/peregrine/compress/target-beside-items", test_target_beside_items);
    g_test_add_func ("/peregrine/compress/labels", test_labels);
    g_test_add_func ("/peregrine/compress/archives-extract", test_archives_extract);
    g_test_add_func ("/peregrine/compress/extract-names", test_extract_names);

    return g_test_run ();
}
