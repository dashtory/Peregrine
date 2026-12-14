/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests of the names of copies ("name copy", "name copy 2") and of the
 * Copy Path text. Copying files into their own folder is tested in
 * test/displayless/test-file-operations-copy-files.c, the view's keys in
 * test-peregrine-duplicate.c.
 */

#include <config.h>

#include <glib.h>

#include <test-utilities.h>

#include <nautilus-file.h>
#include <nautilus-file-utilities.h>

#include "peregrine/peregrine-duplicate.h"

static void
assert_copy_name (const char *name,
                  int         increment,
                  gboolean    is_folder,
                  const char *expected)
{
    g_autofree char *made = peregrine_filename_for_copy (name, increment, -1, is_folder);

    g_assert_cmpstr (made, ==, expected);
}

static void
test_first_copy (void)
{
    assert_copy_name ("foo", 1, FALSE, "foo copy");
    assert_copy_name ("foo.txt", 1, FALSE, "foo copy.txt");
    assert_copy_name ("foo bar.txt", 1, FALSE, "foo bar copy.txt");
    assert_copy_name (".bashrc", 1, FALSE, ".bashrc copy");
    assert_copy_name (".foo.txt", 1, FALSE, ".foo copy.txt");
    /* Upstream's extension rule: .tar.gz stays whole. */
    assert_copy_name ("a.tar.gz", 1, FALSE, "a copy.tar.gz");
    /* A folder's name has no extension. */
    assert_copy_name ("my.dir", 1, TRUE, "my.dir copy");
}

static void
test_next_copies (void)
{
    /* The copy job counts up until a name is free. */
    assert_copy_name ("foo.txt", 2, FALSE, "foo copy 2.txt");
    assert_copy_name ("foo.txt", 3, FALSE, "foo copy 3.txt");

    /* A copy of a copy is the next copy. */
    assert_copy_name ("foo copy.txt", 1, FALSE, "foo copy 2.txt");
    assert_copy_name ("foo copy 2.txt", 1, FALSE, "foo copy 3.txt");
    assert_copy_name ("foo copy 13", 1, FALSE, "foo copy 14");
    assert_copy_name ("foo copy", 2, FALSE, "foo copy 3");
    assert_copy_name ("my.dir copy", 1, TRUE, "my.dir copy 2");
}

static void
test_not_copies (void)
{
    /* Only " copy" and " copy N" (N from 2, no leading zero) count. */
    assert_copy_name ("foocopy", 1, FALSE, "foocopy copy");
    assert_copy_name ("copy", 1, FALSE, "copy copy");
    assert_copy_name ("foo copy 0", 1, FALSE, "foo copy 0 copy");
    assert_copy_name ("foo copy 1", 1, FALSE, "foo copy 1 copy");
    assert_copy_name ("foo copy 02", 1, FALSE, "foo copy 02 copy");
    assert_copy_name ("foo copy bar", 1, FALSE, "foo copy bar copy");
    assert_copy_name ("foo copy 2 bar", 1, FALSE, "foo copy 2 bar copy");
    /* Upstream's names are left alone. */
    assert_copy_name ("foo (Copy).txt", 1, FALSE, "foo (Copy) copy.txt");
}

static void
test_shortened (void)
{
    g_autofree char *made = peregrine_filename_for_copy ("abcdefghij.txt", 1, 15, FALSE);

    /* The name, not the suffix or the extension, gives way. */
    g_assert_cmpstr (made, ==, "abcdef copy.txt");
}

static void
test_pathnames (void)
{
    g_autoptr (NautilusFile) first = nautilus_file_get_by_uri ("file:///tmp/a%20b.txt");
    g_autoptr (NautilusFile) second = nautilus_file_get_by_uri ("file:///tmp/dir");
    /* A scheme with no local path (no gvfs FUSE path either). */
    g_autoptr (NautilusFile) remote = nautilus_file_get_by_uri ("x-peregrine-test://host/x.txt");
    g_autolist (NautilusFile) one = g_list_append (NULL, g_object_ref (first));
    g_autolist (NautilusFile) several = NULL;
    g_autofree char *one_text = NULL;
    g_autofree char *several_text = NULL;

    several = g_list_append (several, g_object_ref (first));
    several = g_list_append (several, g_object_ref (second));
    several = g_list_append (several, g_object_ref (remote));

    one_text = peregrine_pathnames (one);
    several_text = peregrine_pathnames (several);

    /* Paths, not URIs, with no line break after the last. */
    g_assert_cmpstr (one_text, ==, "/tmp/a b.txt");
    g_assert_cmpstr (several_text, ==, "/tmp/a b.txt\n/tmp/dir\nx-peregrine-test://host/x.txt");
}

int
main (int   argc,
      char *argv[])
{
    test_isolate_user_dirs ();
    g_test_init (&argc, &argv, NULL);
    nautilus_ensure_extension_points ();

    g_test_add_func ("/peregrine/copy-names/first", test_first_copy);
    g_test_add_func ("/peregrine/copy-names/next", test_next_copies);
    g_test_add_func ("/peregrine/copy-names/not-copies", test_not_copies);
    g_test_add_func ("/peregrine/copy-names/shortened", test_shortened);
    g_test_add_func ("/peregrine/copy-names/pathnames", test_pathnames);

    return g_test_run ();
}
