/*
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 *
 * Tests of Peregrine's undo manager, which keeps many steps. Assertions
 * are fatal: on upstream's single-step manager the second undo fails its
 * check instead of waiting for a signal that never comes.
 */

#include <config.h>

#include <glib.h>

#include <test-utilities.h>

#include <nautilus-file-operations.h>
#include <nautilus-file-undo-manager.h>
#include <nautilus-file-undo-operations.h>
#include <nautilus-file-utilities.h>
#include <nautilus-tag-manager.h>
#include <nautilus-trash-monitor.h>

#include "peregrine/peregrine-undo-manager.h"

static GFile *
tmp_file (const char *first,
          const char *second)
{
    return g_file_new_build_filename (test_get_tmp_dir (), first, second, NULL);
}

static void
assert_only (GFile *exists,
             GFile *gone_1,
             GFile *gone_2,
             GFile *gone_3)
{
    g_assert_true (g_file_query_exists (exists, NULL));
    g_assert_false (g_file_query_exists (gone_1, NULL));
    g_assert_false (g_file_query_exists (gone_2, NULL));
    g_assert_false (g_file_query_exists (gone_3, NULL));
}

static void
undo_step (void)
{
    g_assert_cmpuint (nautilus_file_undo_manager_get_state (), ==,
                      NAUTILUS_FILE_UNDO_MANAGER_STATE_UNDO);
    test_operation_undo ();
}

static void
move_into (GFile *file,
           GFile *dir)
{
    g_autolist (GFile) files = g_list_prepend (NULL, g_object_ref (file));

    nautilus_file_operations_move_sync (files, dir);
}

static void
rename_done (GFile    *renamed_file,
             gboolean  success,
             gpointer  user_data)
{
    *(gboolean *) user_data = TRUE;
    g_assert_true (success);
}

static void
rename_to (GFile      *file,
           const char *name)
{
    gboolean done = FALSE;

    nautilus_file_operations_rename (file, name, NULL, NULL, rename_done, &done);
    ITER_CONTEXT_WHILE (!done);
}

static NautilusFileUndoInfo *
fake_rename_step (guint n)
{
    g_autofree char *old_name = g_strdup_printf ("old-%u", n);
    g_autofree char *new_name = g_strdup_printf ("new-%u", n);
    g_autoptr (GFile) old_file = tmp_file (old_name, NULL);
    g_autoptr (GFile) new_file = tmp_file (new_name, NULL);
    NautilusFileUndoInfo *info = nautilus_file_undo_info_rename_new ();

    nautilus_file_undo_info_rename_set_data_pre (NAUTILUS_FILE_UNDO_INFO_RENAME (info),
                                                 old_file, old_name, new_name);
    nautilus_file_undo_info_rename_set_data_post (NAUTILUS_FILE_UNDO_INFO_RENAME (info),
                                                  new_file);

    return info;
}

static NautilusFileUndoInfo *
fake_trash_step (void)
{
    g_autoptr (GFile) file = tmp_file ("trashed", NULL);
    NautilusFileUndoInfo *info = nautilus_file_undo_info_trash_new (1);

    nautilus_file_undo_info_trash_add_file (NAUTILUS_FILE_UNDO_INFO_TRASH (info), file);

    return info;
}

/* The window menu's Undo/Redo section, filled as the window fills it. */
static void
assert_menu (gboolean    undo_enabled,
             const char *undo_label,
             gboolean    redo_enabled,
             const char *redo_label)
{
    g_autoptr (GSimpleActionGroup) actions = g_simple_action_group_new ();
    g_autoptr (GSimpleAction) undo = g_simple_action_new ("undo", NULL);
    g_autoptr (GSimpleAction) redo = g_simple_action_new ("redo", NULL);
    g_autoptr (GMenu) section = g_menu_new ();
    g_autofree char *label = NULL;
    g_autofree char *action = NULL;

    g_action_map_add_action (G_ACTION_MAP (actions), G_ACTION (undo));
    g_action_map_add_action (G_ACTION_MAP (actions), G_ACTION (redo));

    peregrine_undo_manager_update_menu (G_ACTION_MAP (actions), section);

    g_assert_cmpint (g_menu_model_get_n_items (G_MENU_MODEL (section)), ==, 2);
    g_assert_cmpint (g_action_get_enabled (G_ACTION (undo)), ==, undo_enabled);
    g_assert_cmpint (g_action_get_enabled (G_ACTION (redo)), ==, redo_enabled);

    g_menu_model_get_item_attribute (G_MENU_MODEL (section), 0, G_MENU_ATTRIBUTE_LABEL, "s", &label);
    g_menu_model_get_item_attribute (G_MENU_MODEL (section), 0, G_MENU_ATTRIBUTE_ACTION, "s", &action);
    g_assert_cmpstr (label, ==, undo_label);
    g_assert_cmpstr (action, ==, "win.undo");
    g_clear_pointer (&label, g_free);
    g_clear_pointer (&action, g_free);

    g_menu_model_get_item_attribute (G_MENU_MODEL (section), 1, G_MENU_ATTRIBUTE_LABEL, "s", &label);
    g_menu_model_get_item_attribute (G_MENU_MODEL (section), 1, G_MENU_ATTRIBUTE_ACTION, "s", &action);
    g_assert_cmpstr (label, ==, redo_label);
    g_assert_cmpstr (action, ==, "win.redo");
}

