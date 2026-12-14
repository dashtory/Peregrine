/*
 * SPDX-FileCopyrightText: 2007-2011 Amos Brocco
 * SPDX-FileCopyrightText: 2010, 2012 Red Hat, Inc.
 * SPDX-FileCopyrightText: 2026 Peregrine contributors
 *
 * SPDX-License-Identifier: GPL-2.0-or-later
 *
 * Peregrine's NautilusFileUndoManager. It implements the interface of
 * src/nautilus-file-undo-manager.h, which upstream fills with one undo step;
 * this one keeps a stack of steps to undo and one of steps to redo.
 * src/meson.build builds this file instead of upstream's
 * src/nautilus-file-undo-manager.c, which stays untouched: port upstream's
 * changes to it here when syncing.
 *
 * Each NautilusFileUndoInfo can be applied either way, again and again, so a
 * step moves between the two stacks as it is undone and redone. File
 * operations record no step while one is applied
 * (nautilus_file_undo_manager_is_operating), as upstream.
 */
#define G_LOG_DOMAIN "nautilus-undo"

#include <config.h>

#include "nautilus-file-undo-manager.h"

#include <glib/gi18n.h>

#include "nautilus-file-undo-operations.h"
#include "nautilus-trash-monitor.h"
#include "nautilus-ui-utilities.h"

#include "peregrine-undo-manager.h"

enum
{
    SIGNAL_UNDO_CHANGED,
    NUM_SIGNALS,
};

static guint signals[NUM_SIGNALS] = { 0, };

struct _NautilusFileUndoManager
{
    GObject parent_instance;

    /* Newest step at the head of each. Both hold references. */
    GQueue undo_steps;
    GQueue redo_steps;

    /* The step being applied, out of both stacks meanwhile. */
    NautilusFileUndoInfo *applying;
    gboolean applying_undo;
    /* Bumped by every new action, so a step that was being applied
     * meanwhile is dropped, as upstream drops it. */
    guint generation;
    guint applying_generation;

    guint is_operating : 1;

    gulong trash_signal_id;
};

G_DEFINE_FINAL_TYPE (NautilusFileUndoManager, nautilus_file_undo_manager, G_TYPE_OBJECT)

static NautilusFileUndoManager *undo_singleton = NULL;

NautilusFileUndoManager *
nautilus_file_undo_manager_new (void)
{
    if (undo_singleton != NULL)
    {
        return g_object_ref (undo_singleton);
    }

    undo_singleton = g_object_new (NAUTILUS_TYPE_FILE_UNDO_MANAGER, NULL);
    g_object_add_weak_pointer (G_OBJECT (undo_singleton), (gpointer) & undo_singleton);

    return undo_singleton;
}

static void
emit_changed (NautilusFileUndoManager *self)
{
    g_signal_emit (self, signals[SIGNAL_UNDO_CHANGED], 0);
}

static gboolean
clear_steps (GQueue *steps)
{
    gboolean had_steps = !g_queue_is_empty (steps);

    g_queue_clear_full (steps, g_object_unref);

    return had_steps;
}

/* Drops the oldest steps past PEREGRINE_UNDO_MAX_STEPS. */
static void
trim_steps (GQueue *steps)
{
    while (g_queue_get_length (steps) > PEREGRINE_UNDO_MAX_STEPS)
    {
        g_object_unref (g_queue_pop_tail (steps));
    }
}

static void
push_step (GQueue               *steps,
           NautilusFileUndoInfo *info)
{
    g_queue_push_head (steps, info);
    trim_steps (steps);
}

static void
trash_state_changed_cb (NautilusTrashMonitor *monitor,
                        gboolean              is_empty,
                        gpointer              user_data)
{
    NautilusFileUndoManager *self = user_data;

    if (!is_empty)
    {
        return;
    }

    /* Files moved to the Trash cannot come back once it is emptied. The
     * newest such step goes, and every older one too: they may act on the
     * files that are gone. Newer steps did not need those files. */
    for (GList *l = self->undo_steps.head; l != NULL; l = l->next)
    {
        if (NAUTILUS_IS_FILE_UNDO_INFO_TRASH (l->data))
        {
            while (self->undo_steps.tail != l)
            {
                g_object_unref (g_queue_pop_tail (&self->undo_steps));
            }
            g_object_unref (g_queue_pop_tail (&self->undo_steps));

            emit_changed (self);
            return;
        }
    }
}

static void
nautilus_file_undo_manager_init (NautilusFileUndoManager *self)
{
    g_queue_init (&self->undo_steps);
    g_queue_init (&self->redo_steps);
}

