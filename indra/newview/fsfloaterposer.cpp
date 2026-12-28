/**
 * @file fsfloaterposer.cpp
 * @brief View Model for posing your (and other) avatar(s).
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

#include "fsfloaterposer.h"
#include "fsposeranimator.h"
#include "fsvirtualtrackpad.h"
#include "glm/mat4x4.hpp"
#include "lljointdata.h"
#include "llagent.h"
#include "llappviewer.h"
#include "llavatarnamecache.h"
#include "llcheckboxctrl.h"
#include "llcommonutils.h"
#include "llcontrolavatar.h"
#include "llfloaterreg.h"
#include "lldiriterator.h"
#include "llinventoryfunctions.h"
#include "llloadingindicator.h"
#include "llmutelist.h"
#include "llnotificationsutil.h"
#include "llscrolllistctrl.h"
#include "llselectmgr.h"
#include "llsdserialize.h"
#include "llsliderctrl.h"
#include "llstring.h"
#include "lltabcontainer.h"
#include "lltoolcomp.h"
#include "llviewercontrol.h"
#include "llviewerobject.h"
#include "llviewerregion.h"
#include "llviewerwindow.h"
#include "llvoavatarself.h"
#include "llwindow.h"
#include "v4color.h"

#include <algorithm>
#include <cctype>
#include <set>

namespace
{
constexpr char             POSE_INTERNAL_FORMAT_FILE_MASK[]    = "*.xml";
constexpr char             POSE_INTERNAL_FORMAT_FILE_EXT[]     = ".xml";
constexpr char             POSE_EXTERNAL_FORMAT_FILE_EXT[]     = ".bvh";
constexpr char             POSE_SAVE_SUBDIRECTORY[]            = "poses";
constexpr std::string_view POSE_PRESETS_HANDS_SUBDIRECTORY     = "hand_presets";
constexpr std::string_view POSE_PRESETS_FACE_SUBDIRECTORY      = "face_presets";
constexpr char             XML_LIST_HEADER_STRING_PREFIX[]     = "header_";
constexpr char             XML_LIST_TITLE_STRING_PREFIX[]      = "title_";
constexpr char             XML_JOINT_TRANSFORM_STRING_PREFIX[] = "joint_transform_";
constexpr char             XML_JOINT_FRAME_TRANSFORM_PREFIX[]  = "joint_frame_";
constexpr char             XML_JOINT_DELTAROT_STRING_PREFIX[]  = "joint_delta_rotate_";
constexpr char             BVH_JOINT_TRANSFORM_STRING_PREFIX[] = "bvh_joint_transform_";
constexpr std::string_view POSER_TRACKPAD_SENSITIVITY_SAVE_KEY = "FSPoserTrackpadSensitivity";
constexpr std::string_view POSER_STOPPOSINGWHENCLOSED_SAVE_KEY = "FSPoserStopPosingWhenClosed";
constexpr std::string_view POSER_AUTOSAVEWHENCLOSED_SAVE_KEY   = "FSPoserAutoSaveWhenClosed";
constexpr char             AUTOSAVE_FILE_PREFIX[]              = "Autosave - ";
constexpr size_t           AUTOSAVE_MINIMUM_EDITS              = 3;  // fewer net edits than this are not worth keeping
constexpr size_t           AUTOSAVE_MAXIMUM_FILES              = 10; // the oldest beyond this are removed
constexpr char             ANIMESH_PLACEHOLDER_NAME[]          = "Animesh"; // until the sim gives the name of an object
constexpr F64              OBJECT_NAME_RETRY_SECONDS           = 15.0;      // how long to wait on a reply before asking again
constexpr std::string_view POSER_SAVEEXTERNALFORMAT_SAVE_KEY   = "FSPoserSaveExternalFileAlso";
constexpr std::string_view POSER_SAVECONFIRMREQUIRED_SAVE_KEY  = "FSPoserOnSaveConfirmOverwrite";
constexpr std::string_view POSER_UNLOCKPELVISINBVH_SAVE_KEY    = "FSPoserPelvisUnlockedForBvhSave";
constexpr std::string_view POSER_SHOWBONEHIGHLIGHTS_SAVE_KEY   = "FSManipShowJointMarkers";
constexpr char             ICON_SAVE_OK[]                      = "icon_rotation_is_own_work";
constexpr char             ICON_SAVE_FAILED[]                  = "icon_save_failed_button";

}  // namespace

/// <summary>
/// The amount of deflection 'one unit' on the trackpad translates to in radians.
/// The trackpad ordinarily has a range of +1..-1; multiplied by PI, gives PI to -PI, or all 360 degrees of deflection.
/// </summary>
constexpr F32 NormalTrackpadRangeInRads = F_PI;

FSFloaterPoser::FSFloaterPoser(const LLSD& key) : LLFloater(key)
{
    // Bind requests, other controls are find-and-binds, see postBuild()
    mCommitCallbackRegistrar.add("Poser.RefreshAvatars", [this](LLUICtrl*, const LLSD&) { onAvatarsRefresh(); });
    mCommitCallbackRegistrar.add("Poser.StartStopAnimating", [this](LLUICtrl*, const LLSD&) { onPoseStartStop(); });
    mCommitCallbackRegistrar.add("Poser.ToggleLoadSavePanel", [this](LLUICtrl*, const LLSD&) { onToggleLoadSavePanel(); });
    mCommitCallbackRegistrar.add("Poser.ToggleVisualManipulators", [this](LLUICtrl*, const LLSD&) { onToggleVisualManipulators(); });
    mCommitCallbackRegistrar.add("Poser.ToggleRotationFrame", [this](LLUICtrl* button, const LLSD&) { onToggleRotationFrameButton(button); });
    mCommitCallbackRegistrar.add("Poser.ScrollListJointClick", [this](LLUICtrl*, const LLSD&) { onJointTabSelect(); });

    mCommitCallbackRegistrar.add("Poser.UndoLastRotation", [this](LLUICtrl*, const LLSD&) { onUndoLastChange(); });
    mCommitCallbackRegistrar.add("Poser.RedoLastRotation", [this](LLUICtrl*, const LLSD&) { onRedoLastChange(); });
    mCommitCallbackRegistrar.add("Poser.ToggleMirrorChanges", [this](LLUICtrl*, const LLSD&) { onToggleMirrorChange(); });
    mCommitCallbackRegistrar.add("Poser.ToggleSympatheticChanges", [this](LLUICtrl*, const LLSD&) { onToggleSympatheticChange(); });
    mCommitCallbackRegistrar.add("Poser.AdjustTrackPadSensitivity", [this](LLUICtrl*, const LLSD&) { onAdjustTrackpadSensitivity(); });

    mCommitCallbackRegistrar.add("Poser.PositionSet", [this](LLUICtrl*, const LLSD&) { onPositionSet(); });
    mCommitCallbackRegistrar.add("Poser.SetToTPose", [this](LLUICtrl*, const LLSD&) { onSetAvatarToTpose(); });

    mCommitCallbackRegistrar.add("Poser.Advanced.ScaleSet", [this](LLUICtrl*, const LLSD&) { onScaleSet(); });
    mCommitCallbackRegistrar.add("Poser.UndoLastPosition", [this](LLUICtrl*, const LLSD&) { onUndoLastChange(); });
    mCommitCallbackRegistrar.add("Poser.RedoLastPosition", [this](LLUICtrl*, const LLSD&) { onRedoLastChange(); });
    mCommitCallbackRegistrar.add("Poser.ResetJoint", [this](LLUICtrl*, const LLSD& data) { onResetJoint(data); });

    mCommitCallbackRegistrar.add("Poser.Save", [this](LLUICtrl*, const LLSD&) { onClickPoseSave(); });
    mCommitCallbackRegistrar.add("Pose.Menu", [this](LLUICtrl*, const LLSD& data) { onPoseMenuAction(data); });
    mCommitCallbackRegistrar.add("Poser.BrowseCache", [this](LLUICtrl*, const LLSD&) { onClickBrowsePoseCache(); });
    mCommitCallbackRegistrar.add("Poser.LoadLeftHand", [this](LLUICtrl*, const LLSD&) { onClickLoadLeftHandPose(); });
    mCommitCallbackRegistrar.add("Poser.LoadRightHand", [this](LLUICtrl*, const LLSD&) { onClickLoadRightHandPose(); });
    mCommitCallbackRegistrar.add("Poser.LoadFace", [this](LLUICtrl*, const LLSD&) { onClickLoadFacePose(false); });
    mCommitCallbackRegistrar.add("Poser.LoadFaceSelected", [this](LLUICtrl*, const LLSD&) { onClickLoadFacePose(true); });

    mCommitCallbackRegistrar.add("Poser.FlipPose", [this](LLUICtrl*, const LLSD&) { onClickFlipPose(); });
    mCommitCallbackRegistrar.add("Poser.FlipJoint", [this](LLUICtrl*, const LLSD&) { onClickFlipSelectedJoints(); });
    mCommitCallbackRegistrar.add("Poser.RecaptureSelectedBones", [this](LLUICtrl*, const LLSD&) { onClickRecaptureSelectedBones(); });
    mCommitCallbackRegistrar.add("Poser.TogglePosingSelectedBones", [this](LLUICtrl*, const LLSD&) { onClickToggleSelectedBoneEnabled(); });

    mCommitCallbackRegistrar.add("Poser.CommitSpinner", [this](LLUICtrl* spinner, const LLSD& data) { onCommitSpinner(spinner, data); });
    mCommitCallbackRegistrar.add("Poser.CommitSlider", [this](LLUICtrl* slider, const LLSD& data) { onCommitSlider(slider, data); });
    mCommitCallbackRegistrar.add("Poser.Symmetrize", [this](LLUICtrl*, const LLSD& data) { onClickSymmetrize(data); });

    mLoadPoseTimer = new FSLoadPoseTimer(boost::bind(&FSFloaterPoser::timedReload, this));
}

FSFloaterPoser::~FSFloaterPoser()
{
    // The manipulators outlive the viewer's objects, so must not keep hold of an avatar should onClose() not have run
    FSToolCompPose::getInstance()->setAvatar(nullptr);
    FSToolCompPoseTranslate::getInstance()->setAvatar(nullptr);
}

bool FSFloaterPoser::postBuild()
{
    mAvatarTrackball = getChild<FSVirtualTrackpad>("limb_rotation");
    mAvatarTrackball->setCommitCallback([this](LLUICtrl *, const LLSD &) { onTrackballChanged(); });

    mJointsTabs = getChild<LLTabContainer>("joints_tabs");
    mJointsTabs->setCommitCallback(
        [this](LLUICtrl*, const LLSD&)
        {
            onJointTabSelect();
            setRotationChangeButtons(false, false);
        });

    mAvatarSelectionScrollList = getChild<LLScrollListCtrl>("avatarSelection_scroll");
    mAvatarSelectionScrollList->setCommitOnSelectionChange(true);
    mAvatarSelectionScrollList->setCommitCallback([this](LLUICtrl *, const LLSD &) { onAvatarSelect(); });

    mBodyJointsScrollList = getChild<LLScrollListCtrl>("body_joints_scroll");
    mFaceJointsScrollList = getChild<LLScrollListCtrl>("face_joints_scroll");
    mHandJointsScrollList = getChild<LLScrollListCtrl>("hand_joints_scroll");
    mMiscJointsScrollList = getChild<LLScrollListCtrl>("misc_joints_scroll");
    mCollisionVolumesScrollList = getChild<LLScrollListCtrl>("collision_volumes_scroll");
    mEntireAvJointScroll = getChild<LLScrollListCtrl>("entireAv_joint_scroll");

    mPosesScrollList = getChild<LLScrollListCtrl>("poses_scroll");
    mPosesScrollList->setCommitOnSelectionChange(true);
    mPosesScrollList->setCommitCallback([this](LLUICtrl *, const LLSD &) { onPoseFileSelect(); });

    mToggleVisualManipulators = getChild<LLButton>("toggleVisualManipulators");
    mToggleVisualManipulators->setToggleState(true);

    mTrackpadSensitivitySlider = getChild<LLSliderCtrl>("trackpad_sensitivity_slider");

    mPoseSaveNameEditor = getChild<LLLineEditor>("pose_save_name");
    mPoseSaveNameEditor->setPrevalidate(&LLTextValidate::validateASCIIPrintableNoPipe);

    mHandPresetsScrollList = getChild<LLScrollListCtrl>("hand_presets_scroll");
    mFacePresetsScrollList = getChild<LLScrollListCtrl>("face_presets_scroll");
    mFacePresetStrengthSlider = getChild<LLSliderCtrl>("face_preset_strength_slider");
    mFacePresetStrengthSpnr   = getChild<LLUICtrl>("face_preset_strength_spinner");
    mFacePresetStrengthSlider->setCommitCallback(
        [this](LLUICtrl*, const LLSD&)
        {
            mFacePresetStrengthSpnr->setValue(mFacePresetStrengthSlider->getValue());
            onFacePresetStrengthChanged();
        });
    mFacePresetStrengthSpnr->setCommitCallback(
        [this](LLUICtrl*, const LLSD&)
        {
            mFacePresetStrengthSlider->setValue(mFacePresetStrengthSpnr->getValue());
            onFacePresetStrengthChanged();
        });

    mPosXSlider = getChild<LLSliderCtrl>("av_position_inout");
    mPosYSlider = getChild<LLSliderCtrl>("av_position_leftright");
    mPosZSlider = getChild<LLSliderCtrl>("av_position_updown");

    mAdvRotXSlider = getChild<LLSliderCtrl>("limb_pitch_slider");
    mAdvRotYSlider = getChild<LLSliderCtrl>("limb_yaw_slider");
    mAdvRotZSlider = getChild<LLSliderCtrl>("limb_roll_slider");

    mAdvPosXSlider = getChild<LLSliderCtrl>("Advanced_Position_X");
    mAdvPosYSlider = getChild<LLSliderCtrl>("Advanced_Position_Y");
    mAdvPosZSlider = getChild<LLSliderCtrl>("Advanced_Position_Z");

    mAdvScaleXSlider = getChild<LLSliderCtrl>("Advanced_Scale_X");
    mAdvScaleYSlider = getChild<LLSliderCtrl>("Advanced_Scale_Y");
    mAdvScaleZSlider = getChild<LLSliderCtrl>("Advanced_Scale_Z");

    mPosesLoadSavePnl = getChild<LLPanel>("poses_loadSave");
    mStartStopPosingBtn = getChild<LLButton>("start_stop_posing_button");
    mToggleLoadSavePanelBtn = getChild<LLButton>("toggleLoadSavePanel");
    mBrowserFolderBtn = getChild<LLButton>("open_poseDir_button");
    mLoadPosesBtn = getChild<LLButton>("load_poses_button");
    mSavePosesBtn = getChild<LLButton>("save_poses_button");
    mSavePosesBtn->setMouseLeaveCallback([this](LLUICtrl*, const LLSD&) { onMouseLeaveSavePoseBtn(); });

    mFlipPoseBtn = getChild<LLButton>("FlipPose_avatar");
    mFlipJointBtn = getChild<LLButton>("FlipJoint_avatar");
    mRecaptureBtn = getChild<LLButton>("button_RecaptureParts");
    mTogglePosingBonesBtn = getChild<LLButton>("toggle_PosingSelectedBones");
    mToggleLockWorldRotBtn = getChild<LLButton>("toggle_LockWorldRotation");
    mToggleLockWorldRotBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onClickLockWorldRotBtn(); });
    mTogglePinJointBtn = getChild<LLButton>("toggle_PinJoint");
    mTogglePinJointBtn->setClickedCallback([this](LLUICtrl*, const LLSD&) { onClickPinJointBtn(); });

    mToggleMirrorRotationBtn = getChild<LLButton>("button_toggleMirrorRotation");
    mToggleSympatheticRotationBtn = getChild<LLButton>("button_toggleSympatheticRotation");
    mToggleDeltaModeBtn = getChild<LLButton>("delta_mode_toggle");
    mRedoChangeBtn = getChild<LLButton>("button_redo_change");
    mUndoChangeBtn = getChild<LLButton>("undo_change");
    mSetToTposeButton = getChild<LLButton>("set_t_pose_button");
    mBtnJointReset = getChild<LLButton>("poser_joint_reset");

    mBtnWorldFrame = getChild<LLButton>("poser_world_frame_toggle");
    mBtnAvatarFrame = getChild<LLButton>("poser_avatar_frame_toggle");
    mBtnScreenFrame = getChild<LLButton>("poser_screen_frame_toggle");
    FSToolCompPose::getInstance()->setReferenceFrame(getReferenceFrame());
    FSToolCompPoseTranslate::getInstance()->setReferenceFrame(getReferenceFrame());

    mJointsParentPnl = getChild<LLPanel>("joints_parent_panel");
    mTrackballPnl = getChild<LLPanel>("trackball_panel");
    mPositionPnl = getChild<LLPanel>("position_panel");
    mMoveTabPnl = getChild<LLPanel>("move_tab_panel");
    mTrackballButtonPnl = getChild<LLPanel>("trackball_button_panel");
    mPositionRotationPnl = getChild<LLPanel>("positionRotation_panel");
    mBodyJointsPnl = getChild<LLPanel>("body_joints_panel");
    mFaceTabs = getChild<LLTabContainer>("face_tabs");
    mFaceJointsPnl = mFaceTabs->getChild<LLPanel>("face_joints_panel");
    mFaceTabs->setCommitCallback([this](LLUICtrl*, const LLSD&) { specifyVisualManipulatorArea(); });
    mHandsTabs = getChild<LLTabContainer>("hands_tabs");
    mHandsJointsPnl = mHandsTabs->getChild<LLPanel>("hands_joints_panel");
    mMiscJointsPnl = getChild<LLPanel>("misc_joints_panel");
    mCollisionVolumesPnl = getChild<LLPanel>("collision_volumes_panel");
    mSettingsTabs = getChild<LLTabContainer>("settings_tabs");
    mSettingsTabs->setCommitCallback([this](LLUICtrl*, const LLSD&) { onJointTabSelect(); });
    mMarkerSettingsPnl = mSettingsTabs->getChild<LLPanel>("marker_settings_panel");

    mUnlockPelvisInBvhSaveCbx = getChild<LLCheckBoxCtrl>("unlock_pelvis_for_bvh_save_checkbox");
    mUnlockPelvisInBvhSaveCbx->setVisible(getSavingToBvh());
    mPoserAnimator.setSavingToBvh(getSavingToBvh());
    mAlsoSaveBvhCbx = getChild<LLCheckBoxCtrl>("also_save_bvh_checkbox");
    mAlsoSaveBvhCbx->setCommitCallback([this](LLUICtrl*, const LLSD&) { onClickSavingToBvh(); });

    mTrackpadSensitivitySpnr = getChild<LLUICtrl>("trackpad_sensitivity_spinner");
    mYawSpnr                 = getChild<LLUICtrl>("limb_yaw_spinner");
    mYawSpnr->setCommitCallback([this](LLUICtrl*, const LLSD&) { onYawPitchRollChanged(); });
    mPitchSpnr               = getChild<LLUICtrl>("limb_pitch_spinner");
    mPitchSpnr->setCommitCallback([this](LLUICtrl*, const LLSD&) { onYawPitchRollChanged(); });
    mRollSpnr = getChild<LLUICtrl>("limb_roll_spinner");
    mRollSpnr->setCommitCallback([this](LLUICtrl*, const LLSD&) { onYawPitchRollChanged(); });
    mUpDownSpnr              = getChild<LLUICtrl>("av_position_updown_spinner");
    mLeftRightSpnr           = getChild<LLUICtrl>("av_position_leftright_spinner");
    mInOutSpnr               = getChild<LLUICtrl>("av_position_inout_spinner");
    mAdvPosXSpnr             = getChild<LLUICtrl>("adv_posx_spinner");
    mAdvPosYSpnr             = getChild<LLUICtrl>("adv_posy_spinner");
    mAdvPosZSpnr             = getChild<LLUICtrl>("adv_posz_spinner");
    mScaleXSpnr              = getChild<LLUICtrl>("adv_scalex_spinner");
    mScaleYSpnr              = getChild<LLUICtrl>("adv_scaley_spinner");
    mScaleZSpnr              = getChild<LLUICtrl>("adv_scalez_spinner");

    mBtnJointRotate = getChild<LLButton>("button_joint_rotate_tool");

    return true;
}

void FSFloaterPoser::onOpen(const LLSD& key)
{
    createUserPoseDirectoryIfNeeded();
    onAvatarsRefresh();
    refreshJointScrollListMembers();
    onJointTabSelect();
    refreshPoseScroll(mHandPresetsScrollList, POSE_PRESETS_HANDS_SUBDIRECTORY);
    refreshPoseScroll(mFacePresetsScrollList, POSE_PRESETS_FACE_SUBDIRECTORY);
    startPosingSelf();

    enableVisualManipulators();
    LLFloater::onOpen(key);
}

void FSFloaterPoser::onFocusReceived()
{
    LLEditMenuHandler::gEditMenuHandler = this;
}

void FSFloaterPoser::onFocusLost()
{
    if (LLEditMenuHandler::gEditMenuHandler == this)
        LLEditMenuHandler::gEditMenuHandler = nullptr;
}

void FSFloaterPoser::draw()
{
    LLFloater::draw();

    drawOnHoverJointHint();
}

void FSFloaterPoser::markSelectedJointsToHighlight()
{
    bool toolsEnabled = mToggleVisualManipulators->getValue().asBoolean();
    if (toolsEnabled)
        return;

    bool showHighlights = gSavedSettings.getBOOL(POSER_SHOWBONEHIGHLIGHTS_SAVE_KEY);
    if (!showHighlights)
        return;

    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    std::string jointName   = selectedJoints[0]->jointName();
    bool        isRightLimb = jointName.find("Right") != std::string::npos;
    bool        isLeftLimb  = jointName.find("Left") != std::string::npos;

    if (!(isRightLimb || isLeftLimb))
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    mLastSelectedJoint = selectedJoints[0];
    timeFadeStartedMicrosec = gFrameTime;
}

void FSFloaterPoser::drawOnHoverJointHint()
{
    if (!mLastSelectedJoint)
        return;

    constexpr U64 GLOW_TIME_US = 300000;
    U64           fadeTimeUs   = gFrameTime - timeFadeStartedMicrosec;
    if (fadeTimeUs > GLOW_TIME_US)
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    LLJoint* joint = avatar->getJoint(std::string(mLastSelectedJoint->jointName()));
    if (!joint)
        return;

    F32                              alphaFade = 1.f * (GLOW_TIME_US - fadeTimeUs) / GLOW_TIME_US;
    static LLCachedControl<LLColor4> marker_color(gSavedSettings, "FSPoserMarkerColor", LLColor4(1.f, 0.6f, 0.1f, 1.f));
    LLColor4                         beaconColour = marker_color;
    beaconColour.setAlpha(alphaFade);
    LLVector3        joint_world_position = joint->getWorldPosition();

    static LLCachedControl<S32> beacon_line_width(gSavedSettings, "DebugBeaconLineWidth");
    gObjectList.addDebugBeacon(joint_world_position, "", beaconColour, beaconColour, beacon_line_width);
}

void FSFloaterPoser::enableVisualManipulators()
{
    if (!gAgentAvatarp || gAgentAvatarp.isNull())
    {
        mToggleVisualManipulators->setToggleState(false);
        return;
    }

    if (LLToolMgr::getInstance()->getCurrentToolset() != gCameraToolset)
        mLastToolset = LLToolMgr::getInstance()->getCurrentToolset();

    LLToolMgr::getInstance()->setCurrentToolset(gPoserToolset);
    LLToolMgr::getInstance()->getCurrentToolset()->selectTool(FSToolCompPose::getInstance());

    LLVOAvatar* avatar = getUiSelectedAvatar();
    retargetVisualManipulators(avatar);
}

void FSFloaterPoser::disableVisualManipulators() const
{
    if (mLastToolset)
        LLToolMgr::getInstance()->setCurrentToolset(mLastToolset);

    FSToolCompPose::getInstance()->setAvatar(nullptr);
    FSToolCompPoseTranslate::getInstance()->setAvatar(nullptr);
}

void FSFloaterPoser::retargetVisualManipulators(LLVOAvatar* avatar) const
{
    FSToolCompPose::getInstance()->setAvatar(avatar);
    FSToolCompPoseTranslate::getInstance()->setAvatar(avatar);

    if (!avatar)
        return;

    updateVisualManipulators();
}

void FSFloaterPoser::updateVisualManipulators() const
{
    auto selectedJoints = getUiSelectedPoserJoints();

    // Remember the selection of the joint tabs, so the marker settings can show the same gimbal.
    auto activeTab = mJointsTabs->getCurrentPanel();
    if (activeTab && getScrollListForTab(activeTab))
        mLastTabSelectedJoints = selectedJoints;
    else if (isShowingMarkerSettings())
        selectedJoints = mLastTabSelectedJoints;

    updateManipWithFirstSelectedJoint(selectedJoints);
}

bool FSFloaterPoser::isShowingMarkerSettings() const
{
    return mJointsTabs->getCurrentPanel() == mSettingsTabs && mSettingsTabs->getCurrentPanel() == mMarkerSettingsPnl;
}

void FSFloaterPoser::specifyVisualManipulatorArea() const
{
    E_PoserJointArea area = POSER_JOINT_AREA_NONE;
    auto activeTab = mJointsTabs->getCurrentPanel();
    if (activeTab)
    {
        if (activeTab == mBodyJointsPnl)
            area = POSER_JOINT_AREA_BODY;
        else if (activeTab == mFaceTabs)
        {
            // the face presets work on the whole face, so its dots are hidden until the joints are showing again
            if (mFaceTabs->getCurrentPanel() == mFaceJointsPnl)
                area = POSER_JOINT_AREA_FACE;
        }
        else if (activeTab == mHandsTabs)
            area = POSER_JOINT_AREA_HANDS;
        else if (activeTab == mMiscJointsPnl)
            area = POSER_JOINT_AREA_MISC;
        else if (activeTab == mCollisionVolumesPnl)
            area = POSER_JOINT_AREA_COLLISION_VOLUMES;
        else if (isShowingMarkerSettings())
            area = POSER_JOINT_AREA_ALL;
    }

    FSToolCompPose::getInstance()->setHighlightArea(area);
}

void FSFloaterPoser::onClose(bool app_quitting)
{
    if (gSavedSettings.getBOOL(POSER_STOPPOSINGWHENCLOSED_SAVE_KEY))
    {
        // must come first: only an avatar still being posed can be saved
        if (gSavedSettings.getBOOL(POSER_AUTOSAVEWHENCLOSED_SAVE_KEY))
            autoSaveAllPosedAvatars();

        stopPosingAllAvatars();
    }

    disableVisualManipulators();
    delete mLoadPoseTimer;
    LLFloater::onClose(app_quitting);
}

void FSFloaterPoser::refreshPoseScroll(LLScrollListCtrl* posesScrollList, std::optional<std::string_view> subDirectory)
{
    if (!posesScrollList)
        return;

    posesScrollList->clearRows();

    std::string dir = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);
    if (subDirectory.has_value())
        gDirUtilp->append(dir, std::string(subDirectory.value()));

    static const std::string date_format_str = getString(gSavedSettings.getBOOL("Use24HourClock") ? "FiledateFormat" : "FiledateFormatAMPM");
    std::string   file;
    llstat        stat_data;
    time_t        last_modified = 0;
    LLDirIterator dir_iter(dir, POSE_INTERNAL_FORMAT_FILE_MASK);
    while (dir_iter.next(file))
    {
        std::string path = gDirUtilp->add(dir, file);
        std::string name = gDirUtilp->getBaseFileName(LLURI::unescape(path), true);

        if (LLFile::stat(path, &stat_data))
            last_modified = 0;
        else
            last_modified = stat_data.st_mtime;

        std::string date_str = date_format_str;
        LLSD substitution;
        substitution["datetime"] = (F64)last_modified;
        LLStringUtil::format(date_str, substitution);

        LLSD row;
        row["columns"][0]["column"] = "load_file_name_column";
        row["columns"][0]["value"] = name;
        row["columns"][1]["column"] = "load_file_date_column";
        row["columns"][1]["value"] = date_str;
        row["columns"][2]["column"] = "load_file_date_sort_column";
        row["columns"][2]["value"] = llformat("%u", (U64)last_modified);

        llifstream infile(path.c_str());
        if (!infile.is_open())
        {
            LL_WARNS("Posing") << "Skipping: Cannot read file in: " << path << LL_ENDL;
            continue;
        }

        LLSD data;
        if (LLSDParser::PARSE_FAILURE == LLSDSerialize::fromXML(data, infile))
        {
            LL_WARNS("Posing") << "Skipping: Failed to parse pose file: " << path << LL_ENDL;
            continue;
        }

        posesScrollList->addElement(row);
    }
}

void FSFloaterPoser::onPoseFileSelect()
{
    LLScrollListItem* item = mPosesScrollList->getFirstSelected();
    if (!item)
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
        return;

    bool enableButtons = mPoserAnimator.isPosingAvatar(avatar);
    mLoadPosesBtn->setEnabled(enableButtons);
    mSavePosesBtn->setEnabled(enableButtons);

    std::string poseName = item->getColumn(0)->getValue().asString();
    if (poseName.empty())
        return;

    LLStringExplicit name = LLStringExplicit(poseName);
    mPoseSaveNameEditor->setEnabled(enableButtons);
    mPoseSaveNameEditor->setText(name);

    bool isDeltaSave = !poseFileStartsFromTeePose(name);
    if (isDeltaSave)
        mLoadPosesBtn->setLabel(tryGetString("LoadDiffLabel"));
    else
        mLoadPosesBtn->setLabel(tryGetString("LoadPoseLabel"));
}

void FSFloaterPoser::doPoseSave(LLVOAvatar* avatar, const std::string& filename)
{
    if (!avatar)
        return;

    bool successfulSave = savePoseToXml(avatar, filename);
    if (successfulSave)
    {
        refreshPoseScroll(mPosesScrollList);
        setUiSelectedAvatarSaveFileName(filename);

        if (getSavingToBvh())
            savePoseToBvh(avatar, filename);

        mSavePosesBtn->setImageOverlay(tryGetString(ICON_SAVE_OK), mSavePosesBtn->getImageOverlayHAlign());
        setSavePosesButtonText(!mPoserAnimator.allBaseRotationsAreZero(avatar));
    }
    else
    {
         mSavePosesBtn->setImageOverlay(tryGetString(ICON_SAVE_FAILED), mSavePosesBtn->getImageOverlayHAlign());
    }
}

void FSFloaterPoser::onClickPoseSave()
{
    std::string filename = mPoseSaveNameEditor->getValue().asString();
    if (filename.empty())
    {
        mSavePosesBtn->setImageOverlay(tryGetString(ICON_SAVE_FAILED), mSavePosesBtn->getImageOverlayHAlign());
        return;
    }

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
    {
        mSavePosesBtn->setImageOverlay(tryGetString(ICON_SAVE_FAILED), mSavePosesBtn->getImageOverlayHAlign());
        return;
    }

    // if prompts are disabled or file doesn't exist, do the save immediately:
    const bool prompt = gSavedSettings.getBOOL(POSER_SAVECONFIRMREQUIRED_SAVE_KEY);

    std::string fullPath = gDirUtilp->getExpandedFilename(
        LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, filename + POSE_INTERNAL_FORMAT_FILE_EXT);
    const bool exists = gDirUtilp->fileExists(fullPath);

    if (!prompt || !exists)
    {
        // new file or no overwrite guard
        doPoseSave(avatar, filename);
    }
    else
    {
        // show a modal dialog, passing the pose name along
        LLSD args;
        args["POSE_NAME"] = filename;
       
        LLNotificationsUtil::add("ConfirmPoserOverwrite", args, LLSD(), // no payload
            [this, avatar, filename](const LLSD& notification, const LLSD& response)
            {
                if (LLNotificationsUtil::getSelectedOption(notification, response) == 0)
                {
                    // user clicked “Yes”
                    doPoseSave(avatar, filename);
                }
                // else do nothing (cancel)
            });
    }
}

void FSFloaterPoser::onMouseLeaveSavePoseBtn()
{
    mSavePosesBtn->setImageOverlay(tryGetString("icon_save_button"), mSavePosesBtn->getImageOverlayHAlign());

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    setSavePosesButtonText(!mPoserAnimator.allBaseRotationsAreZero(avatar));
}

void FSFloaterPoser::createUserPoseDirectoryIfNeeded()
{
    std::string userPath =
        gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);

    try
    {
        if (!gDirUtilp->fileExists(userPath))
        {
            LL_WARNS("Poser") << "Couldn't find folder: " << userPath << " - creating one." << LL_ENDL;
            LLFile::mkdir(userPath);
        }

        for (std::string_view presetSubDirectory : { POSE_PRESETS_HANDS_SUBDIRECTORY, POSE_PRESETS_FACE_SUBDIRECTORY })
        {
            std::string userPresetsPath = userPath + gDirUtilp->getDirDelimiter() + std::string(presetSubDirectory);
            if (!gDirUtilp->fileExists(userPresetsPath))
            {
                LL_WARNS("Poser") << "Couldn't find folder: " << userPresetsPath << " - creating one." << LL_ENDL;
                LLFile::mkdir(userPresetsPath);
            }

            std::string sourcePresetPath =
                gDirUtilp->getExpandedFilename(LL_PATH_APP_SETTINGS, POSE_SAVE_SUBDIRECTORY, std::string(presetSubDirectory));

            if (!gDirUtilp->fileExists(sourcePresetPath))
            {
                LL_WARNS("Poser") << "Can not copy poser presets because failed to find path: " << sourcePresetPath << LL_ENDL;
                continue;
            }

            auto posesToCopy = gDirUtilp->getFilesInDir(sourcePresetPath);
            for (const auto& pose : posesToCopy)
            {
                std::string source      = sourcePresetPath + gDirUtilp->getDirDelimiter() + pose;
                std::string destination = userPresetsPath + gDirUtilp->getDirDelimiter() + pose;

                S32 sourceVersion = tryGetPoseVersion(source);
                S32 destinationVersion = tryGetPoseVersion(destination);
                if (destinationVersion >= sourceVersion)
                    continue;

                if (gDirUtilp->fileExists(destination))
                {
                    LL_WARNS("Poser") << "Removing pose file " << destination << " to replace with updated version " << LL_ENDL;
                    LLFile::remove(destination);
                }

                if (!LLFile::copy(source, destination))
                    LL_WARNS("Poser") << "Failed to copy " << source << " to " << destination << LL_ENDL;
            }
        }
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Exception caught trying to create/update poses: " << e.what() << LL_ENDL;
    }
}

bool FSFloaterPoser::savePoseToXml(LLVOAvatar* avatar, const std::string& poseFileName, bool isAutoSave)
{
    if (poseFileName.empty())
        return false;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return false;

    createUserPoseDirectoryIfNeeded();

    try
    {
        bool savingDiff = !mPoserAnimator.allBaseRotationsAreZero(avatar);
        LLSD record;
        record["version"]["value"] = (S32)8;
        record["startFromTeePose"]["value"] = !savingDiff;

        // Marks this as ours to replace or remove; loading ignores any key which isn't a joint's name.
        if (isAutoSave)
            record["autosave"]["value"] = true;

        if (savingDiff)
            mPoserAnimator.savePosingState(avatar, false, &record);

        LLVector3 rotation, position, scale, zeroVector;
        bool      baseRotationIsZero, userSetBaseRotationToZero;

        for (const FSPoserAnimator::FSPoserJoint& pj : mPoserAnimator.PoserJoints)
        {
            std::string bone_name = pj.jointName();
            bool posingThisJoint  = mPoserAnimator.isPosingAvatarJoint(avatar, pj);
            bool jointRotLocked   = mPoserAnimator.getRotationIsWorldLocked(avatar, pj);
            bool jointRotMirrored = mPoserAnimator.getRotationIsMirrored(avatar, pj);

            record[bone_name]             = bone_name;
            record[bone_name]["enabled"]  = posingThisJoint;
            if (!posingThisJoint)
                continue;

            record[bone_name]["mirrored"] = jointRotMirrored;

            if (!mPoserAnimator.tryGetJointSaveVectors(avatar, pj, &rotation, &position, &scale, &baseRotationIsZero,
                                                       &userSetBaseRotationToZero))
                continue;

            bool jointRotPosScaleAllZero = rotation == zeroVector && position == zeroVector && scale == zeroVector;

            if (savingDiff && jointRotPosScaleAllZero)
                continue;

            record[bone_name]["jointBaseRotationIsZero"]   = baseRotationIsZero;
            record[bone_name]["userSetBaseRotationToZero"] = userSetBaseRotationToZero;
            record[bone_name]["rotation"]                  = rotation.getValue();
            record[bone_name]["position"]                  = position.getValue();
            record[bone_name]["scale"]                     = scale.getValue();
            record[bone_name]["worldLocked"]               = jointRotLocked;
        }

        std::string fullSavePath =
            gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, poseFileName + POSE_INTERNAL_FORMAT_FILE_EXT);

        llofstream file;
        file.open(fullSavePath.c_str());
        if (!file.is_open())
        {
            LL_WARNS("Poser") << "Unable to save pose!" << LL_ENDL;
            return false;
        }
        LLSDSerialize::toPrettyXML(record, file);
        file.close();
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Exception caught in saveToXml: " << e.what() << LL_ENDL;
        return false;
    }

    mPoserAnimator.markPoseSaved(avatar); // so closing does not autosave what has just been saved
    return true;
}

void FSFloaterPoser::onClickToggleSelectedBoneEnabled()
{
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    for (auto item : selectedJoints)
    {
        bool currentlyPosing = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
        mPoserAnimator.setPosingAvatarJoint(avatar, *item, !currentlyPosing);
    }

    refreshRotationSlidersAndSpinners();
    refreshTrackpadCursor();
    refreshTextHighlightingOnJointScrollLists();
    refreshPinButton();
}

void FSFloaterPoser::onClickFlipSelectedJoints()
{
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    {
        FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_FLIP);

        for (auto item : selectedJoints)
        {
            // need to be posing the joint to flip
            bool currentlyPosingJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
            if (!currentlyPosingJoint)
                continue;

            auto oppositeJoint = mPoserAnimator.getPoserJointByName(item->mirrorJointName());
            if (oppositeJoint)
            {
                bool currentlyPosingOppositeJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *oppositeJoint);
                if (!currentlyPosingOppositeJoint)
                    continue;
            }

            // If one selects a joint and its opposite, this would otherwise flip each of them sequentially to yeild no net result.
            // This allows the user to select a joint and its opposite, or only select one joint, and get the same result.
            if (std::find(selectedJoints.begin(), selectedJoints.end(), oppositeJoint) != selectedJoints.end())
            {
                if (!item->dontFlipOnMirror())
                    continue;
            }

            mPoserAnimator.releasePinsAffectedBy(avatar, *item, true); // a flipped limb is no longer where its pin was
            mPoserAnimator.reflectJoint(avatar, item);
        }
    }

    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    enableOrDisableRedoAndUndoButton();
    refreshTrackpadCursor();
}

void FSFloaterPoser::onClickFlipPose()
{
    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    mPoserAnimator.clearAllPins(avatar); // the pins would be on the wrong side
    mPoserAnimator.flipEntirePose(avatar);

    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    enableOrDisableRedoAndUndoButton();
    refreshTrackpadCursor();
}

void FSFloaterPoser::onClickRecaptureSelectedBones()
{
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    {
        FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_RECAPTURE);

        mPoserAnimator.updatePosingState(avatar, selectedJoints);

        for (auto item : selectedJoints)
        {
            bool currentlyPosing = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
            if (currentlyPosing)
                continue;

            // recapturing takes the joint from the animation again, which a pin would undo
            mPoserAnimator.releasePinsAffectedBy(avatar, *item, false);
            mPoserAnimator.recaptureJoint(avatar, *item);
        }
    }

    refreshPinButton();

    setSavePosesButtonText(true);
    refreshRotationSlidersAndSpinners();
    refreshPositionSlidersAndSpinners();
    refreshScaleSlidersAndSpinners();
    refreshTrackpadCursor();
    refreshTextHighlightingOnJointScrollLists();
    enableOrDisableRedoAndUndoButton();
}

const FSPoserAnimator::FSPoserJoint* FSFloaterPoser::getManipTarget(const std::string& jointName, LLVOAvatar*& avatar)
{
    avatar = getUiSelectedAvatar();
    if (!avatar)
        return nullptr;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return nullptr;

    bool haveImplicitPermission = havePermissionToAnimateAvatar(avatar); // self & control avatars you own
    bool iCanPoseThem           = havePermissionToAnimateOtherAvatar(avatar);
    if (!haveImplicitPermission && !iCanPoseThem)
        return nullptr;

    return mPoserAnimator.getPoserJointByName(jointName);
}

void FSFloaterPoser::updatePosedBones(const std::string& jointName, const LLQuaternion& rotation)
{
    LLVOAvatar* avatar     = nullptr;
    auto        poserJoint = getManipTarget(jointName, avatar);
    if (!poserJoint)
        return;

    mPoserAnimator.updateJointRotationFromManip(avatar, poserJoint, getSavingToBvh(), getUiSelectedBoneDeflectionStyle(),
                                                getReferenceFrame(), rotation);
    refreshAfterManip();
}

void FSFloaterPoser::dragPosedBone(const std::string& jointName, const LLVector3& offset)
{
    LLVOAvatar* avatar     = nullptr;
    auto        poserJoint = getManipTarget(jointName, avatar);
    if (!poserJoint)
        return;

    mPoserAnimator.updateJointPositionFromManip(avatar, poserJoint, getSavingToBvh(), getUiSelectedBoneDeflectionStyle(),
                                                getReferenceFrame(), offset);
    refreshAfterManip();
}

void FSFloaterPoser::refreshAfterManip()
{
    refreshRotationSlidersAndSpinners();
    refreshPositionSlidersAndSpinners();
    refreshScaleSlidersAndSpinners();
    refreshTrackpadCursor();
    enableOrDisableRedoAndUndoButton();
    refreshTextHighlightingOnJointScrollLists();
}

LLQuaternion FSFloaterPoser::getManipGimbalRotation(const std::string& jointName)
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return LLQuaternion();

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return LLQuaternion();

    const FSPoserAnimator::FSPoserJoint* poserJoint = mPoserAnimator.getPoserJointByName(jointName);
    if (!poserJoint)
        return LLQuaternion();

    E_PoserReferenceFrame frame = getReferenceFrame();

    return mPoserAnimator.getManipGimbalRotation(avatar, poserJoint, frame);
}

void FSFloaterPoser::onClickBrowsePoseCache()
{
    createUserPoseDirectoryIfNeeded();

    std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);
    gViewerWindow->getWindow()->openFile(pathname);
}

void FSFloaterPoser::onClickSymmetrize(const S32 ID)
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    mPoserAnimator.clearAllPins(avatar); // copying one side over the other would fight any pin
    mPoserAnimator.symmetrizeLeftToRightOrRightToLeft(avatar, ID == 2);

    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    enableOrDisableRedoAndUndoButton();
    refreshTrackpadCursor();

    if (getSavingToBvh())
        refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::onCommitSpinner(const LLUICtrl* spinner, const S32 id)
{
    if (!spinner)
        return;

    F32 value = (F32)spinner->getValue().asReal();

    switch (id)
    {
        case 0: // av_position_updown_spinner
        {
            mAdvPosZSpnr->setValue(value);
            onPositionSet();
            break;
        }
        case 1: // av_position_leftright
        {
            mAdvPosYSpnr->setValue(value);
            onPositionSet();
            break;
        }
        case 2: // av_position_inout_spinner
        {
            mAdvPosXSpnr->setValue(value);
            onPositionSet();
            break;
        }
        case 3: // trackpad_sensitivity_spinner
        {
            onAdjustTrackpadSensitivity();
            break;
        }
        case 7: // adv_posx_spinner
        case 8: // adv_posy_spinner
        case 9: // adv_posz_spinner
        {
            onPositionSet();
            break;
        }
        case 10: // adv_scalex_spinner
        case 11: // adv_scaley_spinner
        case 12: // adv_scalez_spinner
        {
            onScaleSet();
            break;
        }

        default:
            LL_WARNS("Posing") << "onCommitSpinner passed invalid parameter: " << id << LL_ENDL;
            break;
    }
}

void FSFloaterPoser::onCommitSlider(const LLUICtrl* slider, const S32 id)
{
    if (!slider)
        return;

    F32 value = (F32)slider->getValue().asReal();

    switch (id)
    {
        case 0: // av_position_updown
        case 9: // Advanced_Position_Z
        {
            mAdvPosZSpnr->setValue(value);
            onPositionSet();
            break;
        }

        case 1: // av_position_leftright
        case 8: // Advanced_Position_Y
        {
            mAdvPosYSpnr->setValue(value);
            onPositionSet();
            break;
        }

        case 2: // av_position_inout
        case 7: // Advanced_Position_X
        {
            mAdvPosXSpnr->setValue(value);
            onPositionSet();
            break;
        }

        case 4: // limb_pitch_slider
        {
            mPitchSpnr->setValue(value);
            onYawPitchRollChanged();
            break;
        }
        case 5: // limb_yaw_slider
        {
            mYawSpnr->setValue(value);
            onYawPitchRollChanged();
            break;
        }
        case 6: // limb_roll_slider
        {
            mRollSpnr->setValue(value);
            onYawPitchRollChanged();
            break;
        }

        case 10: // Advanced_Scale_X
        {
            mScaleXSpnr->setValue(value);
            onScaleSet();
            break;
        }
        case 11: // Advanced_Scale_Y
        {
            mScaleYSpnr->setValue(value);
            onScaleSet();
            break;
        }
        case 12: // Advanced_Scale_Z
        {
            mScaleZSpnr->setValue(value);
            onScaleSet();
            break;
        }

        default:
            LL_WARNS("Posing") << "onCommitSlider passed invalid parameter: " << id << LL_ENDL;
            break;
    }
}

void FSFloaterPoser::onPoseMenuAction(const LLSD& param)
{
    std::string loadStyle = param.asString();
    if (loadStyle.empty())
        return;

    LLScrollListItem* item = mPosesScrollList->getFirstSelected();
    if (!item)
        return;

    std::string poseName = item->getColumn(0)->getValue().asString();

    E_LoadPoseMethods loadType = ROT_POS_AND_SCALES; // the default is to load everything
    if (loadStyle == "rotation")
        loadType = ROTATIONS;
    else if (loadStyle == "position")
        loadType = POSITIONS;
    else if (loadStyle == "scale")
        loadType = SCALES;
    else if (loadStyle == "rot_pos")
        loadType = ROTATIONS_AND_POSITIONS;
    else if (loadStyle == "rot_scale")
        loadType = ROTATIONS_AND_SCALES;
    else if (loadStyle == "pos_scale")
        loadType = POSITIONS_AND_SCALES;
    else if (loadStyle == "all")
        loadType = ROT_POS_AND_SCALES;
    else if (loadStyle == "selective")
        loadType = SELECTIVE;
    else if (loadStyle == "selective_rot")
        loadType = SELECTIVE_ROT;

    mLoadPoseTimer->tryLoading(poseName, loadType);
    setLoadingProgress(true);
}

void FSFloaterPoser::timedReload()
{
    if (!mLoadPoseTimer)
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
        return;

    if (loadPoseFromXml(avatar, mLoadPoseTimer->getPosePath(), mLoadPoseTimer->getLoadMethod()))
    {
        mLoadPoseTimer->completeLoading();
        // rebuilding the lists would lose the selection, leaving the manipulator on a joint which is no longer selected
        refreshTextHighlightingOnJointScrollLists();
        onJointTabSelect();
        setSavePosesButtonText(!mPoserAnimator.allBaseRotationsAreZero(avatar));
    }

    enableOrDisableRedoAndUndoButton();
    refreshPinButton();

    if (mLoadPoseTimer->loadCompleteOrFailed())
        setLoadingProgress(false);
}

void FSFloaterPoser::setLoadingProgress(bool started)
{
    LLLoadingIndicator* mLoadingIndicator = findChild<LLLoadingIndicator>("progress_indicator");
    if (!mLoadingIndicator)
        return;

    mLoadingIndicator->setVisible(started);
    started ? mLoadingIndicator->start() : mLoadingIndicator->stop();
}

void FSFloaterPoser::onClickLoadLeftHandPose()
{
    onClickLoadHandPose(false);
}

void FSFloaterPoser::onClickLoadRightHandPose()
{
    onClickLoadHandPose(true);
}

S32 FSFloaterPoser::tryGetPoseVersion(std::string pathToPoseFile)
{
    S32 version = -1;
    if (pathToPoseFile.empty())
        return version;

    if (!gDirUtilp->fileExists(pathToPoseFile))
        return version;

    try
    {
        LLSD       pose;
        llifstream infile;

        infile.open(pathToPoseFile);
        if (!infile.is_open())
            return version;

        while (!infile.eof())
        {
            S32 lineCount = LLSDSerialize::fromXML(pose, infile);
            if (lineCount == LLSDParser::PARSE_FAILURE)
            {
                LL_WARNS("Posing") << "Failed to parse pose file: " << pathToPoseFile << LL_ENDL;
                return version;
            }

            for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
            {
                std::string const& name        = itr->first;
                LLSD const&        control_map = itr->second;

                if (name == "version")
                    return (S32)control_map["value"].asInteger();
            }
        }
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Threw an exception trying read the pose file: " << pathToPoseFile << " exception: " << e.what() << LL_ENDL;
    }

    return version;
}

void FSFloaterPoser::onClickLoadHandPose(bool isRightHand)
{
    if (!mHandPresetsScrollList)
        return;

    LLScrollListItem* item = mHandPresetsScrollList->getFirstSelected();
    if (!item)
        return;

    LLScrollListCell* nameCell = item->getColumn(0);
    if (!nameCell)
        return;

    std::string poseName = nameCell->getValue().asString();
    if (poseName.empty())
        return;
    std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, std::string(POSE_PRESETS_HANDS_SUBDIRECTORY));
    if (!gDirUtilp->fileExists(pathname))
        return;

    std::string fullPath =
        gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, std::string(POSE_PRESETS_HANDS_SUBDIRECTORY), poseName + POSE_INTERNAL_FORMAT_FILE_EXT);

    LLVOAvatar* avatar   = getUiSelectedAvatar();
    if (!avatar)
        return;
    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
        return;
    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    {
        FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_LOAD);

        try
        {
            LLSD       pose;
            llifstream infile;
            LLVector3  vec3;

            infile.open(fullPath);
            if (!infile.is_open())
                return;

            while (!infile.eof())
            {
                S32 lineCount = LLSDSerialize::fromXML(pose, infile);
                if (lineCount == LLSDParser::PARSE_FAILURE)
                {
                    LL_WARNS("Posing") << "Failed to parse loading a file for a hand: " << poseName << LL_ENDL;
                    return;
                }

                for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
                {
                    std::string const& name        = itr->first;
                    LLSD const&        control_map = itr->second;

                    if (name.find("Hand") == std::string::npos)
                        continue;
                    if (isRightHand != (name.find("Left") == std::string::npos))
                        continue;

                    const FSPoserAnimator::FSPoserJoint* poserJoint = mPoserAnimator.getPoserJointByName(name);
                    if (!poserJoint)
                        continue;

                    vec3.setValue(control_map["rotation"]);
                    mPoserAnimator.loadJointRotation(avatar, poserJoint, true, true, vec3);
                }
            }

            addBoldToScrollList(mHandJointsScrollList, avatar);
        }
        catch ( const std::exception& e )
        {
            LL_WARNS("Posing") << "Threw an exception trying to load a hand pose: " << poseName << " exception: " << e.what() << LL_ENDL;
        }
    }

    onJointTabSelect(); // the edit has ended, so this refreshes the sliders, undo buttons and manipulators
}

void FSFloaterPoser::onClickLoadFacePose(bool selectedJointsOnly)
{
    if (!mFacePresetsScrollList || !mFaceJointsScrollList)
        return;

    LLScrollListItem* item = mFacePresetsScrollList->getFirstSelected();
    if (!item)
        return;

    LLScrollListCell* nameCell = item->getColumn(0);
    if (!nameCell)
        return;

    std::string poseName = nameCell->getValue().asString();
    if (poseName.empty())
        return;

    std::string fullPath =
        gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, std::string(POSE_PRESETS_FACE_SUBDIRECTORY), poseName + POSE_INTERNAL_FORMAT_FILE_EXT);
    if (!gDirUtilp->fileExists(fullPath))
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;
    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
        return;
    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    std::set<std::string> selectedJointNames;
    if (selectedJointsOnly)
    {
        for (auto selectedItem : mFaceJointsScrollList->getAllSelected())
        {
            if (!selectedItem)
                continue;

            LLScrollListCell* cell = selectedItem->getColumn(COL_UUID);
            if (cell && !cell->getValue().asString().empty())
                selectedJointNames.insert(cell->getValue().asString());
        }

        if (selectedJointNames.empty())
            return;
    }

    std::map<std::string, LLSD> preset;
    try
    {
        LLSD       pose;
        llifstream infile;

        infile.open(fullPath);
        if (!infile.is_open())
            return;

        while (!infile.eof())
        {
            S32 lineCount = LLSDSerialize::fromXML(pose, infile);
            if (lineCount == LLSDParser::PARSE_FAILURE)
            {
                LL_WARNS("Posing") << "Failed to parse loading a file for a face: " << poseName << LL_ENDL;
                return;
            }

            for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
            {
                if (!itr->second.isMap())
                    continue;

                const FSPoserAnimator::FSPoserJoint* poserJoint = mPoserAnimator.getPoserJointByName(itr->first);
                if (!poserJoint || poserJoint->boneType() != FACE)
                    continue;

                if (selectedJointsOnly && !selectedJointNames.count(poserJoint->jointName()))
                    continue;

                preset[poserJoint->jointName()] = itr->second;
            }
        }
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Threw an exception trying to load a face pose: " << poseName << " exception: " << e.what() << LL_ENDL;
        return;
    }

    if (preset.empty())
        return;

    mAppliedFacePreset         = std::move(preset);
    mAppliedFacePresetAvatarId = avatar->getID();
    applyFacePreset(avatar);
}

void FSFloaterPoser::onFacePresetStrengthChanged()
{
    if (mAppliedFacePreset.empty())
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar || avatar->getID() != mAppliedFacePresetAvatarId)
        return;
    if (!havePermissionToAnimateAvatar(avatar) && !havePermissionToAnimateOtherAvatar(avatar))
        return;
    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    applyFacePreset(avatar);
}

void FSFloaterPoser::applyFacePreset(LLVOAvatar* avatar)
{
    if (!avatar || !mFacePresetStrengthSlider)
        return;

    // the preset's values are scaled: 100% applies them as saved, 0% returns the face to its base
    F32 strength = llclamp(mFacePresetStrengthSlider->getValueF32(), 0.f, 200.f) / 100.f;

    // reads a saved vector, if the preset has a well-formed one by that name
    auto tryGetVector = [](const LLSD& values, const char* key, LLVector3& vec3) -> bool
    {
        if (!values.has(key))
            return false;

        const LLSD& value = values[key];
        if (!value.isArray() || value.size() != 3)
            return false;

        vec3.setValue(value);
        return true;
    };

    {
        // changes of strength in quick succession merge into one undo step with this one
        FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_LOAD);
        LLVector3        vec3;

        for (const auto& [jointName, values] : mAppliedFacePreset)
        {
            if (!values.isMap())
                continue;

            const FSPoserAnimator::FSPoserJoint* poserJoint = mPoserAnimator.getPoserJointByName(jointName);
            if (!poserJoint)
                continue;

            mPoserAnimator.setPosingAvatarJoint(avatar, *poserJoint, true);

            if (tryGetVector(values, "position", vec3))
                mPoserAnimator.loadJointPosition(avatar, poserJoint, true, vec3 * strength);

            if (tryGetVector(values, "rotation", vec3))
            {
                // a face preset's rotations are made against the face's rest pose, as a hand preset's are, so the base
                // rotation (whatever the head's own animation was doing when posing began) is zeroed, or it would
                // distort the expression; the edit records this change, so the joint's earlier history stays undoable
                mPoserAnimator.loadJointRotation(avatar, poserJoint, true, true, vec3 * strength, false);
            }

            if (tryGetVector(values, "scale", vec3))
                mPoserAnimator.loadJointScale(avatar, poserJoint, true, vec3 * strength);
        }

        addBoldToScrollList(mFaceJointsScrollList, avatar);
    }

    // the edit has ended, so refresh the sliders, undo buttons and manipulators; the joint selection has not changed,
    // so there is no joint to point out with the beacon
    refreshControlsForSelectedJoints();
}

bool FSFloaterPoser::poseFileStartsFromTeePose(const std::string& poseFileName)
{
    std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);
    if (!gDirUtilp->fileExists(pathname))
        return false;

    std::string fullPath =
        gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, poseFileName + POSE_INTERNAL_FORMAT_FILE_EXT);

    try
    {
        LLSD       pose;
        llifstream infile;
        bool       startFromZeroRot = false;

        infile.open(fullPath);
        if (!infile.is_open())
            return false;

        S32 lineCount = LLSDSerialize::fromXML(pose, infile);
        if (lineCount == LLSDParser::PARSE_FAILURE)
            return startFromZeroRot;

        for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
        {
            std::string const& name        = itr->first;
            LLSD const&        control_map = itr->second;

            if (name == "startFromTeePose")
                startFromZeroRot = control_map["value"].asBoolean();
        }

        return startFromZeroRot;
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Unable to load or parse the pose: " << poseFileName << " exception: " << e.what() << LL_ENDL;
    }

    return false;
}

bool FSFloaterPoser::loadPoseFromXml(LLVOAvatar* avatar, const std::string& poseFileName, E_LoadPoseMethods loadMethod)
{
    bool        loadSuccess = false;
    std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);
    if (!gDirUtilp->fileExists(pathname))
        return loadSuccess;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return loadSuccess;

    // a loaded pose replaces the limbs wholesale; a pin would pull them back to where they were
    mPoserAnimator.clearAllPins(avatar);
    refreshPinButton();

    std::string fullPath =
        gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, poseFileName + POSE_INTERNAL_FORMAT_FILE_EXT);

    bool loadRotations = loadMethod == ROTATIONS || loadMethod == ROTATIONS_AND_POSITIONS || loadMethod == ROTATIONS_AND_SCALES ||
                         loadMethod == ROT_POS_AND_SCALES || loadMethod == SELECTIVE || loadMethod == SELECTIVE_ROT;
    bool loadPositions = loadMethod == POSITIONS || loadMethod == ROTATIONS_AND_POSITIONS || loadMethod == POSITIONS_AND_SCALES ||
                         loadMethod == ROT_POS_AND_SCALES || loadMethod == SELECTIVE;
    bool loadScales    = loadMethod == SCALES || loadMethod == POSITIONS_AND_SCALES || loadMethod == ROTATIONS_AND_SCALES ||
                         loadMethod == ROT_POS_AND_SCALES || loadMethod == SELECTIVE;
    bool loadSelective = loadMethod == SELECTIVE || loadMethod == SELECTIVE_ROT;

    try
    {
        LLSD         pose;
        llifstream   infile;
        LLVector3    vec3;
        LLQuaternion quat;
        bool         enabled;
        bool         setJointBaseRotationToZero;
        bool         userSetBaseRotationToZero;
        bool         worldLocked;
        bool         mirroredJoint;
        S32          version = 0;
        bool startFromZeroRot = true;

        infile.open(fullPath);
        if (!infile.is_open())
            return loadSuccess;

        // loading a pose starts afresh: nothing before it can be undone
        mPoserAnimator.clearHistory(avatar);
        mAppliedFacePreset.clear(); // nor should a change of face preset strength rework the face it loads

        loadSuccess = true;
        while (!infile.eof())
        {
            S32 lineCount = LLSDSerialize::fromXML(pose, infile);
            if (lineCount == LLSDParser::PARSE_FAILURE)
            {
                LL_WARNS("Posing") << "Failed to parse file: " << poseFileName << LL_ENDL;
                return loadSuccess;
            }

            for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
            {
                std::string const& name        = itr->first;
                LLSD const&        control_map = itr->second;

                if (name == "startFromTeePose")
                    startFromZeroRot = control_map["value"].asBoolean();

                if (name == "version")
                    version = (S32)control_map["value"].asInteger();
            }

            if (version > 5 && startFromZeroRot)
                mPoserAnimator.setAllAvatarStartingRotationsToZero(avatar);

            bool loadPositionsAndScalesAsDeltas = false;
            if (version > 3)
                loadPositionsAndScalesAsDeltas = true;

            for (LLSD::map_const_iterator itr = pose.beginMap(); itr != pose.endMap(); ++itr)
            {
                std::string const& name        = itr->first;
                LLSD const&        control_map = itr->second;

                const FSPoserAnimator::FSPoserJoint *poserJoint = mPoserAnimator.getPoserJointByName(name);
                if (!poserJoint)
                    continue;

                if (loadSelective && mPoserAnimator.isPosingAvatarJoint(avatar, *poserJoint))
                    continue;

                if (control_map.has("enabled"))
                {
                    enabled = control_map["enabled"].asBoolean();
                    mPoserAnimator.setPosingAvatarJoint(avatar, *poserJoint, enabled || loadSelective);
                }

                if (control_map.has("jointBaseRotationIsZero"))
                    setJointBaseRotationToZero = control_map["jointBaseRotationIsZero"].asBoolean();
                else
                    setJointBaseRotationToZero = startFromZeroRot;

                if (control_map.has("userSetBaseRotationToZero"))
                    userSetBaseRotationToZero = control_map["userSetBaseRotationToZero"].asBoolean();
                else
                    userSetBaseRotationToZero = startFromZeroRot;

                if (loadPositions && control_map.has("position"))
                    vec3.setValue(control_map["position"]);
                else
                    vec3.clear();

                mPoserAnimator.loadJointPosition(avatar, poserJoint, loadPositionsAndScalesAsDeltas, vec3);

                if (loadRotations && control_map.has("rotation"))
                    vec3.setValue(control_map["rotation"]);
                else
                    vec3.clear();

                mPoserAnimator.loadJointRotation(avatar, poserJoint, setJointBaseRotationToZero, userSetBaseRotationToZero, vec3);

                if (loadScales && control_map.has("scale"))
                    vec3.setValue(control_map["scale"]);
                else
                    vec3.clear();

                mPoserAnimator.loadJointScale(avatar, poserJoint, loadPositionsAndScalesAsDeltas, vec3);

                worldLocked = control_map.has("worldLocked") ? control_map["worldLocked"].asBoolean() : false;
                mPoserAnimator.setRotationIsWorldLocked(avatar, *poserJoint, worldLocked);

                mirroredJoint = control_map.has("mirrored") ? control_map["mirrored"].asBoolean() : false;
                mPoserAnimator.setRotationIsMirrored(avatar, *poserJoint, mirroredJoint);
            }

            if (version > 6 && !startFromZeroRot && !loadSelective)
                loadSuccess = mPoserAnimator.loadPosingState(avatar, true, pose);
        }
    }
    catch ( const std::exception & e )
    {
        loadSuccess = false;
        LL_WARNS("Posing") << "Everything caught fire trying to load the pose: " << poseFileName << " exception: " << e.what() << LL_ENDL;
    }

    return loadSuccess;
}

void FSFloaterPoser::startPosingSelf()
{
    if (!gAgentAvatarp || gAgentAvatarp.isNull())
        return;

    setUiSelectedAvatar(gAgentAvatarp->getID());
    LLVOAvatar* avatar = getAvatarByUuid(gAgentAvatarp->getID());
    if (!avatar)
        return;

    bool arePosingSelected = mPoserAnimator.isPosingAvatar(avatar);
    if (!arePosingSelected && couldAnimateAvatar(avatar))
        mPoserAnimator.tryPosingAvatar(avatar);

    onAvatarSelect();
}

void FSFloaterPoser::stopPosingAllAvatars()
{
    if (!gAgentAvatarp || gAgentAvatarp.isNull() || !mAvatarSelectionScrollList)
        return;

    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        LLUUID      selectedAvatarId = cell->getValue().asUUID();
        LLVOAvatar* listAvatar       = getAvatarByUuid(selectedAvatarId);

        if (mPoserAnimator.isPosingAvatar(listAvatar))
            mPoserAnimator.stopPosingAvatar(listAvatar);
    }

    onAvatarSelect();
}

namespace
{
/// Makes a name safe and ASCII-only for a file name. Each character beyond ASCII becomes one underscore, not one per byte.
/// Names made alike by this are told apart by the identifier given to them, so are not a concern.
std::string sanitiseForAutoSaveFileName(const std::string& name)
{
    constexpr size_t         MAXIMUM_LENGTH = 40;
    constexpr std::string_view FORBIDDEN    = "<>:\"/\\|?*";

    std::string safe;
    for (unsigned char c : name)
    {
        if ((c & 0xC0) == 0x80)
            continue; // the rest of a multi-byte character, already replaced

        safe += (c >= ' ' && c <= '~' && FORBIDDEN.find(static_cast<char>(c)) == std::string_view::npos) ? static_cast<char>(c) : '_';
        if (safe.size() >= MAXIMUM_LENGTH)
            break;
    }

    LLStringUtil::trim(safe);
    while (!safe.empty() && safe.back() == '.') // Windows drops trailing dots
        safe.pop_back();

    return safe.empty() ? "unnamed" : safe;
}

/// Whether the pose file was written by autosave; anything else is the user's, and is never replaced or removed.
bool isAutoSaveFile(const std::string& path)
{
    llifstream infile;
    infile.open(path);
    if (!infile.is_open())
        return false;

    LLSD pose;
    if (LLSDSerialize::fromXML(pose, infile) == LLSDParser::PARSE_FAILURE)
        return false;

    return pose.has("autosave");
}

/// Whether a file name, without extension, is the prefix followed by an animesh identifier: eight hex digits in brackets.
bool isAutoSaveOfAnimesh(const std::string& fileName, const std::string& prefix)
{
    constexpr size_t ID_LENGTH = 8;
    if (fileName.size() != prefix.size() + ID_LENGTH + 1 || fileName.compare(0, prefix.size(), prefix) != 0 || fileName.back() != ']')
        return false;

    for (size_t i = prefix.size(); i < prefix.size() + ID_LENGTH; ++i)
    {
        if (!std::isxdigit(static_cast<unsigned char>(fileName[i])))
            return false;
    }

    return true;
}

/// Whether a file name, without extension, ends with the identifier of an animesh's object, whatever it was named.
bool isAutoSaveOfObject(const std::string& fileName, const std::string& objectId)
{
    const std::string suffix = " [" + objectId + "]";
    return !objectId.empty() && fileName.size() > suffix.size() &&
           fileName.compare(fileName.size() - suffix.size(), suffix.size(), suffix) == 0;
}
}  // namespace

void FSFloaterPoser::autoSaveAllPosedAvatars()
{
    // Runs when closing, including when the viewer is quitting: no dialogs, no waiting, and nothing allowed to escape.
    try
    {
        if (!gAgentAvatarp || gAgentAvatarp.isNull() || !mAvatarSelectionScrollList)
            return;

        std::set<std::string>        namesUsed;
        std::vector<AnimeshAutoSave> animeshSaved;
        for (auto listItem : mAvatarSelectionScrollList->getAllData())
        {
            LLScrollListCell* uuidCell = listItem->getColumn(COL_UUID);
            LLScrollListCell* nameCell = listItem->getColumn(COL_NAME);
            if (!uuidCell || !nameCell)
                continue;

            LLVOAvatar* avatar = getAvatarByUuid(uuidCell->getValue().asUUID());
            if (!avatar || !mPoserAnimator.isPosingAvatar(avatar))
                continue;

            if (mPoserAnimator.getUnsavedEditCount(avatar) < AUTOSAVE_MINIMUM_EDITS)
                continue;

            // Name the file for what identifies the avatar, not what it is called: display names are not unique.
            std::string      stem;
            AnimeshAutoSave animesh;
            if (avatar->isSelf())
            {
                // the account name never changes and no two are alike
                LLAvatarName avatarName;
                stem = LLAvatarNameCache::get(avatar->getID(), &avatarName) ? sanitiseForAutoSaveFileName(avatarName.getUserName())
                                                                              : avatar->getID().asString();
            }
            else if (avatar->isControlAvatar())
            {
                // An animesh is given a new ID each time the viewer makes it, so use that of the object, which lasts while rezzed.
                // Another file of the same name and an older object is replaced below.
                LLUUID objectId = avatar->getID();
                if (auto controlAvatar = dynamic_cast<LLControlAvatar*>(avatar))
                {
                    const LLVOVolume*     rootVolume     = controlAvatar->mRootVolp;
                    const LLViewerObject* rootEditObject = rootVolume ? rootVolume->getRootEdit() : nullptr;
                    if (rootEditObject)
                        objectId = rootEditObject->getID();
                }

                const std::string animeshName = sanitiseForAutoSaveFileName(nameCell->getValue().asString());
                animesh.prefix                = AUTOSAVE_FILE_PREFIX + animeshName + " [";
                animesh.objectId              = objectId.asString().substr(0, 8);
                stem                          = animeshName + " [" + animesh.objectId + "]";
            }
            else
            {
                stem = avatar->getID().asString();
            }

            // Never replace what isn't an autosave, whatever it is called: look for a name that is free, or ours.
            const std::string baseName = AUTOSAVE_FILE_PREFIX + stem;
            std::string       fileName = baseName;
            bool              nameFound = false;
            for (S32 attempt = 2; attempt < 20 && !nameFound; ++attempt)
            {
                std::string fullPath = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY,
                                                                      fileName + POSE_INTERNAL_FORMAT_FILE_EXT);
                nameFound = !namesUsed.count(fileName) && (!gDirUtilp->fileExists(fullPath) || isAutoSaveFile(fullPath));
                if (!nameFound)
                    fileName = baseName + " (" + std::to_string(attempt) + ")";
            }

            if (!nameFound)
            {
                LL_WARNS("Poser") << "No free name to autosave pose as " << baseName << LL_ENDL;
                continue;
            }

            if (savePoseToXml(avatar, fileName, true))
            {
                namesUsed.insert(fileName);
                if (!animesh.prefix.empty())
                    animeshSaved.push_back(animesh);
                LL_INFOS("Poser") << "Autosaved pose as " << fileName << LL_ENDL;
            }
            else
            {
                LL_WARNS("Poser") << "Failed to autosave pose as " << fileName << LL_ENDL;
            }
        }

        if (!namesUsed.empty())
            tidyAutoSaveFiles(namesUsed, animeshSaved);
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Poser") << "Exception caught autosaving poses: " << e.what() << LL_ENDL;
    }
}

void FSFloaterPoser::tidyAutoSaveFiles(const std::set<std::string>& writtenThisRun, const std::vector<AnimeshAutoSave>& animeshSaved) const
{
    struct AutoSaveFile
    {
        time_t      modified;
        bool        written;
        std::string path;
    };

    std::string dir = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);

    std::vector<AutoSaveFile> files;
    std::string               file;
    llstat                    stat_data;
    LLDirIterator             dir_iter(dir, std::string(AUTOSAVE_FILE_PREFIX) + POSE_INTERNAL_FORMAT_FILE_MASK);
    while (dir_iter.next(file))
    {
        std::string path = gDirUtilp->add(dir, file);
        if (!isAutoSaveFile(path))
            continue; // the user's own, which merely has a similar name

        std::string baseName = gDirUtilp->getBaseFileName(file, true);
        bool        written  = writtenThisRun.count(baseName) > 0;

        // An animesh made again has a new object, leaving its autosave from the old one behind; and one which was named
        // something else when last saved, such as before the sim gave its name, is the same object by its ID.
        bool stale = !written && std::any_of(animeshSaved.begin(), animeshSaved.end(),
                                             [&baseName](const AnimeshAutoSave& animesh)
                                             {
                                                 return isAutoSaveOfAnimesh(baseName, animesh.prefix) ||
                                                        isAutoSaveOfObject(baseName, animesh.objectId);
                                             });
        if (stale)
        {
            LL_INFOS("Poser") << "Removing autosave of an animesh no longer there: " << path << LL_ENDL;
            LLFile::remove(path);
            continue;
        }

        files.push_back({ LLFile::stat(path, &stat_data) ? 0 : stat_data.st_mtime, written, path });
    }

    if (files.size() <= AUTOSAVE_MAXIMUM_FILES)
        return;

    // what was just written is kept; then the newest
    std::sort(files.begin(), files.end(),
              [](const AutoSaveFile& a, const AutoSaveFile& b)
              { return a.written != b.written ? a.written : a.modified > b.modified; });
    for (size_t i = AUTOSAVE_MAXIMUM_FILES; i < files.size(); ++i)
    {
        LL_INFOS("Poser") << "Removing old autosave " << files[i].path << LL_ENDL;
        LLFile::remove(files[i].path);
    }
}

void FSFloaterPoser::onPoseStartStop()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    bool arePosingSelected = mPoserAnimator.isPosingAvatar(avatar);
    if (arePosingSelected)
    {
        mPoserAnimator.stopPosingAvatar(avatar);
    }
    else
    {
        if (!couldAnimateAvatar(avatar))
            return;

        if (!havePermissionToAnimateAvatar(avatar))
            return;

        mPoserAnimator.tryPosingAvatar(avatar);
    }

    onAvatarsRefresh();
    onAvatarSelect();
}

bool FSFloaterPoser::couldAnimateAvatar(LLVOAvatar* avatar) const
{
    if (!avatar || avatar->isDead())
        return false;
    if (avatar->getRegion() != gAgent.getRegion())
        return false;

    return true;
}

bool FSFloaterPoser::havePermissionToAnimateAvatar(LLVOAvatar* avatar) const
{
    if (!avatar || avatar->isDead())
        return false;
    if (avatar->isSelf())
        return true;

    if (avatar->isControlAvatar())
    {
        LLControlAvatar*      control_av     = dynamic_cast<LLControlAvatar*>(avatar);
        const LLVOVolume*     rootVolume     = control_av->mRootVolp;
        const LLViewerObject* rootEditObject = (rootVolume) ? rootVolume->getRootEdit() : NULL;
        if (!rootEditObject)
            return false;

        return rootEditObject->permYouOwner();
    }

    return false;
}

bool FSFloaterPoser::havePermissionToAnimateOtherAvatar(LLVOAvatar* avatar) const
{
    if (!avatar || avatar->isDead())
        return false;

    return false;
}

void FSFloaterPoser::poseControlsEnable(bool enable)
{
    mTrackballPnl->setEnabled(enable);
    mFlipPoseBtn->setEnabled(enable);
    mFlipJointBtn->setEnabled(enable);
    mRecaptureBtn->setEnabled(enable);
    mTogglePosingBonesBtn->setEnabled(enable);
    mLoadPosesBtn->setEnabled(enable);
    mSavePosesBtn->setEnabled(enable);
    mPoseSaveNameEditor->setEnabled(enable);
    mBtnJointReset->setEnabled(enable);
    mRedoChangeBtn->setEnabled(enable);
    mUndoChangeBtn->setEnabled(enable);
    mPositionPnl->setEnabled(enable);
    mMoveTabPnl->setEnabled(enable);
    mTrackballButtonPnl->setEnabled(enable);
}

void FSFloaterPoser::refreshJointScrollListMembers()
{
    mEntireAvJointScroll->clearRows();
    mBodyJointsScrollList->clearRows();
    mFaceJointsScrollList->clearRows();
    mHandJointsScrollList->clearRows();
    mMiscJointsScrollList->clearRows();
    mCollisionVolumesScrollList->clearRows();

    std::vector<FSPoserAnimator::FSPoserJoint>::const_iterator poserJoint_iter;
    for (poserJoint_iter = mPoserAnimator.PoserJoints.begin();
         poserJoint_iter != mPoserAnimator.PoserJoints.end();
         ++poserJoint_iter)
    {
        LLSD row = createRowForJoint(poserJoint_iter->jointName(), false);
        if (!row)
            continue;

        LLScrollListItem *item = nullptr;
        bool hasListHeader = hasString(XML_LIST_HEADER_STRING_PREFIX + poserJoint_iter->jointName());

        switch (poserJoint_iter->boneType())
        {
            case WHOLEAVATAR:
                item = mEntireAvJointScroll->addElement(row);
                mEntireAvJointScroll->selectFirstItem();
                break;

            case BODY:
                if (hasListHeader)
                    addHeaderRowToScrollList(poserJoint_iter->jointName(), mBodyJointsScrollList);

                item = mBodyJointsScrollList->addElement(row);
                break;

            case FACE:
                if (hasListHeader)
                    addHeaderRowToScrollList(poserJoint_iter->jointName(), mFaceJointsScrollList);

                item = mFaceJointsScrollList->addElement(row);
                break;

            case HANDS:
                if (hasListHeader)
                    addHeaderRowToScrollList(poserJoint_iter->jointName(), mHandJointsScrollList);

                item = mHandJointsScrollList->addElement(row);
                break;

            case MISC:
                if (hasListHeader)
                    addHeaderRowToScrollList(poserJoint_iter->jointName(), mMiscJointsScrollList);

                item = mMiscJointsScrollList->addElement(row);
                break;

            case COL_VOLUMES:
                if (hasListHeader)
                    addHeaderRowToScrollList(poserJoint_iter->jointName(), mCollisionVolumesScrollList);

                item = mCollisionVolumesScrollList->addElement(row);
                break;
        }
    }

    refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::addHeaderRowToScrollList(const std::string& jointName, LLScrollListCtrl* bodyJointsScrollList)
{
    LLSD headerRow = createRowForJoint(jointName, true);
    if (!headerRow)
        return;

    LLScrollListItem *hdrRow = bodyJointsScrollList->addElement(headerRow);
    hdrRow->setEnabled(false);
}

LLSD FSFloaterPoser::createRowForJoint(const std::string& jointName, bool isHeaderRow)
{
    if (jointName.empty())
        return {};

    std::string headerValue = "";
    if (isHeaderRow)
        headerValue = tryGetString("icon_category");

    std::string jointValue    = jointName;
    std::string parameterName = (isHeaderRow ? XML_LIST_HEADER_STRING_PREFIX : XML_LIST_TITLE_STRING_PREFIX) + jointName;
    if (hasString(parameterName))
        jointValue = getString(parameterName);
    else
        return {};

    LLSD row;
    row["columns"][COL_ICON]["column"] = "icon";
    row["columns"][COL_ICON]["type"]   = "icon";
    row["columns"][COL_ICON]["value"]  = headerValue;
    row["columns"][COL_NAME]["column"] = "joint";
    row["columns"][COL_NAME]["value"]  = jointValue;
    row["columns"][COL_UUID]["column"] = "internal_name";
    row["columns"][COL_UUID]["value"] = isHeaderRow ? "" : jointName;

    return row;
}

void FSFloaterPoser::onToggleLoadSavePanel()
{
    if (isMinimized())
        return;

    // Get the load/save button toggle state, find the load/save panel, and set its visibility
    bool loadSavePanelExpanded = mToggleLoadSavePanelBtn->getValue().asBoolean();
    mPosesLoadSavePnl->setVisible(loadSavePanelExpanded);
    mLoadPosesBtn->setVisible(loadSavePanelExpanded);
    mSavePosesBtn->setVisible(loadSavePanelExpanded);
    mBrowserFolderBtn->setVisible(loadSavePanelExpanded);

    // change the width of the Poser panel for the (dis)appearance of the load/save panel
    S32 currentWidth       = getRect().getWidth();
    S32 loadSavePanelWidth = mPosesLoadSavePnl->getRect().getWidth();

    S32 poserFloaterHeight = getRect().getHeight();
    S32 poserFloaterWidth  = loadSavePanelExpanded ? currentWidth + loadSavePanelWidth : currentWidth - loadSavePanelWidth;

    if (poserFloaterWidth < 0)
        return;

    reshape(poserFloaterWidth, poserFloaterHeight);

    if (loadSavePanelExpanded)
        refreshPoseScroll(mPosesScrollList);
}

void FSFloaterPoser::onToggleMirrorChange()
{
    setRotationChangeButtons(true, false);
}

void FSFloaterPoser::onToggleSympatheticChange()
{
    setRotationChangeButtons(false, true);
}

void FSFloaterPoser::setRotationChangeButtons(bool togglingMirror, bool togglingSympathetic)
{
    if (togglingSympathetic)
        mToggleMirrorRotationBtn->setValue(false);

    if (togglingMirror)
        mToggleSympatheticRotationBtn->setValue(false);

    refreshTrackpadCursor();
}

void FSFloaterPoser::onToggleRotationFrameButton(const LLUICtrl* toggleButton)
{
    if (!toggleButton)
        return;

    if (bool buttonDown = toggleButton->getValue().asBoolean())
    {
        mBtnAvatarFrame->setValue(toggleButton == mBtnAvatarFrame);
        mBtnScreenFrame->setValue(toggleButton == mBtnScreenFrame);
        mBtnWorldFrame->setValue(toggleButton == mBtnWorldFrame);
    }

    FSToolCompPose::getInstance()->setReferenceFrame(getReferenceFrame());
    FSToolCompPoseTranslate::getInstance()->setReferenceFrame(getReferenceFrame());
    refreshRotationSlidersAndSpinners();
}

void FSFloaterPoser::onUndoLastChange()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    mPoserAnimator.undoOrRedo(avatar, getPosedSelectedJoints(avatar), false);

    enableOrDisableRedoAndUndoButton();
    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    refreshPositionSlidersAndSpinners();
    refreshScaleSlidersAndSpinners();
    refreshTrackpadCursor();
    if (getSavingToBvh())
        refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::onSetAvatarToTpose()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    setSavePosesButtonText(false);
    mPoserAnimator.clearAllPins(avatar);

    // This discards all undo history and must not itself be undoable: undo must never bring back rotations
    // captured from an in-world animation once the record of that animation's ownership has been purged.
    mPoserAnimator.setAllAvatarStartingRotationsToZero(avatar);

    refreshPinButton();
    refreshTextHighlightingOnJointScrollLists();
    enableOrDisableRedoAndUndoButton();
}

void FSFloaterPoser::onResetJoint(const LLSD& data)
{
    int resetType = data.asInteger();

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    {
        FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_RESET);

        // release pins before resetting anything, or they would re-bend joints which have just been reset
        for (auto item : selectedJoints)
        {
            if (mPoserAnimator.isPosingAvatarJoint(avatar, *item))
                mPoserAnimator.releasePinsOfLimb(avatar, *item, getUiSelectedBoneDeflectionStyle());
        }

        for (auto item : selectedJoints)
        {
            bool currentlyPosing = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
            if (!currentlyPosing)
                continue;

            mPoserAnimator.resetJoint(avatar, *item, getUiSelectedBoneDeflectionStyle());
        }
    }

    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    refreshPositionSlidersAndSpinners();
    refreshScaleSlidersAndSpinners();
    refreshTrackpadCursor();
    enableOrDisableRedoAndUndoButton();
    refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::onRedoLastChange()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    mPoserAnimator.undoOrRedo(avatar, getPosedSelectedJoints(avatar), true);

    enableOrDisableRedoAndUndoButton();
    refreshPinButton();
    refreshRotationSlidersAndSpinners();
    refreshTrackpadCursor();
    refreshScaleSlidersAndSpinners();
    refreshPositionSlidersAndSpinners();
    if (getSavingToBvh())
        refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::enableOrDisableRedoAndUndoButton()
{
    const FSPoseHistoryEntry* undoEntry = nullptr;
    const FSPoseHistoryEntry* redoEntry = nullptr;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (avatar && mPoserAnimator.isPosingAvatar(avatar))
    {
        const auto joints = getPosedSelectedJoints(avatar);
        undoEntry         = mPoserAnimator.getNextHistoryEntry(avatar, joints, false);
        redoEntry         = mPoserAnimator.getNextHistoryEntry(avatar, joints, true);
    }

    mUndoChangeBtn->setEnabled(undoEntry != nullptr);
    mUndoChangeBtn->setToolTip(describeHistoryEntry(undoEntry, "history_undo"));
    mRedoChangeBtn->setEnabled(redoEntry != nullptr);
    mRedoChangeBtn->setToolTip(describeHistoryEntry(redoEntry, "history_redo"));
}

std::vector<const FSPoserAnimator::FSPoserJoint*> FSFloaterPoser::getPosedSelectedJoints(LLVOAvatar* avatar)
{
    std::vector<const FSPoserAnimator::FSPoserJoint*> joints;
    for (auto item : getUiSelectedPoserJoints())
    {
        if (mPoserAnimator.isPosingAvatarJoint(avatar, *item))
            joints.push_back(item);
    }

    return joints;
}

std::string FSFloaterPoser::describeHistoryEntry(const FSPoseHistoryEntry* entry, const std::string& stringPrefix)
{
    if (!entry)
        return getString(stringPrefix + "_none");

    // in the order of E_PoserEditKind
    static const char* KIND_NAMES[] = { "rotate",    "move",       "scale", "reset", "flip", "recapture",
                                        "flip_pose", "symmetrize", "load" };
    static_assert(sizeof(KIND_NAMES) / sizeof(KIND_NAMES[0]) == POSER_EDIT_COUNT, "every kind of edit needs a name");

    std::string description = getString(std::string("history_kind_") + KIND_NAMES[entry->kind]);
    if (!entry->editedJoints.empty())
    {
        const std::string& jointName = *entry->editedJoints.begin();
        description += " " + (hasString("title_" + jointName) ? getString("title_" + jointName) : jointName);

        if (entry->editedJoints.size() > 1)
            description += " (+" + std::to_string(entry->editedJoints.size() - 1) + ")";
    }

    LLStringUtil::format_map_t args;
    args["[EDIT]"] = description;

    return getString(stringPrefix + "_tip", args);
}

void FSFloaterPoser::onToggleVisualManipulators()
{
    bool tools_enabled = mToggleVisualManipulators->getValue().asBoolean() && mPoserAnimator.isPosingAvatar(getUiSelectedAvatar());

    if (tools_enabled)
        enableVisualManipulators();
    else
        disableVisualManipulators();
}

void FSFloaterPoser::selectJointByName(const std::string& jointName)
{
    LLTabContainer* tabContainer = mJointsTabs;
    std::vector<LLPanel*> panels = {
        mPositionRotationPnl,
        mBodyJointsPnl,
        mFaceTabs,
        mHandsTabs,
        mMiscJointsPnl,
        mCollisionVolumesPnl
    };
    
    std::vector<LLScrollListCtrl*> scrollLists = {
        mEntireAvJointScroll,
        mBodyJointsScrollList,
        mFaceJointsScrollList,
        mHandJointsScrollList,
        mMiscJointsScrollList,
        mCollisionVolumesScrollList
    };

    bool found = false;
    for (S32 i = 0; i < tabContainer->getTabCount(); ++i)
    {
        LLPanel* panel = tabContainer->getPanelByIndex(i);
        tabContainer->selectTabPanel(panel);

        // Hands and face tabs have their own tabpanels for joints and presets, want to select a joint
        if (panel == mHandsTabs)
            mHandsTabs->selectTabPanel(mHandsJointsPnl);
        else if (panel == mFaceTabs)
            mFaceTabs->selectTabPanel(mFaceJointsPnl);

        auto scrollList = getScrollListForTab(panel);
        if (!scrollList)
            continue;

        std::vector<LLScrollListItem*> items = scrollList->getAllData();
        for (auto item : items)
        {
            LLScrollListCell* cell = item->getColumn(COL_UUID);
            if (!cell)
                continue;

            std::string userDataName = cell->getValue().asString();
            if (userDataName.empty())
                continue;

            if (boost::iequals(userDataName, jointName))
            {
                tabContainer->selectTab(i);
                scrollList->selectNthItem(scrollList->getItemIndex(item));
                scrollList->scrollToShowSelected();
                onJointTabSelect(); // selecting programmatically does not commit, so refresh the UI and manipulators here
                return; // Exit the loop once we've found and selected the joint
            }
        }
    }
    LL_WARNS() << "Joint not found: " << jointName << LL_ENDL;
}

LLScrollListCtrl* FSFloaterPoser::getScrollListForTab(LLPanel* tabPanel) const
{
    if (tabPanel == mPositionRotationPnl)
    {
        return mEntireAvJointScroll;
    }
    else if (tabPanel == mBodyJointsPnl)
    {
        return mBodyJointsScrollList;
    }
    else if (tabPanel == mFaceTabs)
    {
        return mFaceJointsScrollList;
    }
    else if (tabPanel == mHandsTabs)
    {
        return mHandJointsScrollList;
    }
    else if (tabPanel == mMiscJointsPnl)
    {
        return mMiscJointsScrollList;
    }
    else if (tabPanel == mCollisionVolumesPnl)
    {
        return mCollisionVolumesScrollList;
    }

    return nullptr;
}

std::vector<const FSPoserAnimator::FSPoserJoint*> FSFloaterPoser::getUiSelectedPoserJoints() const
{
    std::vector<const FSPoserAnimator::FSPoserJoint*> joints;

    auto activeTab = mJointsTabs->getCurrentPanel();
    if (!activeTab)
    {
        return joints;
    }

    LLScrollListCtrl* scrollList{ nullptr };

    scrollList = getScrollListForTab(activeTab);
    if (activeTab == mPositionRotationPnl)
    {
        mEntireAvJointScroll->selectFirstItem();
    }
    else if (activeTab == mHandsTabs)
    {
        auto activeHandsSubTab = mHandsTabs->getCurrentPanel();
        if (!activeHandsSubTab)
        {
            return joints;
        }
    }
    if (!scrollList)
    {
        return joints;
    }

    for (auto item : scrollList->getAllSelected())
    {
        LLScrollListCell* cell = item->getColumn(COL_UUID);
        if (!cell)
            continue;

        std::string userDataName = cell->getValue().asString();
        if (userDataName.empty())
            continue;

        if (auto* userData = mPoserAnimator.getPoserJointByName(userDataName))
        {
            joints.push_back(userData);
        }
    }

    return joints;
}

void FSFloaterPoser::updateManipWithFirstSelectedJoint(const std::vector<const FSPoserAnimator::FSPoserJoint*>& joints) const
{
    auto avatarp = getUiSelectedAvatar();
    if (!avatarp)
        return;

    bool haveImplicitPermission = havePermissionToAnimateAvatar(avatarp);
    bool iCanPoseThem           = havePermissionToAnimateOtherAvatar(avatarp);

    if (haveImplicitPermission || iCanPoseThem)
    {
        if (joints.empty())
        {
            FSToolCompPose::getInstance()->setJoint(nullptr);
            FSToolCompPoseTranslate::getInstance()->setJoint(nullptr);
        }
        else
        {
            FSToolCompPose::getInstance()->setJoint(avatarp->getJoint(joints[0]->jointName()));
            FSToolCompPoseTranslate::getInstance()->setJoint(avatarp->getJoint(joints[0]->jointName()));
        }
    }
    else
        disableVisualManipulators();
}

E_RotationStyle FSFloaterPoser::getUiSelectedBoneRotationStyle(const std::string& jointName) const
{
    if (jointName.empty())
        return ABSOLUTE_ROT;

    bool hasRotationStylePreferenceParameter = hasString(XML_JOINT_DELTAROT_STRING_PREFIX + jointName);
    if (!hasRotationStylePreferenceParameter)
        return ABSOLUTE_ROT;
 
    std::string paramValue = getString(XML_JOINT_DELTAROT_STRING_PREFIX + jointName);
    if (paramValue == "true")
        return DELTAIC_ROT;

    return ABSOLUTE_ROT;
}

E_BoneDeflectionStyles FSFloaterPoser::getUiSelectedBoneDeflectionStyle() const
{
    bool isDelta = mToggleDeltaModeBtn->getValue().asBoolean();

    if (mToggleMirrorRotationBtn->getValue().asBoolean())
        return isDelta ? MIRROR_DELTA : MIRROR;

    if (mToggleSympatheticRotationBtn->getValue().asBoolean())
        return isDelta ? SYMPATHETIC_DELTA : SYMPATHETIC;

    return isDelta ? DELTAMODE : NONE;
}

LLVOAvatar* FSFloaterPoser::getUiSelectedAvatar() const
{
    LLScrollListItem* item = mAvatarSelectionScrollList->getFirstSelected();
    if (!item)
        return nullptr;

    LLScrollListCell* cell = item->getColumn(COL_UUID);
    if (!cell)
        return nullptr;

    LLUUID selectedAvatarId = cell->getValue().asUUID();

    return getAvatarByUuid(selectedAvatarId);
}

void FSFloaterPoser::setUiSelectedAvatar(const LLUUID& avatarToSelect)
{
    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        LLUUID avatarId = cell->getValue().asUUID();
        if (avatarId != avatarToSelect)
            continue;

        listItem->setSelected(true);
        break;
    }
}

void FSFloaterPoser::setPoseSaveFileTextBoxToUiSelectedAvatarSaveFileName()
{
    LLScrollListItem* item = mAvatarSelectionScrollList->getFirstSelected();
    if (!item)
        return;

    LLScrollListCell* cell = item->getColumn(COL_SAVE);
    if (!cell)
        return;

    std::string lastSetName = cell->getValue().asString();
    if (lastSetName.empty())
        return;

    LLStringExplicit name = LLStringExplicit(lastSetName);
    mPoseSaveNameEditor->setText(name);
}

void FSFloaterPoser::setUiSelectedAvatarSaveFileName(const std::string& saveFileName)
{
    LLScrollListItem* item = mAvatarSelectionScrollList->getFirstSelected();
    if (!item)
        return;

    LLScrollListCell* cell = item->getColumn(COL_SAVE);
    if (!cell)
        return;

    return cell->setValue(saveFileName);
}

LLVOAvatar* FSFloaterPoser::getAvatarByUuid(const LLUUID& avatarToFind) const
{
    if (avatarToFind.isNull())
        return nullptr;

    for (LLCharacter* character : LLCharacter::sInstances)
    {
        if (avatarToFind != character->getID())
            continue;

        LLVOAvatar* avatar = dynamic_cast<LLVOAvatar*>(character);
        return avatar;
    }

    return nullptr;
}

void FSFloaterPoser::onPositionSet()
{
    LLVector3 absolutePosition, deltaPosition;
    absolutePosition.mV[VX] = (F32)mAdvPosXSpnr->getValue().asReal();
    absolutePosition.mV[VY] = (F32)mAdvPosYSpnr->getValue().asReal();
    absolutePosition.mV[VZ] = (F32)mAdvPosZSpnr->getValue().asReal();

    mInOutSpnr->setValue(absolutePosition.mV[VX]);
    mLeftRightSpnr->setValue(absolutePosition.mV[VY]);
    mUpDownSpnr->setValue(absolutePosition.mV[VZ]);
    mAdvPosXSlider->setValue(absolutePosition.mV[VX]);
    mAdvPosYSlider->setValue(absolutePosition.mV[VY]);
    mAdvPosZSlider->setValue(absolutePosition.mV[VZ]);
    mPosXSlider->setValue(absolutePosition.mV[VX]);
    mPosYSlider->setValue(absolutePosition.mV[VY]);
    mPosZSlider->setValue(absolutePosition.mV[VZ]);

    deltaPosition       = absolutePosition - mLastSliderPosition;
    mLastSliderPosition = absolutePosition;

    setSelectedJointsPosition(deltaPosition);
    refreshPositionSlidersAndSpinners();
    enableOrDisableRedoAndUndoButton();
}

void FSFloaterPoser::onScaleSet()
{
    F32 scX = (F32)mScaleXSpnr->getValue().asReal();
    F32 scY = (F32)mScaleYSpnr->getValue().asReal();
    F32 scZ = (F32)mScaleZSpnr->getValue().asReal();

    mAdvScaleXSlider->setValue(scX);
    mAdvScaleYSlider->setValue(scY);
    mAdvScaleZSlider->setValue(scZ);

    setSelectedJointsScale(scX, scY, scZ);
    refreshScaleSlidersAndSpinners();
    enableOrDisableRedoAndUndoButton();
}

void FSFloaterPoser::onTrackballChanged()
{
    LLVector3 trackPadDeltaPos;
    LLSD      deltaPosition = mAvatarTrackball->getValueDelta();

    if (deltaPosition.isArray() && deltaPosition.size() == 3)
        trackPadDeltaPos.setValue(deltaPosition);
    else
        return;

    F32 trackPadSensitivity = llmax(gSavedSettings.getF32(POSER_TRACKPAD_SENSITIVITY_SAVE_KEY), 0.0001f);

    trackPadDeltaPos[VX] *= NormalTrackpadRangeInRads * trackPadSensitivity * RAD_TO_DEG;
    trackPadDeltaPos[VY] *= NormalTrackpadRangeInRads * trackPadSensitivity * RAD_TO_DEG;
    trackPadDeltaPos[VZ] *= NormalTrackpadRangeInRads * RAD_TO_DEG;

    F32 axis1 = clipRange((F32)mYawSpnr->getValue().asReal() + trackPadDeltaPos[VX]);
    F32 axis2 = (F32)mPitchSpnr->getValue().asReal() + trackPadDeltaPos[VY];
    F32 axis3 = (F32)mRollSpnr->getValue().asReal() + trackPadDeltaPos[VZ];

    mYawSpnr->setValue(axis1);
    mPitchSpnr->setValue(axis2);
    mRollSpnr->setValue(axis3);

    onYawPitchRollChanged(true);
}

F32 FSFloaterPoser::clipRange(F32 value)
{
    F32 result = fmodf(value, 3600.f); // to avoid time consuming while loops
    while (result > 180.f)
        result -= 360.f;
    while (result < -180.f)
        result += 360.f;

    return result;
}

void FSFloaterPoser::onYawPitchRollChanged(bool skipUpdateTrackpad)
{
    LLVector3 absoluteRotation, deltaRotation;
    absoluteRotation.mV[VX] = (F32)mYawSpnr->getValue().asReal();
    absoluteRotation.mV[VY] = (F32)mPitchSpnr->getValue().asReal();
    absoluteRotation.mV[VZ] = (F32)mRollSpnr->getValue().asReal();

    mAdvRotXSlider->setValue(absoluteRotation.mV[VY]);
    mAdvRotYSlider->setValue(absoluteRotation.mV[VX]);
    mAdvRotZSlider->setValue(absoluteRotation.mV[VZ]);

    absoluteRotation *= DEG_TO_RAD;
    deltaRotation = absoluteRotation - mLastSliderRotation;
    mLastSliderRotation = absoluteRotation;

    setSelectedJointsRotation(absoluteRotation, deltaRotation);
    enableOrDisableRedoAndUndoButton();

    if (!skipUpdateTrackpad)
        refreshTrackpadCursor();
}

void FSFloaterPoser::onAdjustTrackpadSensitivity()
{
    refreshTrackpadCursor();
}

void FSFloaterPoser::refreshTrackpadCursor()
{
    F32 trackPadSensitivity = llmax(gSavedSettings.getF32(POSER_TRACKPAD_SENSITIVITY_SAVE_KEY), 0.0001f);
    F32 axis1 = (F32)mYawSpnr->getValue().asReal() * DEG_TO_RAD / NormalTrackpadRangeInRads / trackPadSensitivity;
    F32 axis2 = (F32)mPitchSpnr->getValue().asReal() * DEG_TO_RAD / NormalTrackpadRangeInRads / trackPadSensitivity;
    F32 axis3 = (F32)mRollSpnr->getValue().asReal() * DEG_TO_RAD / NormalTrackpadRangeInRads;

    mAvatarTrackball->setValue(axis1, axis2, axis3);
}

void FSFloaterPoser::refreshRotationSlidersAndSpinners()
{
    LLVector3 rotation = getRotationOfFirstSelectedJoint();

    mLastSliderRotation = rotation;
    mYawSpnr->setValue(rotation.mV[VX] *= RAD_TO_DEG);
    mPitchSpnr->setValue(rotation.mV[VY] *= RAD_TO_DEG);
    mRollSpnr->setValue(rotation.mV[VZ] *= RAD_TO_DEG);
    mAdvRotXSlider->setValue(rotation.mV[VY]);
    mAdvRotYSlider->setValue(rotation.mV[VX]);
    mAdvRotZSlider->setValue(rotation.mV[VZ]);
}

void FSFloaterPoser::refreshPositionSlidersAndSpinners()
{
    LLVector3 position = getPositionOfFirstSelectedJoint();

    mLastSliderPosition = position;
    mAdvPosXSlider->setValue(position.mV[VX]);
    mAdvPosXSpnr->setValue(position.mV[VX]);
    mAdvPosYSlider->setValue(position.mV[VY]);
    mAdvPosYSpnr->setValue(position.mV[VY]);
    mAdvPosZSlider->setValue(position.mV[VZ]);
    mAdvPosZSpnr->setValue(position.mV[VZ]);

    auto activeTab = mJointsTabs->getCurrentPanel();
    if (!activeTab)
        return;

    if (activeTab != mPositionRotationPnl)
        return; // if the active tab isn't the av position one, don't set anything.

    mPosXSlider->setValue(position.mV[VX]);
    mInOutSpnr->setValue(position.mV[VX]);
    mPosYSlider->setValue(position.mV[VY]);
    mLeftRightSpnr->setValue(position.mV[VY]);
    mPosZSlider->setValue(position.mV[VZ]);
    mUpDownSpnr->setValue(position.mV[VZ]);
}

void FSFloaterPoser::refreshScaleSlidersAndSpinners()
{
    LLVector3 rotation = getScaleOfFirstSelectedJoint();

    mAdvScaleXSlider->setValue(rotation.mV[VX]);
    mScaleXSpnr->setValue(rotation.mV[VX]);
    mAdvScaleYSlider->setValue(rotation.mV[VY]);
    mScaleYSpnr->setValue(rotation.mV[VY]);
    mAdvScaleZSlider->setValue(rotation.mV[VZ]);
    mScaleZSpnr->setValue(rotation.mV[VZ]);
}

void FSFloaterPoser::setSelectedJointsPosition(const LLVector3& deltaPos)
{
    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    E_BoneDeflectionStyles defl  = getUiSelectedBoneDeflectionStyle();
    E_PoserReferenceFrame  frame = getReferenceFrame();

    FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_MOVE);
    for (auto item : getUiSelectedPoserJoints())
    {
        bool currentlyPosingJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
        if (!currentlyPosingJoint)
            continue;

        mPoserAnimator.setJointPosition(avatar, item, deltaPos, frame, defl);
    }

    if (getSavingToBvh())
        refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::setSelectedJointsRotation(const LLVector3& absoluteRot, const LLVector3& deltaRot)
{
    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    auto                   selectedJoints   = getUiSelectedPoserJoints();
    bool                   savingToExternal = getSavingToBvh();
    E_BoneDeflectionStyles deflection       = getUiSelectedBoneDeflectionStyle();
    E_PoserReferenceFrame  frame            = getReferenceFrame();

    FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_ROTATE);
    for (auto item : selectedJoints)
    {
        bool currentlyPosingJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
        if (!currentlyPosingJoint)
            continue;

        auto oppositeJoint = mPoserAnimator.getPoserJointByName(item->mirrorJointName());
        if (oppositeJoint)
        {
            bool oppositeJointAlsoSelectedOnUi =
                std::find(selectedJoints.begin(), selectedJoints.end(), oppositeJoint) != selectedJoints.end();

            bool deflectionDoesOppositeLimbs = !(deflection == NONE || deflection == DELTAMODE);
            if (oppositeJointAlsoSelectedOnUi && deflectionDoesOppositeLimbs && item->dontFlipOnMirror())
                continue;
        }

        S32                   jointNegation = getJointNegation(frame, item->jointName());
        E_BoneAxisTranslation translation   = getJointTranslation(frame, item->jointName());
        E_RotationStyle       style         = getUiSelectedBoneRotationStyle(item->jointName());

        mPoserAnimator.setJointRotation(avatar, item, absoluteRot, deltaRot, deflection, frame, translation, jointNegation,
                                        savingToExternal, style);
    }

    if (savingToExternal)
        refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::setSelectedJointsScale(F32 x, F32 y, F32 z)
{
    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    LLVector3              vec3  = LLVector3(x, y, z);
    E_BoneDeflectionStyles defl  = getUiSelectedBoneDeflectionStyle();
    E_PoserReferenceFrame  frame = getReferenceFrame();

    FSScopedPoseEdit edit(mPoserAnimator, avatar, POSER_EDIT_SCALE);
    for (auto item : getUiSelectedPoserJoints())
    {
        bool currentlyPosingJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
        if (!currentlyPosingJoint)
            continue;

        mPoserAnimator.setJointScale(avatar, item, vec3, frame, defl);
    }
}

LLVector3 FSFloaterPoser::getRotationOfFirstSelectedJoint() const
{
    LLVector3 rotation;
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return rotation;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return rotation;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return rotation;

    E_PoserReferenceFrame frame = getReferenceFrame();

    rotation = mPoserAnimator.getJointRotation(avatar, *selectedJoints.front(), getJointTranslation(frame, selectedJoints.front()->jointName()),
                                        getJointNegation(frame, selectedJoints.front()->jointName()));

    return rotation;
}

LLVector3 FSFloaterPoser::getPositionOfFirstSelectedJoint() const
{
    LLVector3 position;
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return position;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return position;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return position;

    position = mPoserAnimator.getJointPosition(avatar, *selectedJoints.front());
    return position;
}

LLVector3 FSFloaterPoser::getScaleOfFirstSelectedJoint() const
{
    LLVector3 scale;
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return scale;

    LLVOAvatar *avatar = getUiSelectedAvatar();
    if (!avatar)
        return scale;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return scale;

    scale = mPoserAnimator.getJointScale(avatar, *selectedJoints.front());
    return scale;
}

void FSFloaterPoser::onJointTabSelect()
{
    markSelectedJointsToHighlight();
    refreshControlsForSelectedJoints();
}

void FSFloaterPoser::refreshControlsForSelectedJoints()
{
    refreshPositionSlidersAndSpinners();
    refreshRotationSlidersAndSpinners(); 
    refreshTrackpadCursor();
    enableOrDisableRedoAndUndoButton();
    refreshScaleSlidersAndSpinners();
    specifyVisualManipulatorArea();
    updateVisualManipulators();
    refreshPinButton();
}

E_BoneAxisTranslation FSFloaterPoser::getJointTranslation(E_PoserReferenceFrame frame, const std::string& jointName) const
{
    if (jointName.empty())
        return SWAP_NOTHING;

    std::string paramName;
    if (frame == POSER_FRAME_BONE)
        paramName = XML_JOINT_TRANSFORM_STRING_PREFIX + jointName;
    else
        paramName = XML_JOINT_FRAME_TRANSFORM_PREFIX + jointName;

    bool hasTransformParameter = hasString(paramName);
    if (!hasTransformParameter)
        return SWAP_NOTHING;

    std::string paramValue = getString(paramName);

    if (strstr(paramValue.c_str(), "SWAP_YAW_AND_ROLL"))
        return SWAP_YAW_AND_ROLL;
    else if (strstr(paramValue.c_str(), "SWAP_YAW_AND_PITCH"))
        return SWAP_YAW_AND_PITCH;
    else if (strstr(paramValue.c_str(), "SWAP_ROLL_AND_PITCH"))
        return SWAP_ROLL_AND_PITCH;
    else if (strstr(paramValue.c_str(), "SWAP_X2Y_Y2Z_Z2X"))
        return SWAP_X2Y_Y2Z_Z2X;
    else if (strstr(paramValue.c_str(), "SWAP_X2Z_Y2X_Z2Y"))
        return SWAP_X2Z_Y2X_Z2Y;
    else
        return SWAP_NOTHING;
}

S32 FSFloaterPoser::getJointNegation(E_PoserReferenceFrame frame, const std::string& jointName) const
{
    S32 result = NEGATE_NOTHING;

    if (jointName.empty())
        return result;

    std::string paramName;
    if (frame == POSER_FRAME_BONE)
        paramName = XML_JOINT_TRANSFORM_STRING_PREFIX + jointName;
    else
        paramName = XML_JOINT_FRAME_TRANSFORM_PREFIX + jointName;

    bool hasNegationParameter = hasString(paramName);
    if (!hasNegationParameter)
        return result;

    std::string paramValue = getString(paramName);

    if (strstr(paramValue.c_str(), "NEGATE_YAW"))
        result |= NEGATE_YAW;
    if (strstr(paramValue.c_str(), "NEGATE_PITCH"))
        result |= NEGATE_PITCH;
    if (strstr(paramValue.c_str(), "NEGATE_ROLL"))
        result |= NEGATE_ROLL;
    if (strstr(paramValue.c_str(), "NEGATE_ALL"))
        return NEGATE_ALL;

    return result;
}

E_PoserReferenceFrame FSFloaterPoser::getReferenceFrame() const
{
    bool toggleButtonValue = mBtnScreenFrame->getValue().asBoolean();
    if (toggleButtonValue)
        return POSER_FRAME_CAMERA;

    toggleButtonValue = mBtnAvatarFrame->getValue().asBoolean();
    if (toggleButtonValue)
        return POSER_FRAME_AVATAR;

    toggleButtonValue = mBtnWorldFrame->getValue().asBoolean();
    if (toggleButtonValue)
        return POSER_FRAME_WORLD;

    return POSER_FRAME_BONE;
}

/// <summary>
/// An event handler for selecting an avatar or animesh on the POSES_AVATAR_SCROLL_LIST_NAME.
/// In general this will refresh the views for joints or their proxies, and (dis/en)able elements of the view.
/// </summary>
void FSFloaterPoser::onAvatarSelect()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    bool          isSelf                 = avatar->isSelf();
    bool          haveImplicitPermission = havePermissionToAnimateAvatar(avatar); // self & control avatars you own
    bool          haveExplicitPermission = havePermissionToAnimateOtherAvatar(avatar); // as permissions allow

    if (haveImplicitPermission || haveExplicitPermission)
    {
        FSToolCompPose::getInstance()->setAvatar(avatar);
        FSToolCompPoseTranslate::getInstance()->setAvatar(avatar);
    }
    else
    {
        FSToolCompPose::getInstance()->setAvatar(nullptr);
        FSToolCompPoseTranslate::getInstance()->setAvatar(nullptr);
    }

    bool arePosingSelected = mPoserAnimator.isPosingAvatar(avatar);

    mStartStopPosingBtn->setEnabled(haveImplicitPermission);
    mStartStopPosingBtn->setValue(arePosingSelected);

    mSetToTposeButton->setEnabled(haveImplicitPermission && arePosingSelected);
    poseControlsEnable(arePosingSelected && haveImplicitPermission);

    refreshTextHighlightingOnAvatarScrollList();
    refreshTextHighlightingOnJointScrollLists();
    onJointTabSelect();
    setPoseSaveFileTextBoxToUiSelectedAvatarSaveFileName();
}

uuid_vec_t FSFloaterPoser::getNearbyAvatarsAndAnimeshes() const
{
    uuid_vec_t avatar_ids;

    for (LLCharacter* character : LLCharacter::sInstances)
    {
        LLVOAvatar* avatar = dynamic_cast<LLVOAvatar*>(character);
        if (!avatarIsNearbyMe(avatar))
            continue;

        bool isMuted = LLMuteList::getInstance()->isMuted(avatar->getID());
        if (isMuted)
            continue;

        bool isSelfOrCtrl = avatar->isControlAvatar() || avatar->isSelf();

        if (!isSelfOrCtrl)
            continue;

        avatar_ids.emplace_back(character->getID());
    }

    return avatar_ids;
}

bool FSFloaterPoser::avatarIsNearbyMe(LLCharacter* character) const
{
    if (!gAgentAvatarp || gAgentAvatarp.isNull() || !character)
        return false;

    LLVector3 separationVector = character->getCharacterPosition() - gAgentAvatarp->getCharacterPosition();

    return separationVector.magVec() < 50.f;
}

uuid_vec_t FSFloaterPoser::getCurrentlyListedAvatarsAndAnimeshes() const
{
    uuid_vec_t avatar_ids;

    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        LLUUID avatarId = cell->getValue().asUUID();
        avatar_ids.emplace_back(avatarId);
    }

    return avatar_ids;
}

S32 FSFloaterPoser::getAvatarListIndexForUuid(const LLUUID& toFind) const
{
    S32 result = -1;
    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        result++;

        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        LLUUID avatarId = cell->getValue().asUUID();
        if (avatarId == toFind)
            return result;
    }

    return -1;
}

void FSFloaterPoser::onAvatarsRefresh()
{
    uuid_vec_t avatarsToAddToList, avatarsToRemoveFromList;
    uuid_vec_t nearbyAvatarIds = getNearbyAvatarsAndAnimeshes();
    uuid_vec_t currentlyListedAvatars = getCurrentlyListedAvatarsAndAnimeshes();
    LLCommonUtils::computeDifference(nearbyAvatarIds, currentlyListedAvatars, avatarsToAddToList, avatarsToRemoveFromList);

    for (LLUUID toRemove : avatarsToRemoveFromList)
    {
        S32 indexToRemove = getAvatarListIndexForUuid(toRemove);
        if (indexToRemove >= 0)
            mAvatarSelectionScrollList->deleteSingleItem(indexToRemove);
    }

    std::string iconObjectName = "Inv_Object";
    if (hasString("icon_object"))
        iconObjectName = getString("icon_object");

    // Add non-Animesh avatars
    for (LLCharacter* character : LLCharacter::sInstances)
    {
        LLUUID uuid = character->getID();
        if (std::find(avatarsToAddToList.begin(), avatarsToAddToList.end(), uuid) == avatarsToAddToList.end())
            continue;

        LLVOAvatar* avatar = dynamic_cast<LLVOAvatar*>(character);
        if (!couldAnimateAvatar(avatar))
            continue;

        if (avatar->isControlAvatar())
            continue;

        LLAvatarName av_name;
        if (!LLAvatarNameCache::get(uuid, &av_name))
            continue;

        if (LLMuteList::getInstance()->isMuted(uuid))
            continue;

        if (!avatar->isSelf())
            continue;

        LLSD row;
        row["columns"][COL_ICON]["column"] = "icon";
        row["columns"][COL_ICON]["type"]   = "icon";
        row["columns"][COL_ICON]["value"]  = getIconNameForAvatar(avatar);
        row["columns"][COL_NAME]["column"] = "name";
        row["columns"][COL_NAME]["value"]  = av_name.getDisplayName();
        row["columns"][COL_UUID]["column"] = "uuid";
        row["columns"][COL_UUID]["value"]  = uuid;
        row["columns"][COL_SAVE]["column"] = "saveFileName";
        row["columns"][COL_SAVE]["value"]  = "";
        LLScrollListItem* item             = mAvatarSelectionScrollList->addElement(row);
    }

    // Add Animesh avatars
    for (auto character : LLControlAvatar::sInstances)
    {
        LLUUID uuid = character->getID();
        if (std::find(avatarsToAddToList.begin(), avatarsToAddToList.end(), uuid) == avatarsToAddToList.end())
            continue;

        LLControlAvatar* avatar = dynamic_cast<LLControlAvatar* >(character);
        if (!couldAnimateAvatar(avatar))
            continue;

        LLAvatarName av_name;
        std::string animeshName = getControlAvatarName(avatar);
        if (animeshName.empty())
            continue;

        LLSD row;
        row["columns"][COL_ICON]["column"] = "icon";
        row["columns"][COL_ICON]["type"]   = "icon";
        row["columns"][COL_ICON]["value"]  = iconObjectName;
        row["columns"][COL_NAME]["column"] = "name";
        row["columns"][COL_NAME]["value"]  = animeshName;
        row["columns"][COL_UUID]["column"] = "uuid";
        row["columns"][COL_UUID]["value"]  = avatar->getID();
        row["columns"][COL_SAVE]["column"] = "saveFileName";
        row["columns"][COL_SAVE]["value"]  = "";
        mAvatarSelectionScrollList->addElement(row);
    }

    mAvatarSelectionScrollList->updateLayout();
    refreshTextHighlightingOnAvatarScrollList();
}

std::string FSFloaterPoser::getIconNameForAvatar(LLVOAvatar* avatar)
{
    std::string iconName = "Inv_BodyShape";
    if (hasString("icon_category"))
        iconName = getString("icon_category");

    if (!avatar)
        return iconName;

    if (avatar->isControlAvatar() && hasString("icon_object"))
        return getString("icon_object");

    return iconName;
}

std::map<LLUUID, std::string> FSFloaterPoser::sObjectNames;
std::map<LLUUID, F64>         FSFloaterPoser::sObjectNameRequests;

void FSFloaterPoser::onObjectNameReceived(const LLUUID& objectId, const std::string& name)
{
    // only what the poser asked for: the sim answers others too, and they are not ours to keep
    if (sObjectNameRequests.erase(objectId) == 0 || name.empty())
        return;

    sObjectNames[objectId] = name;

    FSFloaterPoser* floater = LLFloaterReg::findTypedInstance<FSFloaterPoser>("fs_poser");
    if (floater)
        floater->setAnimeshNameInList(objectId, name);
}

void FSFloaterPoser::setAnimeshNameInList(const LLUUID& objectId, const std::string& name)
{
    if (!mAvatarSelectionScrollList)
        return;

    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        LLScrollListCell* uuidCell = listItem->getColumn(COL_UUID);
        LLScrollListCell* nameCell = listItem->getColumn(COL_NAME);
        if (!uuidCell || !nameCell)
            continue;

        LLControlAvatar* avatar = dynamic_cast<LLControlAvatar*>(getAvatarByUuid(uuidCell->getValue().asUUID()));
        if (!avatar || !avatar->mRootVolp)
            continue;

        const LLViewerObject* rootEditObject = avatar->mRootVolp->getRootEdit();
        if (rootEditObject && rootEditObject->getID() == objectId)
            nameCell->setValue(name);
    }
}

std::string FSFloaterPoser::getControlAvatarName(const LLControlAvatar* avatar)
{
    if (!avatar)
        return {};

    const LLVOVolume* rootVolume = avatar->mRootVolp;
    const LLViewerObject* rootEditObject = rootVolume ? rootVolume->getRootEdit() : nullptr;
    if (!rootEditObject)
        return {};

    const LLViewerInventoryItem* attachedItem =
        (rootEditObject->isAttachment()) ? gInventory.getItem(rootEditObject->getAttachmentItemID()) : nullptr;

    if (attachedItem)
        return attachedItem->getName();

    if (rootEditObject->permYouOwner())
    {
        const LLUUID& objectId = rootEditObject->getID();
        auto          known    = sObjectNames.find(objectId);
        if (known != sObjectNames.end())
            return known->second;

        // Only the sim knows the name. Ask, and again if it seems not to have heard; the reply fills in the list.
        const F64 now     = LLTimer::getTotalSeconds();
        auto      pending = sObjectNameRequests.find(objectId);
        if (rootEditObject->getRegion() && (pending == sObjectNameRequests.end() || now - pending->second > OBJECT_NAME_RETRY_SECONDS))
        {
            sObjectNameRequests[objectId] = now;
            LLSelectMgr::getInstance()->requestObjectPropertiesFamily(const_cast<LLViewerObject*>(rootEditObject));
        }

        return ANIMESH_PLACEHOLDER_NAME;
    }

    return {};
}

void FSFloaterPoser::refreshTextHighlightingOnAvatarScrollList()
{
    for (auto listItem : mAvatarSelectionScrollList->getAllData())
    {
        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        LLUUID selectedAvatarId = cell->getValue().asUUID();
        LLVOAvatar* listAvatar = getAvatarByUuid(selectedAvatarId);

        listItem->getColumn(COL_ICON)->setValue(getIconNameForAvatar(listAvatar));

        if (mPoserAnimator.isPosingAvatar(listAvatar))
            ((LLScrollListText*)listItem->getColumn(COL_NAME))->setFontStyle(LLFontGL::BOLD);
        else
            ((LLScrollListText*)listItem->getColumn(COL_NAME))->setFontStyle(LLFontGL::NORMAL);
    }
}

void FSFloaterPoser::refreshTextHighlightingOnJointScrollLists()
{
    LLVOAvatar *avatar = getUiSelectedAvatar();

    addBoldToScrollList(mBodyJointsScrollList, avatar);
    addBoldToScrollList(mFaceJointsScrollList, avatar);
    addBoldToScrollList(mHandJointsScrollList, avatar);
    addBoldToScrollList(mMiscJointsScrollList, avatar);
    addBoldToScrollList(mCollisionVolumesScrollList, avatar);
}

void FSFloaterPoser::setSavePosesButtonText(bool setAsSaveDiff)
{
    setAsSaveDiff ? mSavePosesBtn->setLabel(tryGetString("SaveDiffLabel")) : mSavePosesBtn->setLabel(tryGetString("SavePoseLabel"));
}

void FSFloaterPoser::addBoldToScrollList(LLScrollListCtrl* list, LLVOAvatar* avatar)
{
    if (!avatar)
        return;

    if (!list)
        return;

    std::string iconValue                    = "";
    bool        considerExternalFormatSaving = getSavingToBvh();

    for (auto listItem : list->getAllData())
    {
        LLScrollListCell* cell = listItem->getColumn(COL_UUID);
        if (!cell)
            continue;

        std::string userDataName = cell->getValue().asString();
        if (userDataName.empty())
            continue;

        auto poserJoint = mPoserAnimator.getPoserJointByName(userDataName);
        if (!poserJoint)
            continue;

        listItem->getColumn(COL_ICON)->setValue(getScrollListIconForJoint(avatar, *poserJoint));

        if (mPoserAnimator.isPosingAvatarJoint(avatar, *poserJoint))
            ((LLScrollListText*)listItem->getColumn(COL_NAME))->setFontStyle(LLFontGL::BOLD);
        else
            ((LLScrollListText*)listItem->getColumn(COL_NAME))->setFontStyle(LLFontGL::NORMAL);
    }
}

std::string FSFloaterPoser::getScrollListIconForJoint(LLVOAvatar* avatar, FSPoserAnimator::FSPoserJoint joint)
{
    if (!avatar)
        return {};

    if (mPoserAnimator.getRotationIsWorldLocked(avatar, joint))
        return tryGetString("icon_rotation_is_world_locked");

    if (!getSavingToBvh())
        return {};

    // collision volumes have no base rotation to zero: they export only if the user has moved or rotated them
    if (joint.boneType() == COL_VOLUMES)
    {
        if (mPoserAnimator.exportWillAnimateCollisionVolume(avatar, joint))
            return tryGetString("icon_rotation_bvh_locked_edited");
        else
            return tryGetString("icon_rotation_bvh_unlocked");
    }

    if (mPoserAnimator.userSetBaseRotationToZero(avatar, joint))
    {
        if (mPoserAnimator.exportRotationWillLockJoint(avatar, joint))
            return tryGetString("icon_rotation_bvh_locked_edited");
        else
            return tryGetString("icon_rotation_bvh_locked_unedited");
    }
    else
        return tryGetString("icon_rotation_bvh_unlocked");
}

std::string FSFloaterPoser::tryGetString(std::string_view name)
{
    if (name.empty())
        return {};

    return hasString(name) ? getString(name) : "";
}

bool FSFloaterPoser::savePoseToBvh(LLVOAvatar* avatar, const std::string& poseFileName)
{
    if (poseFileName.empty())
        return false;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return false;

    bool writeSuccess = false;

    try
    {
        std::string pathname = gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY);
        if (!gDirUtilp->fileExists(pathname))
        {
            LL_WARNS("Poser") << "Couldn't find folder: " << pathname << " - creating one." << LL_ENDL;
            LLFile::mkdir(pathname);
        }

        std::string fullSavePath =
            gDirUtilp->getExpandedFilename(LL_PATH_USER_SETTINGS, POSE_SAVE_SUBDIRECTORY, poseFileName + POSE_EXTERNAL_FORMAT_FILE_EXT);

        llofstream file(fullSavePath.c_str());
        if (!file.is_open())
        {
            LL_WARNS("Poser") << "Unable to save pose!" << LL_ENDL;
            return false;
        }

        writeSuccess = writePoseAsBvh(&file, avatar);

        file.close();
    }
    catch (const std::exception& e)
    {
        LL_WARNS("Posing") << "Exception caught in SaveToBVH: " << e.what() << LL_ENDL;
        return false;
    }

    return writeSuccess;
}

bool FSFloaterPoser::writePoseAsBvh(llofstream* fileStream, LLVOAvatar* avatar)
{
    if (!fileStream || !avatar)
        return false;

    *fileStream << "HIERARCHY" << std::endl;
    auto startingJoint = mPoserAnimator.getPoserJointByName("mPelvis");
    writeBvhFragment(fileStream, avatar, startingJoint, 0);
    *fileStream << "MOTION" << std::endl;
    *fileStream << "Frames:    2" << std::endl;
    *fileStream << "Frame Time: 1" << std::endl;
    std::vector<LLJointData> skeleton;
    avatar->getJointMatricesAndHierarhy(skeleton);
    writeFirstFrameOfBvhMotion(fileStream, avatar, startingJoint, skeleton);
    *fileStream << std::endl;
    writeBvhMotion(fileStream, avatar, startingJoint, skeleton);
    *fileStream << std::endl;

    return true;
}

void FSFloaterPoser::writeBvhFragment(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint* joint, S32 tabStops)
{
    if (!joint)
        return;

    auto saveAxis = getBvhJointTranslation(joint->jointName());

    switch (joint->boneType())
    {
        case WHOLEAVATAR:
            *fileStream << "ROOT " + joint->jointName() << std::endl;
            *fileStream << "{" << std::endl;
            *fileStream << getTabs(tabStops + 1) + "OFFSET " + joint->bvhOffset() << std::endl;
// <AS:chanayane> BVH fixes
            *fileStream << getTabs(tabStops + 1) + "CHANNELS 6 Xposition Yposition Zposition Zrotation Xrotation Yrotation" << std::endl;
// </AS:chanayane>
            break;

        case COL_VOLUMES:
            *fileStream << getTabs(tabStops) + "JOINT " + joint->jointName() << std::endl;
            *fileStream << getTabs(tabStops) + "{" << std::endl;
            *fileStream << getTabs(tabStops + 1) + "OFFSET " + joint->bvhOffset() << std::endl;
            // llbvhloader.cpp does not change the axes of collision volumes, so these are in the viewer's order
            *fileStream << getTabs(tabStops + 1) + "CHANNELS 6 Xposition Yposition Zposition Xrotation Yrotation Zrotation" << std::endl;
            break;

        default:
            *fileStream << getTabs(tabStops) + "JOINT " + joint->jointName() << std::endl;
            *fileStream << getTabs(tabStops) + "{" << std::endl;
            *fileStream << getTabs(tabStops + 1) + "OFFSET " + joint->bvhOffset() << std::endl;

            switch (saveAxis)
            {
                default:
                case SWAP_NOTHING:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Xrotation Yrotation Zrotation" << std::endl;
                    break;

                case SWAP_YAW_AND_ROLL:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Zrotation Yrotation Xrotation" << std::endl;
                    break;

                case SWAP_ROLL_AND_PITCH:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Xrotation Zrotation Yrotation" << std::endl;
                    break;

                case SWAP_X2Z_Y2X_Z2Y:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Yrotation Zrotation Xrotation" << std::endl;
                    break;

                case SWAP_X2Y_Y2Z_Z2X:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Zrotation Xrotation Yrotation" << std::endl;
                    break;

                case SWAP_YAW_AND_PITCH:
                    *fileStream << getTabs(tabStops + 1) + "CHANNELS 3 Yrotation Xrotation Zrotation" << std::endl;
                    break;
            }
            break;
    }

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    if (numberOfBvhChildNodes > 0)
    {
        for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
        {
            auto nextJoint = mPoserAnimator.getPoserJointByName(joint->bvhChildren().at(index));
            writeBvhFragment(fileStream, avatar, nextJoint, tabStops + 1);
        }
    }
    else
    {
        // append the End Site offset
        *fileStream << getTabs(tabStops + 1) + "End Site" << std::endl;
        *fileStream << getTabs(tabStops + 1) + "{" << std::endl;
        *fileStream << getTabs(tabStops + 2) + "OFFSET " + joint->bvhEndSite() << std::endl;
        *fileStream << getTabs(tabStops + 1) + "}" << std::endl;
    }

    *fileStream << getTabs(tabStops) + "}" << std::endl;
}

void FSFloaterPoser::writeFirstFrameOfBvhMotion(llofstream* fileStream, LLVOAvatar* avatar,
                                                const FSPoserAnimator::FSPoserJoint* joint, const std::vector<LLJointData>& skeleton)
{
    if (!joint)
        return;

    switch (joint->boneType())
    {
        case WHOLEAVATAR:
            *fileStream << "0.000000 0.000000 0.000000 0.0 0.0 0.0";
            break;

        case COL_VOLUMES:
            // the reference frame is the default pose, so unchanged volumes are not animated
            writeBvhCollisionVolumeMotion(fileStream, avatar, *joint, skeleton, false);
            break;

        default:
            *fileStream << "  0.0 0.0 0.0";
            break;
    }

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
    {
        auto nextJoint = mPoserAnimator.getPoserJointByName(joint->bvhChildren().at(index));
        writeFirstFrameOfBvhMotion(fileStream, avatar, nextJoint, skeleton);
    }
}

void FSFloaterPoser::writeBvhMotion(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint* joint,
                                    const std::vector<LLJointData>& skeleton)
{
    if (!joint)
        return;

    bool lockPelvisJoint = gSavedSettings.getBOOL(POSER_UNLOCKPELVISINBVH_SAVE_KEY);

    auto rotation = mPoserAnimator.getJointExportRotation(avatar, *joint, !lockPelvisJoint);
    auto position = mPoserAnimator.getJointPosition(avatar, *joint);

    switch (joint->boneType())
    {
        case WHOLEAVATAR:
            *fileStream << positionToString(position) + " " + rotationToString(rotation);
            break;

        case COL_VOLUMES:
            writeBvhCollisionVolumeMotion(fileStream, avatar, *joint, skeleton, true);
            break;

        default:
            *fileStream << " " + rotationToString(rotation);
            break;
    }

    size_t numberOfBvhChildNodes = joint->bvhChildren().size();
    for (size_t index = 0; index != numberOfBvhChildNodes; ++index)
    {
        auto nextJoint = mPoserAnimator.getPoserJointByName(joint->bvhChildren().at(index));
        writeBvhMotion(fileStream, avatar, nextJoint, skeleton);
    }
}

void FSFloaterPoser::writeBvhCollisionVolumeMotion(llofstream* fileStream, LLVOAvatar* avatar,
                                                   const FSPoserAnimator::FSPoserJoint& joint,
                                                   const std::vector<LLJointData>& skeleton, bool includeUserChanges)
{
    // on failure both frames receive zeroes, so the volume is not animated
    LLVector3 position, rotation;
    mPoserAnimator.tryGetCollisionVolumeExportVectors(avatar, joint, skeleton, includeUserChanges, &position, &rotation);

    *fileStream << " " + collisionVolumePositionToString(position) + " " + rotationToString(rotation);
}

std::string FSFloaterPoser::positionToString(const LLVector3& val)
{
    constexpr F32 metersToInches = 39.37008f;
    return std::to_string(metersToInches * val[VY]) + " " + std::to_string(metersToInches * val[VZ]) + " " + std::to_string(metersToInches * val[VX]);
}

std::string FSFloaterPoser::collisionVolumePositionToString(const LLVector3& val)
{
    constexpr F32 metersToInches = 39.37008f;
    return std::to_string(metersToInches * val[VX]) + " " + std::to_string(metersToInches * val[VY]) + " " + std::to_string(metersToInches * val[VZ]);
}

std::string FSFloaterPoser::rotationToString(const LLVector3& val)
{
    return std::to_string(val[VX] * RAD_TO_DEG) + " " + std::to_string(val[VY] * RAD_TO_DEG) + " " + std::to_string(val[VZ] * RAD_TO_DEG);
}

std::string FSFloaterPoser::getTabs(S32 numOfTabstops)
{
    std::string tabSpaces;
    for (S32 i = 0; i < numOfTabstops; i++)
        tabSpaces += "\t";

    return tabSpaces;
}

E_BoneAxisTranslation FSFloaterPoser::getBvhJointTranslation(const std::string& jointName) const
{
    if (jointName.empty())
        return SWAP_X2Y_Y2Z_Z2X;

    bool hasTransformParameter = hasString(BVH_JOINT_TRANSFORM_STRING_PREFIX + jointName);
    if (!hasTransformParameter)
        return SWAP_X2Y_Y2Z_Z2X;

    std::string paramValue = getString(BVH_JOINT_TRANSFORM_STRING_PREFIX + jointName);

    if (strstr(paramValue.c_str(), "SWAP_YAW_AND_ROLL"))
        return SWAP_YAW_AND_ROLL;
    else if (strstr(paramValue.c_str(), "SWAP_YAW_AND_PITCH"))
        return SWAP_YAW_AND_PITCH;
    else if (strstr(paramValue.c_str(), "SWAP_ROLL_AND_PITCH"))
        return SWAP_ROLL_AND_PITCH;
    else if (strstr(paramValue.c_str(), "SWAP_X2Y_Y2Z_Z2X"))
        return SWAP_X2Y_Y2Z_Z2X;
    else if (strstr(paramValue.c_str(), "SWAP_X2Z_Y2X_Z2Y"))
        return SWAP_X2Z_Y2X_Z2Y;
    else
        return SWAP_NOTHING;
}

S32 FSFloaterPoser::getBvhJointNegation(const std::string& jointName) const
{
    S32 result = NEGATE_NOTHING;

    if (jointName.empty())
        return result;

    bool hasTransformParameter = hasString(BVH_JOINT_TRANSFORM_STRING_PREFIX + jointName);
    if (!hasTransformParameter)
        return result;

    std::string paramValue = getString(BVH_JOINT_TRANSFORM_STRING_PREFIX + jointName);

    if (strstr(paramValue.c_str(), "NEGATE_YAW"))
        result |= NEGATE_YAW;
    if (strstr(paramValue.c_str(), "NEGATE_PITCH"))
        result |= NEGATE_PITCH;
    if (strstr(paramValue.c_str(), "NEGATE_ROLL"))
        result |= NEGATE_ROLL;
    if (strstr(paramValue.c_str(), "NEGATE_ALL"))
        return NEGATE_ALL;

    return result;
}

bool FSFloaterPoser::getSavingToBvh() const
{
    return gSavedSettings.getBOOL(POSER_SAVEEXTERNALFORMAT_SAVE_KEY);
}

void FSFloaterPoser::onClickSavingToBvh()
{
    mUnlockPelvisInBvhSaveCbx->setVisible(getSavingToBvh());
    mPoserAnimator.setSavingToBvh(getSavingToBvh());
    refreshTextHighlightingOnJointScrollLists();
}

void FSFloaterPoser::onClickPinJointBtn()
{
    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar || !mPoserAnimator.isPosingAvatar(avatar))
        return;

    std::vector<const FSPoserAnimator::FSPoserJoint*> pinnableJoints;
    for (auto item : getUiSelectedPoserJoints())
    {
        if (FSPoserAnimator::jointIsPinnable(*item))
            pinnableJoints.push_back(item);
    }

    if (pinnableJoints.empty())
        return;

    // If everything selected is pinned, release them. Otherwise pin them all, so a mixed selection ends up consistent.
    bool allPinned = true;
    for (auto item : pinnableJoints)
        allPinned = allPinned && mPoserAnimator.getJointIsPinned(avatar, *item);

    for (auto item : pinnableJoints)
    {
        if (allPinned)
            mPoserAnimator.unpinJoint(avatar, *item);
        else if (!mPoserAnimator.getJointIsPinned(avatar, *item))
            mPoserAnimator.pinJoint(avatar, *item);
    }

    refreshPinButton();
}

void FSFloaterPoser::refreshPinButton()
{
    bool enablePin = false;
    bool showPinned = false;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (avatar && mPoserAnimator.isPosingAvatar(avatar) && havePermissionToAnimateAvatar(avatar))
    {
        bool allPinned = true;
        for (auto item : getUiSelectedPoserJoints())
        {
            if (!FSPoserAnimator::jointIsPinnable(*item))
                continue;

            // a joint which is not being posed cannot be held where it is
            if (!mPoserAnimator.isPosingAvatarJoint(avatar, *item))
                continue;

            enablePin = true;
            allPinned = allPinned && mPoserAnimator.getJointIsPinned(avatar, *item);
        }

        showPinned = enablePin && allPinned;
    }

    mTogglePinJointBtn->setEnabled(enablePin);
    mTogglePinJointBtn->setToggleState(showPinned);
}

void FSFloaterPoser::onClickLockWorldRotBtn()
{
    auto selectedJoints = getUiSelectedPoserJoints();
    if (selectedJoints.empty())
        return;

    LLVOAvatar* avatar = getUiSelectedAvatar();
    if (!avatar)
        return;

    if (!mPoserAnimator.isPosingAvatar(avatar))
        return;

    for (auto item : selectedJoints)
    {
        bool currentlyPosingJoint = mPoserAnimator.isPosingAvatarJoint(avatar, *item);
        if (!currentlyPosingJoint)
            continue;

        bool newLockState = !mPoserAnimator.getRotationIsWorldLocked(avatar, *item);
        mPoserAnimator.setRotationIsWorldLocked(avatar, *item, newLockState);
    }

    refreshTextHighlightingOnJointScrollLists();
}

FSLoadPoseTimer::FSLoadPoseTimer(FSLoadPoseTimer::callback_t callback) : LLEventTimer(0.5f), mCallback(callback)
{
}

bool FSLoadPoseTimer::tick()
{
    if (!mAttemptLoading)
        return false;
    if (!mCallback)
        return false;

    if (mLoadAttempts >= mMaxLoadAttempts)
        mAttemptLoading = false;

    mLoadAttempts++;
    mCallback();
    return false;
}

void FSLoadPoseTimer::tryLoading(std::string filePath, E_LoadPoseMethods loadMethod)
{
    mPoseFullPath   = filePath;
    mLoadType       = loadMethod;
    mLoadAttempts   = 0;
    mAttemptLoading = true;
}