/* Three real operations are undone one by one, then redone one by one. */
static void
test_many_steps (void)
{
    g_autoptr (GFile) first_dir = tmp_file ("undo_first_dir", NULL);
    g_autoptr (GFile) second_dir = tmp_file ("undo_second_dir", NULL);
    g_autoptr (GFile) start = tmp_file ("undo_first_dir", "undo_first_dir_child");
    g_autoptr (GFile) moved = tmp_file ("undo_second_dir", "undo_first_dir_child");
    g_autoptr (GFile) renamed = tmp_file ("undo_second_dir", "renamed");
    g_autoptr (GFile) back = tmp_file ("undo_first_dir", "renamed");

    nautilus_file_undo_manager_set_action (NULL);
    create_one_file ("undo");

    move_into (start, second_dir);
    rename_to (moved, "renamed");
    move_into (renamed, first_dir);
    assert_only (back, start, moved, renamed);

    undo_step ();
    assert_only (renamed, start, moved, back);
    undo_step ();
    assert_only (moved, start, renamed, back);
    undo_step ();
    assert_only (start, moved, renamed, back);

    g_assert_cmpuint (nautilus_file_undo_manager_get_state (), ==,
                      NAUTILUS_FILE_UNDO_MANAGER_STATE_REDO);

    test_operation_redo ();
    assert_only (moved, start, renamed, back);
    test_operation_redo ();
    assert_only (renamed, start, moved, back);
    test_operation_redo ();
    assert_only (back, start, moved, renamed);

    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 3);
    g_assert_cmpuint (peregrine_undo_manager_get_redo_count (), ==, 0);

    test_clear_tmp_dir ();
}

/* A new action after an undo drops what could be redone, and the steps
 * older than the undone one stay. */
static void
test_new_action_drops_redo (void)
{
    g_autoptr (GFile) second_dir = tmp_file ("undo_second_dir", NULL);
    g_autoptr (GFile) start = tmp_file ("undo_first_dir", "undo_first_dir_child");
    g_autoptr (GFile) moved = tmp_file ("undo_second_dir", "undo_first_dir_child");
    g_autoptr (GFile) renamed = tmp_file ("undo_second_dir", "renamed");
    g_autoptr (GFile) other = tmp_file ("undo_second_dir", "other-name");

    nautilus_file_undo_manager_set_action (NULL);
    create_one_file ("undo");

    move_into (start, second_dir);
    rename_to (moved, "renamed");
    undo_step ();
    assert_only (moved, start, renamed, other);
    g_assert_cmpuint (peregrine_undo_manager_get_redo_count (), ==, 1);

    rename_to (moved, "other-name");
    assert_only (other, start, moved, renamed);
    g_assert_cmpuint (peregrine_undo_manager_get_redo_count (), ==, 0);
    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 2);

    undo_step ();
    assert_only (moved, start, renamed, other);
    undo_step ();
    assert_only (start, moved, renamed, other);
    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 0);
    g_assert_cmpuint (peregrine_undo_manager_get_redo_count (), ==, 2);

    test_clear_tmp_dir ();
}