static void
nautilus_file_undo_manager_finalize (GObject *object)
{
    NautilusFileUndoManager *self = NAUTILUS_FILE_UNDO_MANAGER (object);

    if (self->trash_signal_id != 0)
    {
        g_clear_signal_handler (&self->trash_signal_id, nautilus_trash_monitor_get ());
    }

    clear_steps (&self->undo_steps);
    clear_steps (&self->redo_steps);
    g_clear_object (&self->applying);

    G_OBJECT_CLASS (nautilus_file_undo_manager_parent_class)->finalize (object);
}

static void
nautilus_file_undo_manager_class_init (NautilusFileUndoManagerClass *klass)
{
    GObjectClass *oclass;

    oclass = G_OBJECT_CLASS (klass);

    oclass->finalize = nautilus_file_undo_manager_finalize;

    signals[SIGNAL_UNDO_CHANGED] =
        g_signal_new ("undo-changed",
                      G_TYPE_FROM_CLASS (klass),
                      G_SIGNAL_RUN_LAST,
                      0, NULL, NULL,
                      g_cclosure_marshal_VOID__VOID,
                      G_TYPE_NONE, 0);
}

static void
undo_info_apply_ready (GObject      *source,
                       GAsyncResult *res,
                       gpointer      user_data)
{
    NautilusFileUndoManager *self = user_data;
    g_autoptr (NautilusFileUndoInfo) info = g_steal_pointer (&self->applying);
    gboolean success, user_cancel = FALSE;

    g_assert (info == NAUTILUS_FILE_UNDO_INFO (source));

    success = nautilus_file_undo_info_apply_finish (info, res, &user_cancel, NULL);

    self->is_operating = FALSE;

    if (self->generation != self->applying_generation)
    {
        /* A new action came meanwhile and dropped the steps to redo; this
         * one belongs to the history it replaced. */
    }
    else if (success)
    {
        push_step (self->applying_undo ? &self->redo_steps : &self->undo_steps,
                   g_steal_pointer (&info));
    }
    else if (user_cancel)
    {
        push_step (self->applying_undo ? &self->undo_steps : &self->redo_steps,
                   g_steal_pointer (&info));
    }
    /* Otherwise the step failed and is forgotten; the others stay. */

    emit_changed (self);
}

static void
apply_step (NautilusFileUndoManager        *self,
            gboolean                        undo,
            GtkWindow                      *parent_window,
            NautilusFileOperationsDBusData *dbus_data)
{
    GQueue *steps = undo ? &self->undo_steps : &self->redo_steps;

    if (self->is_operating || g_queue_is_empty (steps))
    {
        g_warning ("Called %s, but there is nothing to %s!",
                   undo ? "undo" : "redo", undo ? "undo" : "redo");
        return;
    }

    self->applying = g_queue_pop_head (steps);
    self->applying_undo = undo;
    self->applying_generation = self->generation;
    self->is_operating = TRUE;

    nautilus_file_undo_info_apply_async (self->applying, undo, parent_window,
                                         dbus_data,
                                         undo_info_apply_ready, self);

    /* Both actions are off while a step is applied, as upstream. */
    emit_changed (self);
}

void
nautilus_file_undo_manager_redo (GtkWindow                      *parent_window,
                                 NautilusFileOperationsDBusData *dbus_data)
{
    apply_step (undo_singleton, FALSE, parent_window, dbus_data);
}

void
nautilus_file_undo_manager_undo (GtkWindow                      *parent_window,
                                 NautilusFileOperationsDBusData *dbus_data)
{
    apply_step (undo_singleton, TRUE, parent_window, dbus_data);
}

void
nautilus_file_undo_manager_set_action (NautilusFileUndoInfo *info)
{
    NautilusFileUndoManager *self = undo_singleton;
    gboolean changed;

    g_debug ("Setting undo information %p", info);

    if (info == NULL)
    {
        /* Callers pass NULL to forget everything. */
        self->generation++;
        changed = clear_steps (&self->undo_steps);
        changed = clear_steps (&self->redo_steps) || changed;
        if (changed)
        {
            emit_changed (self);
        }
        return;
    }

    if (nautilus_file_undo_info_is_noop (info))
    {
        /* Nothing happened (a rename to the same name, a cancelled copy):
         * the history stays as it was. */
        return;
    }

    self->generation++;
    clear_steps (&self->redo_steps);
    push_step (&self->undo_steps, g_object_ref (info));

    /* Connect to the trash monitor lazily instead of in _init() to
     * avoid mounting the trash backend when Nautilus is only running
     * as a D-Bus service e.g. for the shell search provider. */
    if (NAUTILUS_IS_FILE_UNDO_INFO_TRASH (info) &&
        self->trash_signal_id == 0)
    {
        self->trash_signal_id =
            g_signal_connect (nautilus_trash_monitor_get (),
                              "trash-state-changed",
                              G_CALLBACK (trash_state_changed_cb),
                              self);
    }

    emit_changed (self);
}

