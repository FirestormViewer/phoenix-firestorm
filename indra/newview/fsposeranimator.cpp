/**
 * @file fsposeranimator.cpp
 * @brief business-layer for posing your (and other) avatar(s) and animeshes.
 *
 * $LicenseInfo:firstyear=2024&license=viewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (c) 2024 Angeldark Raymaker @ Second Life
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

#include <boost/algorithm/string.hpp>
#include <boost/scope/scope_exit.hpp>
#include "fsposeranimator.h"
#include "llcharacter.h"
#include "llagent.h"
#include "llagentcamera.h"
#include "fsposingmotion.h"
#include "glm/mat4x4.hpp"
#include "lljointdata.h"

std::map<LLUUID, LLAssetID> FSPoserAnimator::sAvatarIdToRegisteredAnimationId;

namespace
{
/// <summary>
/// Gets the joint whose frame a pin is measured in: the root of the skeleton, which only moves when the avatar does.
/// </summary>
LLJoint* getPinFrameJoint(LLVOAvatar* avatar)
{
    LLJoint* root = avatar->getJoint("mRoot");
    if (root)
        return root;

    LLJoint* pelvis = avatar->getJoint("mPelvis");
    return pelvis ? pelvis->getParent() : nullptr;
}

/// <summary>
/// Determines whether the supplied name is that of the last bone of a finger, such as mHandIndex3Left.
/// </summary>
bool isFingertipName(const std::string& jointName)
{
    return jointName.compare(0, 5, "mHand") == 0 && (jointName.find("3Left") != std::string::npos || jointName.find("3Right") != std::string::npos);
}

/// <summary>
/// Gets the world position which a pin on the supplied joint holds: the joint itself, or for a fingertip the end of its bone.
/// The end of a finger's last bone is fixed to that bone, so a finger can be bent at its other two joints to hold it.
/// </summary>
LLVector3 getPinPointWorldPosition(LLJoint* joint)
{
    if (!isFingertipName(joint->getName()))
        return joint->getWorldPosition();

    LLVector3 end = joint->getEnd();
    end.scaleVec(joint->getScale());

    return joint->getWorldPosition() + end * joint->getWorldRotation();
}

/// <summary>
/// Determines whether the supplied rotation is one a joint can be given: a number, with unit length.
/// </summary>
bool isUsableRotation(const LLQuaternion& rotation)
{
    F32 sumOfSquares = 0.f;
    for (S32 axis = 0; axis < 4; ++axis)
    {
        if (llisnan(rotation.mQ[axis]))
            return false;

        sumOfSquares += rotation.mQ[axis] * rotation.mQ[axis];
    }

    return fabs(sqrt(sumOfSquares) - 1.f) < 0.01f;
}

const LLJointData* findJointData(const std::vector<LLJointData>& joints, const std::string& name)
{
    for (const LLJointData& data : joints)
    {
        if (data.mName == name)
            return &data;

        if (const LLJointData* found = findJointData(data.mChildren, name))
            return found;
    }

    return nullptr;
}
} // namespace

bool FSPoserAnimator::isPosingAvatarJoint(LLVOAvatar* avatar, const FSPoserJoint& joint)
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    if (posingMotion->isStopped())
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return posingMotion->currentlyPosingJoint(jointPose);
}

bool FSPoserAnimator::hasJointBeenChanged(LLVOAvatar* avatar, const FSPoserJoint& joint)
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    if (posingMotion->isStopped())
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return jointPose->getJointModified();
}

void FSPoserAnimator::setPosingAvatarJoint(LLVOAvatar* avatar, const FSPoserJoint& joint, bool shouldPose)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    bool arePosing = isPosingAvatarJoint(avatar, joint);
    if ( (arePosing && shouldPose) || (!arePosing && !shouldPose) ) // could !XOR, but this is readable
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    if (posingMotion->isStopped())
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return;

    if (shouldPose)
        posingMotion->addJointToState(jointPose);
    else
        posingMotion->removeJointFromState(jointPose);
}

void FSPoserAnimator::resetJoint(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneDeflectionStyles style)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    if (posingMotion->isStopped())
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_RESET);
    noteEditedJoint(joint);

    boost::scope::scope_exit holdPins([&]() { reapplyPins(avatar, posingMotion); });

    jointPose->resetJoint(); // also releases the joint's own pin

    if (style == NONE || style == DELTAMODE)
        return;

    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint.mirrorJointName());
    if (!oppositeJointPose)
        return;

    oppositeJointPose->resetJoint();
}

void FSPoserAnimator::beginEdit(LLVOAvatar* avatar, E_PoserEditKind kind)
{
    if (mEdit.depth++ > 0)
        return; // already part of a larger edit

    mEdit.posingMotion = isAvatarSafeToUse(avatar) ? getPosingMotion(avatar) : nullptr;
    mEdit.entry        = FSPoseHistoryEntry();
    mEdit.entry.kind   = kind;
    mEdit.before.clear();
    mEdit.pinsBefore.clear();

    if (!mEdit.posingMotion)
        return;

    mEdit.before     = captureStates(mEdit.posingMotion);
    mEdit.pinsBefore = capturePins(mEdit.posingMotion);
}

void FSPoserAnimator::noteEditedJoint(const FSPoserJoint& joint)
{
    // edits of the whole pose are not described by joint
    if (mEdit.depth <= 0 || mEdit.entry.kind >= POSER_EDIT_FLIP_POSE)
        return;

    mEdit.entry.editedJoints.insert(joint.jointName());

    if (mEdit.posingMotion)
    {
        const std::set<size_t> indexes = getJointIndexes(mEdit.posingMotion, { &joint });
        mEdit.entry.editedIndexes.insert(indexes.begin(), indexes.end());
    }
}

void FSPoserAnimator::endEdit()
{
    if (mEdit.depth <= 0 || --mEdit.depth > 0)
        return;

    FSPosingMotion* posingMotion = mEdit.posingMotion;
    mEdit.posingMotion           = nullptr;
    if (!posingMotion)
        return;

    std::vector<FSJointPose>& poses = posingMotion->getJointPoses();
    if (poses.size() != mEdit.before.size())
        return;

    FSPoseHistoryEntry entry = std::move(mEdit.entry);
    for (size_t index = 0; index != poses.size(); ++index)
    {
        if (!poses[index].getState().isSamePoseAs(mEdit.before[index]))
            entry.joints[index] = { mEdit.before[index], poses[index].getState() };
    }

    if (entry.joints.empty())
        return;

    // only pins which exist both before and after: undo never creates or removes one
    for (const auto& pin : capturePins(posingMotion))
    {
        auto before = mEdit.pinsBefore.find(pin.first);
        if (before != mEdit.pinsBefore.end())
            entry.pins[pin.first] = { before->second, pin.second };
    }

    entry.gesture = mGesture;
    posingMotion->getHistory().record(std::move(entry));
}

std::vector<FSJointPose::FSJointState> FSPoserAnimator::captureStates(FSPosingMotion* posingMotion)
{
    std::vector<FSJointPose::FSJointState> states;
    states.reserve(posingMotion->getJointPoses().size());
    for (const FSJointPose& pose : posingMotion->getJointPoses())
        states.push_back(pose.getState());

    return states;
}

std::map<size_t, LLVector3> FSPoserAnimator::capturePins(FSPosingMotion* posingMotion)
{
    std::map<size_t, LLVector3> pins;
    std::vector<FSJointPose>&   poses = posingMotion->getJointPoses();
    for (size_t index = 0; index != poses.size(); ++index)
    {
        if (poses[index].getPinned())
            pins[index] = poses[index].getPinPosition();
    }

    return pins;
}

std::set<size_t> FSPoserAnimator::getJointIndexes(FSPosingMotion* posingMotion, const std::vector<const FSPoserJoint*>& joints) const
{
    std::set<size_t>          indexes;
    std::vector<FSJointPose>& poses = posingMotion->getJointPoses();
    for (const FSPoserJoint* joint : joints)
    {
        if (!joint)
            continue;

        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
        if (jointPose)
            indexes.insert(static_cast<size_t>(jointPose - poses.data()));
    }

    return indexes;
}

const FSPoseHistoryEntry* FSPoserAnimator::getNextHistoryEntry(LLVOAvatar* avatar, const std::vector<const FSPoserJoint*>& joints,
                                                               bool redo) const
{
    if (!isAvatarSafeToUse(avatar))
        return nullptr;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion || posingMotion->isStopped())
        return nullptr;

    const std::set<size_t> indexes = getJointIndexes(posingMotion, joints);

    return redo ? posingMotion->getHistory().nextRedo(indexes) : posingMotion->getHistory().nextUndo(indexes);
}

void FSPoserAnimator::undoOrRedo(LLVOAvatar* avatar, const std::vector<const FSPoserJoint*>& joints, bool redo)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion || posingMotion->isStopped())
        return;

    const std::set<size_t> indexes = getJointIndexes(posingMotion, joints);
    FSPoseHistory&         history = posingMotion->getHistory();
    FSPoseHistoryEntry*    entry   = redo ? history.redo(indexes) : history.undo(indexes);
    if (!entry)
        return;

    std::vector<FSJointPose>&                    poses   = posingMotion->getJointPoses();
    const std::vector<FSJointPose::FSJointState> current = captureStates(posingMotion);

    for (const auto& change : entry->joints)
    {
        if (change.first < poses.size())
            poses[change.first].restoreState(redo ? change.second.after : change.second.before);
    }

    const std::vector<FSJointPose::FSJointState> restored = captureStates(posingMotion);

    // A pinned limb which this entry changed takes its pin with it, otherwise the pin would immediately reverse the change
    for (const FSPoserJoint& poserJoint : PoserJoints)
    {
        if (!jointIsPinnable(poserJoint))
            continue;

        FSJointPose* pinnedPose = posingMotion->getJointPoseByJointName(poserJoint.jointName());
        if (!pinnedPose || !pinnedPose->getPinned())
            continue;

        bool limbChanged = false;
        for (const auto& change : entry->joints)
        {
            if (change.first < poses.size())
                limbChanged = limbChanged || pinnedLimbContains(avatar, poserJoint.jointName(), poses[change.first].jointName());
        }

        if (!limbChanged)
            continue;

        auto recorded = entry->pins.find(static_cast<size_t>(pinnedPose - poses.data()));
        if (recorded != entry->pins.end())
            pinnedPose->movePin(redo ? recorded->second.after : recorded->second.before);
        else
            movePinToJoint(avatar, posingMotion, poserJoint);
    }

    // hold the remaining pins, and make what that changes part of this entry, so it is reversed with it
    reapplyPins(avatar, posingMotion);

    for (size_t index = 0; index != poses.size(); ++index)
    {
        const FSJointPose::FSJointState& solved = poses[index].getState();
        if (solved.isSamePoseAs(restored[index]))
            continue;

        auto change = entry->joints.find(index);
        if (change == entry->joints.end())
            entry->joints[index] = redo ? FSPoseHistoryEntry::JointChange{ current[index], solved }
                                        : FSPoseHistoryEntry::JointChange{ solved, current[index] };
        else if (redo)
            change->second.after = solved;
        else
            change->second.before = solved;
    }
}

void FSPoserAnimator::clearHistory(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (posingMotion)
        posingMotion->getHistory().clear();
}

void FSPoserAnimator::markPoseSaved(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (posingMotion)
        posingMotion->getHistory().markSaved();
}

size_t FSPoserAnimator::getUnsavedEditCount(LLVOAvatar* avatar) const
{
    if (!isAvatarSafeToUse(avatar))
        return 0;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion || posingMotion->isStopped())
        return 0;

    const FSPoseHistory& history = posingMotion->getHistory();
    return history.hasUnsavedEdits() ? history.getEditCount() : 0;
}

LLVector3 FSPoserAnimator::getJointPosition(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    LLVector3 pos;
    if (!isAvatarSafeToUse(avatar))
        return pos;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return pos;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return pos;

    return jointPose->getPublicPosition();
}

void FSPoserAnimator::setJointPosition(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& positionDelta,
                                       E_PoserReferenceFrame frame, E_BoneDeflectionStyles style)
{
    if (!isAvatarSafeToUse(avatar))
        return;
    if (!joint)
        return;

    std::string jn = joint->jointName();
    if (jn.empty())
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(jn);
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_MOVE);
    noteEditedJoint(*joint);

    boost::scope::scope_exit holdPins([&]() { reapplyPins(avatar, posingMotion); });

    LLVector3 jointPosition = jointPose->getPublicPosition();

    switch (style)
    {
        case MIRROR:
        case MIRROR_DELTA:
        case SYMPATHETIC_DELTA:
        case SYMPATHETIC:
            jointPose->setPublicPosition(jointPosition + positionDelta);
            break;

        case DELTAMODE:
        case NONE:
        default:
            jointPose->setPublicPosition(jointPosition + positionDelta);
            return;
    }

    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint->mirrorJointName());
    if (!oppositeJointPose)
        return;

    LLVector3 oppositeJointPosition = oppositeJointPose->getPublicPosition();

    switch (style)
    {
        case MIRROR:
        case MIRROR_DELTA:
            oppositeJointPose->setPublicPosition(oppositeJointPosition - positionDelta);
            break;

        case SYMPATHETIC_DELTA:
        case SYMPATHETIC:
            oppositeJointPose->setPublicPosition(oppositeJointPosition + positionDelta);
            break;

        default:
            break;
    }
}

bool FSPoserAnimator::getRotationIsMirrored(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return jointPose->getRotationMirrorState();
}

void FSPoserAnimator::setRotationIsMirrored(LLVOAvatar* avatar, const FSPoserJoint& joint, bool newState)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return;

    jointPose->setRotationMirrorState(newState);
}

bool FSPoserAnimator::getRotationIsWorldLocked(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return jointPose->getWorldRotationLockState();
}

void FSPoserAnimator::setRotationIsWorldLocked(LLVOAvatar* avatar, const FSPoserJoint& joint, bool newState)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return;

    jointPose->setWorldRotationLockState(newState);
}

bool FSPoserAnimator::exportRotationWillLockJoint(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    constexpr F32 ROTATION_KEYFRAME_THRESHOLD = 0.01f; // this is a guestimate: see BVH loader

    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    if (!jointPose->userHasSetBaseRotationToZero())
        return false;

    F32          rot_threshold = ROTATION_KEYFRAME_THRESHOLD / llmax((F32)getChildJointDepth(&joint, 0) * 0.33f, 1.f);
    LLQuaternion rotToExport = jointPose->getPublicRotation();

    F32 x_delta  = dist_vec(LLVector3::x_axis * LLQuaternion::DEFAULT, LLVector3::x_axis * rotToExport); // when exporting multiple frames this will need to compare frames.
    F32 y_delta  = dist_vec(LLVector3::y_axis * LLQuaternion::DEFAULT, LLVector3::y_axis * rotToExport);
    F32 rot_test = x_delta + y_delta;

    return rot_test > rot_threshold;
}

bool FSPoserAnimator::userSetBaseRotationToZero(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return jointPose->userHasSetBaseRotationToZero();
}

bool FSPoserAnimator::allBaseRotationsAreZero(LLVOAvatar* avatar) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    bool allStartingRotationsAreZero = posingMotion->allStartingRotationsAreZero();
    if (allStartingRotationsAreZero)
        return true;

    return false;
}

void FSPoserAnimator::setAllAvatarStartingRotationsToZero(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    posingMotion->setAllRotationsToZeroAndClearUndo();
    mPosingState.purgeMotionStates(avatar);

    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        auto boneType     = PoserJoints[index].boneType();
        bool setBvhToLock = boneType == BODY || boneType == WHOLEAVATAR;
        if (setBvhToLock)
            continue; // setAllRotationsToZeroAndClearUndo specified this is the default behaviour

        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(PoserJoints[index].jointName());
        if (!jointPose)
            continue;

        posingMotion->setJointBvhLock(jointPose, false);
    }
}

void FSPoserAnimator::recaptureJoint(LLVOAvatar* avatar, const FSPoserJoint& joint)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_RECAPTURE);
    noteEditedJoint(joint);

    jointPose->recaptureJoint();
    setPosingAvatarJoint(avatar, joint, true);
}

void FSPoserAnimator::updateJointRotationFromManip(LLVOAvatar* avatar, const FSPoserJoint* joint, bool resetBaseRotationToZero,
                                           E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, const LLQuaternion& rotation)
{
    if (!joint || !isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_ROTATE);
    noteEditedJoint(*joint);

    boost::scope::scope_exit holdPins([&]() { reapplyPins(avatar, posingMotion); });

    LLQuaternion framedRotation = changeToRotationFrame(avatar, rotation, frame, jointPose);
    jointPose->setPublicRotation(resetBaseRotationToZero, true, framedRotation * jointPose->getPublicRotation());

    deRotateWorldLockedDescendants(joint, posingMotion, framedRotation);

    if (style == NONE || style == DELTAMODE)
        return;

    auto         oppositePoserJoint = getPoserJointByName(joint->mirrorJointName());
    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint->mirrorJointName());
    if (!oppositeJointPose)
        return;

    LLQuaternion mirroredRotation = LLQuaternion(-framedRotation.mQ[VX], framedRotation.mQ[VY], -framedRotation.mQ[VZ], framedRotation.mQ[VW]);
    switch (style)
    {
        case SYMPATHETIC:
        case SYMPATHETIC_DELTA:
            oppositeJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                                 framedRotation * oppositeJointPose->getPublicRotation());
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, framedRotation);
            break;

        case MIRROR:
        case MIRROR_DELTA:
            oppositeJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                                 mirroredRotation * oppositeJointPose->getPublicRotation());
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, mirroredRotation);
            break;

        default:
            break;
    }
}

void FSPoserAnimator::updateJointPositionFromManip(LLVOAvatar* avatar, const FSPoserJoint* joint, bool resetBaseRotationToZero,
                                                   E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, const LLVector3& offset)
{
    if (!joint || !isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    LLJoint* movedJoint = avatar->getJoint(joint->jointName());
    if (!movedJoint)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_MOVE);
    noteEditedJoint(*joint);

    if (!mJointDrag.posingMotion)
        saveDragStartPose(posingMotion, movedJoint, resetBaseRotationToZero);

    // the saved pose belongs to one joint of one avatar
    if (mJointDrag.posingMotion != posingMotion || mJointDrag.jointName != movedJoint->getName())
        return;

    showDragStartPose();
    moveJointFromDragStart(avatar, posingMotion, movedJoint, resetBaseRotationToZero, style, frame, offset);
    restoreDisplayedPose();

    // dragging a pinned joint takes its pin with it; whatever else is pinned stays put
    movePinToJoint(avatar, posingMotion, *joint);
    reapplyPins(avatar, posingMotion);
}

void FSPoserAnimator::saveDragStartPose(FSPosingMotion* posingMotion, LLJoint* movedJoint, bool resetBaseRotationToZero)
{
    if (!posingMotion || !movedJoint)
        return;

    mJointDrag              = FSJointDrag();
    mJointDrag.posingMotion = posingMotion;
    mJointDrag.jointName    = movedJoint->getName();

    // Zeroing a base rotation changes the pose, so it must happen before the pose is saved
    if (resetBaseRotationToZero && !jointShouldMoveByItself(movedJoint))
    {
        LLJoint* joint = movedJoint;
        for (S32 generation = 0; joint && generation < 3; ++generation, joint = joint->getParent())
        {
            FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->getName());
            if (!jointPose)
                continue;

            jointPose->setPublicRotation(true, true, jointPose->getPublicRotation());
        }
    }

    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(PoserJoints[index].jointName());
        if (!jointPose || !jointPose->getJointState()->getJoint())
            continue;

        FSDragJoint dragJoint;
        dragJoint.pose                = jointPose;
        dragJoint.startPublicRotation = jointPose->getPublicRotation();
        dragJoint.startRotation       = jointPose->getTargetRotation();
        dragJoint.startPosition       = jointPose->getTargetPosition();
        mJointDrag.joints.push_back(dragJoint);
    }
}

void FSPoserAnimator::showDragStartPose()
{
    for (FSDragJoint& dragJoint : mJointDrag.joints)
    {
        LLJoint* joint = dragJoint.pose->getJointState()->getJoint();
        if (!joint)
            continue;

        dragJoint.displayedRotation = joint->getRotation();
        dragJoint.displayedPosition = joint->getPosition();
        joint->setRotation(dragJoint.startRotation);
        joint->setPosition(dragJoint.startPosition);
    }
}

void FSPoserAnimator::restoreDisplayedPose()
{
    for (const FSDragJoint& dragJoint : mJointDrag.joints)
    {
        LLJoint* joint = dragJoint.pose->getJointState()->getJoint();
        if (!joint)
            continue;

        joint->setRotation(dragJoint.displayedRotation);
        joint->setPosition(dragJoint.displayedPosition);
    }
}

void FSPoserAnimator::restoreDragStartRotation(FSJointPose* jointPose)
{
    if (!jointPose)
        return;

    for (const FSDragJoint& dragJoint : mJointDrag.joints)
    {
        if (dragJoint.pose != jointPose)
            continue;

        jointPose->setPublicRotation(false, false, dragJoint.startPublicRotation);
        return;
    }
}

void FSPoserAnimator::restoreDragStartRotationOfLockedDescendants(const FSPoserJoint& joint, FSPosingMotion* posingMotion)
{
    if (!posingMotion)
        return;

    for (const auto& childName : joint.bvhChildren())
    {
        auto childJoint = getPoserJointByName(childName);
        if (!childJoint)
            continue;

        FSJointPose* childPose = posingMotion->getJointPoseByJointName(childJoint->jointName());
        if (!childPose)
            continue;

        if (childPose->getWorldRotationLockState())
            restoreDragStartRotation(childPose);
        else
            restoreDragStartRotationOfLockedDescendants(*childJoint, posingMotion);
    }
}

void FSPoserAnimator::moveJointFromDragStart(LLVOAvatar* avatar, FSPosingMotion* posingMotion, LLJoint* movedJoint,
                                             bool resetBaseRotationToZero, E_BoneDeflectionStyles style, E_PoserReferenceFrame frame,
                                             const LLVector3& offset)
{
    if (!posingMotion || !movedJoint)
        return;

    LLJoint* parentJoint = movedJoint->getParent();
    if (!parentJoint)
        return;

    if (jointShouldMoveByItself(movedJoint))
    {
        auto movedPoserJoint = getPoserJointByName(movedJoint->getName());
        // the manipulator supplies a world-space movement, whereas joint positions are relative to the parent joint
        LLVector3 localPositionDelta = (offset - mJointDrag.appliedOffset) * ~parentJoint->getWorldRotation();
        setJointPosition(avatar, movedPoserJoint, localPositionDelta, frame, style);
        mJointDrag.appliedOffset = offset;

        return;
    }

    LLJoint* grandParentJoint = parentJoint->getParent();
    if (!grandParentJoint)
        return;

    LLVector3    oldMovedJointPosition = movedJoint->getWorldPosition();
    LLVector3    parentPosition        = parentJoint->getWorldPosition();
    LLVector3    grandParentPosition   = grandParentJoint->getWorldPosition();
    LLVector3    newMovedJointPosition = oldMovedJointPosition + offset;
    LLQuaternion grandParentWorldRot   = grandParentJoint->getWorldRotation();
    LLQuaternion parentWorldRot        = parentJoint->getWorldRotation();

    FSJointPose* grandParentJointPose = posingMotion->getJointPoseByJointName(grandParentJoint->getName());
    FSJointPose* parentJointPose      = posingMotion->getJointPoseByJointName(parentJoint->getName());
    FSJointPose* movedJointPose       = posingMotion->getJointPoseByJointName(movedJoint->getName());
    if (!grandParentJointPose || !parentJointPose || !movedJointPose)
        return;

    LLQuaternion grandParentFrameRotChange, grandParentLengthRotChange, parentLengthRotChange;
    if (parentJointIsHinge(parentJoint))
    {
        // a movement out of reach goes as far as the limb can
        const LLVector3 reachableOffset =
            getReachablePosition(grandParentPosition, parentPosition, oldMovedJointPosition, newMovedJointPosition) -
            oldMovedJointPosition;

        grandParentFrameRotChange = getRotationToAim(grandParentPosition, oldMovedJointPosition, reachableOffset);

        getPlanarRotationAtAandB(grandParentPosition, parentPosition, oldMovedJointPosition, reachableOffset, grandParentLengthRotChange,
                                 parentLengthRotChange);
    }
    else if (jointMovesWithGrandParent(movedJoint))
    {
        // The grandparent swings the parent in the direction of the movement, carrying the moved joint with it.
        // The parent counters that rotation, so the moved joint and its descendants keep their orientation.
        grandParentLengthRotChange = getRotationToAim(grandParentPosition, parentPosition, offset);
        parentLengthRotChange      = ~grandParentLengthRotChange;
    }
    else
    {
        // Only the parent rotates, swinging the moved joint around it toward the new position.
        parentLengthRotChange = getRotationToAim(parentPosition, oldMovedJointPosition, offset);
    }

    // convert rotations to local frame
    grandParentFrameRotChange = grandParentWorldRot * grandParentFrameRotChange * ~grandParentWorldRot;
    grandParentLengthRotChange = grandParentWorldRot * grandParentLengthRotChange * ~grandParentWorldRot;
    parentLengthRotChange      = parentWorldRot * parentLengthRotChange * ~parentWorldRot;

    auto parentPoserJoint      = getPoserJointByName(parentJoint->getName());
    auto grandParentPoserJoint = getPoserJointByName(grandParentJoint->getName());
    if (!parentPoserJoint || !grandParentPoserJoint)
        return;

    // The movement can be made. The changes are relative to the start of the drag, so return there before applying them.
    restoreDragStartRotation(movedJointPose);
    restoreDragStartRotation(parentJointPose);
    restoreDragStartRotation(grandParentJointPose);
    restoreDragStartRotationOfLockedDescendants(*parentPoserJoint, posingMotion);
    restoreDragStartRotationOfLockedDescendants(*grandParentPoserJoint, posingMotion);

    movedJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                      movedJointPose->getPublicRotation()); // applies the base-rotation choice
    parentJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                       parentLengthRotChange * parentJointPose->getPublicRotation());
    // Each change is pre-multiplied, so the last one applied here is the first to act on the joint.
    // The length change must act first, as its axis is the normal of the triangle before the frame rotates.
    grandParentJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                            grandParentFrameRotChange * grandParentJointPose->getPublicRotation());
    grandParentJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                            grandParentLengthRotChange * grandParentJointPose->getPublicRotation());

    // World-locked joints below the parent inherit both its rotation and the grandparent's, so are compensated for each.
    // The parent must be compensated first: each compensation is pre-multiplied onto the locked joint.
    deRotateWorldLockedDescendants(parentPoserJoint, posingMotion, parentLengthRotChange);

    // The grandparent's whole change, composed in the order applied above. This is identity if only the parent rotates.
    deRotateWorldLockedDescendants(grandParentPoserJoint, posingMotion, grandParentLengthRotChange * grandParentFrameRotChange);
}

void FSPoserAnimator::getPlanarRotationAtAandB(const LLVector3& posA, const LLVector3& posB, const LLVector3& posC, const LLVector3& changeAtC,
                                               LLQuaternion& changeAtA, LLQuaternion& changeAtB)
{
    LLVector3 vectorAC = posC - posA;
    LLVector3 vectorAB = posB - posA;
    F32       lengthAC = vectorAC.length();
    F32       lengthAB = vectorAB.length();
    F32       lengthBC = (posC - posB).length();

    F32       lengthACbeforeRot = vectorAC.length();
    F32       lengthACafterRot = (posC + changeAtC - posA).length();
    LLVector3 rotationAxis = vectorAB % vectorAC;

    rotationAxis.normalize();

    // Distance from posA, along AC, to where B is perpendicular to AC (right angle triangle), before and after moving C; intersecting spheres
    F32 dist1 = (lengthAB * lengthAB - lengthBC * lengthBC + lengthACbeforeRot * lengthACbeforeRot) / (2.f * lengthACbeforeRot);
    F32 dist2 = (lengthAB * lengthAB - lengthBC * lengthBC + lengthACafterRot * lengthACafterRot) / (2.f * lengthACafterRot);

    // the interior angles of the triangle at A and at C, before and after moving C
    // clamped as rounding can take the cosine of a straight limb just beyond 1
    F32 angleAtAbefore = acos(llclamp(dist1 / lengthAB, -1.f, 1.f));
    F32 angleAtAafter  = acos(llclamp(dist2 / lengthAB, -1.f, 1.f));
    F32 angleAtCbefore = acos(llclamp((lengthACbeforeRot - dist1) / lengthBC, -1.f, 1.f));
    F32 angleAtCafter  = acos(llclamp((lengthACafterRot - dist2) / lengthBC, -1.f, 1.f));

    changeAtA = LLQuaternion(angleAtAbefore - angleAtAafter, rotationAxis);

    // B inherits the rotation at A, so it must change by the whole bend at B: the sum of the angles at A and C
    changeAtB = LLQuaternion((angleAtCafter + angleAtAafter) - (angleAtCbefore + angleAtAbefore), rotationAxis);
}

LLQuaternion FSPoserAnimator::getRotationToAim(const LLVector3& pivot, const LLVector3& posC, const LLVector3& changeAtC)
{
    LLVector3 vectorAC    = posC - pivot;
    LLVector3 vectorAnewC = vectorAC + changeAtC;

    // atan2 keeps its precision for the very small angles of a drag, where acos of the dot-product does not
    F32       angle        = atan2((vectorAC % vectorAnewC).length(), vectorAC * vectorAnewC);
    LLVector3 rotationAxis = vectorAC % changeAtC;
    rotationAxis.normalize();

    return LLQuaternion(angle, rotationAxis);
}

bool FSPoserAnimator::parentJointIsHinge(LLJoint* parentJoint)
{
    if (!parentJoint)
        return false;

    std::string jointName = parentJoint->getName();
    if (jointName.find("Elbow") != std::string::npos)
        return true;
    if (jointName.find("Knee") != std::string::npos)
        return true;
    if (jointName.find("Hand") != std::string::npos && jointName.find("2") != std::string::npos) // eg: mHandIndex2Right, the second 'knuckle'
        return true;

    return false;
}

bool FSPoserAnimator::jointMovesWithGrandParent(const LLJoint* joint)
{
    if (!joint)
        return false;

    std::string jointName = joint->getName();
    return jointName == "mHead" || jointName == "mShoulderLeft" || jointName == "mShoulderRight";
}

bool FSPoserAnimator::jointShouldMoveByItself(const LLJoint* joint)
{
    if (!joint)
        return false;

    std::string jointName = joint->getName();
    if (jointName.find("mHead") != std::string::npos)
        return false;
    if (jointName.find("mShoulder") != std::string::npos)
        return false;
    if (jointName.find("mElbow") != std::string::npos)
        return false;
    if (jointName.find("Hand") != std::string::npos)
        return false;
    if (jointName.find("Wrist") != std::string::npos)
        return false;
    if (jointName.find("Ankle") != std::string::npos)
        return false;
    if (jointName.find("Foot") != std::string::npos)
        return false;
    if (jointName.find("Toe") != std::string::npos)
        return false;
    if (jointName.find("HindLimb4") != std::string::npos)
        return false;

    return true;
}

LLVector3 FSPoserAnimator::getReachablePosition(const LLVector3& posA, const LLVector3& posB, const LLVector3& posC,
                                                const LLVector3& posNewC)
{
    // Both are fractions of the length of the straightened limb
    constexpr F32 TRIANGLE_MARGIN = 0.004f; // how far to stay from fully extended, or fully folded
    constexpr F32 MINIMUM_REACH   = 0.08f;  // how close C may come to A

    F32 lengthAB = (posB - posA).length();
    F32 lengthBC = (posC - posB).length();
    F32 reach    = lengthAB + lengthBC;
    F32 startAC  = (posC - posA).length();

    // if the limbs become fully extended then moving back is non-trivial because the 3 joints are not a triangle
    F32 maximumAC = llmax(reach * (1.f - TRIANGLE_MARGIN), startAC);
    F32 minimumAC = llmin(llmax(fabs(lengthAB - lengthBC) + reach * TRIANGLE_MARGIN, reach * MINIMUM_REACH), startAC);

    LLVector3 direction = posNewC - posA;
    F32       wantedAC  = direction.length();
    F32       limitedAC = llclamp(wantedAC, minimumAC, maximumAC);
    if (limitedAC == wantedAC)
        return posNewC;

    // C wanted exactly on A has no direction, so keep the one it started with
    if (direction.normalize() == 0.f)
    {
        direction = posC - posA;
        direction.normalize();
    }

    return posA + direction * limitedAC;
}

LLQuaternion FSPoserAnimator::getManipGimbalRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, E_PoserReferenceFrame frame)
{
    LLQuaternion globalRot(0.f, 0.f, 0.f, 1.f);
    if (frame == POSER_FRAME_WORLD)
        return globalRot;

    if (!joint)
        return globalRot;

    if (!isAvatarSafeToUse(avatar))
        return globalRot;

    if (frame == POSER_FRAME_AVATAR)
    {
        LLJoint* pelvis = avatar->getJoint("mPelvis");
        if (pelvis)
            return pelvis->getWorldRotation();

        return globalRot;
    }

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return globalRot;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return globalRot;

    LLJoint* llJoint = jointPose->getJointState()->getJoint();
    if (!llJoint)
        return globalRot;

    if (frame == POSER_FRAME_BONE)
        return llJoint->getWorldRotation();

    return getQuaternionFromWorldVector(llJoint->getWorldPosition() - gAgentCamera.getCameraPositionAgent());
}

LLQuaternion FSPoserAnimator::getQuaternionFromWorldVector(const LLVector3& worldVector)
{
    LLVector3 skyward(0.f, 0.f, 1.f);
    LLVector3 left(1.f, 0.f, 0.f);
    LLVector3 up, normVector(worldVector);
    normVector.normalize();
    left.setVec(skyward % normVector);
    left.normalize(); // each axis of a rotation must be unit length, which this is not when looking up or down
    up.setVec(normVector % left);

    return LLQuaternion(normVector, left, up);
}

LLVector3 FSPoserAnimator::getJointExportRotation(LLVOAvatar* avatar, const FSPoserJoint& joint, bool lockWholeAvatar) const
{
    auto rotation = getJointRotation(avatar, joint, SWAP_NOTHING, NEGATE_NOTHING);
    if (exportRotationWillLockJoint(avatar, joint))
        return rotation;

    LLVector3 vec3;
    if (!isAvatarSafeToUse(avatar))
        return vec3;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return vec3;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return vec3;

    if (!jointPose->userHasSetBaseRotationToZero())
        return vec3;

    if (lockWholeAvatar && joint.boneType() == WHOLEAVATAR)
        return LLVector3(DEG_TO_RAD * 0.295f, 0.f, 0.f);

    F32 minimumRotation = DEG_TO_RAD * 0.65f / llmax((F32)getChildJointDepth(&joint, 0) * 0.33f, 1.f);

    return LLVector3(minimumRotation, 0.f, 0.f);
}

bool FSPoserAnimator::exportWillAnimateCollisionVolume(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    // these match the 'motion' thresholds llbvhloader.cpp applies between the reference frame and the pose
    constexpr F32 POSITION_THRESHOLD_INCHES = 0.001f;
    constexpr F32 ROTATION_THRESHOLD        = 0.001f;
    constexpr F32 METERS_TO_INCHES          = 39.37008f;

    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    if (jointPose->getPublicPosition().length() * METERS_TO_INCHES > POSITION_THRESHOLD_INCHES)
        return true;

    // the default rotation applies to both frames, so only the poser's rotation can make them differ
    LLQuaternion rotation = jointPose->getPublicRotation();

    F32 x_delta = dist_vec(LLVector3::x_axis, LLVector3::x_axis * rotation);
    F32 y_delta = dist_vec(LLVector3::y_axis, LLVector3::y_axis * rotation);

    return x_delta + y_delta > ROTATION_THRESHOLD;
}

bool FSPoserAnimator::tryGetCollisionVolumeExportVectors(LLVOAvatar* avatar, const FSPoserJoint& joint,
                                                         const std::vector<LLJointData>& skeleton, bool includeUserChanges,
                                                         LLVector3* position, LLVector3* rotation) const
{
    if (!position || !rotation)
        return false;

    LLJoint* avatarJoint = getJoint(avatar, &joint);
    if (!avatarJoint)
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    const LLJointData* jointData = findJointData(skeleton, joint.jointName());
    if (!jointData)
        return false;

    LLVector3 exportPosition = avatarJoint->getDefaultPosition();

    // the joint does not record its default rotation, so build it from the skeleton as LLAvatarAppearance::setupBone() does
    const LLVector3& defaultAngles  = jointData->mRotation;
    LLQuaternion     exportRotation = mayaQ(defaultAngles.mV[VX], defaultAngles.mV[VY], defaultAngles.mV[VZ], LLQuaternion::XYZ);

    if (includeUserChanges)
    {
        exportPosition += jointPose->getPublicPosition();
        exportRotation = jointPose->getPublicRotation() * exportRotation;
    }

    *position = exportPosition;
    *rotation = translateRotationFromQuaternion(jointPose, SWAP_NOTHING, NEGATE_NOTHING, exportRotation);

    return true;
}

LLVector3 FSPoserAnimator::getJointRotation(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneAxisTranslation translation, S32 negation) const
{
    LLVector3 vec3;
    if (!isAvatarSafeToUse(avatar))
        return vec3;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return vec3;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return vec3;

    return translateRotationFromQuaternion(jointPose, translation, negation, jointPose->getPublicRotation());
}

void FSPoserAnimator::setJointRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& absRotation,
                                       const LLVector3& deltaRotation, E_BoneDeflectionStyles style, E_PoserReferenceFrame frame,
                                       E_BoneAxisTranslation translation, S32 negation, bool resetBaseRotationToZero,
                                       E_RotationStyle rotationStyle)
{
    if (!isAvatarSafeToUse(avatar))
        return;
    if (!joint)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_ROTATE);
    noteEditedJoint(*joint);

    boost::scope::scope_exit holdPins([&]() { reapplyPins(avatar, posingMotion); });

    bool translationRequiresDelta = frame != POSER_FRAME_BONE;

    LLQuaternion absRot   = translateRotationToQuaternion(avatar, jointPose, frame, translation, negation, absRotation);
    LLQuaternion deltaRot = translateRotationToQuaternion(avatar, jointPose, frame, translation, negation, deltaRotation);
    switch (style)
    {
        case SYMPATHETIC:
        case MIRROR:
            if (rotationStyle == DELTAIC_ROT || translationRequiresDelta)
                jointPose->setPublicRotation(resetBaseRotationToZero, true, deltaRot * jointPose->getPublicRotation());
            else
                jointPose->setPublicRotation(resetBaseRotationToZero, true, absRot);

            break;

        case SYMPATHETIC_DELTA:
        case MIRROR_DELTA:
            jointPose->setPublicRotation(resetBaseRotationToZero, true, deltaRot * jointPose->getPublicRotation());
            break;

        case DELTAMODE:
            jointPose->setPublicRotation(resetBaseRotationToZero,true,  deltaRot * jointPose->getPublicRotation());
            deRotateWorldLockedDescendants(joint, posingMotion, deltaRot);
            return;

        case NONE:
        default:
            if (rotationStyle == DELTAIC_ROT || translationRequiresDelta)
                jointPose->setPublicRotation(resetBaseRotationToZero, true, deltaRot * jointPose->getPublicRotation());
            else
                jointPose->setPublicRotation(resetBaseRotationToZero, true, absRot);

            deRotateWorldLockedDescendants(joint, posingMotion, deltaRot);
            return;
    }

    deRotateWorldLockedDescendants(joint, posingMotion, deltaRot);

    auto         oppositePoserJoint = getPoserJointByName(joint->mirrorJointName());
    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint->mirrorJointName());
    if (!oppositeJointPose)
        return;

    LLQuaternion mirroredRotation = LLQuaternion(-deltaRot.mQ[VX], deltaRot.mQ[VY], -deltaRot.mQ[VZ], deltaRot.mQ[VW]);
    switch (style)
    {
        case SYMPATHETIC:
            oppositeJointPose->cloneRotationFrom(jointPose);
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, deltaRot);
            break;

        case SYMPATHETIC_DELTA:
            oppositeJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                                 deltaRot * oppositeJointPose->getPublicRotation());
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, deltaRot);
            break;

        case MIRROR:
            oppositeJointPose->mirrorRotationFrom(jointPose);
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, mirroredRotation);
            break;

        case MIRROR_DELTA:
            oppositeJointPose->setPublicRotation(resetBaseRotationToZero, true,
                                                 mirroredRotation * oppositeJointPose->getPublicRotation());
            if (oppositePoserJoint)
                deRotateWorldLockedDescendants(oppositePoserJoint, posingMotion, mirroredRotation);
            break;

        default:
            break;
    }
}

void FSPoserAnimator::reflectJoint(LLVOAvatar* avatar, const FSPoserJoint* joint)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    if (!joint)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_FLIP);
    noteEditedJoint(*joint);

    jointPose->reflectRotation();
    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint->mirrorJointName());

    if (oppositeJointPose)
    {
        oppositeJointPose->reflectRotation();
        jointPose->swapRotationWith(oppositeJointPose);
    }
}

void FSPoserAnimator::symmetrizeLeftToRightOrRightToLeft(LLVOAvatar* avatar, bool rightToLeft)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_SYMMETRIZE);

    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        if (!PoserJoints[index].dontFlipOnMirror())
            continue;

        bool currentlyPosing = isPosingAvatarJoint(avatar, PoserJoints[index]);
        if (!currentlyPosing)
            continue;

        auto oppositeJoint = getPoserJointByName(PoserJoints[index].mirrorJointName());
        if (!oppositeJoint)
            continue;

        bool currentlyPosingOppositeJoint = isPosingAvatarJoint(avatar, *oppositeJoint);
        if (!currentlyPosingOppositeJoint)
            continue;

        FSJointPose* rightJointPose = posingMotion->getJointPoseByJointName(PoserJoints[index].jointName());
        FSJointPose* leftJointPose = posingMotion->getJointPoseByJointName(oppositeJoint->jointName());

        if (!leftJointPose || !rightJointPose)
            return;

        if (rightToLeft)
            leftJointPose->mirrorRotationFrom(rightJointPose);
        else
            rightJointPose->mirrorRotationFrom(leftJointPose);
    }
}

void FSPoserAnimator::flipEntirePose(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_FLIP_POSE);

    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        if (PoserJoints[index].dontFlipOnMirror()) // we only flip one side.
            continue;

        bool currentlyPosing = isPosingAvatarJoint(avatar, PoserJoints[index]);
        if (!currentlyPosing)
            continue;

        auto oppositeJoint = getPoserJointByName(PoserJoints[index].mirrorJointName());
        if (oppositeJoint)
        {
            bool currentlyPosingOppositeJoint = isPosingAvatarJoint(avatar, *oppositeJoint);
            if (!currentlyPosingOppositeJoint)
                continue;
        }

        reflectJoint(avatar, &PoserJoints[index]);
    }
}

// from the UI to the bone. Bone rotations we store are relative to the skeleton (or to T-Pose, if you want to visualize).
LLQuaternion FSPoserAnimator::translateRotationToQuaternion(LLVOAvatar* avatar, FSJointPose* joint, E_PoserReferenceFrame frame,
                                                            E_BoneAxisTranslation translation, S32 negation, LLVector3 rotation)
{
    if (negation & NEGATE_ALL)
    {
        rotation.mV[VX] *= -1;
        rotation.mV[VY] *= -1;
        rotation.mV[VZ] *= -1;
    }
    else
    {
        if (negation & NEGATE_YAW)
            rotation.mV[VX] *= -1;
        if (negation & NEGATE_PITCH)
            rotation.mV[VY] *= -1;
        if (negation & NEGATE_ROLL)
            rotation.mV[VZ] *= -1;
    }

    LLMatrix3 rot_mat;
    switch (translation)
    {
        case SWAP_YAW_AND_ROLL:
            rot_mat = LLMatrix3(rotation.mV[VZ], rotation.mV[VY], rotation.mV[VX]);
            break;

        case SWAP_YAW_AND_PITCH:
            rot_mat = LLMatrix3(rotation.mV[VY], rotation.mV[VX], rotation.mV[VZ]);
            break;

        case SWAP_ROLL_AND_PITCH:
            rot_mat = LLMatrix3(rotation.mV[VX], rotation.mV[VZ], rotation.mV[VY]);
            break;

        case SWAP_X2Y_Y2Z_Z2X:
            rot_mat = LLMatrix3(rotation.mV[VZ], rotation.mV[VX], rotation.mV[VY]);
            break;

        case SWAP_X2Z_Y2X_Z2Y:
            rot_mat = LLMatrix3(rotation.mV[VY], rotation.mV[VZ], rotation.mV[VX]);
            break;

        case SWAP_NOTHING:
        default:
            rot_mat = LLMatrix3(rotation.mV[VX], rotation.mV[VY], rotation.mV[VZ]);
            break;
    }

    LLQuaternion rot_quat;
    rot_quat = LLQuaternion(rot_mat) * rot_quat;
    rot_quat.normalize();

    rot_quat = changeToRotationFrame(avatar, rot_quat, frame, joint);

    return rot_quat;
}

LLJoint* FSPoserAnimator::getJoint(LLVOAvatar* avatar, const FSPoserJoint* joint) const
{
    if (!isAvatarSafeToUse(avatar))
        return nullptr;
    if (!joint)
        return nullptr;

    return avatar->getJoint(joint->jointName());
}

LLQuaternion FSPoserAnimator::changeToRotationFrame(LLVOAvatar* avatar, const LLQuaternion& rotation, E_PoserReferenceFrame frame, FSJointPose* joint)
{
    if (!joint || !avatar)
        return rotation;

    LLJoint* pelvis = avatar->getJoint("mPelvis");
    if (!pelvis)
        return rotation;

    LLVector3 skyward(0.f, 0.f, 1.f);
    LLVector3 left(1.f, 0.f, 0.f);
    LLVector3 forwards(0.f, 1.f, 0.f);
    LLVector3 jointToCameraPosition, jointPosition;
    LLQuaternion worldRotOfWorld(forwards, left, skyward);
    LLQuaternion differenceInWorldRot, rotDiffInChildFrame, worldRotOfPelvis, worldRotOfCamera;
    LLJoint* posedJoint = joint->getJointState()->getJoint();
    if (!posedJoint)
        return rotation;

    LLQuaternion worldRotOfThisJoint = posedJoint->getWorldRotation();

    switch (frame)
    {
        case POSER_FRAME_WORLD:
            differenceInWorldRot = worldRotOfThisJoint * ~worldRotOfWorld;
            break;

        case POSER_FRAME_AVATAR:
            worldRotOfPelvis     = pelvis->getWorldRotation();
            differenceInWorldRot = worldRotOfThisJoint * ~worldRotOfPelvis;
            break;

        case POSER_FRAME_CAMERA:
            jointPosition         = posedJoint->getWorldPosition();
            jointToCameraPosition = jointPosition - gAgentCamera.getCameraPositionAgent();
            worldRotOfCamera = getQuaternionFromWorldVector(jointToCameraPosition);
            differenceInWorldRot = worldRotOfThisJoint * ~worldRotOfCamera;
            break;

        case POSER_FRAME_BONE:
        default:
            return rotation;
    }

    rotDiffInChildFrame = differenceInWorldRot * rotation * ~differenceInWorldRot;
    rotDiffInChildFrame.conjugate();

    return rotDiffInChildFrame;
}

// from the bone to the UI; this is the 'forwards' use of the enum
LLVector3 FSPoserAnimator::translateRotationFromQuaternion(FSJointPose* joint, E_BoneAxisTranslation translation, S32 negation, const LLQuaternion& rotation) const
{
    LLVector3 vec3;

    switch (translation)
    {
        case SWAP_YAW_AND_ROLL:
            rotation.getEulerAngles(&vec3.mV[VZ], &vec3.mV[VY], &vec3.mV[VX]);
            break;

        case SWAP_YAW_AND_PITCH:
            rotation.getEulerAngles(&vec3.mV[VY], &vec3.mV[VX], &vec3.mV[VZ]);
            break;

        case SWAP_ROLL_AND_PITCH:
            rotation.getEulerAngles(&vec3.mV[VX], &vec3.mV[VZ], &vec3.mV[VY]);
            break;

        case SWAP_X2Y_Y2Z_Z2X:
            rotation.getEulerAngles(&vec3.mV[VZ], &vec3.mV[VX], &vec3.mV[VY]);
            break;

        case SWAP_X2Z_Y2X_Z2Y:
            rotation.getEulerAngles(&vec3.mV[VY], &vec3.mV[VZ], &vec3.mV[VX]);
            break;

        case SWAP_NOTHING:
        default:
            rotation.getEulerAngles(&vec3.mV[VX], &vec3.mV[VY], &vec3.mV[VZ]);
            break;
    }

    if (negation & NEGATE_ALL)
    {
        vec3.mV[VX] *= -1;
        vec3.mV[VY] *= -1;
        vec3.mV[VZ] *= -1;
    }
    else
    {
        if (negation & NEGATE_YAW)
            vec3.mV[VX] *= -1;
        if (negation & NEGATE_PITCH)
            vec3.mV[VY] *= -1;
        if (negation & NEGATE_ROLL)
            vec3.mV[VZ] *= -1;
    }

    return vec3;
}

LLVector3 FSPoserAnimator::getJointScale(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    LLVector3 scale;
    if (!isAvatarSafeToUse(avatar))
        return scale;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return scale;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return scale;

    return jointPose->getPublicScale();
}

void FSPoserAnimator::setJointScale(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& scale, E_PoserReferenceFrame frame,
                                    E_BoneDeflectionStyles style)
{
    if (!isAvatarSafeToUse(avatar))
        return;
    if (!joint)
        return;

    std::string jn = joint->jointName();
    if (jn.empty())
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(jn);
    if (!jointPose)
        return;

    FSScopedPoseEdit edit(*this, avatar, POSER_EDIT_SCALE);
    noteEditedJoint(*joint);
    boost::scope::scope_exit holdPins([&]() { reapplyPins(avatar, posingMotion); });

    LLVector3 jointScale = jointPose->getPublicScale();
    LLVector3 scaleDelta = jointScale - scale;

    switch (style)
    {
        case MIRROR:
        case MIRROR_DELTA:
        case SYMPATHETIC_DELTA:
        case SYMPATHETIC:
            jointPose->setPublicScale(jointScale - scaleDelta);
            break;

        case DELTAMODE:
        case NONE:
        default:
            jointPose->setPublicScale(jointScale - scaleDelta);
            return;
    }

    FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(joint->mirrorJointName());
    if (!oppositeJointPose)
        return;

    LLVector3 oppositeJointScale = oppositeJointPose->getPublicScale();

    switch (style)
    {
        case MIRROR:
        case MIRROR_DELTA:
            oppositeJointPose->setPublicScale(oppositeJointScale + scaleDelta);
            break;

        case SYMPATHETIC_DELTA:
        case SYMPATHETIC:
            oppositeJointPose->setPublicScale(oppositeJointScale - scaleDelta);
            break;

        default:
            break;
    }
}

bool FSPoserAnimator::tryGetJointSaveVectors(LLVOAvatar* avatar, const FSPoserJoint& joint, LLVector3* rot, LLVector3* pos,
                                             LLVector3* scale, bool* baseRotationIsZero, bool* userSetBaseRotZero)
{
    if (!rot || !pos || !scale)
        return false;

    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    LLQuaternion rotationDelta = jointPose->getPublicRotation();
    rotationDelta.getEulerAngles(&rot->mV[VX], &rot->mV[VY], &rot->mV[VZ]);
    pos->set(jointPose->getPublicPosition());
    scale->set(jointPose->getPublicScale());
    *baseRotationIsZero = jointPose->isBaseRotationZero();
    *userSetBaseRotZero = jointPose->userHasSetBaseRotationToZero();

    return true;
}

void FSPoserAnimator::loadJointRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, bool setBaseToZero, bool userSetBaseToZero, LLVector3 rotation,
                                        bool discardHistory)
{
    if (!isAvatarSafeToUse(avatar) || !joint)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    if (discardHistory)
        posingMotion->getHistory().discardEntriesFor(static_cast<size_t>(jointPose - posingMotion->getJointPoses().data()));

    LLQuaternion rot = translateRotationToQuaternion(avatar, jointPose, POSER_FRAME_BONE, SWAP_NOTHING, NEGATE_NOTHING, rotation);
    jointPose->setPublicRotation(setBaseToZero, userSetBaseToZero, rot);
}

void FSPoserAnimator::loadJointPosition(LLVOAvatar* avatar, const FSPoserJoint* joint, bool loadPositionAsDelta, LLVector3 position)
{
    if (!isAvatarSafeToUse(avatar) || !joint)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    if (loadPositionAsDelta)
        jointPose->setPublicPosition(position);
    else
    {
        jointPose->setJointPriority(LLJoint::LOW_PRIORITY);
        jointPose->setBasePosition(position, LLJoint::LOW_PRIORITY);
    }
}

void FSPoserAnimator::loadJointScale(LLVOAvatar* avatar, const FSPoserJoint* joint, bool loadScaleAsDelta, LLVector3 scale)
{
    if (!isAvatarSafeToUse(avatar) || !joint)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    if (loadScaleAsDelta)
        jointPose->setPublicScale(scale);
    else
    {
        jointPose->setJointPriority(LLJoint::LOW_PRIORITY);
        jointPose->setBaseScale(scale, LLJoint::LOW_PRIORITY);
        jointPose->setPublicScale(LLVector3::zero);
    }
}

bool FSPoserAnimator::loadPosingState(LLVOAvatar* avatar, bool ignoreOwnership, LLSD pose)
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    mPosingState.purgeMotionStates(avatar);
    mPosingState.restoreMotionStates(avatar, ignoreOwnership, pose);

    return applyStatesToPosingMotion(avatar);
}

bool FSPoserAnimator::applyStatesToPosingMotion(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    bool loadSuccess = mPosingState.applyMotionStatesToPosingMotion(avatar, posingMotion);
    if (loadSuccess)
        applyJointMirrorToBaseRotations(posingMotion);

    return loadSuccess;
}

void FSPoserAnimator::applyJointMirrorToBaseRotations(FSPosingMotion* posingMotion)
{
    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(PoserJoints[index].jointName());
        if (!jointPose)
            continue;

        if (!jointPose->getRotationMirrorState())
            continue;

        if (PoserJoints[index].dontFlipOnMirror()) // we only flip one side.
            continue;

        jointPose->reflectBaseRotation();
        FSJointPose* oppositeJointPose = posingMotion->getJointPoseByJointName(PoserJoints[index].mirrorJointName());

        if (!oppositeJointPose)
            continue;

        oppositeJointPose->reflectBaseRotation();
        jointPose->swapBaseRotationWith(oppositeJointPose);
    }
}

void FSPoserAnimator::savePosingState(LLVOAvatar* avatar, bool ignoreOwnership, LLSD* saveRecord)
{
    mPosingState.writeMotionStates(avatar, ignoreOwnership, saveRecord);
}

const FSPoserAnimator::FSPoserJoint* FSPoserAnimator::getPoserJointByName(const std::string& jointName) const
{
    for (size_t index = 0; index != PoserJoints.size(); ++index)
    {
        if (boost::iequals(PoserJoints[index].jointName(), jointName))
            return &PoserJoints[index];
    }

    return nullptr;
}

const FSPoserAnimator::FSPoserJoint* FSPoserAnimator::getPoserJointByNumber(LLVOAvatar* avatar, const S32 jointNumber) const
{
    if (!avatar)
        return nullptr;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return nullptr;

    FSJointPose* parentJoint = posingMotion->getJointPoseByJointNumber(jointNumber);
    if (!parentJoint)
        return nullptr;

    return getPoserJointByName(parentJoint->jointName());
}

bool FSPoserAnimator::tryGetJointNumber(LLVOAvatar* avatar, const FSPoserJoint &poserJoint, S32& jointNumber)
{
    if (!avatar)
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* parentJoint = posingMotion->getJointPoseByJointName(poserJoint.jointName());
    if (!parentJoint)
        return false;

    jointNumber = parentJoint->getJointNumber();
    return jointNumber >= 0;
}

bool FSPoserAnimator::tryPosingAvatar(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = findOrCreatePosingMotion(avatar);
    if (!posingMotion)
        return false;

    if (posingMotion->isStopped())
    {
        if (avatar->isSelf())
            gAgent.stopFidget();

        clearAllPins(avatar);
        posingMotion->getHistory().clear();
        mPosingState.captureMotionStates(avatar);
        avatar->startDefaultMotions();
        avatar->startMotion(posingMotion->motionId());

        return true;
    }

    return false;
}

void FSPoserAnimator::updatePosingState(LLVOAvatar* avatar, const std::vector<const FSPoserAnimator::FSPoserJoint*>& jointsRecaptured)
{
    if (!avatar)
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    std::vector<S32> jointNumbersRecaptured;
    for (auto item : jointsRecaptured)
    {
        auto poserJoint = posingMotion->getJointPoseByJointName(item->jointName());
        if (!poserJoint)
            continue;

        jointNumbersRecaptured.push_back(poserJoint->getJointNumber());
    }

    mPosingState.updateMotionStates(avatar, posingMotion, jointNumbersRecaptured);
}

void FSPoserAnimator::stopPosingAvatar(LLVOAvatar* avatar)
{
    if (!avatar || avatar->isDead())
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    clearAllPins(avatar);
    posingMotion->getHistory().clear();
    mPosingState.purgeMotionStates(avatar);
    avatar->stopMotion(posingMotion->motionId());
}

bool FSPoserAnimator::isPosingAvatar(LLVOAvatar* avatar) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    return !posingMotion->isStopped();
}

FSPosingMotion* FSPoserAnimator::getPosingMotion(LLVOAvatar* avatar) const
{
    if (!isAvatarSafeToUse(avatar))
        return nullptr;

    if (sAvatarIdToRegisteredAnimationId.find(avatar->getID()) == sAvatarIdToRegisteredAnimationId.end())
        return nullptr;

    return dynamic_cast<FSPosingMotion*>(avatar->findMotion(sAvatarIdToRegisteredAnimationId[avatar->getID()]));
}

FSPosingMotion* FSPoserAnimator::findOrCreatePosingMotion(LLVOAvatar* avatar)
{
    FSPosingMotion* motion = getPosingMotion(avatar);
    if (motion)
        return motion;

    LLTransactionID mTransactionID;
    mTransactionID.generate();
    LLAssetID animationAssetId = mTransactionID.makeAssetID(gAgent.getSecureSessionID());

    if (avatar->registerMotion(animationAssetId, FSPosingMotion::create))
        sAvatarIdToRegisteredAnimationId[avatar->getID()] = animationAssetId;

    return dynamic_cast<FSPosingMotion*>(avatar->createMotion(animationAssetId));
}

bool FSPoserAnimator::isAvatarSafeToUse(LLVOAvatar* avatar) const
{
    if (!avatar)
        return false;
    if (avatar->isDead())
        return false;
    if (avatar->getRegion() != gAgent.getRegion())
        return false;

    return true;
}

int FSPoserAnimator::getChildJointDepth(const FSPoserJoint* joint, S32 depth) const
{
    if (joint->bvhChildren().empty())
        return depth;

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    depth++;

    for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
    {
        auto nextJoint = getPoserJointByName(joint->bvhChildren().at(index));
        if (!nextJoint)
            continue;

        depth = llmax(depth, getChildJointDepth(nextJoint, depth));
    }

    return depth;
}

void FSPoserAnimator::deRotateWorldLockedDescendants(const FSPoserJoint* joint, FSPosingMotion* posingMotion, LLQuaternion rotationChange)
{
    if (!joint || !posingMotion || joint->bvhChildren().empty())
        return;

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    FSJointPose* parentJoint = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!parentJoint)
        return;

    LLJoint* pJoint = parentJoint->getJointState()->getJoint();
    if (!pJoint)
        return;

    for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
    {
        auto nextJoint = getPoserJointByName(joint->bvhChildren().at(index));
        if (!nextJoint)
            continue;

        deRotateJointOrFirstLockedChild(nextJoint, posingMotion, pJoint->getWorldRotation(), rotationChange);
    }
}

void FSPoserAnimator::deRotateJointOrFirstLockedChild(const FSPoserJoint* joint, FSPosingMotion* posingMotion, LLQuaternion rotatedParentWorldRot, LLQuaternion rotationChange)
{
    if (!joint || !posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->jointName());
    if (!jointPose)
        return;

    if (jointPose->getWorldRotationLockState())
    {
        LLJoint* lockedJoint = jointPose->getJointState()->getJoint();
        if (!lockedJoint)
            return;

        LLQuaternion worldRotOfThisJoint  = lockedJoint->getWorldRotation();
        LLQuaternion differenceInWorldRot = worldRotOfThisJoint * ~rotatedParentWorldRot;
        LLQuaternion rotDiffInChildFrame  = differenceInWorldRot * rotationChange * ~differenceInWorldRot;
        rotDiffInChildFrame.conjugate();

        jointPose->setPublicRotation(false, false, rotDiffInChildFrame * jointPose->getPublicRotation());
        return;
    }

    if (joint->bvhChildren().empty())
        return;

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
    {
        auto nextJoint = getPoserJointByName(joint->bvhChildren().at(index));
        if (!nextJoint)
            continue;

        deRotateJointOrFirstLockedChild(nextJoint, posingMotion, rotatedParentWorldRot, rotationChange);
    }
}

bool FSPoserAnimator::jointIsPinnable(const FSPoserJoint& joint)
{
    const std::string jointName = joint.jointName();

    return jointName == "mWristLeft" || jointName == "mWristRight" || jointName == "mAnkleLeft" || jointName == "mAnkleRight" ||
           jointName == "mHead" || isFingertipName(jointName);
}

bool FSPoserAnimator::getJointIsPinned(LLVOAvatar* avatar, const FSPoserJoint& joint) const
{
    if (!isAvatarSafeToUse(avatar))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose)
        return false;

    return jointPose->getPinned();
}

bool FSPoserAnimator::pinJoint(LLVOAvatar* avatar, const FSPoserJoint& joint)
{
    if (!isAvatarSafeToUse(avatar) || !jointIsPinnable(joint))
        return false;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion || posingMotion->isStopped())
        return false;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose || !posingMotion->currentlyPosingJoint(jointPose))
        return false;

    // the limb's other two joints must be posed, or there is nothing which could hold the pin
    LLJoint* pinnedJoint = avatar->getJoint(joint.jointName());
    LLJoint* parentJoint = pinnedJoint ? pinnedJoint->getParent() : nullptr;
    LLJoint* grandParent = parentJoint ? parentJoint->getParent() : nullptr;
    if (!grandParent || !(parentJointIsHinge(parentJoint) || jointMovesWithGrandParent(pinnedJoint)))
        return false;

    FSJointPose* parentPose      = posingMotion->getJointPoseByJointName(parentJoint->getName());
    FSJointPose* grandParentPose = posingMotion->getJointPoseByJointName(grandParent->getName());
    if (!parentPose || !grandParentPose || !posingMotion->currentlyPosingJoint(parentPose) ||
        !posingMotion->currentlyPosingJoint(grandParentPose))
        return false;

    LLVector3 position;
    if (!tryGetTargetPositionRelativeToRoot(avatar, posingMotion, joint, position))
        return false;

    jointPose->setPin(position);

    return true;
}

void FSPoserAnimator::unpinJoint(LLVOAvatar* avatar, const FSPoserJoint& joint)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (jointPose)
        jointPose->clearPin();
}

void FSPoserAnimator::clearAllPins(LLVOAvatar* avatar)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    FSPosingMotion* posingMotion = getPosingMotion(avatar);
    if (!posingMotion)
        return;

    for (const FSPoserJoint& poserJoint : PoserJoints)
    {
        if (!jointIsPinnable(poserJoint))
            continue;

        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(poserJoint.jointName());
        if (jointPose)
            jointPose->clearPin();
    }
}

bool FSPoserAnimator::pinnedLimbContains(LLVOAvatar* avatar, const std::string& pinnedJointName, const std::string& jointName) const
{
    if (!avatar)
        return false;

    LLJoint* limbJoint = avatar->getJoint(pinnedJointName);

    // the limb is the pinned joint, its parent and its grandparent
    for (S32 depth = 0; limbJoint && depth < 3; ++depth)
    {
        if (limbJoint->getName() == jointName)
            return true;

        limbJoint = limbJoint->getParent();
    }

    return false;
}

void FSPoserAnimator::releasePinsOfLimb(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneDeflectionStyles style)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    const bool includeOpposite = style != NONE && style != DELTAMODE;

    for (const FSPoserJoint& poserJoint : PoserJoints)
    {
        if (!jointIsPinnable(poserJoint))
            continue;

        if (pinnedLimbContains(avatar, poserJoint.jointName(), joint.jointName()) ||
            (includeOpposite && pinnedLimbContains(avatar, poserJoint.jointName(), joint.mirrorJointName())))
            unpinJoint(avatar, poserJoint);
    }
}

void FSPoserAnimator::releasePinsAffectedBy(LLVOAvatar* avatar, const FSPoserJoint& joint, bool includeOpposite)
{
    if (!isAvatarSafeToUse(avatar))
        return;

    for (const FSPoserJoint& poserJoint : PoserJoints)
    {
        if (!jointIsPinnable(poserJoint))
            continue;

        // changing a joint moves everything below it, so look up from the pinned joint
        for (LLJoint* ancestor = avatar->getJoint(poserJoint.jointName()); ancestor; ancestor = ancestor->getParent())
        {
            const std::string& name = ancestor->getName();
            if (name == joint.jointName() || (includeOpposite && name == joint.mirrorJointName()))
            {
                unpinJoint(avatar, poserJoint);
                break;
            }
        }
    }
}

void FSPoserAnimator::showTargetPose(FSPosingMotion* posingMotion, std::vector<FSDisplayedJoint>& displayed, LLJoint* tip, LLJoint* limbTop)
{
    displayed.clear();
    if (!posingMotion || !tip)
        return;

    std::set<LLJoint*> needed;
    auto               addWithAncestors = [&needed](LLJoint* joint)
    {
        // once one is already present, so are all above it
        while (joint && needed.insert(joint).second)
            joint = joint->getParent();
    };

    addWithAncestors(tip);

    if (limbTop)
    {
        for (FSJointPose& pose : posingMotion->getJointPoses())
        {
            if (!pose.getWorldRotationLockState() || pose.isCollisionVolume() || !posingMotion->currentlyPosingJoint(&pose))
                continue;

            LLJoint* lockedJoint = pose.getJointState()->getJoint();
            LLJoint* ancestor    = lockedJoint;
            while (ancestor && ancestor != limbTop)
                ancestor = ancestor->getParent();

            if (ancestor)
                addWithAncestors(lockedJoint);
        }
    }

    for (LLJoint* joint : needed)
    {
        FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint->getName());
        if (!jointPose || jointPose->isCollisionVolume() || !posingMotion->currentlyPosingJoint(jointPose))
            continue;

        FSDisplayedJoint record;
        record.joint    = joint;
        record.rotation = joint->getRotation();
        record.position = joint->getPosition();
        displayed.push_back(record);

        joint->setRotation(jointPose->getTargetRotation());
        joint->setPosition(jointPose->getTargetPosition());
    }
}

void FSPoserAnimator::restoreDisplayedJoints(const std::vector<FSDisplayedJoint>& displayed)
{
    for (const FSDisplayedJoint& record : displayed)
    {
        record.joint->setRotation(record.rotation);
        record.joint->setPosition(record.position);
    }
}

bool FSPoserAnimator::tryGetTargetPositionRelativeToRoot(LLVOAvatar* avatar, FSPosingMotion* posingMotion, const FSPoserJoint& joint,
                                                         LLVector3& rootRelativePosition)
{
    if (!isAvatarSafeToUse(avatar) || !posingMotion)
        return false;

    LLJoint* avatarJoint = avatar->getJoint(joint.jointName());
    if (!avatarJoint)
        return false;

    std::vector<FSDisplayedJoint> displayed;
    showTargetPose(posingMotion, displayed, avatarJoint, nullptr);

    LLVector3 worldPosition = getPinPointWorldPosition(avatarJoint);
    LLJoint*  frameJoint    = getPinFrameJoint(avatar);
    if (frameJoint)
        rootRelativePosition = (worldPosition - frameJoint->getWorldPosition()) * ~frameJoint->getWorldRotation();
    else
        rootRelativePosition = worldPosition;

    restoreDisplayedJoints(displayed);

    return true;
}

void FSPoserAnimator::movePinToJoint(LLVOAvatar* avatar, FSPosingMotion* posingMotion, const FSPoserJoint& joint)
{
    if (!posingMotion || !jointIsPinnable(joint))
        return;

    FSJointPose* jointPose = posingMotion->getJointPoseByJointName(joint.jointName());
    if (!jointPose || !jointPose->getPinned())
        return;

    LLVector3 position;
    if (tryGetTargetPositionRelativeToRoot(avatar, posingMotion, joint, position))
        jointPose->movePin(position);
}

void FSPoserAnimator::reapplyPins(LLVOAvatar* avatar, FSPosingMotion* posingMotion)
{
    if (!posingMotion || !isAvatarSafeToUse(avatar))
        return;

    // The chest swings the arms with the head, and an arm carries its fingers: hold the head, then the limbs, then the fingers.
    for (S32 pass = 0; pass < 3; ++pass)
    {
        for (const FSPoserJoint& poserJoint : PoserJoints)
        {
            if (!jointIsPinnable(poserJoint))
                continue;

            const std::string& name = poserJoint.jointName();
            const S32          order = name == "mHead" ? 0 : (isFingertipName(name) ? 2 : 1);
            if (order != pass)
                continue;

            FSJointPose* jointPose = posingMotion->getJointPoseByJointName(poserJoint.jointName());
            if (!jointPose || !jointPose->getPinned())
                continue;

            pullPinnedJointToPin(avatar, posingMotion, jointPose);
        }
    }
}

void FSPoserAnimator::pullPinnedJointToPin(LLVOAvatar* avatar, FSPosingMotion* posingMotion, FSJointPose* pinnedPose)
{
    constexpr S32 MAXIMUM_ITERATIONS = 3;       // one is nearly always enough; more cover the limb solver's rounding error
    constexpr F32 CLOSE_ENOUGH       = 0.0005f; // meters
    constexpr F32 STRAIGHT_LIMB      = 1e-4f;   // below this the limb has no plane to bend in

    if (!pinnedPose || !posingMotion->currentlyPosingJoint(pinnedPose))
        return;

    LLJoint* movedJoint       = avatar->getJoint(pinnedPose->jointName());
    LLJoint* parentJoint      = movedJoint ? movedJoint->getParent() : nullptr;
    LLJoint* grandParentJoint = parentJoint ? parentJoint->getParent() : nullptr;
    // a limb bends at its hinge; the head instead swings on the chest, with the neck keeping the head's orientation
    const bool swingsOnGrandParent = jointMovesWithGrandParent(movedJoint);
    if (!grandParentJoint || !(parentJointIsHinge(parentJoint) || swingsOnGrandParent))
        return;

    auto parentPoserJoint      = getPoserJointByName(parentJoint->getName());
    auto grandParentPoserJoint = getPoserJointByName(grandParentJoint->getName());
    if (!parentPoserJoint || !grandParentPoserJoint)
        return;

    FSJointPose* parentPose      = posingMotion->getJointPoseByJointName(parentJoint->getName());
    FSJointPose* grandParentPose = posingMotion->getJointPoseByJointName(grandParentJoint->getName());
    if (!parentPose || !grandParentPose)
        return;

    // a limb with a joint switched off cannot be held; the user turned it off to stop posing it
    if (!posingMotion->currentlyPosingJoint(parentPose) || !posingMotion->currentlyPosingJoint(grandParentPose))
        return;

    // Solving in BVH mode zeroes the base rotations of the limb, which would snap it away from the captured animation.
    // So the first solve of such a limb releases its pin instead, and no captured rotation is ever rewritten by a pin.
    if (mSavingToBvh && (!pinnedPose->isBaseRotationZero() || !parentPose->isBaseRotationZero() || !grandParentPose->isBaseRotationZero()))
    {
        pinnedPose->clearPin();
        return;
    }

    LLJoint* frameJoint = getPinFrameJoint(avatar);

    for (S32 iteration = 0; iteration < MAXIMUM_ITERATIONS; ++iteration)
    {
        std::vector<FSDisplayedJoint> displayed;
        showTargetPose(posingMotion, displayed, movedJoint, grandParentJoint);

        LLVector3 pinWorldPosition = pinnedPose->getPinPosition();
        if (frameJoint)
            pinWorldPosition = pinWorldPosition * frameJoint->getWorldRotation() + frameJoint->getWorldPosition();

        const LLVector3 posA = grandParentJoint->getWorldPosition();
        const LLVector3 posB = parentJoint->getWorldPosition();
        const LLVector3 posC = getPinPointWorldPosition(movedJoint);

        // as far as the limb can reach toward the pin
        const LLVector3 reachableOffset = swingsOnGrandParent ? pinWorldPosition - posC : getReachablePosition(posA, posB, posC, pinWorldPosition) - posC;
        const bool      settled         = reachableOffset.length() < CLOSE_ENOUGH;
        if (settled)
        {
            restoreDisplayedJoints(displayed);
            return;
        }

        // This is the same limb solution as dragging the joint: aim the limb, then bend it to the new length.
        LLQuaternion frameRotChange = getRotationToAim(posA, posC, reachableOffset);
        LLQuaternion grandParentLengthRotChange, parentLengthRotChange;

        // a limb which is perfectly straight has no bend-plane, so it can only be aimed
        const bool limbIsStraight = ((posB - posA) % (posC - posA)).length() < STRAIGHT_LIMB * (posC - posA).length();
        if (swingsOnGrandParent)
        {
            // the chest swings the head toward the pin, and the neck counters that so the head keeps its orientation
            grandParentLengthRotChange = frameRotChange;
            frameRotChange             = LLQuaternion::DEFAULT;
            parentLengthRotChange      = ~grandParentLengthRotChange;
        }
        else if (limbIsStraight)
        {
            grandParentLengthRotChange = LLQuaternion::DEFAULT;
            parentLengthRotChange      = LLQuaternion::DEFAULT;
        }
        else
        {
            getPlanarRotationAtAandB(posA, posB, posC, reachableOffset, grandParentLengthRotChange, parentLengthRotChange);
        }

        // convert rotations to local frame
        const LLQuaternion grandParentWorldRot = grandParentJoint->getWorldRotation();
        const LLQuaternion parentWorldRot      = parentJoint->getWorldRotation();

        frameRotChange             = grandParentWorldRot * frameRotChange * ~grandParentWorldRot;
        grandParentLengthRotChange = grandParentWorldRot * grandParentLengthRotChange * ~grandParentWorldRot;
        parentLengthRotChange      = parentWorldRot * parentLengthRotChange * ~parentWorldRot;

        if (!isUsableRotation(frameRotChange) || !isUsableRotation(grandParentLengthRotChange) || !isUsableRotation(parentLengthRotChange))
        {
            restoreDisplayedJoints(displayed);
            return;
        }

        pinnedPose->setPublicRotation(mSavingToBvh, true, pinnedPose->getPublicRotation()); // applies the base-rotation choice
        parentPose->setPublicRotation(mSavingToBvh, true, parentLengthRotChange * parentPose->getPublicRotation());
        // each change is pre-multiplied, so the length change, applied last, acts first
        grandParentPose->setPublicRotation(mSavingToBvh, true, frameRotChange * grandParentPose->getPublicRotation());
        grandParentPose->setPublicRotation(mSavingToBvh, true,
                                           grandParentLengthRotChange * grandParentPose->getPublicRotation());

        // world-locked joints below the limb keep their rotation; the parent must be compensated first
        deRotateWorldLockedDescendants(parentPoserJoint, posingMotion, parentLengthRotChange);
        deRotateWorldLockedDescendants(grandParentPoserJoint, posingMotion, grandParentLengthRotChange * frameRotChange);

        restoreDisplayedJoints(displayed);
    }
}
