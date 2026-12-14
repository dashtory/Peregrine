/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include <config.h>

#include <glib.h>

#include "peregrine/peregrine-file-operations.h"
#include "peregrine/peregrine-preferences.h"

static void
set_confirm_empty_trash (gboolean value)
{
    g_settings_set_boolean (peregrine_preferences_get (),
                            PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH,
                            value);
}

static void
test_confirms_by_default (void)
{
    g_settings_reset (peregrine_preferences_get (),
                      PEREGRINE_PREFERENCES_CONFIRM_EMPTY_TRASH);

    g_assert_true (peregrine_empty_trash_needs_confirmation (TRUE));
}

static void
test_setting_turns_warning_off (void)
{
    set_confirm_empty_trash (FALSE);
    g_assert_false (peregrine_empty_trash_needs_confirmation (TRUE));

    set_confirm_empty_trash (TRUE);
    g_assert_true (peregrine_empty_trash_needs_confirmation (TRUE));
}

static void
test_unrequested_stays_unrequested (void)
{
    set_confirm_empty_trash (TRUE);
    g_assert_false (peregrine_empty_trash_needs_confirmation (FALSE));
}

/* The window says nothing after a file operation, unless the key asks for
 * upstream's notifications. */
static void
test_operation_toasts (void)
{
    GSettings *settings = peregrine_preferences_get ();

    g_settings_reset (settings, PEREGRINE_PREFERENCES_OPERATION_TOASTS);
    g_assert_false (peregrine_shows_operation_toasts ());

    g_settings_set_boolean (settings, PEREGRINE_PREFERENCES_OPERATION_TOASTS, TRUE);
    g_assert_true (peregrine_shows_operation_toasts ());

    g_settings_reset (settings, PEREGRINE_PREFERENCES_OPERATION_TOASTS);
}

int
main (int   argc,
      char *argv[])
{
    g_test_init (&argc, &argv, G_TEST_OPTION_ISOLATE_DIRS, NULL);

    g_test_add_func ("/peregrine/empty-trash/confirms-by-default", test_confirms_by_default);
    g_test_add_func ("/peregrine/empty-trash/setting-turns-warning-off", test_setting_turns_warning_off);
    g_test_add_func ("/peregrine/empty-trash/unrequested-stays-unrequested", test_unrequested_stays_unrequested);
    g_test_add_func ("/peregrine/operation-toasts/off-unless-asked", test_operation_toasts);

    return g_test_run ();
}
