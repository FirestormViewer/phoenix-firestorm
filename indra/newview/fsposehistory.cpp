/**
 * @file fsposehistory.cpp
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

#include <algorithm>
#include "fsposehistory.h"

namespace
{
/// Edits of the same kind, to the same joints, made closer together than this are one entry.
constexpr std::chrono::milliseconds MERGE_INTERVAL(800);
}

bool FSPoseHistoryEntry::changesAnyOf(const std::set<size_t>& jointIndexes) const
{
    for (size_t index : jointIndexes)
    {
        // dragging the end of a limb turns the joints above it, but the edit still belongs to the end too
        if (joints.count(index) || editedIndexes.count(index))
            return true;
    }

    return false;
}

bool FSPoseHistoryEntry::sharesJointsWith(const FSPoseHistoryEntry& other) const
{
    for (const auto& change : other.joints)
    {
        if (joints.count(change.first))
            return true;
    }

    return false;
}

void FSPoseHistory::record(FSPoseHistoryEntry&& entry)
{
    // A redo entry cannot be re-applied over a newer edit to its joints, nor can any entry which must be re-applied after it.
    // Entries needing others re-applied first are earlier in the list, so walk from the back.
    FSPoseHistoryEntry lost;
    lost.joints = entry.joints;
    for (S32 i = static_cast<S32>(mRedoEntries.size()) - 1; i >= 0; --i)
    {
        if (!mRedoEntries[i].sharesJointsWith(lost))
            continue;

        lost.joints.insert(mRedoEntries[i].joints.begin(), mRedoEntries[i].joints.end());
        mRedoEntries.erase(mRedoEntries.begin() + i);
    }

    entry.time = std::chrono::steady_clock::now();

    if (!mUndoEntries.empty())
    {
        FSPoseHistoryEntry& last = mUndoEntries.back();

        bool continues = !last.closed && last.kind == entry.kind && last.editedJoints == entry.editedJoints &&
                         last.gesture == entry.gesture && (entry.gesture != 0 || entry.time - last.time < MERGE_INTERVAL);
        if (continues)
        {
            // keep the oldest 'before' and take the newest 'after'
            for (const auto& change : entry.joints)
            {
                auto inserted = last.joints.insert(change);
                if (!inserted.second)
                    inserted.first->second.after = change.second.after;
            }

            for (const auto& pin : entry.pins)
            {
                auto inserted = last.pins.insert(pin);
                if (!inserted.second)
                    inserted.first->second.after = pin.second.after;
            }

            last.time = entry.time;
            return;
        }
    }

    entry.sequence = mNextSequence++;
    mUndoEntries.push_back(std::move(entry));

    if (mUndoEntries.size() > MAXIMUM_ENTRIES)
        mUndoEntries.erase(mUndoEntries.begin());
}

S32 FSPoseHistory::findNext(const std::vector<FSPoseHistoryEntry>& entries, const std::set<size_t>& jointIndexes)
{
    const S32 count = static_cast<S32>(entries.size());

    S32 target = count - 1;
    while (target >= 0 && !entries[target].changesAnyOf(jointIndexes))
        --target;

    if (target < 0)
        return -1;

    // anything later in the list which shares a joint with the target is in its way, and goes first
    for (S32 i = count - 1; i > target; --i)
    {
        if (!entries[i].sharesJointsWith(entries[target]))
            continue;

        target = i;
        i      = count; // look again for anything in the way of the new target
    }

    return target;
}

const FSPoseHistoryEntry* FSPoseHistory::nextUndo(const std::set<size_t>& jointIndexes) const
{
    S32 index = findNext(mUndoEntries, jointIndexes);
    return index < 0 ? nullptr : &mUndoEntries[index];
}

const FSPoseHistoryEntry* FSPoseHistory::nextRedo(const std::set<size_t>& jointIndexes) const
{
    S32 index = findNext(mRedoEntries, jointIndexes);
    return index < 0 ? nullptr : &mRedoEntries[index];
}

FSPoseHistoryEntry* FSPoseHistory::undo(const std::set<size_t>& jointIndexes)
{
    S32 index = findNext(mUndoEntries, jointIndexes);
    if (index < 0)
        return nullptr;

    mRedoEntries.push_back(std::move(mUndoEntries[index]));
    mUndoEntries.erase(mUndoEntries.begin() + index);

    // a new edit must not merge with whatever is now last
    if (!mUndoEntries.empty())
        mUndoEntries.back().closed = true;

    return &mRedoEntries.back();
}

FSPoseHistoryEntry* FSPoseHistory::redo(const std::set<size_t>& jointIndexes)
{
    S32 index = findNext(mRedoEntries, jointIndexes);
    if (index < 0)
        return nullptr;

    FSPoseHistoryEntry entry = std::move(mRedoEntries[index]);
    mRedoEntries.erase(mRedoEntries.begin() + index);
    entry.closed = true;

    // return it to its place in the order the edits were made
    auto position = std::find_if(mUndoEntries.begin(), mUndoEntries.end(),
                                 [&entry](const FSPoseHistoryEntry& other) { return other.sequence > entry.sequence; });
    position      = mUndoEntries.insert(position, std::move(entry));
    mUndoEntries.back().closed = true;

    return &*position;
}

void FSPoseHistory::discardEntriesFor(size_t jointIndex)
{
    auto changesJoint = [jointIndex](const FSPoseHistoryEntry& entry) { return entry.joints.count(jointIndex) > 0; };

    mUndoEntries.erase(std::remove_if(mUndoEntries.begin(), mUndoEntries.end(), changesJoint), mUndoEntries.end());
    mRedoEntries.erase(std::remove_if(mRedoEntries.begin(), mRedoEntries.end(), changesJoint), mRedoEntries.end());
}

void FSPoseHistory::clear()
{
    mUndoEntries.clear();
    mRedoEntries.clear();
    mSavedSignature = getSignature(); // an empty history is the pose as it stands: nothing to save
}

U64 FSPoseHistory::getSignature() const
{
    // sequences are unique and never reused, so the same entries always give the same value, in any order
    U64 signature = 0;
    for (const FSPoseHistoryEntry& entry : mUndoEntries)
        signature ^= entry.sequence * 0x9E3779B97F4A7C15ULL;

    return signature;
}

void FSPoseHistory::markSaved()
{
    // a later edit must not merge into an entry which has been saved, or the pose would change but not the signature
    if (!mUndoEntries.empty())
        mUndoEntries.back().closed = true;

    mSavedSignature = getSignature();
}
