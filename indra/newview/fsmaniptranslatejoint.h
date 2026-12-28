/**
 * @file fsmaniptranslatejoint.h
 * @brief custom manipulator for moving joints
 *
 * $LicenseInfo:firstyear=2024&license=viewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (c) 2025 Angeldark Raymaker @ Second Life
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
 * The Phoenix Firestorm Project, Inc., 1831 Oakwood Drive, Fairmont, Minnesota 56031-3225 USA
 * https://www.firestormviewer.org
 * $/LicenseInfo$
 */

#ifndef FS_MANIP_TRANSLATE_JOINT_H
#define FS_MANIP_TRANSLATE_JOINT_H

#include "fsmaniprotatejoint.h"
#include "llmaniptranslate.h"

class LLJoint;
class LLVOAvatar; // for LLVOAvatarSelf, etc.

class FSManipTranslateJoint : public LLManipTranslate
{
public:
    FSManipTranslateJoint(LLToolComposite* composite);
    virtual ~FSManipTranslateJoint(); // defined where LLVOAvatar is complete, as releasing mAvatar requires

    /// <summary>
    /// Sets the joint we are going to manipulate.
    /// </summary>
    /// <param name="joint">The joint to interact with.</param>
    void setJoint(LLJoint* joint);

    /// <summary>
    /// Sets the avatar the manip should interact with.
    /// </summary>
    /// <param name="avatar">The avatar to interact with.</param>
    void setAvatar(LLVOAvatar* avatar);

    /// <summary>
    /// Sets the reference frame for the manipulator.
    /// </summary>
    /// <param name="frame">The E_PoserReferenceFrame to use.</param>
    void setReferenceFrame(const E_PoserReferenceFrame frame) { mReferenceFrame = frame; };

    static U32  getGridTexName();
    static void destroyGL();
    static void restoreGL();
    bool        handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool        handleMouseUp(S32 x, S32 y, MASK mask) override;
    void        onMouseCaptureLost() override;
    bool        handleHover(S32 x, S32 y, MASK mask) override;
    void        render() override;
    void        handleSelect() override;

    void highlightManipulators(S32 x, S32 y) override;
    bool handleMouseDownOnPart(S32 x, S32 y, MASK mask) override;
    bool canAffectSelection() override;

protected:
    void renderArrow(S32 which_arrow, S32 selected_arrow, F32 box_size, F32 arrow_size, F32 handle_size, bool reverse_direction);
    void renderTranslationHandles();
    void renderText();

private:
    bool isAvatarAndJointSafeToUse();

    // The orientation of the handles: that of the reference frame, held as it was at the start of any drag
    LLQuaternion getHandleRotation();
    // The normal of the plane the mouse moves in while dragging the arrow or plane manipulator
    void getManipJointNormal(EManipPart manip, LLVector3& normal);
    // The direction of an arrow, returning false for any other manipulator part
    bool getManipJointAxis(EManipPart manip, LLVector3& axis);
    // The camera frame's X arrow points away from the viewer, so cannot usefully be dragged
    bool isArrowHidden(EManipPart manip) const { return mReferenceFrame == POSER_FRAME_CAMERA && manip == LL_X_ARROW; };

    LLJoint*              mJoint          = nullptr;
    // Held so that the avatar, and so its joints, outlive any use of them here, even once dead
    LLPointer<LLVOAvatar> mAvatar;
    E_PoserReferenceFrame mReferenceFrame = POSER_FRAME_BONE;
    bool                  mVisible        = true;
    LLQuaternion          mDragRotation;
};

#endif
