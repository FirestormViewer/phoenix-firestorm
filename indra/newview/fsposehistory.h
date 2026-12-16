/**
 * @file fsposehistory.h
 * @brief Undo and redo history for the poser.
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (c) 2026 Angeldark Raymaker @ Second Life
 *
 * This library is free software; you can redistribute it and/or
 * modify it under the terms of the GNU Lesser General Public
 * License as published by the Free Software Foundation;
 * version 2.1 of the License only.
 *
 * This library is distributed in the hope that it will be useful,
 * but WITHOUT ANY WARRANTY; without even the implied warranty of
 * MERCHANTABILITY or FITNESS FOR A PARTICULAR PURPOSE.  See the GNU
 * Lesser General Public License for more details.
 *
 * You should have received a copy of the GNU Lesser General Public
 * License along with this library; if not, write to the Free Software
 * Foundation, Inc., 51 Franklin Street, Fifth Floor, Boston, MA  02110-1301  USA
 *
 * Linden Research, Inc., 945 Battery Street, San Francisco, CA  94111  USA
 * $/LicenseInfo$
 */

#ifndef FS_POSEHISTORY_H
#define FS_POSEHISTORY_H

#include <chrono>
#include <map>
#include <set>
#include <vector>
#include "fsjointpose.h"

/// <summary>
/// The kind of edit a history entry records; used to describe it to the user.
/// </summary>
typedef enum E_PoserEditKind
{
    POSER_EDIT_ROTATE = 0,
    POSER_EDIT_MOVE,
    POSER_EDIT_SCALE,
    POSER_EDIT_RESET,
    POSER_EDIT_FLIP,
    POSER_EDIT_RECAPTURE,
    // the following change the pose wholesale, so are not described by joint
    POSER_EDIT_FLIP_POSE,
    POSER_EDIT_SYMMETRIZE,
    POSER_EDIT_LOAD,
    POSER_EDIT_COUNT, // not a kind of edit; keep last
} E_PoserEditKind;

/// <summary>
/// One edit made by the user, and every joint it changed.
/// Joints are identified by their index in the posing motion.
/// </summary>
struct FSPoseHistoryEntry
{
    struct JointChange
    {
        FSJointPose::FSJointState before;
        FSJointPose::FSJointState after;
    };

    struct PinChange
    {
        LLVector3 before;
        LLVector3 after;
    };

    E_PoserEditKind               kind = POSER_EDIT_ROTATE;
    std::set<std::string>         editedJoints; // the joints the user edited, which may be fewer than the joints changed
    std::set<size_t>              editedIndexes; // the same joints, which can reach this entry even when unchanged
    std::map<size_t, JointChange> joints;
    std::map<size_t, PinChange>   pins;

    U64                                   sequence = 0;
    U32                                   gesture  = 0; // non-zero while made by a mouse-drag
    bool                                  closed   = false; // no further changes may be merged into this
    std::chrono::steady_clock::time_point time;

    bool changesAnyOf(const std::set<size_t>& jointIndexes) const;
    bool sharesJointsWith(const FSPoseHistoryEntry& other) const;
};

/// <summary>
/// The undo and redo history of one posed avatar.
/// </summary>
/// <remarks>
/// An edit may change several joints. Undo, requested at some joints, targets the newest edit which changed any of them;
/// but a newer edit sharing a joint with that target must be undone before it. Redo is the mirror of this.
/// So each request undoes or redoes exactly one entry, and entries restore exact states without conflict.
/// </remarks>
class FSPoseHistory
{
  public:
    /// <summary>
    /// Records a new edit, merging it with the previous one if it continues it.
    /// Discards any redo entries the new edit makes impossible.
    /// </summary>
    void record(FSPoseHistoryEntry&& entry);

    /// <summary>
    /// Gets the entry which undo, requested at the supplied joints, would reverse, or null if there is none.
    /// </summary>
    const FSPoseHistoryEntry* nextUndo(const std::set<size_t>& jointIndexes) const;

    /// <summary>
    /// Gets the entry which redo, requested at the supplied joints, would re-apply, or null if there is none.
    /// </summary>
    const FSPoseHistoryEntry* nextRedo(const std::set<size_t>& jointIndexes) const;

    /// <summary>
    /// Moves the entry given by nextUndo() to the redo list and returns it for the caller to apply, or null if there is none.
    /// </summary>
    FSPoseHistoryEntry* undo(const std::set<size_t>& jointIndexes);

    /// <summary>
    /// Moves the entry given by nextRedo() to the undo list and returns it for the caller to apply, or null if there is none.
    /// </summary>
    FSPoseHistoryEntry* redo(const std::set<size_t>& jointIndexes);

    /// <summary>
    /// Discards every entry which changed the supplied joint.
    /// </summary>
    void discardEntriesFor(size_t jointIndex);

    void clear();

    /// <summary>
    /// Gets the number of net edits made since posing began or a pose was loaded; undone edits are not counted.
    /// </summary>
    size_t getEditCount() const { return mUndoEntries.size(); }

    /// <summary>
    /// Notes that the pose, as it is now, has been saved.
    /// </summary>
    void markSaved();

    /// <summary>
    /// Gets whether the pose differs from how it was when markSaved() was last called; or from when it started, if never saved.
    /// </summary>
    /// <remarks>
    /// Undo removes an entry and redo restores it, so the pose matches the saved one only when the same entries are present.
    /// Losing the oldest entry to the size limit also counts as a difference; that errs toward saving.
    /// </remarks>
    bool hasUnsavedEdits() const { return getSignature() != mSavedSignature; }

  private:
    /// The entries present, regardless of their order.
    U64 getSignature() const;

    static constexpr size_t MAXIMUM_ENTRIES = 100;

    static S32 findNext(const std::vector<FSPoseHistoryEntry>& entries, const std::set<size_t>& jointIndexes);

    std::vector<FSPoseHistoryEntry> mUndoEntries; // oldest edit first
    std::vector<FSPoseHistoryEntry> mRedoEntries; // most recently undone last
    U64                             mNextSequence = 1;
    U64                             mSavedSignature = 0;
};

#endif // FS_POSEHISTORY_H