/* Upstream's readers (the D-Bus UndoStatus, the window's toasts) know one
 * step: the next to undo if there is one, else the next to redo. */
NautilusFileUndoInfo *
nautilus_file_undo_manager_get_action (void)
{
    NautilusFileUndoInfo *info = peregrine_undo_manager_get_undo_info ();

    return info != NULL ? info : peregrine_undo_manager_get_redo_info ();
}

NautilusFileUndoManagerState
nautilus_file_undo_manager_get_state (void)
{
    if (peregrine_undo_manager_get_undo_info () != NULL)
    {
        return NAUTILUS_FILE_UNDO_MANAGER_STATE_UNDO;
    }
    if (peregrine_undo_manager_get_redo_info () != NULL)
    {
        return NAUTILUS_FILE_UNDO_MANAGER_STATE_REDO;
    }

    return NAUTILUS_FILE_UNDO_MANAGER_STATE_NONE;
}

gboolean
nautilus_file_undo_manager_is_operating (void)
{
    return undo_singleton->is_operating;
}

NautilusFileUndoManager *
nautilus_file_undo_manager_get (void)
{
    return undo_singleton;
}

/**
 * peregrine_undo_manager_get_undo_info:
 *
 * Returns: (transfer none) (nullable): the step Undo would undo; %NULL while
 * a step is being applied, as nothing can be undone then.
 */
NautilusFileUndoInfo *
peregrine_undo_manager_get_undo_info (void)
{
    if (undo_singleton->is_operating)
    {
        return NULL;
    }

    return g_queue_peek_head (&undo_singleton->undo_steps);
}

/**
 * peregrine_undo_manager_get_redo_info:
 *
 * Returns: (transfer none) (nullable): the step Redo would redo; %NULL while
 * a step is being applied.
 */
NautilusFileUndoInfo *
peregrine_undo_manager_get_redo_info (void)
{
    if (undo_singleton->is_operating)
    {
        return NULL;
    }

    return g_queue_peek_head (&undo_singleton->redo_steps);
}

guint
peregrine_undo_manager_get_undo_count (void)
{
    return g_queue_get_length (&undo_singleton->undo_steps);
}

guint
peregrine_undo_manager_get_redo_count (void)
{
    return g_queue_get_length (&undo_singleton->redo_steps);
}

static void
append_item (GMenu                *menu,
             GActionMap           *window,
             const char           *action_name,
             NautilusFileUndoInfo *info,
             gboolean              undo)
{
    g_autofree gchar *undo_label = NULL;
    g_autofree gchar *undo_description = NULL;
    g_autofree gchar *redo_label = NULL;
    g_autofree gchar *redo_description = NULL;
    g_autofree gchar *detailed_action = g_strconcat ("win.", action_name, NULL);
    const gchar *label = NULL;
    GAction *action;

    if (info != NULL)
    {
        nautilus_file_undo_info_get_strings (info, &undo_label, &undo_description,
                                             &redo_label, &redo_description);
        label = undo ? undo_label : redo_label;
    }
    if (label == NULL)
    {
        label = undo ? _("_Undo") : _("_Redo");
    }

    g_menu_append (menu, label, detailed_action);

    action = g_action_map_lookup_action (window, action_name);
    g_simple_action_set_enabled (G_SIMPLE_ACTION (action), info != NULL);
}

/**
 * peregrine_undo_manager_update_menu:
 * @window: the window that owns the "undo" and "redo" actions
 * @section: the window menu's Undo/Redo section
 *
 * Names the next step to undo and the next to redo in @section and enables
 * each action on its own: both can be possible at once. Upstream's window
 * enabled one of them at a time.
 */
void
peregrine_undo_manager_update_menu (GActionMap *window,
                                    GMenu      *section)
{
    g_autoptr (GMenu) updated_section = g_menu_new ();

    append_item (updated_section, window, "undo",
                 peregrine_undo_manager_get_undo_info (), TRUE);
    append_item (updated_section, window, "redo",
                 peregrine_undo_manager_get_redo_info (), FALSE);

    nautilus_gmenu_set_from_model (section, G_MENU_MODEL (updated_section));
}
