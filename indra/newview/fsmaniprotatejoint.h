/**
 * @file fsmaniprotatejoint.h
 * @brief custom manipulator for rotating joints
 *
 * $LicenseInfo:firstyear=2024&license=viewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (c) 2025 Beq Janus @ Second Life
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

#ifndef FS_MANIP_ROTATE_JOINT_H
#define FS_MANIP_ROTATE_JOINT_H

#include "llselectmgr.h"
#include "llmaniprotate.h"
#include "llpointer.h"

class LLJoint;
class LLVOAvatar;  // for LLVOAvatarSelf, etc.

/// <summary>
/// A set of reference frames for presenting the gimbal within.
/// </summary>
typedef enum E_PoserReferenceFrame
{
    POSER_FRAME_BONE   = 0, // frame is the bone the gimbal is centered on
    POSER_FRAME_WORLD  = 1, // frame is world North-South-East-West-Up-Down
    POSER_FRAME_AVATAR = 2, // frame is mPelvis rotation
    POSER_FRAME_CAMERA = 3, // frame is defined by vector of camera position to bone position
} E_PoserReferenceFrame;

/// <summary>
/// The areas of the avatar whose joints can be highlighted for selection.
/// </summary>
typedef enum E_PoserJointArea
{
    POSER_JOINT_AREA_NONE              = -1, // no joints are highlighted
    POSER_JOINT_AREA_BODY              = 0,
    POSER_JOINT_AREA_FACE              = 1,
    POSER_JOINT_AREA_HANDS             = 2,
    POSER_JOINT_AREA_MISC              = 3,
    POSER_JOINT_AREA_COLLISION_VOLUMES = 4,
    POSER_JOINT_AREA_ALL               = 5, // the joints of every area, to preview the marker settings
} E_PoserJointArea;

namespace {
    const F32 AXIS_ONTO_CAM_TOLERANCE = cos( 85.f * DEG_TO_RAD ); // cos() is not constexpr til c++26
    constexpr F32 RADIUS_PIXELS = 100.f;                          // size in screen space
    constexpr S32 CIRCLE_STEPS = 100;
    constexpr F32 CIRCLE_STEP_SIZE = 2.0f * F_PI / CIRCLE_STEPS;
    constexpr F32 SQ_RADIUS = RADIUS_PIXELS * RADIUS_PIXELS;
    constexpr F32 WIDTH_PIXELS = 8;
    constexpr F32 MAX_MANIP_SELECT_DISTANCE = 100.f;
    constexpr F32 SNAP_ANGLE_INCREMENT = 5.625f;
    constexpr F32 SNAP_ANGLE_DETENTE = SNAP_ANGLE_INCREMENT;
    constexpr F32 SNAP_GUIDE_RADIUS_1 = 2.8f;
    constexpr F32 SNAP_GUIDE_RADIUS_2 = 2.4f;
    constexpr F32 SNAP_GUIDE_RADIUS_3 = 2.2f;
    constexpr F32 SNAP_GUIDE_RADIUS_4 = 2.1f;
    constexpr F32 SNAP_GUIDE_RADIUS_5 = 2.05f;
    constexpr F32 SNAP_GUIDE_INNER_RADIUS = 2.f;
    constexpr F32 SELECTED_MANIPULATOR_SCALE = 1.05f;
    constexpr F32 MANIPULATOR_SCALE_HALF_LIFE = 0.07f;
    constexpr S32 VERTICAL_OFFSET = 100;
}

class FSManipRotateJoint : public LLManipRotate
{
    // Used for overriding the natural "up" direction of a joint.
    // if no override is set then the world up direction is used unless the joint is vertical in which case we pick an arbitrary normal
    static std::unordered_map<std::string, LLVector3> sReferenceUpVectors;

    struct BoneAxes
    {
        LLVector3 naturalX;
        LLVector3 naturalY;
        LLVector3 naturalZ;
    };    
    static LLQuaternion computeAlignmentQuat(const BoneAxes& boneAxes);
    static BoneAxes     computeBoneAxes(const LLJoint* joint);

public:
    FSManipRotateJoint(LLToolComposite* composite);
    virtual ~FSManipRotateJoint(); // defined where LLVOAvatar is complete, as releasing mAvatar requires
    static std::string getManipPartString(EManipPart part);

    /// <summary>
    /// Gets the poser's own size setting for the gimbal of a joint, which replaces the viewer-wide handle scaling.
    /// </summary>
    /// <param name="joint">The joint the gimbal is centered on.</param>
    /// <returns>The scale for face or hand joints, otherwise the scale for the body.</returns>
    static F32 getGimbalScale(const LLJoint* joint);

    /// <summary>
    /// Gets the orientation in which to present a manipulator for a joint, including the natural alignment setting.
    /// </summary>
    /// <param name="joint">The joint the manipulator is centered on.</param>
    /// <param name="frame">The reference frame to present the manipulator in.</param>
    /// <returns>The world rotation for the axes of the manipulator.</returns>
    static LLQuaternion getFrameRotation(LLJoint* joint, E_PoserReferenceFrame frame);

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
    /// Specifies which area of the avatar should be highlighted for joint selection.
    /// </summary>
    /// <param name="area">The area of the avatar to highlight.</param>
    void setHighlightArea(E_PoserJointArea area) { mJointAreaSelection = area; };

    /// <summary>
    /// Sets the reference frame for the manipulator.
    /// </summary>
    /// <param name="avatar">The E_PoserReferenceFrame to use.</param>
    void setReferenceFrame(const E_PoserReferenceFrame frame) { mReferenceFrame = frame; };

    // Overrides
    void handleSelect() override;
    bool updateVisiblity() override;
    void render() override;
    void renderNameXYZ(const LLQuaternion& rot);
    bool handleMouseDown(S32 x, S32 y, MASK mask) override;
    bool handleMouseUp(S32 x, S32 y, MASK mask) override;
    void onMouseCaptureLost() override;
    bool handleHover(S32 x, S32 y, MASK mask) override;
    void drag(S32 x, S32 y) override;
    bool isAlwaysRendered() override { return true; }
    void highlightManipulators(S32 x, S32 y) override;
    bool handleMouseDownOnPart(S32 x, S32 y, MASK mask) override; 
    void highlightHoverSpheres(S32 mouseX, S32 mouseY);

protected:
    LLQuaternion dragUnconstrained( S32 x, S32 y );
    LLQuaternion dragConstrained( S32 x, S32 y );
    LLVector3 getConstraintAxis() const { return mConstraintAxis; };
    LLVector3 setConstraintAxis();

    // Instead of selecting an LLViewerObject, we have a single joint
    LLJoint*     mJoint        = nullptr;
    // Held so that the avatar, and so its joints, outlive any use of them here, even once dead
    LLPointer<LLVOAvatar> mAvatar;
    // We'll store the joint's original rotation for reference
    LLQuaternion mSavedJointRot;
    LLJoint * mHighlightedJoint = nullptr;
    F32       mHighlightedPartDistance = 0.f;
    LLVector3 mLastEuler = LLVector3::zero; // last euler angles in degrees
    LLVector3 mInitialIntersection;  // The initial point on the manipulator’s sphere (in agent space)
    const std::vector<std::string_view> getSelectableJoints(E_PoserJointArea area);
    const F32                           getJointHintSizeMultiplier(E_PoserJointArea area);

private:
    bool isMouseOverJoint(S32 mouseX, S32 mouseY, const LLVector3& jointWorldPos, F32 jointRadius, F32& outDistanceFromCamera, F32& outDistanceFromCenter) const;

    // Joints are always in the world, so these are used instead of the LLManipRotate equivalents, which give a
    // HUD ray while the viewer's selection is, or was last, a HUD attachment.
    static void      jointMouseToRay(S32 x, S32 y, LLVector3& ray_pt, LLVector3& ray_dir);
    static LLVector3 intersectMouseWithJointSphere(S32 x, S32 y, const LLVector3& sphere_center, F32 sphere_radius);

    static const std::vector<std::string_view> sSelectableBodyJoints;
    static const std::vector<std::string_view> sSelectableFaceJoints;
    static const std::vector<std::string_view> sSelectableHandJoints;
    static const std::vector<std::string_view> sSelectableMiscJoints;
    static const std::vector<std::string_view> sSelectableCollisionVolumes;
    static const F32                           sHintSphereRadius;
    // Pairs of face joints to draw lines between, outlining the features of the face.
    static const std::vector<std::pair<std::string_view, std::string_view>> sFaceContourLines;

    // A selectable joint, with the size and depth of the marker drawn for it.
    struct JointMarker
    {
        LLJoint*         joint;
        E_PoserJointArea area;
        LLVector3        position;    // agent space: the joint, or the end of its bone for lips and eyelids
        F32              cameraDepth; // distance along the camera's view axis
        F32              nearness;    // 0 for the rear of the joints in this area, 1 for the front
        F32              radius;      // used both to draw the marker and to detect the mouse over it
    };

    /// <summary>
    /// Gets the markers for the selectable joints, ordered farthest from the camera first.
    /// </summary>
    std::vector<JointMarker> getSortedJointMarkers();

    /// <summary>
    /// Draws lines between the joint markers: contours for the face, otherwise
    /// from each joint to its nearest ancestor which has a marker in the same area.
    /// </summary>
    /// <param name="markers">The markers to connect.</param>
    void renderJointLines(const std::vector<JointMarker>& markers);

    // Structure holding parameters needed to render one manipulator ring.
    struct RingRenderParams
    {
        EManipPart part;             // e.g. LL_ROT_Z, LL_ROT_Y, LL_ROT_X, etc.
        LLVector4 targetScale;       // Target scale for mManipulatorScales for this part.
        F32 extraRotateAngle;        // Extra rotation angle (in degrees) to apply.
        LLVector3 extraRotateAxis;   // Axis for the extra rotation.
        int scaleIndex;              // Which component of mManipulatorScales to use (0: X, 1: Y, 2: Z, 3: Roll).
    };

    static const std::unordered_map<EManipPart, RingRenderParams> sRingParams;
    void updateManipulatorScale(EManipPart part, LLVector4& scales);
    void renderActiveRing( F32 radius, F32 width, const LLColor4& front_color, const LLColor4& back_color);
    void renderManipulatorRings(const LLVector3& center, const LLQuaternion& finalAlignment);

    void renderCenterCircle(const F32 radius, const LLColor4& normal_color = LLColor4(0.7f,0.7f,0.7f,0.2f), const LLColor4& highlight_color = LLColor4(0.8f,0.8f,0.8f,0.3f));
    void renderCenterSphere(const F32 radius, const LLColor4& normal_color = LLColor4(0.7f,0.7f,0.7f,0.2f), const LLColor4& highlight_color = LLColor4(0.8f,0.8f,0.8f,0.3f));
    void renderRingPass(const RingRenderParams& params, float radius, float width, int pass);
    void renderAxes(const LLVector3& center, F32 size, const LLQuaternion& rotation);

    bool isAvatarAndJointSafeToUse();
    bool isAvatarSafeToUse();
    bool isJointSafeToUse();

    LLQuaternion getSelectedJointWorldRotation();
    // The orientation of the gimbal, for the reference frame and alignment in use
    LLQuaternion getGimbalRotation() { return getFrameRotation(mJoint, mReferenceFrame); };

    F32                   mLastAngle = 0.f;
    LLVector3             mConstraintAxis;
    E_PoserReferenceFrame mReferenceFrame = POSER_FRAME_BONE;
    LLQuaternion          mLastSetRotation;
    bool                  mVisible            = true;
    E_PoserJointArea      mJointAreaSelection = POSER_JOINT_AREA_NONE;
};

#endif // FS_MANIP_ROTATE_JOINT_H
