/**
 * @file fsposeranimator.h
 * @brief business-layer for posing your (and other) avatar(s).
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

#ifndef LL_FSPoserAnimator_H
#define LL_FSPoserAnimator_H

#include "fsposingmotion.h"
#include "fsposestate.h"
#include "llvoavatar.h"
#include "fsmaniprotatejoint.h"

/// <summary>
/// Describes how we will cluster the joints/bones/thingos.
/// Each joint/bone/thingo should have one of these, FSPoserAnimator.PoserJoints.
/// </summary>
typedef enum E_BoneTypes
{
    WHOLEAVATAR = 0,  // required to be a single instance of, this one manipulates everything
    BODY        = 1,
    FACE        = 2,
    HANDS       = 3,
    MISC        = 4,
    COL_VOLUMES = 5
} E_BoneTypes;

/// <summary>
/// When we're adjusting a bone/joint/thingo we may want to do something else simultaneously.
/// This describes the other things we might do: eg: mirror the change to the opposite joint.
/// </summary>
typedef enum E_BoneDeflectionStyles
{
    NONE              = 0,  // do nothing additional
    MIRROR            = 1,  // change the other joint, like in a mirror, eg: one left one right
    SYMPATHETIC       = 2,  // change the other joint, but opposite to a mirrored way, eg: both go right or both go left
    DELTAMODE         = 3,  // each selected joint changes by the same supplied amount relative to their current
    MIRROR_DELTA      = 4,  // Applies a MIRROR delta, this limb and its opposite change by opposite amount
    SYMPATHETIC_DELTA = 5,  // Applies a SYMPATHETIC delta, this limb and the opposite change by the same amount
} E_BoneDeflectionStyles;

/// <summary>
/// Joints may have rotations applied by applying an absolute value or a delta value.
/// When applying a rotation as absolutes, feedback via the UI can tend to Gimbal lock control of the quaternion.
/// For certain joints, particularly "down the centreline", absolute rotations provide the best feel.
/// For other joints, such as hips, knees, elbows and wrists, Gimbal lock readily occurs (sitting poses particularly), and
/// applying small angle changes directly to the quaternion (rather than going via the locked absolute) makes for
/// a more sensible user experience.
/// </summary>
typedef enum E_RotationStyle
{
    ABSOLUTE_ROT = 0,  //  The rotation should be applied as an absolute value because while it can Gimbal lock, it doesn't happen often.
    DELTAIC_ROT  = 1,  //  The rotation should be applied as a delta value because it is apt to Gimbal lock.
} E_RotationStyle;

/// <summary>
/// When we're going from bone-rotation to the UI sliders, some of the axes need swapping so they make sense in UI-terms.
/// eg: for one bone, the X-axis may mean up and down, but for another bone, the x-axis might be left-right.
/// This is an ease-of-use option making the trackpad more 'natural' when manipulating a joint.
/// </summary>
typedef enum E_BoneAxisTranslation
{
    SWAP_NOTHING        = 0,
    SWAP_YAW_AND_ROLL   = 1,
    SWAP_YAW_AND_PITCH  = 2,
    SWAP_ROLL_AND_PITCH = 3,
    SWAP_X2Y_Y2Z_Z2X    = 4,
    SWAP_X2Z_Y2X_Z2Y    = 5,
} E_BoneAxisTranslation;

/// <summary>
/// Similar to translating axes from LLJoint rotations to UI sliders for up/down/left/right, these
/// negate (multiply by -1) axial changes.
/// This makes using the trackpad more 'natural' when manipulating a joint.
/// </summary>
typedef enum E_BoneAxisNegation
{
    NEGATE_NOTHING = 0,
    NEGATE_YAW     = 1,
    NEGATE_PITCH   = 2,
    NEGATE_ROLL    = 4,
    NEGATE_ALL     = 8,
} E_BoneAxisNegation;

class FSPoserAnimator
{
public:
    FSPoserAnimator() = default;

    virtual ~FSPoserAnimator() = default;

    /// <summary>
    /// A class encapsulating 'metadata' for a joint, such as its catagory and its opposite joint name.
    /// You'll note it's privates and methods: this is just emulating { get; private set; } from C#
    /// </summary>
    class FSPoserJoint
    {
        std::string              mJointName;  // expected to be a match to LLJoint.getName() for a joint implementation.
        std::string              mMirrorJointName;
        E_BoneTypes              mBoneList;
        std::vector<std::string> mBvhChildren;
        std::string              bvhOffsetValue;
        std::string              bvhEndSiteOffset;
        bool                     mDontFlipOnMirror = false;

      public:
        /// <summary>
        /// Gets the name of the joint.
        /// </summary>
        std::string jointName() const { return mJointName; }

        /// <summary>
        /// Gets the name of the mirror of this joint, or an empty string if there is no mirror.
        /// </summary>
        std::string mirrorJointName() const { return mMirrorJointName; }

        /// <summary>
        /// Gets the E_BoneTypes of the joint.
        /// </summary>
        E_BoneTypes boneType() const { return mBoneList; }

        /// <summary>
        /// Gets whether when mirroring the entire body, should this joint flip its counterpart.
        /// </summary>
        bool dontFlipOnMirror() const { return mDontFlipOnMirror; }

        /// <summary>
        /// Gets the collection of child bvh joints for this.
        /// </summary>
        std::vector<std::string> bvhChildren() const { return mBvhChildren; }

        /// <summary>
        /// Gets the bvh offset value for this joint.
        /// </summary>
        /// <remarks>
        /// These values are derived from \newview\character\avatar_skeleton.xml
        /// </remarks>
        std::string bvhOffset() const { return bvhOffsetValue; }

        /// <summary>
        /// Gets the bvh end site offset magic number for this joint.
        /// </summary>
        std::string bvhEndSite() const { return bvhEndSiteOffset; }

        /// <summary>
        /// Creates a new instance of a PoserJoint.
        /// </summary>
        /// <param name="joint_name">
        /// The joint name, should be one of the well known bones/joints/thingos.
        /// An example for an LLJoints implementation would be what LLJoint.getName() returns, like 'mChest'.
        /// Very likely case-sensitive.
        /// </param>
        /// <param name="mirror_joint_name">The opposite joint name, if any. Also expected to be a well-known name.</param>
        /// <param name="bone_list">The type of bone, often determining with which other bones the new instance would appear with.</param>
        /// <param name="bhv_children">The optional array of joints, needed for BVH saving, which are the direct decendent(s) of this joint.</param>
        /// <param name="dont_flip_on_mirror">The option for whether this joint should rotation-flip it counterpart when mirroring the pose of the entire body.</param>
        FSPoserJoint(std::string joint_name, std::string mirror_joint_name, E_BoneTypes bone_list,
                     std::vector<std::string> bhv_children = {}, std::string bvhOffset = "", std::string bvhEndSiteValue = "",
                     bool dont_flip_on_mirror = false)
        {
            mJointName           = joint_name;
            mMirrorJointName     = mirror_joint_name;
            mBoneList            = bone_list;
            mBvhChildren         = bhv_children;
            bvhOffsetValue       = bvhOffset;
            mDontFlipOnMirror    = dont_flip_on_mirror;
            bvhEndSiteOffset     = bvhEndSiteValue;
        }
    };

    /// <summary>
    /// An ordered list of poser joints, clustered by body-area.
    /// Order is based on ease-of-use.
    /// </summary>
    /// <remarks>
    /// For an implementation of something other than LLJoints, different name(s) may be required.
    /// A bvhEndSiteValue is only required if the bone has no descendants.
    /// </remarks>
    const std::vector<FSPoserJoint> PoserJoints{
        // head, torso, legs
        { "mHead", "", BODY, { "mEyeLeft", "mEyeRight", "mFaceRoot", "mSkull", "HEAD" }, "0.000 0.076 0.000" },
        { "mNeck", "", BODY, { "mHead", "NECK" }, "0.000 0.251 -0.010" },
        { "mPelvis", "", WHOLEAVATAR, { "mSpine1", "mHipLeft", "mHipRight", "mTail1", "mGroin", "mHindLimbsRoot", "PELVIS", "BUTT" }, "0.000000 0.000000 0.000000" },
        { "mChest", "", BODY, { "mNeck", "mCollarLeft", "mCollarRight", "mWingsRoot", "CHEST", "LEFT_PEC", "RIGHT_PEC", "UPPER_BACK" }, "0.000 0.205 -0.015" },
        { "mTorso", "", BODY, { "mSpine3", "BELLY", "LEFT_HANDLE", "RIGHT_HANDLE", "LOWER_BACK" }, "0.000 0.084 0.000" },
        { "mCollarLeft", "mCollarRight", BODY, { "mShoulderLeft", "L_CLAVICLE" }, "0.085 0.165 -0.021" },
        { "mShoulderLeft", "mShoulderRight", BODY, { "mElbowLeft", "L_UPPER_ARM" }, "0.079 0.000 0.000" },
        { "mElbowLeft", "mElbowRight", BODY, { "mWristLeft", "L_LOWER_ARM" }, "0.248 0.000 0.000" },
        { "mWristLeft", "mWristRight", BODY, { "mHandThumb1Left", "mHandIndex1Left", "mHandMiddle1Left", "mHandRing1Left", "mHandPinky1Left", "L_HAND" }, "0.205 0.000 0.000" },
        { "mCollarRight", "mCollarLeft", BODY, { "mShoulderRight", "R_CLAVICLE" }, "-0.085 0.165 -0.021", "", true },
        { "mShoulderRight", "mShoulderLeft", BODY, { "mElbowRight", "R_UPPER_ARM" }, "-0.079 0.000 0.000", "", true },
        { "mElbowRight", "mElbowLeft", BODY, { "mWristRight", "R_LOWER_ARM" }, "-0.248 0.000 0.000", "", true },
        { "mWristRight", "mWristLeft", BODY, { "mHandThumb1Right", "mHandIndex1Right", "mHandMiddle1Right", "mHandRing1Right", "mHandPinky1Right", "R_HAND" }, "-0.205 0.000 0.000", "", true },
        { "mHipLeft", "mHipRight", BODY, { "mKneeLeft", "L_UPPER_LEG" }, "0.127 -0.041 0.034" },
        { "mKneeLeft", "mKneeRight", BODY, { "mAnkleLeft", "L_LOWER_LEG" }, "-0.046 -0.491 -0.001" },
        { "mAnkleLeft", "mAnkleRight", BODY, { "mFootLeft", "L_FOOT" }, "0.001 -0.468 -0.029" },
        { "mFootLeft", "mFootRight", BODY, { "mToeLeft" }, "0.000 -0.061 0.112" },
        { "mToeLeft", "mToeRight", BODY, {}, "0.000 0.000 0.109", "0.000 0.020 0.000" },
        { "mHipRight", "mHipLeft", BODY, { "mKneeRight", "R_UPPER_LEG" }, "-0.129 -0.041 0.034", "", true },
        { "mKneeRight", "mKneeLeft", BODY, { "mAnkleRight", "R_LOWER_LEG" }, "0.049 -0.491 -0.001", "", true },
        { "mAnkleRight", "mAnkleLeft", BODY, { "mFootRight", "R_FOOT" }, "0.000 -0.468 -0.029", "", true },
        { "mFootRight", "mFootLeft", BODY, { "mToeRight" }, "0.000 -0.061 0.112", "", true },
        { "mToeRight", "mToeLeft", BODY, {}, "0.000 0.000 0.109", "0.000 0.020 0.000", true },

        // face
        { "mFaceRoot",
          "",
          FACE,
          {
              "mFaceForeheadLeft", "mFaceForeheadCenter", "mFaceForeheadRight",
              "mFaceEyebrowOuterLeft", "mFaceEyebrowCenterLeft", "mFaceEyebrowInnerLeft",
              "mFaceEyebrowOuterRight", "mFaceEyebrowCenterRight", "mFaceEyebrowInnerRight",
              "mFaceEyeLidUpperLeft", "mFaceEyeLidLowerLeft", "mFaceEyecornerInnerLeft",
              "mFaceEyeLidUpperRight", "mFaceEyeLidLowerRight", "mFaceEyecornerInnerRight",
              "mFaceEar1Left", "mFaceEar1Right",
              "mFaceNoseBase", "mFaceNoseBridge", "mFaceNoseLeft", "mFaceNoseCenter", "mFaceNoseRight",
              "mFaceCheekUpperLeft", "mFaceCheekLowerLeft",
              "mFaceCheekUpperRight", "mFaceCheekLowerRight",
              "mFaceJaw", "mFaceTeethUpper"
          },
          "0.000 0.045 0.025" },
        { "mFaceForeheadLeft", "mFaceForeheadRight", FACE, {}, "0.035 0.083 0.061", "0.004 0.018 0.024" },
        { "mFaceForeheadCenter", "", FACE, {}, "0.000 0.065 0.069", "0.000 0.000 0.036" },
        { "mFaceForeheadRight", "mFaceForeheadLeft", FACE, {}, "-0.035 0.083 0.061", "-0.004 0.018 0.024", true },
        { "mFaceEyebrowOuterLeft", "mFaceEyebrowOuterRight", FACE, {}, "0.051 0.048 0.064", "0.013 0.000 0.023" },
        { "mFaceEyebrowCenterLeft", "mFaceEyebrowCenterRight", FACE, {}, "0.043 0.056 0.070", "0.000 0.000 0.027" },
        { "mFaceEyebrowInnerLeft", "mFaceEyebrowInnerRight", FACE, {}, "0.022 0.051 0.075", "0.000 0.000 0.026" },
        { "mFaceEyebrowOuterRight", "mFaceEyebrowOuterLeft", FACE, {}, "-0.051 0.048 0.064", "-0.013 0.000 0.023", true },
        { "mFaceEyebrowCenterRight", "mFaceEyebrowCenterLeft", FACE, {}, "-0.043 0.056 0.070", "0.000 0.000 0.027", true },
        { "mFaceEyebrowInnerRight", "mFaceEyebrowInnerLeft", FACE, {}, "-0.022 0.051 0.075", "0.000 0.000 0.026", true },

        { "mEyeLeft", "mEyeRight", FACE, {}, "-0.036 0.079 0.098", "0.000 0.000 0.025" },
        { "mEyeRight", "mEyeLeft", FACE, {}, "0.036 0.079 0.098", "0.000 0.000 0.025", true },
        { "mFaceEyeLidUpperLeft", "mFaceEyeLidUpperRight", FACE, {}, "0.036 0.034 0.073", "0.000 0.005 0.027" },
        { "mFaceEyecornerInnerLeft", "mFaceEyecornerInnerRight", FACE, {}, "0.032 0.075 0.017", "0.000 0.016 0.000" },
        { "mFaceEyeLidLowerLeft", "mFaceEyeLidLowerRight", FACE, {}, "0.036 0.034 0.073", "0.000 -0.007 0.024" },
        { "mFaceEyeLidUpperRight", "mFaceEyeLidUpperLeft", FACE, {}, "-0.036 0.034 0.073", "0.000 0.005 0.027", true },
        { "mFaceEyecornerInnerRight", "mFaceEyecornerInnerLeft", FACE, {}, "0.032 0.075 -0.017", "0.000 0.016 0.000", true },
        { "mFaceEyeLidLowerRight", "mFaceEyeLidLowerLeft", FACE, {}, "-0.036 0.034 0.073", "0.000 -0.007 0.024", true },

        { "mFaceEar1Left", "mFaceEar1Right", FACE, { "mFaceEar2Left" }, "0.080 0.002 0.000", "" },
        { "mFaceEar2Left", "mFaceEar2Right", FACE, {}, "0.018 0.025 -0.019", "0.000 0.033 0.000" },
        { "mFaceEar1Right", "mFaceEar1Left", FACE, { "mFaceEar2Right" }, "-0.080 0.002 0.000", "", true },
        { "mFaceEar2Right", "mFaceEar2Left", FACE, {}, "-0.018 0.025 -0.019", "0.000 0.033 0.000", true },
        { "mFaceNoseBase", "", FACE, {}, "-0.016 0.094 0.000", "0.000 0.014 0.000" },
        { "mFaceNoseBridge", "", FACE, {}, "0.020 0.091 0.000", "0.008 0.015 0.000" },
        { "mFaceNoseLeft", "mFaceNoseRight", FACE, {}, "0.015 -0.004 0.086", "0.004 0.000 0.015" },
        { "mFaceNoseCenter", "", FACE, {}, "0.000 0.000 0.102", "0.000 0.000 0.025" },
        { "mFaceNoseRight", "mFaceNoseLeft", FACE, {}, "-0.015 -0.004 0.086", "-0.004 0.000 0.015", true },

        { "mFaceCheekUpperLeft", "mFaceCheekUpperRight", FACE, {}, "0.034 -0.005 0.070", "0.015 0.000 0.022" },
        { "mFaceCheekLowerLeft", "mFaceCheekLowerRight", FACE, {}, "0.034 -0.031 0.050", "0.030 0.000 0.013" },
        { "mFaceCheekUpperRight", "mFaceCheekUpperLeft", FACE, {}, "-0.034 -0.005 0.070", "-0.015 0.000 0.022", true },
        { "mFaceCheekLowerRight", "mFaceCheekLowerLeft", FACE, {}, "-0.034 -0.031 0.050", "-0.030 0.000 0.013", true },
        { "mFaceLipUpperLeft", "mFaceLipUpperRight", FACE, {}, "0.000 -0.003 0.045", "0.015 0.000 0.041" },
        { "mFaceLipUpperCenter", "", FACE, {}, "0.000 -0.003 0.045", "0.000 0.002 0.043" },
        { "mFaceLipUpperRight", "mFaceLipUpperLeft", FACE, {}, "0.000 -0.003 0.045", "-0.015 0.000 0.041", true },
        { "mFaceLipCornerLeft", "mFaceLipCornerRight", FACE, {}, "-0.019 -0.010 0.028", "0.051 0.000 0.045" },
        { "mFaceLipCornerRight", "mFaceLipCornerLeft", FACE, {}, "0.019 -0.010 0.028", "-0.051 0.000 0.045", true },
        { "mFaceTeethUpper", "", FACE, { "mFaceLipUpperLeft","mFaceLipUpperCenter", "mFaceLipUpperRight", "mFaceLipCornerLeft", "mFaceLipCornerRight" }, "0.000 -0.030 0.020" },
        { "mFaceTeethLower", "", FACE, { "mFaceLipLowerLeft", "mFaceLipLowerCenter", "mFaceLipLowerRight", "mFaceTongueBase" }, "0.000 -0.039 0.021" },
        { "mFaceTongueBase", "", FACE, { "mFaceTongueTip" }, "0.000 0.005 0.039" },
        { "mFaceTongueTip", "", FACE, {}, "0.000 0.007 0.022", "0.000 0.000 0.010", true },
        { "mFaceLipLowerLeft", "mFaceLipLowerRight", FACE, {}, "0.000 0.000 0.045", "0.017 0.005 0.034" },
        { "mFaceLipLowerCenter", "", FACE, {}, "0.000 0.000 0.045", "0.000 0.002 0.040" },
        { "mFaceLipLowerRight", "mFaceLipLowerLeft", FACE, {}, "0.000 0.000 0.045", "-0.017 0.005 0.034", true },
        { "mFaceJaw", "", FACE, { "mFaceChin", "mFaceTeethLower" }, "0.000 -0.015 -0.001", "" },
        { "mFaceChin", "", FACE, {}, "0.000 -0.015 -0.001", "0.000 -0.018 0.021" },

        // left hand
        { "mHandThumb1Left", "mHandThumb1Right", HANDS, { "mHandThumb2Left" }, "0.026 0.004 0.031" },
        { "mHandThumb2Left", "mHandThumb2Right", HANDS, { "mHandThumb3Left" }, "0.032 -0.001 0.028" },
        { "mHandThumb3Left", "mHandThumb3Right", HANDS, {}, "0.031 -0.001 0.023", "0.025 0.000 0.015" },
        { "mHandIndex1Left", "mHandIndex1Right", HANDS, { "mHandIndex2Left" }, "0.097 0.015 0.038" },
        { "mHandIndex2Left", "mHandIndex2Right", HANDS, { "mHandIndex3Left" }, "0.036 -0.006 0.017" },
        { "mHandIndex3Left", "mHandIndex3Right", HANDS, {}, "0.032 -0.006 0.014", "0.025 -0.004 0.011" },
        { "mHandMiddle1Left", "mHandMiddle1Right", HANDS, { "mHandMiddle2Left" }, "0.101 0.015 0.013" },
        { "mHandMiddle2Left", "mHandMiddle2Right", HANDS, { "mHandMiddle3Left" }, "0.040 -0.006 -0.001" },
        { "mHandMiddle3Left", "mHandMiddle3Right", HANDS, {}, "0.049 -0.008 -0.001", "0.033 -0.006 -0.002" },
        { "mHandRing1Left", "mHandRing1Right", HANDS, { "mHandRing2Left" }, "0.099 0.009 -0.010" },
        { "mHandRing2Left", "mHandRing2Right", HANDS, { "mHandRing3Left" }, "0.038 -0.008 -0.013" },
        { "mHandRing3Left", "mHandRing3Right", HANDS, {}, "0.040 -0.009 -0.013", "0.028 -0.006 -0.010" },
        { "mHandPinky1Left", "mHandPinky1Right", HANDS, { "mHandPinky2Left" }, "0.095 0.003 -0.031" },
        { "mHandPinky2Left", "mHandPinky2Right", HANDS, { "mHandPinky3Left" }, "0.025 -0.006 -0.024" },
        { "mHandPinky3Left", "mHandPinky3Right", HANDS, {}, "0.018 -0.004 -0.015", "0.016 -0.004 -0.013" },

        // right hand
        { "mHandThumb1Right", "mHandThumb1Left", HANDS, { "mHandThumb2Right" }, "-0.026 0.004 0.031", "", true },
        { "mHandThumb2Right", "mHandThumb2Left", HANDS, { "mHandThumb3Right" }, "-0.032 -0.001 0.028", "", true },
        { "mHandThumb3Right", "mHandThumb3Left", HANDS, {}, "-0.031 -0.001 0.023", "-0.025 0.000 0.015", true },
        { "mHandIndex1Right", "mHandIndex1Left", HANDS, { "mHandIndex2Right" }, "-0.097 0.015 0.038", "", true },
        { "mHandIndex2Right", "mHandIndex2Left", HANDS, { "mHandIndex3Right" }, "-0.036 -0.006 0.017", "", true },
        { "mHandIndex3Right", "mHandIndex3Left", HANDS, {}, "-0.032 -0.006 0.014", "-0.025 -0.004 0.011", true },
        { "mHandMiddle1Right", "mHandMiddle1Left", HANDS, { "mHandMiddle2Right" }, "-0.101 0.015 0.013", "", true },
        { "mHandMiddle2Right", "mHandMiddle2Left", HANDS, { "mHandMiddle3Right" }, "-0.040 -0.006 -0.001", "", true },
        { "mHandMiddle3Right", "mHandMiddle3Left", HANDS, {}, "-0.049 -0.008 -0.001", "-0.033 -0.006 -0.002", true },
        { "mHandRing1Right", "mHandRing1Left", HANDS, { "mHandRing2Right" }, "-0.099 0.009 -0.010", "", true },
        { "mHandRing2Right", "mHandRing2Left", HANDS, { "mHandRing3Right" }, "-0.038 -0.008 -0.013", "", true },
        { "mHandRing3Right", "mHandRing3Left", HANDS, {}, "-0.040 -0.009 -0.013", "-0.028 -0.006 -0.010", true },
        { "mHandPinky1Right", "mHandPinky1Left", HANDS, { "mHandPinky2Right" }, "-0.095 0.003 -0.031", "", true },
        { "mHandPinky2Right", "mHandPinky2Left", HANDS, { "mHandPinky3Right" }, "-0.025 -0.006 -0.024", "", true },
        { "mHandPinky3Right", "mHandPinky3Left", HANDS, {}, "-0.018 -0.004 -0.015", "-0.016 -0.004 -0.013", true },

        // tail and hind limbs
        { "mTail1", "", MISC, { "mTail2" }, "0.000 0.047 -0.116" },
        { "mTail2", "", MISC, { "mTail3" }, "0.000 0.000 -0.197" },
        { "mTail3", "", MISC, { "mTail4" }, "0.000 0.000 -0.168" },
        { "mTail4", "", MISC, { "mTail5" }, "0.000 0.000 -0.142" },
        { "mTail5", "", MISC, { "mTail6" }, "0.000 0.000 -0.112" },
        { "mTail6", "", MISC, {}, "0.000 0.000 -0.094", "0.000 0.000 -0.089" },
        { "mGroin", "", MISC, {}, "0.000 -0.097 0.064", "0.000 -0.066 0.004" },
        { "mHindLimbsRoot", "", MISC, { "mHindLimb1Left", "mHindLimb1Right" }, "0.000 0.084 -0.200" },
        { "mHindLimb1Left", "mHindLimb1Right", MISC, { "mHindLimb2Left" }, "0.129 -0.125 -0.204" },
        { "mHindLimb2Left", "mHindLimb2Right", MISC, { "mHindLimb3Left" }, "-0.046 -0.491 0.002" },
        { "mHindLimb3Left", "mHindLimb3Right", MISC, { "mHindLimb4Left" }, "-0.003 -0.468 -0.030" },
        { "mHindLimb4Left", "mHindLimb4Right", MISC, {}, "0.000 -0.061 0.112", "0.008 0.000 0.105" },
        { "mHindLimb1Right", "mHindLimb1Left", MISC, { "mHindLimb2Right" }, "-0.129 -0.125 -0.204", "", true },
        { "mHindLimb2Right", "mHindLimb2Left", MISC, { "mHindLimb3Right" }, "0.046 -0.491 0.002", "", true },
        { "mHindLimb3Right", "mHindLimb3Left", MISC, { "mHindLimb4Right" }, "0.003 -0.468 -0.030", "", true },
        { "mHindLimb4Right", "mHindLimb4Left", MISC, {}, "0.000 -0.061 0.112", "-0.008 0.000 0.105", true },

        // wings
        { "mWingsRoot", "", MISC, { "mWing1Left", "mWing1Right" }, "0.000 0.000 -0.014" },
        { "mWing1Left", "mWing1Right", MISC, { "mWing2Left" }, "0.105 0.181 -0.099" },
        { "mWing2Left", "mWing2Right", MISC, { "mWing3Left" }, "0.169 0.067 -0.168" },
        { "mWing3Left", "mWing3Right", MISC, { "mWing4Left", "mWing4FanLeft" }, "0.183 0.000 -0.181" },
        { "mWing4Left", "mWing4Right", MISC, {}, "0.173 0.000 -0.171", "0.132 0.000 -0.146" },
        { "mWing4FanLeft", "mWing4FanRight", MISC, {}, "0.173 0.000 -0.171", "0.062 -0.159 -0.068" },
        { "mWing1Right", "mWing1Left", MISC, { "mWing2Right" }, "-0.105 0.181 -0.099", "", true },
        { "mWing2Right", "mWing2Left", MISC, { "mWing3Right" }, "-0.169 0.067 -0.168", "", true },
        { "mWing3Right", "mWing3Left", MISC, { "mWing4Right", "mWing4FanRight" }, "-0.183 0.000 -0.181", "", true },
        { "mWing4Right", "mWing4Left", MISC, {}, "-0.173 0.000 -0.171", "-0.132 0.000 -0.146", true },
        { "mWing4FanRight", "mWing4FanLeft", MISC, {}, "-0.173 0.000 -0.171", "-0.062 -0.159 -0.068", true },

        // Misc body parts
        { "mSkull", "", MISC, {}, "0.079 0.000 0.000", "0.033 0.000 0.000" },
        { "mSpine1", "", MISC, { "mSpine2" }, "0.084 0.000 0.000" },
        { "mSpine2", "", MISC, { "mTorso", }, "-0.084 0.000 0.000" },
        { "mSpine3", "", MISC, { "mSpine4" }, "0.205 -0.015 0.000" },
        { "mSpine4", "", MISC, { "mChest", }, "-0.205 0.015 0.000" },

        // Collision Volumes
        { "HEAD", "", COL_VOLUMES, {}, "0 0.07 0.02", "0.000 0.100 0.000" },
        { "NECK", "", COL_VOLUMES, {}, "0 0.02 0.0", "0.000 0.080 0.000" },
        { "L_CLAVICLE", "R_CLAVICLE", COL_VOLUMES, {}, "0 0.02 0.02", "0.1 0.0 0.0" },
        { "R_CLAVICLE", "L_CLAVICLE", COL_VOLUMES, {}, "0 0.02 0.02", "-0.1 0.0 0.0", true },
        { "CHEST", "", COL_VOLUMES, {}, "0 0.07 0.028", "0.000 0.152 -0.096" },
        { "LEFT_PEC", "RIGHT_PEC", COL_VOLUMES, {}, "0.082 0.042 0.119", "0.000 -0.006 0.080" },
        { "RIGHT_PEC", "LEFT_PEC", COL_VOLUMES, {}, "-0.082 0.042 0.119", "0.000 -0.006 0.080", true },
        { "UPPER_BACK", "", COL_VOLUMES, {}, "0.0 0.017 0.0", "0.0 0.0 -0.100" },
        { "LEFT_HANDLE", "RIGHT_HANDLE", COL_VOLUMES, {}, "0.10 0.058 0.0", "0.100 0.000 0.000" },
        { "RIGHT_HANDLE", "LEFT_HANDLE", COL_VOLUMES, {}, "-0.10 0.058 0.0", "-0.100 0.000 0.000", true },
        { "BELLY", "", COL_VOLUMES, {}, "0 0.04 0.028", "0.000 0.094 0.028" },
        { "PELVIS", "", COL_VOLUMES, {}, "0 -0.02 -0.01", "0.000 0.095 0.030" },
        { "BUTT", "", COL_VOLUMES, {}, "0 -0.1 -0.06", "0.000 0.000 -0.100" },
        { "L_UPPER_ARM", "R_UPPER_ARM", COL_VOLUMES, {}, "0.12 0.01 0.0", "0.130 -0.003 0.000" },
        { "R_UPPER_ARM", "L_UPPER_ARM", COL_VOLUMES, {}, "-0.12 0.01 0.0", "-0.130 -0.003 0.000", true },
        { "L_LOWER_ARM", "R_LOWER_ARM", COL_VOLUMES, {}, "0.1 0.0 0.0", "0.100 -0.001 0.000" },
        { "R_LOWER_ARM", "L_LOWER_ARM", COL_VOLUMES, {}, "-0.1 0.0 0.0", "-0.100 -0.001 0.000", true },
        { "L_HAND", "R_HAND", COL_VOLUMES, {}, "0.05 0.0 0.01", "0.049 -0.001 0.005" },
        { "R_HAND", "L_HAND", COL_VOLUMES, {}, "-0.05 0.0 0.01", "-0.049 -0.001 0.005", true },
        { "L_UPPER_LEG", "R_UPPER_LEG", COL_VOLUMES, {}, "-0.05 -0.22 -0.02", "0.000 -0.200 0.000" },
        { "R_UPPER_LEG", "L_UPPER_LEG", COL_VOLUMES, {}, "0.05 -0.22 -0.02", "0.000 -0.200 0.000", true },
        { "L_LOWER_LEG", "R_LOWER_LEG", COL_VOLUMES, {}, "0.0 -0.2 -0.02", "0.000 -0.150 -0.010" },
        { "R_LOWER_LEG", "L_LOWER_LEG", COL_VOLUMES, {}, "0.0 -0.2 -0.02", "0.000 -0.150 -0.010", true },
        { "L_FOOT", "R_FOOT", COL_VOLUMES, {}, "0.0 -0.041 0.077", "0.000 -0.026 0.089" },
        { "R_FOOT", "L_FOOT", COL_VOLUMES, {}, "0.0 -0.041 0.077", "0.000 -0.026 0.089", true },
    };
    
public:
    /// <summary>
    /// Get a PoserJoint case-insensitive-matching the supplied name.
    /// </summary>
    /// <param name="jointName">The name of the joint to match.</param>
    /// <returns>The matching joint if found, otherwise nullptr</returns>
    const FSPoserJoint* getPoserJointByName(const std::string& jointName) const;

    /// <summary>
    /// Get a PoserJoint case-insensitive-matching the supplied name.
    /// </summary>
    /// <param name="jointNumber">The name of the joint to match.</param>
    /// <returns>The matching joint if found, otherwise nullptr</returns>
    const FSPoserJoint* getPoserJointByNumber(LLVOAvatar* avatar, const S32 jointNumber) const;

    /// <summary>
    /// Get a PoserJoint by its LLJoint number.
    /// </summary>
    /// <param name="jointNumber">The name of the joint to match.</param>
    /// <returns>The matching joint if found, otherwise nullptr</returns>
    bool tryGetJointNumber(LLVOAvatar* avatar, const FSPoserJoint &poserJoint, S32& jointNumber);

    /// <summary>
    /// Tries to start posing the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to begin posing.</param>
    /// <returns>True if the avatar was able to begin posing, otherwise false.</returns>
    bool tryPosingAvatar(LLVOAvatar* avatar);

    /// <summary>
    /// Stops posing the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to stop posing.</param>
    void stopPosingAvatar(LLVOAvatar* avatar);

    /// <summary>
    /// Determines if the supplied avatar is being posed by this.
    /// </summary>
    /// <param name="avatar">The avatar to query posing status for.</param>
    /// <returns>True if this is posing the supplied avatar, otherwise false.</returns>
    bool isPosingAvatar(LLVOAvatar* avatar) const;

    /// <summary>
    /// Determines whether the supplied PoserJoint for the supplied avatar is being posed.
    /// </summary>
    /// <param name="avatar">The avatar having the joint to which we refer.</param>
    /// <param name="joint">The joint being queried for.</param>
    /// <returns>True if this is joint is being posed for the supplied avatar, otherwise false.</returns>
    bool isPosingAvatarJoint(LLVOAvatar* avatar, const FSPoserJoint& joint);

    /// <summary>
    /// Determines whether the supplied PoserJoint for the supplied avatar has been modified this session, even if all change has been reverted.
    /// </summary>
    /// <param name="avatar">The avatar having the joint to which we refer.</param>
    /// <param name="joint">The joint being queried for.</param>
    /// <returns>True if this is joint has been changed while posing even if the change has been reverted or undone, otherwise false.</returns>
    bool hasJointBeenChanged(LLVOAvatar* avatar, const FSPoserJoint& joint);

    /// <summary>
    /// Sets whether the supplied PoserJoint for the supplied avatar should be posed.
    /// </summary>
    /// <param name="avatar">The avatar having the joint to which we refer.</param>
    /// <param name="joint">The joint being queried for.</param>
    /// <param name="posing">Whether the joint should be posed, or not.</param>
    /// <remarks>
    /// If this is not posing the joint, then it is free to be posed by other things.
    /// </remarks>
    void setPosingAvatarJoint(LLVOAvatar* avatar, const FSPoserJoint& joint, bool shouldPose);

    /// <summary>
    /// Resets the supplied PoserJoint to the position it had when poser was started.
    /// </summary>
    /// <param name="avatar">The avatar having the joint to which we refer.</param>
    /// <param name="joint">The joint with the position to reset.</param>
    /// <param name="style">The style to apply the reset with; if a style that support more than one joint, more that one joint will be reset.</param>
    void resetJoint(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneDeflectionStyles style);

    /// <summary>
    /// Gets the position of a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is being queried.</param>
    /// <param name="joint">The joint to determine the position for.</param>
    /// <returns>The position of the requested joint, if determinable, otherwise a default vector.</returns>
    LLVector3 getJointPosition(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Moves a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be moved.</param>
    /// <param name="joint">The joint to move.</param>
    /// <param name="positionDelta">The change in position, relative to the parent joint.</param>
    /// <param name="frame">The selected reference frame (currently unused).</param>
    /// <param name="style">Any ancilliary action to be taken with the change to be made.</param>
    void setJointPosition(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& positionDelta, E_PoserReferenceFrame frame,
                          E_BoneDeflectionStyles style);

    /// <summary>
    /// Gets the rotation of a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is being queried.</param>
    /// <param name="joint">The joint to determine the rotation for.</param>
    /// <param name="translation">The joint to determine the rotation for.</param>
    /// <param name="negation">The style of negation to dis-apply to the get.</param>
    /// <param name="rotType">The type of rotation to get from the supplied joint for the supplied avatar.</param>
    /// <returns>The rotation of the requested joint, if determinable, otherwise a default vector.</returns>
    LLVector3 getJointRotation(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneAxisTranslation translation, S32 negation) const;

    /// <summary>
    /// Gets the rotation of a joint for the supplied avatar for export.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is being queried.</param>
    /// <param name="joint">The joint to determine the rotation for.</param>
    /// <param name="lockWholeAvatar">Whether the whole avatar should be rotation/position locked in the BVH export.</param>
    /// <returns>The rotation of the requested joint for export.</returns>
    /// <remarks>
    /// The BVH export format requires some minimal amount of rotation so it animates the joint on upload.
    /// The WHOLEAVATAR joint (mPelvis) never exports as 'free'.
    /// </remarks>
    LLVector3 getJointExportRotation(LLVOAvatar* avatar, const FSPoserJoint& joint, bool lockWholeAvatar) const;

    /// <summary>
    /// Determines whether a BVH export of the current pose would animate the supplied collision volume.
    /// </summary>
    /// <param name="avatar">The avatar whose collision volume is being queried.</param>
    /// <param name="joint">The collision volume to query.</param>
    /// <returns>True if the poser's changes are large enough for llbvhloader.cpp to keep the volume, otherwise false.</returns>
    bool exportWillAnimateCollisionVolume(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Gets the position and rotation of a collision volume for export.
    /// </summary>
    /// <param name="avatar">The avatar whose collision volume is being queried.</param>
    /// <param name="joint">The collision volume to get the values for.</param>
    /// <param name="skeleton">The default skeleton, as supplied by LLAvatarAppearance::getJointMatricesAndHierarhy().</param>
    /// <param name="includeUserChanges">Whether to apply the poser's changes to the default values.</param>
    /// <param name="position">The position, relative to the parent joint.</param>
    /// <param name="rotation">The rotation, as Euler angles in radians.</param>
    /// <returns>True if the values could be determined, otherwise false and the outputs are unchanged.</returns>
    /// <remarks>
    /// The values are built only from the skeleton defaults and the poser's own changes, never from the live joint.
    /// The live joint may include the effect of other animations, which must not be copied into an export.
    /// </remarks>
    bool tryGetCollisionVolumeExportVectors(LLVOAvatar* avatar, const FSPoserJoint& joint, const std::vector<LLJointData>& skeleton,
                                            bool includeUserChanges, LLVector3* position, LLVector3* rotation) const;

    /// <summary>
    /// Gets the rotation suitable for the Manip gimbal for the supplied avatar and joint.
    /// </summary>
    /// <param name="avatar">The avatar having the Manip gimbal placed upon it.</param>
    /// <param name="joint">The joint on the avatar where the manip should be placed.</param>
    /// <param name="frame">The frame of reference for the gimbal.</param>
    /// <returns>The rotation to set the gimbal to.</returns>
    LLQuaternion getManipGimbalRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, E_PoserReferenceFrame frame);

    /// <summary>
    /// Sets the rotation of a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be set.</param>
    /// <param name="joint">The joint to set.</param>
    /// <param name="absRotation">The absolute rotation to apply to the joint, if appropriate.</param>
    /// <param name="deltaRotation">The delta of rotation to apply to the joint, if appropriate.</param>
    /// <param name="style">Any ancilliary action to be taken with the change to be made.</param>
    /// <param name="translation">The axial translation form the supplied joint.</param>
    /// <param name="negation">The style of negation to apply to the set.</param>
    /// <param name="resetBaseRotationToZero">Whether to set the base rotation to zero on setting the rotation.</param>
    /// <param name="rotationStyle">Whether to apply the supplied rotation as a delta to the supplied joint.</param>
    void setJointRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& absRotation, const LLVector3& deltaRotation,
                          E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, E_BoneAxisTranslation translation, S32 negation,
                          bool resetBaseRotationToZero, E_RotationStyle rotationStyle);

    /// <summary>
    /// Gets the scale of a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is being queried.</param>
    /// <param name="joint">The joint to determine the scale for.</param>
    /// <returns>The scale of the requested joint, if determinable, otherwise a default vector.</returns>
    LLVector3 getJointScale(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Sets the scale of a joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be set.</param>
    /// <param name="joint">The joint to set.</param>
    /// <param name="scale">The scale to set the joint to.</param>
    /// <param name="frame">The frame to translate the position to.</param>
    /// <param name="style">Any ancilliary action to be taken with the change to be made.</param>
    void setJointScale(LLVOAvatar* avatar, const FSPoserJoint* joint, const LLVector3& scale, E_PoserReferenceFrame frame,
                       E_BoneDeflectionStyles style);

    /// <summary>
    /// Reflects the joint with its opposite if it has one, or just mirror the rotation of itself.
    /// </summary>
    /// <param name="avatar">The avatar whose joint should flip left-right.</param>
    /// <param name="joint">The joint to mirror rotation for.</param>
    void reflectJoint(LLVOAvatar* avatar, const FSPoserJoint* joint);

    /// <summary>
    /// Reflects every joint of the supplied avatar with its opposite if it has one, or mirrors the rotation of the joint if it does not have an opposite.
    /// </summary>
    /// <param name="avatar">The avatar whose pose should flip left-right.</param>
    void flipEntirePose(LLVOAvatar* avatar);

    /// <summary>
    /// Symmetrizes the rotations of the joints from one side of the supplied avatar to the other.
    /// </summary>
    /// <param name="avatar">The avatar to symmetrize.</param>
    /// <param name="rightToLeft">Whether to symmetrize rotations from right to left, otherwise symmetrize left to right.</param>
    void symmetrizeLeftToRightOrRightToLeft(LLVOAvatar* avatar, bool rightToLeft);

    /// <summary>
    /// Recaptures the rotation, position and scale state of the supplied joint for the supplied avatar.
    /// AsDelta variant retains the original base and creates a delta relative to it.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be recaptured.</param>
    /// <param name="joint">The joint to recapture.</param>
    void recaptureJoint(LLVOAvatar* avatar, const FSPoserJoint& joint);

    /// <summary>
    /// Rotates a joint as directed by an in-world manipulator.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be rotated.</param>
    /// <param name="joint">The joint to rotate.</param>
    /// <param name="resetBaseRotationToZero">Whether to set the base rotation to zero on setting the rotation.</param>
    /// <param name="style">Any ancilliary action to be taken with the change to be made.</param>
    /// <param name="frame">The frame of reference of the rotation.</param>
    /// <param name="rotation">The change in rotation of the supplied joint.</param>
    void updateJointRotationFromManip(LLVOAvatar* avatar, const FSPoserJoint* joint, bool resetBaseRotationToZero,
                                      E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, const LLQuaternion& rotation);

    /// <summary>
    /// Starts a new drag of a joint by an in-world manipulator.
    /// The pose is saved on the first following call to updateJointPositionFromManip(...).
    /// </summary>
    void beginJointDrag()
    {
        mJointDrag = FSJointDrag();
        mGesture   = ++mLastGesture; // every change until endJointDrag() is one undo step
    }

    /// <summary>
    /// Ends a drag started with beginJointDrag().
    /// </summary>
    void endJointDrag() { mGesture = 0; }

    /// <summary>
    /// Starts a change to the pose which is to be undone as one step. Every joint changed before the matching endEdit() is
    /// recorded, however it was changed. Calls may be nested: the outermost defines the step. Prefer FSScopedPoseEdit.
    /// </summary>
    /// <param name="avatar">The avatar being edited.</param>
    /// <param name="kind">The kind of edit, to describe it to the user.</param>
    void beginEdit(LLVOAvatar* avatar, E_PoserEditKind kind);

    /// <summary>
    /// Ends a change started with beginEdit().
    /// </summary>
    void endEdit();

    /// <summary>
    /// Gets the history entry which undo or redo, requested at the supplied joints, would apply.
    /// </summary>
    /// <returns>The entry, or null if there is none.</returns>
    const FSPoseHistoryEntry* getNextHistoryEntry(LLVOAvatar* avatar, const std::vector<const FSPoserJoint*>& joints, bool redo) const;

    /// <summary>
    /// Undoes or redoes one step, as requested at the supplied joints.
    /// </summary>
    void undoOrRedo(LLVOAvatar* avatar, const std::vector<const FSPoserJoint*>& joints, bool redo);

    /// Discards the whole undo and redo history of the supplied avatar.
    void clearHistory(LLVOAvatar* avatar);

    /// <summary>
    /// Notes that the pose of the supplied avatar has been saved, so closing needs not save it again.
    /// </summary>
    void markPoseSaved(LLVOAvatar* avatar);

    /// <summary>
    /// Gets the number of net edits made to the pose of the supplied avatar which have not been saved.
    /// </summary>
    /// <returns>Zero if the avatar is not being posed, or its pose is as it was when last saved; otherwise the count of its edits.</returns>
    size_t getUnsavedEditCount(LLVOAvatar* avatar) const;

    /// <summary>
    /// Moves a joint as directed by an in-world manipulator, during a drag started with beginJointDrag().
    /// </summary>
    /// <param name="avatar">The avatar whose joint is to be moved.</param>
    /// <param name="joint">The joint to move.</param>
    /// <param name="resetBaseRotationToZero">Whether to set the base rotation to zero on setting any rotation.</param>
    /// <param name="style">Any ancilliary action to be taken with the change to be made.</param>
    /// <param name="frame">The frame of reference of the movement.</param>
    /// <param name="offset">The total world-referenced movement of the joint since the drag started.</param>
    /// <remarks>
    /// Every call solves from the pose saved at the start of the drag. So the result does not depend on how far the
    /// displayed skeleton has eased toward earlier changes, and a movement which can't be made loses nothing.
    /// </remarks>
    void updateJointPositionFromManip(LLVOAvatar* avatar, const FSPoserJoint* joint, bool resetBaseRotationToZero,
                                      E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, const LLVector3& offset);

    /// <summary>
    /// Sets all of the joint rotations of the supplied avatar to zero.
    /// </summary>
    /// <param name="avatar">The avatar whose joint rotations should be set to zero.</param>
    void setAllAvatarStartingRotationsToZero(LLVOAvatar* avatar);

    /// <summary>
    /// Determines if the supplied joint has a base rotation of zero.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the supplied joint has a 'base' rotation of zero (thus user-supplied change only), otherwise false.</returns>
    bool userSetBaseRotationToZero(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Gets whether the supplied joints position will be set in an export.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the export will 'lock' the joint, otherwise false.</returns>
    /// <remarks>
    /// BVH import leaves a joint 'free' if its rotation is less than something arbitrary.
    /// </remarks>
    bool exportRotationWillLockJoint(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Gets whether the supplied joint for the supplied avatar is rotationally locked to the world.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the joint is maintaining a fixed-rotation in world, otherwise false.</returns>
    bool getRotationIsWorldLocked(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Sets the world-rotation-lock status for supplied joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <param name="newState">The lock state to apply.</param>
    void setRotationIsWorldLocked(LLVOAvatar* avatar, const FSPoserJoint& joint, bool newState);

    /// <summary>
    /// Gets whether the supplied joint is one whose position may be pinned: a wrist, an ankle, the head or the end of a finger.
    /// </summary>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the joint may be pinned, otherwise false.</returns>
    /// <remarks>
    /// These are the joints at the end of a two-bone limb with a hinge in the middle, which is what the limb solver handles.
    /// </remarks>
    static bool jointIsPinnable(const FSPoserJoint& joint);

    /// <summary>
    /// Gets whether the supplied joint for the supplied avatar is pinned to a place in the world.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the joint is pinned, otherwise false.</returns>
    bool getJointIsPinned(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Pins the supplied joint at the position it has now. Whenever other joints change, its limb is re-posed to keep it there.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to pin; the joint, its parent and its grandparent must all be posed.</param>
    /// <returns>True if the joint is now pinned, otherwise false.</returns>
    bool pinJoint(LLVOAvatar* avatar, const FSPoserJoint& joint);

    /// <summary>
    /// Releases the pin on the supplied joint, if it has one.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to release.</param>
    void unpinJoint(LLVOAvatar* avatar, const FSPoserJoint& joint);

    /// <summary>
    /// Releases the pin of any limb which the supplied joint is part of. For use before resetting joints.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint about to be changed.</param>
    /// <param name="style">The deflection style; styles which also change the opposite joint release its limb too.</param>
    void releasePinsOfLimb(LLVOAvatar* avatar, const FSPoserJoint& joint, E_BoneDeflectionStyles style);

    /// <summary>
    /// Releases every pin which changing the supplied joint would move: the pin on the joint itself or on any joint below it.
    /// Pins elsewhere stay.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint about to be changed.</param>
    /// <param name="includeOpposite">Whether the joint's opposite is to be changed too.</param>
    void releasePinsAffectedBy(LLVOAvatar* avatar, const FSPoserJoint& joint, bool includeOpposite);

    /// <summary>
    /// Sets whether pin solving should zero the base rotation of the joints it rotates, as other edits do in BVH mode.
    /// </summary>
    void setSavingToBvh(bool savingToBvh) { mSavingToBvh = savingToBvh; }

    /// <summary>
    /// Releases all of the pins on the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose pins should be released.</param>
    /// <remarks>
    /// For when something sets the pose wholesale (such as loading a pose); a pin would drag the limb back to its old place.
    /// </remarks>
    void clearAllPins(LLVOAvatar* avatar);

    /// <summary>
    /// Gets whether the supplied joint for the supplied avatar has been mirrored.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>True if the joint is maintaining a fixed-rotation in world, otherwise false.</returns>
    bool getRotationIsMirrored(LLVOAvatar* avatar, const FSPoserJoint& joint) const;

    /// <summary>
    /// Sets the mirrored status for supplied joint for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <param name="newState">The mirror state to apply.</param>
    void setRotationIsMirrored(LLVOAvatar* avatar, const FSPoserJoint& joint, bool newState);

    /// <summary>
    /// Determines if the kind of save to perform should be a 'delta' save, or a complete save.
    /// </summary>
    /// <param name="avatar">The avatar whose pose-rotations are being considered for saving.</param>
    /// <returns>True if the save should save only 'deltas' to the rotation, otherwise false.</returns>
    /// <remarks>
    /// A save of the rotation 'deltas' facilitates a user saving their changes to an existing animation.
    /// Thus the save represents 'nothing other than the changes the user made', to some other pose which they may have limited rights to.
    /// </remarks>
    bool allBaseRotationsAreZero(LLVOAvatar* avatar) const;

    /// <summary>
    /// Tries to get the rotation, position and scale changes from initial conditions, to save in some export container.
    /// </summary>
    /// <param name="avatar">The avatar whose pose is being considered for saving.</param>
    /// <param name="joint">The joint we are considering the save for.</param>
    /// <param name="rot">The quaternion to store the rotation to save in.</param>
    /// <param name="pos">The vector to store the position to save in.</param>
    /// <param name="scale">The vector to store the scale to save in.</param>
    /// <param name="baseRotationIsZero">The bool to store whether the base rotation is zero.</param>
    /// <param name="userSetBaseRotZero">The bool indicating rotation was set to zero by user action.</param>
    /// <returns>True if the joint should be saved, otherwise false.</returns>
    /// <remarks>
    /// Our objective is to protect peoples novel work: the poses created with this, and poses from other sources, such as in-world.
    /// In all scenarios, this yeilds 'deltas' of rotation/position/scale.
    /// The deltas represent the user's novel work, and may be relative to some initial values (as from a pose), or to 'nothing' (such as all rotations == 0, or, the 'T-Pose').
    /// </remarks>
    bool tryGetJointSaveVectors(LLVOAvatar* avatar, const FSPoserJoint& joint, LLVector3* rot, LLVector3* pos, LLVector3* scale,
                                bool* baseRotationIsZero, bool* userSetBaseRotZero);

    /// <summary>
    /// Loads a joint rotation for the supplied joint on the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to load the rotation for.</param>
    /// <param name="joint">The joint to load the rotation for.</param>
    /// <param name="setBaseToZero">Whether to start from a zero base rotation.</param>
    /// <param name="userSetBaseToZero">Whether the user has set zero base rotation, such as by editing when BVH export enabled.</param>
    /// <param name="rotation">The rotation to load.</param>
    /// <param name="discardHistory">Whether to discard the joint's undo history; keep it when the load is itself recorded as an edit.</param>
    /// <remarks>
    /// All rotations we load are deltas to the current rotation the supplied joint has.
    /// Whether the joint already has a rotation because some animation is playing,
    /// or whether its rotation is zero, the result is always the same: just 'add' the supplied rotation to the existing rotation.
    /// </remarks>
    void loadJointRotation(LLVOAvatar* avatar, const FSPoserJoint* joint, bool setBaseToZero, bool userSetBaseToZero, LLVector3 rotation,
                           bool discardHistory = true);

    /// <summary>
    /// Loads a joint position for the supplied joint on the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to load the position for.</param>
    /// <param name="joint">The joint to load the position for.</param>
    /// <param name="loadPositionAsDelta">Whether to the supplied position as a delta to the current position, or not.</param>
    /// <param name="position">The Position to apply to the supplied joint.</param>
    /// <remarks>
    /// A position is saved as an absolute if the user created the pose from 'scratch' (at present the 'T-Pose').
    /// Otherwise the position is saved as a delta.
    /// The primary purpose is aesthetic: the numbers inside of a 'delta save file' have 'zeros everywhere'.
    /// A delta-save thus accurately reflects what the user changed, and not what the original pose is.
    /// 'Legacy' (pre save format version-4) poses we expect to load as absolutes.
    /// </remarks>
    void loadJointPosition(LLVOAvatar* avatar, const FSPoserJoint* joint, bool loadPositionAsDelta, LLVector3 position);

    /// <summary>
    /// Loads a joint scale for the supplied joint on the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to load the scale for.</param>
    /// <param name="joint">The joint to load the scale for.</param>
    /// <param name="loadScaleAsDelta">Whether to the supplied scale as a delta to the current scale, or not.</param>
    /// <param name="scale">The scale to apply to the supplied joint.</param>
    /// <remarks>
    /// A scale is saved as an absolute if the user created the pose from 'scratch' (at present the 'T-Pose').
    /// Otherwise the scale is saved as a delta.
    /// The primary purpose is somewhat aesthetic: the numbers inside of a 'pose modification XML' has zeros everywhere.
    /// A delta-save thus accurately reflects what the user changed, and not what the original creator of the modified pose specified.
    /// </remarks>
    void loadJointScale(LLVOAvatar* avatar, const FSPoserJoint* joint, bool loadScaleAsDelta, LLVector3 scale);

    /// <summary>
    /// Loads the posing state (base rotations) to the supplied avatars posing-motion, from the supplied record.
    /// </summary>
    /// <param name="avatar">That avatar whose posing state should be loaded.</param>
    /// <param name="ignoreOwnership">Whether to ignore ownership. For use when reading a local file.</param>
    /// <param name="pose">The record to read the posing state from.</param>
    /// <returns>True if the pose loaded successfully, otherwise false.</returns>
    /// <remarks>
    /// When a save embeds animations that need to be restored at a certain time,
    /// it can take several frames for the animation to be loaded and ready.
    /// It may therefore be necessary to attempt this several times.
    /// </remarks>
    bool loadPosingState(LLVOAvatar* avatar, bool ignoreOwnership, LLSD pose);

    /// <summary>
    /// Applies the posing states to the posing motion for the supplied avatar.
    /// </summary>
    /// <param name="avatar">That avatar whose posing state should be loaded.</param>
    /// <returns>True if the state applied successfully, otherwise false.</returns>
    bool applyStatesToPosingMotion(LLVOAvatar* avatar);

    /// <summary>
    /// Adds the posing state for the supplied avatar to the supplied record.
    /// </summary>
    /// <param name="avatar">That avatar whose posing state should be written.</param>
    /// <param name="ignoreOwnership">Whether to ignore ownership while saving.</param>
    /// <param name="saveRecord">The record to write the posing state to.</param>
    void savePosingState(LLVOAvatar* avatar, bool ignoreOwnership, LLSD* saveRecord);

    /// <summary>
    /// Purges and recaptures the pose state for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar whose pose state is to be recapture.</param>
    /// <param name="jointsRecaptured">The joints which were recaptured.</param>
    void updatePosingState(LLVOAvatar* avatar, const std::vector<const FSPoserAnimator::FSPoserJoint*>& jointsRecaptured);

    /// <summary>
    /// Traverses the joints and applies reversals to the base rotations if needed.
    /// </summary>
    /// <param name="posingMotion">The posing motion whose pose states require updating.</param>
    /// <remarks>
    /// Required after restoring a diff. The base rotations will be in their original arrangment.
    /// </remarks>
    void applyJointMirrorToBaseRotations(FSPosingMotion* posingMotion);

  private:
    /// <summary>
    /// The state of a joint when a manipulator drag started.
    /// </summary>
    struct FSDragJoint
    {
        FSJointPose* pose = nullptr;
        LLQuaternion startPublicRotation;
        LLQuaternion startRotation;
        LLVector3    startPosition;
        LLQuaternion displayedRotation; // only meaningful between showDragStartPose() and restoreDisplayedPose()
        LLVector3    displayedPosition; // as above
    };

    /// <summary>
    /// The state of a manipulator drag.
    /// </summary>
    struct FSJointDrag
    {
        FSPosingMotion*          posingMotion = nullptr; // null until the starting pose is saved
        std::string              jointName;
        LLVector3                appliedOffset; // for joints which move by themselves
        std::vector<FSDragJoint> joints;
    };

    /// <summary>
    /// Saves the pose at the start of a drag.
    /// </summary>
    /// <param name="posingMotion">The posing motion.</param>
    /// <param name="movedJoint">The joint being dragged.</param>
    /// <param name="resetBaseRotationToZero">Whether the base rotations of the joints to be rotated should be zeroed.</param>
    void saveDragStartPose(FSPosingMotion* posingMotion, LLJoint* movedJoint, bool resetBaseRotationToZero);

    /// <summary>
    /// Sets the skeleton to the pose saved at the start of the drag, so that world positions and rotations may be read from it.
    /// </summary>
    void showDragStartPose();

    /// <summary>
    /// Returns the skeleton to how it was before showDragStartPose().
    /// </summary>
    void restoreDisplayedPose();

    /// <summary>
    /// Returns the rotation of a joint to its value at the start of the drag.
    /// </summary>
    /// <param name="jointPose">The joint to restore.</param>
    void restoreDragStartRotation(FSJointPose* jointPose);

    /// <summary>
    /// Restores the starting rotation of the first world-locked descendants of the supplied joint.
    /// </summary>
    /// <param name="joint">The joint whose descendants may be world-locked.</param>
    /// <param name="posingMotion">The posing motion.</param>
    void restoreDragStartRotationOfLockedDescendants(const FSPoserJoint& joint, FSPosingMotion* posingMotion);

    /// <summary>
    /// Moves a joint from where it was at the start of the drag.
    /// Requires the skeleton to be showing the starting pose.
    /// </summary>
    void moveJointFromDragStart(LLVOAvatar* avatar, FSPosingMotion* posingMotion, LLJoint* movedJoint, bool resetBaseRotationToZero,
                                E_BoneDeflectionStyles style, E_PoserReferenceFrame frame, const LLVector3& offset);

    /// <summary>
    /// Whether the BVH saving option is on; see setSavingToBvh().
    /// </summary>
    bool mSavingToBvh{ false };

    /// <summary>
    /// Determines whether the named joint is part of the limb which ends at the named pinnable joint.
    /// </summary>
    bool pinnedLimbContains(LLVOAvatar* avatar, const std::string& pinnedJointName, const std::string& jointName) const;

    /// <summary>
    /// The edit between beginEdit() and endEdit().
    /// </summary>
    struct FSEditInProgress
    {
        S32                                    depth        = 0;
        FSPosingMotion*                        posingMotion = nullptr;
        FSPoseHistoryEntry                     entry;
        std::vector<FSJointPose::FSJointState> before;
        std::map<size_t, LLVector3>            pinsBefore;
    };

    FSEditInProgress mEdit;
    U32              mGesture{ 0 };
    U32              mLastGesture{ 0 };

    /// <summary>
    /// Records that the user is editing the supplied joint, as part of the current edit.
    /// </summary>
    void noteEditedJoint(const FSPoserJoint& joint);

    static std::vector<FSJointPose::FSJointState> captureStates(FSPosingMotion* posingMotion);
    static std::map<size_t, LLVector3>            capturePins(FSPosingMotion* posingMotion);
    std::set<size_t> getJointIndexes(FSPosingMotion* posingMotion, const std::vector<const FSPoserJoint*>& joints) const;

    /// <summary>
    /// What a joint was displaying before showTargetPose().
    /// </summary>
    struct FSDisplayedJoint
    {
        LLJoint*     joint = nullptr;
        LLQuaternion rotation;
        LLVector3    position;
    };

    /// <summary>
    /// Sets the joints which determine where the supplied joint is to the pose the user has asked for, rather than where the
    /// animation has eased to so far, so that world positions and rotations may be read from it.
    /// Those are the joint itself and everything above it, and, if a limb's top joint is supplied, the joints between that and any
    /// world-locked joint below it. Showing only these keeps the cost to a handful of joints, not the whole skeleton.
    /// </summary>
    /// <param name="posingMotion">The posing motion.</param>
    /// <param name="displayed">Receives what the joints were showing, for restoreDisplayedJoints().</param>
    /// <param name="tip">The joint whose world position is to be read.</param>
    /// <param name="limbTop">Optional: the highest joint of a limb about to be rotated, whose world-locked descendants are read.</param>
    void showTargetPose(FSPosingMotion* posingMotion, std::vector<FSDisplayedJoint>& displayed, LLJoint* tip, LLJoint* limbTop);

    /// <summary>
    /// Returns the skeleton to how it was before showTargetPose().
    /// </summary>
    void restoreDisplayedJoints(const std::vector<FSDisplayedJoint>& displayed);

    /// <summary>
    /// Re-poses the limb of every pinned joint on the avatar so the joint returns to its pin.
    /// </summary>
    /// <param name="avatar">The avatar to hold the pins of.</param>
    /// <param name="posingMotion">The avatar's posing motion.</param>
    /// <remarks>
    /// Call after anything which may move a pinned joint: it does nothing when no joint is pinned.
    /// </remarks>
    void reapplyPins(LLVOAvatar* avatar, FSPosingMotion* posingMotion);

    /// <summary>
    /// Brings one pinned joint back to its pin, by bending its limb.
    /// </summary>
    /// <param name="avatar">The avatar owning the joint.</param>
    /// <param name="posingMotion">The avatar's posing motion.</param>
    /// <param name="pinnedPose">The pose of the pinned joint.</param>
    void pullPinnedJointToPin(LLVOAvatar* avatar, FSPosingMotion* posingMotion, FSJointPose* pinnedPose);

    /// <summary>
    /// Gets the world position of the supplied joint, in the pose the user has asked for, as a position relative to the avatar's root.
    /// </summary>
    /// <param name="avatar">The avatar owning the joint.</param>
    /// <param name="posingMotion">The avatar's posing motion.</param>
    /// <param name="joint">The joint to get the position of.</param>
    /// <param name="rootRelativePosition">Receives the position.</param>
    /// <returns>True if the position could be found, otherwise false.</returns>
    bool tryGetTargetPositionRelativeToRoot(LLVOAvatar* avatar, FSPosingMotion* posingMotion, const FSPoserJoint& joint,
                                            LLVector3& rootRelativePosition);

    /// <summary>
    /// Moves the pin of the supplied joint to where the joint now is. For when the user drags a pinned joint.
    /// </summary>
    void movePinToJoint(LLVOAvatar* avatar, FSPosingMotion* posingMotion, const FSPoserJoint& joint);

    /// <summary>
    /// Translates the supplied rotation vector from UI to a Quaternion for the bone.
    /// Also performs the axis-swapping and other transformations for up/down/left/right to make sense.
    /// </summary>
    /// <param name="avatar">The avatar whose joint is being manipulated.</param>
    /// <param name="joint">The joint which is being altered.</param>
    /// <param name="frame">The frame of reference the translation should be performed in.</param>
    /// <param name="translation">The axis translation to perform.</param>
    /// <param name="negation">The style of axis-negation.</param>
    /// <param name="rotation">The rotation to translate and transform to quaternion.</param>
    /// <returns>The translated rotation quaternion.</returns>
    LLQuaternion translateRotationToQuaternion(LLVOAvatar* avatar, FSJointPose* joint, E_PoserReferenceFrame frame,
                                               E_BoneAxisTranslation translation, S32 negation, LLVector3 rotation);

    /// <summary>
    /// Translates a bone-rotation quaternion to a vector usable easily on the UI.
    /// </summary>
    /// <param name="translation">The axis translation to perform.</param>
    /// <param name="rotation">The rotation to transform to matrix.</param>
    /// <returns>The rotation vector.</returns>
    LLVector3 translateRotationFromQuaternion(FSJointPose* joint, E_BoneAxisTranslation translation, S32 negation, const LLQuaternion& rotation) const;

    /// <summary>
    /// Creates a posing motion for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to create the posing motion for.</param>
    /// <returns>The posing motion, if created, otherwise nullptr.</returns>
    /// <remarks>
    /// When a pose is created for the avatar, it is 'registered' with their character for use later on.
    /// Thus we start & stop posing the same animation.
    /// </remarks>
    FSPosingMotion* findOrCreatePosingMotion(LLVOAvatar* avatar);

    /// <summary>
    /// Gets the poser posing-motion for the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to get the posing motion for.</param>
    /// <returns>The posing motion if found, otherwise nullptr.</returns>
    FSPosingMotion* getPosingMotion(LLVOAvatar* avatar) const;

    /// <summary>
    /// Determines if the avatar can be used.
    /// </summary>
    /// <param name="avatar">The avatar to test if it is safe to animate.</param>
    /// <returns>True if the avatar is safe to manipulate, otherwise false.</returns>
    bool isAvatarSafeToUse(LLVOAvatar* avatar) const;

    /// <summary>
    /// Gets the depth of descendant joints for the supplied joint.
    /// </summary>
    /// <param name="joint">The joint to determine the depth for.</param>
    /// <param name="depth">The depth of the supplied joint.</param>
    /// <returns>The number of generations of descendents the joint has, if none, then zero.</returns>
    int getChildJointDepth(const FSPoserJoint* joint, S32 depth) const;

    /// <summary>
    /// Derotates the first world-locked child joint to the supplied joint.
    /// </summary>
    /// <param name="joint">The edited joint, whose children may be world-locked.</param>
    /// <param name="posingMotion">The posing motion.</param>
    /// <param name="rotation">The rotation the supplied joint was/is being changed by.</param>
    /// <remarks>
    /// There are two ways to resolve this problem: before the rotation is applied in the PosingMotion (the animation) or after.
    /// If performed after, a feedback loop is created, because you're noting the world-rotation in one frame, then correcting it back to that in another.
    /// This implementation works by applying an opposing-rotation to the locked child joint which is corrected for the relative world-rotations of parent and child.
    /// </remarks>
    void deRotateWorldLockedDescendants(const FSPoserJoint* joint, FSPosingMotion* posingMotion, LLQuaternion rotation);

    /// <summary>
    /// Recursively tests the supplied joint and all its children for their world-locked status, and applies a de-rotation if it is world-locked.
    /// </summary>
    /// <param name="joint">The edited joint, whose children may be world-locked.</param>
    /// <param name="posingMotion">The posing motion.</param>
    /// <param name="parentWorldRot">The world-rotation of the joint that was edited.</param>
    /// <param name="rotation">The rotation the joint was edit is being changed by.</param>
    void deRotateJointOrFirstLockedChild(const FSPoserJoint* joint, FSPosingMotion* posingMotion, LLQuaternion parentWorldRot,
                                         LLQuaternion rotation);

    /// <summary>
    /// Converts the supplied rotation into the desired frame.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="rotation">The rotation to convert.</param>
    /// <param name="frame">The frame to translate the rotation to.</param>
    /// <param name="joint">The joint whose rotation is being changed.</param>
    /// <remarks>
    /// Input rotations have no implicit frame: it's just a rotation and ordinarily applied, inherits the joint's rotational framing.
    /// This method imposes a framing upon the supplied rotation, meaning user input is considered as relative to something like
    /// 'the world', 'avatar pelvis' or the position of the camera relative to the joint.
    /// </remarks>
    LLQuaternion changeToRotationFrame(LLVOAvatar* avatar, const LLQuaternion& rotation, E_PoserReferenceFrame frame, FSJointPose* joint);

    /// <summary>
    /// Determines the rotation about a pivot which aims a joint at its new position.
    /// </summary>
    /// <param name="pivot">The world position of the joint being rotated.</param>
    /// <param name="posC">The world position of the moved joint.</param>
    /// <param name="changeAtC">The world-referenced movement of the moved joint.</param>
    /// <returns>The world-referenced rotation to apply at the pivot.</returns>
    /// <remarks>
    /// It finds the vector of the pivot to the moved joint (vectorAC) before and after movement, then uses
    /// atan2 of the cross and dot products to determine the angle change.
    /// Cross product of the change-vector and AC determines the axis of rotation.
    /// When the parent joint is a hinge, the pivot is the grandparent, and this rotates the entire frame (a triangle)
    /// of joint-parent-grandparent: the first of a 2-part treatment completed by getPlanarRotationAtAandB.
    /// Otherwise the pivot is the parent, and this is the whole treatment.
    /// </remarks>
    LLQuaternion getRotationToAim(const LLVector3& pivot, const LLVector3& posC, const LLVector3& changeAtC);

    /// <summary>
    /// Determines the rotation changes for the grandparent and parent joints to position the child when the parent joint is a hinge.
    /// </summary>
    /// <param name="posA">The world position of the grand-parent joint.</param>
    /// <param name="posB">The world position of the parent joint.</param>
    /// <param name="posC">The world position of the moved joint.</param>
    /// <param name="changeAtC">The world-referenced movement of the moved joint.</param>
    /// <param name="changeAtA">The rotation at the grandparent to extend or retract the moved joint.</param>
    /// <param name="changeAtB">The rotation at the parent to extend or retract the moved joint.</param>
    /// <remarks>
    /// The second of a 2-part treatment to move a joint by changing the rotation of its two parents.
    /// This method calculates rotations at grandparent and parent so that the length AC (grandparent to child) changes.
    /// Both rotations are in the plane created by grandparent-parent-child.
    /// This emulates the behaviour of a 'hinge' joint, like 'flexing' an elbow or knee.
    /// Child movement is along vector AC (grandparent-child), and does not account for 'world movement' differences in C because of changeAtC,
    /// as that is handled by getRotationToAim.
    /// </remarks>
    void getPlanarRotationAtAandB(const LLVector3& posA, const LLVector3& posB, const LLVector3& posC, const LLVector3& changeAtC,
                                  LLQuaternion& changeAtA, LLQuaternion& changeAtB);

    LLQuaternion getQuaternionFromWorldVector(const LLVector3& worldVector);

    /// <summary>
    /// Determines whether the specified parent joint is a hinge joint.
    /// </summary>
    /// <param name="parentJoint">Pointer to the parent joint to check.</param>
    /// <returns>true if the parent joint is a hinge joint; otherwise false.</returns>
    bool parentJointIsHinge(LLJoint* parentJoint);

    /// <summary>
    /// Determines if the supplied joint should move by itself, or if it should be moved by rotating its parent and grandparent.
    /// </summary>
    /// <param name="joint">The joint to test.</param>
    /// <returns>True if the joint should move by itself, otherwise false.</returns>
    bool jointShouldMoveByItself(const LLJoint* joint);

    /// <summary>
    /// Determines if the supplied joint should be moved by rotating its grandparent, with its parent countering that rotation.
    /// </summary>
    /// <param name="joint">The joint to test.</param>
    /// <returns>True for the head and shoulders, otherwise false.</returns>
    bool jointMovesWithGrandParent(const LLJoint* joint);

    /// <summary>
    /// Limits a movement of a joint whose parent is a hinge to a position its parent and grandparent can reach,
    /// while keeping the three joints as a triangle.
    /// </summary>
    /// <param name="posA">The world position of the grand-parent joint.</param>
    /// <param name="posB">The world position of the parent joint.</param>
    /// <param name="posC">The world position of the moved joint.</param>
    /// <param name="posNewC">The world position the moved joint is wanted at.</param>
    /// <returns>The wanted position, moved toward or away from posA as far as needed to be in reach.</returns>
    /// <remarks>
    /// The limits are in proportion to the length of the limb, so they suit fingers as well as arms and legs.
    /// A limb which starts beyond a limit may stay there, but goes no further.
    /// </remarks>
    LLVector3 getReachablePosition(const LLVector3& posA, const LLVector3& posB, const LLVector3& posC, const LLVector3& posNewC);

    /// <summary>
    /// Gets the LLJoint pointer for the supplied FSPoserJoint.
    /// </summary>
    /// <param name="avatar">Pointer to the avatar which owns the joint.</param>
    /// <param name="joint">Pointer to the FSPoserJoint.</param>
    /// <returns>Pointer to the corresponding LLJoint.</returns>
    LLJoint* getJoint(LLVOAvatar* avatar, const FSPoserJoint* joint) const;

    /// <summary>
    /// Maps the avatar's ID to the animation registered to them.
    /// Thus we start/stop the same animation, and get/set the same rotations etc.
    /// Among other things this provides for the 'undo' of changes to shape/position when the poser stops animating someone.
    /// An avatar's animation exists so long as their session does, and there is consideration for renewal (like if they relog/crash and their character is renewed).
    /// Is static, so the animationId is not lost between sessions (such as when the UI floater is closed and reopened).
    /// </summary>
    static std::map<LLUUID, LLAssetID> sAvatarIdToRegisteredAnimationId;

    FSPoseState mPosingState;

    FSJointDrag mJointDrag;
};

/// <summary>
/// Makes every change to a pose during its lifetime one undo step.
/// </summary>
class FSScopedPoseEdit
{
  public:
    FSScopedPoseEdit(FSPoserAnimator& animator, LLVOAvatar* avatar, E_PoserEditKind kind) : mAnimator(animator)
    {
        mAnimator.beginEdit(avatar, kind);
    }
    ~FSScopedPoseEdit() { mAnimator.endEdit(); }

    FSScopedPoseEdit(const FSScopedPoseEdit&)            = delete;
    FSScopedPoseEdit& operator=(const FSScopedPoseEdit&) = delete;

  private:
    FSPoserAnimator& mAnimator;
};

#endif // LL_FSPoserAnimator_H