/* With older steps left after an undo, Undo and Redo are both possible. */
static void
test_both_possible (void)
{
    g_autoptr (GFile) start = tmp_file ("undo_first_dir", "undo_first_dir_child");
    g_autoptr (GFile) once = tmp_file ("undo_first_dir", "once");
    NautilusFileUndoInfo *older;
    NautilusFileUndoInfo *newer;

    nautilus_file_undo_manager_set_action (NULL);
    create_one_file ("undo");

    rename_to (start, "once");
    older = peregrine_undo_manager_get_undo_info ();
    rename_to (once, "twice");
    newer = peregrine_undo_manager_get_undo_info ();
    g_assert_nonnull (older);
    g_assert_true (newer != older);
    g_assert_null (peregrine_undo_manager_get_redo_info ());
    assert_menu (TRUE, "_Undo Rename", FALSE, "_Redo");

    undo_step ();

    g_assert_true (peregrine_undo_manager_get_undo_info () == older);
    g_assert_true (peregrine_undo_manager_get_redo_info () == newer);
    g_assert_cmpuint (nautilus_file_undo_manager_get_state (), ==,
                      NAUTILUS_FILE_UNDO_MANAGER_STATE_UNDO);
    g_assert_true (nautilus_file_undo_manager_get_action () == older);
    /* Both at once, which upstream's window menu never showed. */
    assert_menu (TRUE, "_Undo Rename", TRUE, "_Redo Rename");

    nautilus_file_undo_manager_set_action (NULL);
    g_assert_cmpuint (nautilus_file_undo_manager_get_state (), ==,
                      NAUTILUS_FILE_UNDO_MANAGER_STATE_NONE);
    assert_menu (FALSE, "_Undo", FALSE, "_Redo");

    test_clear_tmp_dir ();
}

/* The oldest steps go past the limit. */
static void
test_depth (void)
{
    g_autoptr (NautilusFileUndoInfo) first = fake_rename_step (0);

    nautilus_file_undo_manager_set_action (NULL);
    nautilus_file_undo_manager_set_action (first);
    for (guint i = 1; i <= PEREGRINE_UNDO_MAX_STEPS; i++)
    {
        g_autoptr (NautilusFileUndoInfo) info = fake_rename_step (i);

        nautilus_file_undo_manager_set_action (info);
    }

    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==,
                      PEREGRINE_UNDO_MAX_STEPS);
    /* The first step was dropped: only its reference here is left. */
    g_assert_cmpuint (G_OBJECT (first)->ref_count, ==, 1);

    nautilus_file_undo_manager_set_action (NULL);
}

/* A step that changed nothing leaves the history alone. */
static void
test_noop_keeps_history (void)
{
    g_autoptr (NautilusFileUndoInfo) step = fake_rename_step (1);
    g_autoptr (NautilusFileUndoInfo) noop = nautilus_file_undo_info_rename_new ();

    nautilus_file_undo_manager_set_action (NULL);
    nautilus_file_undo_manager_set_action (step);
    nautilus_file_undo_manager_set_action (noop);

    g_assert_true (peregrine_undo_manager_get_undo_info () == step);

    nautilus_file_undo_manager_set_action (NULL);
}

/* Emptying the Trash forgets the newest trash step and all older ones. */
static void
test_trash_emptied (void)
{
    g_autoptr (NautilusFileUndoInfo) oldest = fake_rename_step (1);
    g_autoptr (NautilusFileUndoInfo) trash = fake_trash_step ();
    g_autoptr (NautilusFileUndoInfo) newest = fake_rename_step (2);

    nautilus_file_undo_manager_set_action (NULL);
    nautilus_file_undo_manager_set_action (oldest);
    nautilus_file_undo_manager_set_action (trash);
    nautilus_file_undo_manager_set_action (newest);
    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 3);

    g_signal_emit_by_name (nautilus_trash_monitor_get (), "trash-state-changed", FALSE);
    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 3);

    g_signal_emit_by_name (nautilus_trash_monitor_get (), "trash-state-changed", TRUE);
    g_assert_cmpuint (peregrine_undo_manager_get_undo_count (), ==, 1);
    g_assert_true (peregrine_undo_manager_get_undo_info () == newest);

    nautilus_file_undo_manager_set_action (NULL);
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

    g_test_add_func ("/peregrine/undo-manager/many-steps", test_many_steps);
    g_test_add_func ("/peregrine/undo-manager/new-action-drops-redo", test_new_action_drops_redo);
    g_test_add_func ("/peregrine/undo-manager/both-possible", test_both_possible);
    g_test_add_func ("/peregrine/undo-manager/depth", test_depth);
    g_test_add_func ("/peregrine/undo-manager/noop-keeps-history", test_noop_keeps_history);
    g_test_add_func ("/peregrine/undo-manager/trash-emptied", test_trash_emptied);

    ret = g_test_run ();

    test_clear_tmp_dir ();

    return ret;
}
