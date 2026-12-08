/**
 * @file fsjointpose.cpp
 * @brief Container for the pose of a joint.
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

#include "fsposingmotion.h"
#include "llcharacter.h"

FSJointPose::FSJointPose(LLJoint* joint, U32 usage, bool isCollisionVolume)
{
    mJointState = new LLJointState;
    mJointState->setJoint(joint);
    mJointState->setUsage(usage);

    mJointName         = joint->getName();
    mIsCollisionVolume = isCollisionVolume;
    mJointNumber       = joint->getJointNum();

    mCurrentState = FSJointState(joint);
}

void FSJointPose::setPublicPosition(const LLVector3& pos)
{
    mModifiedThisSession = true;
    mCurrentState.mPosition.set(pos);
}

void FSJointPose::setPublicRotation(bool zeroBase, bool zeroBaseAsUser, const LLQuaternion& rot)
{
    mModifiedThisSession = true;

    if (zeroBase)
        zeroBaseRotation(zeroBaseAsUser);
    else
        mCurrentState.mUserSpecifiedBaseZero = false;

    mCurrentState.mRotation.set(rot);
}

void FSJointPose::setPublicScale(const LLVector3& scale)
{
    mModifiedThisSession = true;
    mCurrentState.mScale.set(scale);
}

void FSJointPose::restoreState(const FSJointState& state)
{
    const bool worldLocked               = mCurrentState.mRotationIsWorldLocked;
    mCurrentState                        = state;
    mCurrentState.mRotationIsWorldLocked = worldLocked;
    mModifiedThisSession                 = true;
}

void FSJointPose::resetJoint()
{
    mModifiedThisSession = true;
    mCurrentState.resetJoint();
    mPinned = false;
}

void FSJointPose::setPin(const LLVector3& position)
{
    mPinPosition = position;
    mPinned      = true;
}

void FSJointPose::recaptureJoint()
{
    LLJoint* joint = mJointState->getJoint();
    if (!joint)
        return;

    mModifiedThisSession = true;

    if (mIsCollisionVolume)
    {
        mCurrentState.mPosition.clear();
        mCurrentState.mScale.clear();
    }

    mCurrentState = FSJointState(joint);
}

LLQuaternion FSJointPose::updateJointAsDelta(bool zeroBase, const LLQuaternion& rotation, const LLVector3& position, const LLVector3& scale)
{
    mModifiedThisSession = true;

    return mCurrentState.updateFromJointProperties(zeroBase, rotation, position, scale);
}

void FSJointPose::setBaseRotation(const LLQuaternion& rotation, LLJoint::JointPriority priority)
{
    mCurrentState.resetBaseRotation(rotation, priority);
}

void FSJointPose::setBasePosition(const LLVector3& position, LLJoint::JointPriority priority)
{
    mCurrentState.resetBasePosition(position, priority);
}

void FSJointPose::setBaseScale(const LLVector3& scale, LLJoint::JointPriority priority)
{
    mCurrentState.resetBaseScale(scale, priority);
}

void FSJointPose::setJointPriority(LLJoint::JointPriority priority)
{
    mCurrentState.setPriority(priority);
}

void FSJointPose::swapRotationWith(FSJointPose* oppositeJoint)
{
    if (!oppositeJoint)
        return;
    if (mIsCollisionVolume)
        return;

    auto tempState = FSJointState(mCurrentState);
    mCurrentState.cloneRotationFrom(oppositeJoint->mCurrentState);
    oppositeJoint->mCurrentState.cloneRotationFrom(tempState);
}

void FSJointPose::swapBaseRotationWith(FSJointPose* oppositeJoint)
{
    if (!oppositeJoint)
        return;
    if (mIsCollisionVolume)
        return;

    auto tempState = FSJointState(mCurrentState);
    mCurrentState.cloneBaseRotationFrom(oppositeJoint->mCurrentState);
    oppositeJoint->mCurrentState.cloneBaseRotationFrom(tempState);
}

void FSJointPose::cloneRotationFrom(FSJointPose* fromJoint)
{
    if (!fromJoint)
        return;

    mModifiedThisSession = true;
    mCurrentState.cloneRotationFrom(fromJoint->mCurrentState);
}

void FSJointPose::mirrorRotationFrom(FSJointPose* fromJoint)
{
    if (!fromJoint)
        return;

    cloneRotationFrom(fromJoint);
    mCurrentState.reflectRotation();
}

void FSJointPose::revertJoint()
{
    mCurrentState.revertJointToBase(mJointState->getJoint());
}

void FSJointPose::reflectRotation()
{
    if (mIsCollisionVolume)
        return;

    mModifiedThisSession = true;
    mCurrentState.reflectRotation();
}

void FSJointPose::reflectBaseRotation()
{
    if (mIsCollisionVolume)
        return;

    mCurrentState.reflectBaseRotation();
}

void FSJointPose::zeroBaseRotation(bool lockInBvh)
{
    if (mIsCollisionVolume)
        return;

    mCurrentState.zeroBaseRotation();
    mCurrentState.mUserSpecifiedBaseZero = lockInBvh;
}

bool FSJointPose::isBaseRotationZero() const
{
    if (mIsCollisionVolume)
        return true;

    return mCurrentState.baseRotationIsZero();
}

bool FSJointPose::userHasSetBaseRotationToZero() const
{
    return mCurrentState.mUserSpecifiedBaseZero;
}

bool FSJointPose::getWorldRotationLockState() const
{
    return mCurrentState.mRotationIsWorldLocked;
}

void FSJointPose::setWorldRotationLockState(bool newState)
{
    mCurrentState.mRotationIsWorldLocked = newState;
}

bool FSJointPose::getRotationMirrorState() const
{
    return mCurrentState.mJointRotationIsMirrored;
}

void FSJointPose::setRotationMirrorState(bool newState)
{
    mCurrentState.mJointRotationIsMirrored = newState;
}
