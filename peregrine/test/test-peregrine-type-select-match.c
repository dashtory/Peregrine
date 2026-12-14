/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Which names a typed text selects: those that start with it, case and
 * accents aside. The view's keys are tested in
 * test-peregrine-type-select.c.
 */

#include <config.h>

#include <glib.h>

#include "peregrine/peregrine-type-select.h"

static void
test_prefix (void)
{
    g_assert_true (peregrine_type_select_matches ("beta.txt", "b"));
    g_assert_true (peregrine_type_select_matches ("beta.txt", "beta.txt"));
    g_assert_false (peregrine_type_select_matches ("beta.txt", "eta"));
    g_assert_false (peregrine_type_select_matches ("beta", "beta.txt"));
    g_assert_false (peregrine_type_select_matches ("beta", ""));
    g_assert_false (peregrine_type_select_matches ("", ""));
}

static void
test_case (void)
{
    g_assert_true (peregrine_type_select_matches ("Bravo", "br"));
    g_assert_true (peregrine_type_select_matches ("bravo", "BR"));
    g_assert_true (peregrine_type_select_matches ("Straße", "STRASS"));
    g_assert_true (peregrine_type_select_matches ("Фото", "фо"));
    g_assert_true (peregrine_type_select_matches ("фото", "ФО"));
}

static void
test_accents (void)
{
    g_assert_true (peregrine_type_select_matches ("Élan.txt", "e"));
    g_assert_true (peregrine_type_select_matches ("elan.txt", "é"));
    g_assert_true (peregrine_type_select_matches ("Café", "cafe"));
    /* Composed and decomposed forms are the same text. */
    g_assert_true (peregrine_type_select_matches ("Cafe\xcc\x81 noir", "caf\xc3\xa9 n"));
    g_assert_true (peregrine_type_select_matches ("Ёлка", "ел"));
}

static void
test_spaces (void)
{
    g_assert_true (peregrine_type_select_matches ("my file.txt", "my "));
    g_assert_true (peregrine_type_select_matches ("my file.txt", "my f"));
    g_assert_false (peregrine_type_select_matches ("myfile.txt", "my f"));
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, NULL);

    g_test_add_func ("/peregrine/type-select/match/prefix", test_prefix);
    g_test_add_func ("/peregrine/type-select/match/case", test_case);
    g_test_add_func ("/peregrine/type-select/match/accents", test_accents);
    g_test_add_func ("/peregrine/type-select/match/spaces", test_spaces);

    return g_test_run ();
}
