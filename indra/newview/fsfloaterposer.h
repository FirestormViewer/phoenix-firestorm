/**
 * @file fsfloaterposer.h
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


#ifndef FS_FLOATER_POSER_H
#define FS_FLOATER_POSER_H

#include "llfloater.h"
#include "lltoolmgr.h"
#include "fsposeranimator.h"
#include "fsmaniprotatejoint.h"

#include <map>
#include <set>
#include <string>
#include <vector>

class FSVirtualTrackpad;
class LLButton;
class LLCheckBoxCtrl;
class LLLineEditor;
class LLScrollListCtrl;
class LLSliderCtrl;
class LLTabContainer;
class FSLoadPoseTimer;

/// <summary>
/// Describes how to load a pose file.
/// </summary>
typedef enum E_LoadPoseMethods
{
    ROTATIONS               = 1,
    POSITIONS               = 2,
    SCALES                  = 3,
    ROTATIONS_AND_POSITIONS = 4,
    ROTATIONS_AND_SCALES    = 5,
    POSITIONS_AND_SCALES    = 6,
    ROT_POS_AND_SCALES      = 7,
    HAND_RIGHT              = 8,
    HAND_LEFT               = 9,
    FACE_ONLY               = 10,
    SELECTIVE               = 11,
    SELECTIVE_ROT           = 12,
} E_LoadPoseMethods;

/// <summary>
/// Describes the columns of the avatars scroll-list.
/// </summary>
typedef enum E_Columns
{
    COL_ICON = 0,
    COL_NAME = 1,
    COL_UUID = 2,
    COL_SAVE = 3,
} E_Columns;

/// <summary>
/// A class containing the UI fiddling for the Poser Floater.
/// Please don't do LLJoint stuff here, fsposingmotion (the LLMotion derivative) is the class for that.
/// </summary>
class FSFloaterPoser : public LLFloater, public LLEditMenuHandler
{
    friend class LLFloaterReg;
    FSFloaterPoser(const LLSD &key);
    ~FSFloaterPoser() override;
public:
    /// <summary>
    /// Whether any request for the name of an object is waiting on its reply from the sim.
    /// </summary>
    static bool isAwaitingObjectNames() { return !sObjectNameRequests.empty(); }

    /// <summary>
    /// Takes the name the sim gave an object, if it was asked for one by the poser.
    /// </summary>
    /// <param name="objectId">The ID of the object.</param>
    /// <param name="name">The name of the object.</param>
    static void onObjectNameReceived(const LLUUID& objectId, const std::string& name);

    void updatePosedBones(const std::string& jointName, const LLQuaternion& rotation);
    void beginPosedBoneDrag() { mPoserAnimator.beginJointDrag(); }
    void endPosedBoneDrag() { mPoserAnimator.endJointDrag(); }
    void dragPosedBone(const std::string& jointName, const LLVector3& offset);
    LLQuaternion getManipGimbalRotation(const std::string& jointName);
    void selectJointByName(const std::string& jointName);
    void undo() override { onUndoLastChange(); };
    bool canUndo() const override { return true; }
    void redo() override { onRedoLastChange(); };
    bool canRedo() const override { return true; }
 private:
    // Gets the selected avatar and the named joint, if a manipulator may change them
    const FSPoserAnimator::FSPoserJoint* getManipTarget(const std::string& jointName, LLVOAvatar*& avatar);
    void refreshAfterManip();
    // Helper function to encapsualte save logic
    void doPoseSave(LLVOAvatar* avatar, const std::string& filename);
    bool postBuild() override;
    void onOpen(const LLSD& key) override;
    void onClose(bool app_quitting) override;
    void onFocusReceived() override;
    void onFocusLost() override;
    void draw() override;

    /// <summary>
    /// Refreshes the supplied pose list from the supplued subdirectory.
    /// </summary>
    void refreshPoseScroll(LLScrollListCtrl* posesScrollList, std::optional<std::string_view> subDirectory = std::nullopt);

    /// <summary>
    /// (Dis)Enables all of the posing controls; such as when you can't pose for reasons.
    /// </summary>
    /// <param name="enable">Whether to enable the pose controls.</param>
    void poseControlsEnable(bool enable);

    /// <summary>
    /// Refreshes all of the 'joint/bones/thingos' lists (lists-zah, all of them).
    /// </summary>
    void refreshJointScrollListMembers();

    /// <summary>
    /// Adds a 'header' menu item to the supplied scroll list, handy for demarking clusters of joints on the UI.
    /// </summary>
    /// <param name="jointName">
    /// The well-known name of the joint, eg: mChest
    /// This does a lookup into the poser XML for a friendly header title by joint name, if it exists.
    /// </param>
    /// <param name="bodyJointsScrollList">The scroll list to add the header-row to.</param>
    void addHeaderRowToScrollList(const std::string& jointName, LLScrollListCtrl* bodyJointsScrollList);

    /// <summary>
    /// Generates the data for a row to add to a scroll-list.
    /// The supplied joint name is looked up in the UI XML to find a friendly name.
    /// </summary>
    /// <param name="jointName">The well-known joint name of the joint to add the row for, eg: mChest.</param>
    /// <param name="isHeaderRow">Whether the joint is one which should come immediately after a header.</param>
    /// <returns>The data required to make the row.</returns>
    LLSD createRowForJoint(const std::string& jointName, bool isHeaderRow);

    /// <summary>
    /// Gets the collection of poser joints currently selected on the active bones-tab of the UI.
    /// </summary>
    /// <returns>The selected joints</returns>
    std::vector<const FSPoserAnimator::FSPoserJoint*> getUiSelectedPoserJoints() const;

    /// <summary>
    /// Updates the visual with the first selected joint from the supplied collection, if any.
    /// </summary>
    /// <param name="joints">The collection of selected joints.</param>
    void updateManipWithFirstSelectedJoint(const std::vector<const FSPoserAnimator::FSPoserJoint*>& joints) const;

    /// <summary>
    /// Gets a detectable avatar by its UUID.
    /// </summary>
    /// <param name="avatarToFind">The ID of the avatar to find.</param>
    /// <returns>The avatar, if found, otherwise nullptr.</returns>
    LLVOAvatar* getAvatarByUuid(const LLUUID& avatarToFind) const;

    /// <summary>
    /// Gets the currently selected avatar or animesh.
    /// </summary>
    /// <returns>The currently selected avatar or animesh.</returns>
    LLVOAvatar* getUiSelectedAvatar() const;

    /// <summary>
    /// Sets the UI selection for avatar or animesh.
    /// </summary>
    /// <param name="avatarToSelect">The ID of the avatar to select, if found.</param>
    void setUiSelectedAvatar(const LLUUID& avatarToSelect);

    /// <summary>
    /// Gets the current bone-deflection style: encapsulates 'anything else you want to do' while you're manipulating a joint.
    /// Such as: fiddle the opposite joint too.
    /// </summary>
    /// <returns>A E_BoneDeflectionStyles member.</returns>
    E_BoneDeflectionStyles getUiSelectedBoneDeflectionStyle() const;

    /// <summary>
    /// Gets the means by which the rotation should be applied to the supplied joint name.
    /// Such as: fiddle the opposite joint too.
    /// </summary>
    /// <param name="jointName">The well-known joint name of the joint to add the row for, eg: mChest.</param>
    /// <returns>A E_RotationStyle member.</returns>
    E_RotationStyle getUiSelectedBoneRotationStyle(const std::string& jointName) const;

    /// <summary>
    /// Gets the collection of UUIDs for nearby avatars.
    /// </summary>
    /// <returns>A the collection of UUIDs for nearby avatars.</returns>
    uuid_vec_t getNearbyAvatarsAndAnimeshes() const;

    /// <summary>
    /// Gets whether the supplied character is within chat range of gAgentAvatar.
    /// </summary>
    /// <param name="character">The character to query whether nearby.</param>
    /// <returns>True if the supplied character is within chat range, otherwise false.</returns>
    bool avatarIsNearbyMe(LLCharacter* character) const;

    /// <summary>
    /// Gets a collection of UUIDs for avatars currently being presented on the UI.
    /// </summary>
    /// <returns>A the collection of UUIDs.</returns>
    uuid_vec_t getCurrentlyListedAvatarsAndAnimeshes() const;

    /// <summary>
    /// Gets the scroll-list index of the supplied avatar.
    /// </summary>
    /// <param name="toFind">The avatar UUID to find on the avatars scroll list.</param>
    /// <returns>The scroll-list index for the supplied avatar, if found, otherwise -1.</returns>
    S32 getAvatarListIndexForUuid(const LLUUID& toFind) const;
    
    /// <summary>
    /// There are several control-callbacks manipulating rotations etc, they all devolve to these.
    /// In these are the appeals to the posing business layer.
    /// </summary>
    /// <remarks>
    /// Using a set, then a get does not guarantee the value you just set.
    /// There may be +/- PI difference two axes, because harmonics.
    /// Thus keep your UI synced with less gets.
    /// </remarks>    
    void setSelectedJointsRotation(const LLVector3& absoluteRot, const LLVector3& deltaRot);
    void setSelectedJointsPosition(const LLVector3& deltaPos);
    void setSelectedJointsScale(F32 x, F32 y, F32 z);
    /// <summary>
    /// Yeilds the rotation of the first selected joint (one may multi-select).
    /// </summary>
    /// <remarks>
    /// Using a set, then a get does not guarantee the value you just set.
    /// There may be +/- PI difference two axes, because harmonics.
    /// Thus keep your UI synced with less gets.
    /// </remarks>
    LLVector3 getRotationOfFirstSelectedJoint() const;
    LLVector3 getPositionOfFirstSelectedJoint() const;
    LLVector3 getScaleOfFirstSelectedJoint() const;

    LLScrollListCtrl* getScrollListForTab(LLPanel* tabPanel) const;
    // Pose load/save
    void createUserPoseDirectoryIfNeeded();
    void onToggleLoadSavePanel();
    void onClickPoseSave();
    void onMouseLeaveSavePoseBtn();
    void onPoseFileSelect();
    /// <param name="isAutoSave">Whether to mark the file as written by autosave, so only autosave replaces or removes it.</param>
    bool savePoseToXml(LLVOAvatar* avatar, const std::string& posePath, bool isAutoSave = false);
    bool savePoseToBvh(LLVOAvatar* avatar, const std::string& posePath);
    void onClickBrowsePoseCache();
    void onPoseMenuAction(const LLSD& param);
    bool loadPoseFromXml(LLVOAvatar* avatar, const std::string& poseFileName, E_LoadPoseMethods loadMethod);
    bool poseFileStartsFromTeePose(const std::string& poseFileName);
    S32  tryGetPoseVersion(std::string pathToPoseFile);
    void setPoseSaveFileTextBoxToUiSelectedAvatarSaveFileName();
    void setUiSelectedAvatarSaveFileName(const std::string& saveFileName);
    void timedReload();
    void setLoadingProgress(bool started);
    void startPosingSelf();
    void stopPosingAllAvatars();

    /// <summary>
    /// What identifies the autosave file of an animesh.
    /// </summary>
    struct AnimeshAutoSave
    {
        std::string prefix;   // the start of its file name, up to the identifier
        std::string objectId; // the start of the ID of its object, as it appears in the file name
    };

    /// <summary>
    /// Saves the pose of each avatar being posed which has enough unsaved edits to be worth keeping.
    /// You have one autosave file, named for your account; each animesh has one, named for it and its object.
    /// Needs no UI and shows no dialogs, so is safe when closing or quitting.
    /// </summary>
    void autoSaveAllPosedAvatars();

    /// <summary>
    /// Removes autosave files made stale by autosaving, and the oldest beyond a limit. Only files marked as autosave are touched.
    /// </summary>
    /// <param name="writtenThisRun">The names, without extension, of the autosaves just written; these are kept.</param>
    /// <param name="animeshSaved">The animesh just saved; an older file of the same name or the same object is stale.</param>
    void tidyAutoSaveFiles(const std::set<std::string>& writtenThisRun, const std::vector<AnimeshAutoSave>& animeshSaved) const;
    // visual manipulators control
    void enableVisualManipulators();
    void disableVisualManipulators() const;
    void retargetVisualManipulators(LLVOAvatar* avatar) const;
    void updateVisualManipulators() const;
    // Whether the settings for the joint markers and gimbals are on show
    bool isShowingMarkerSettings() const;
    void specifyVisualManipulatorArea() const;

    // Visual cue for which bone is under the mouse-cursor
    void drawOnHoverJointHint();
    /// <summary>
    /// Starts the debug highlighting of the selected joints on the UI, if enabled.
    /// </summary>
    void markSelectedJointsToHighlight();

    // UI Event Handlers
    void onAvatarsRefresh();
    void onAvatarSelect();
    void onJointTabSelect();

    /// <summary>
    /// Refreshes the sliders, buttons and manipulators which describe the selected joints, after they or the pose change.
    /// Unlike onJointTabSelect(), it does not point out the selected joint with the beacon.
    /// </summary>
    void refreshControlsForSelectedJoints();
    void onToggleMirrorChange();
    void onToggleSympatheticChange();
    void onToggleRotationFrameButton(const LLUICtrl* toggleButton);
    void onToggleVisualManipulators();
    void setRotationChangeButtons(bool mirror, bool sympathetic);
    void onUndoLastChange();
    void onRedoLastChange();
    void onResetJoint(const LLSD& data);
    void onSetAvatarToTpose();
    void onPoseStartStop();
    void onTrackballChanged();
    void onYawPitchRollChanged(bool skipUpdateTrackpad = false);
    void onPositionSet();
    void onScaleSet();
    void onClickToggleSelectedBoneEnabled();
    void onClickRecaptureSelectedBones();
    void onClickFlipPose();
    void onClickFlipSelectedJoints();
    void onAdjustTrackpadSensitivity();
    void onClickLoadLeftHandPose();
    void onClickLoadRightHandPose();
    void onClickLoadHandPose(bool isRightHand);

    /// <summary>
    /// Applies the face preset selected in the face presets list to the selected avatar, scaled by the face preset strength.
    /// </summary>
    /// <param name="selectedJointsOnly">Whether to apply it only to the face joints selected in the face joints list.</param>
    void onClickLoadFacePose(bool selectedJointsOnly);

    /// <summary>
    /// Re-applies the face preset last applied, to the joints it was applied to, at the current face preset strength.
    /// </summary>
    void onFacePresetStrengthChanged();

    /// <summary>
    /// Applies the remembered face preset to the supplied avatar at the current face preset strength, as one undoable step.
    /// </summary>
    void applyFacePreset(LLVOAvatar* avatar);
    void onClickSavingToBvh();
    void onCommitSpinner(const LLUICtrl* spinner, const S32 ID);
    void onCommitSlider(const LLUICtrl* slider, const S32 id);
    void onClickSymmetrize(const S32 ID);
    void onClickLockWorldRotBtn();
    /// <summary>
    /// Pins the selected wrists and ankles where they are, or releases them if all are already pinned.
    /// </summary>
    void onClickPinJointBtn();
    /// <summary>
    /// Enables the pin button when a wrist or ankle that is being posed is selected, and shows whether the selection is pinned.
    /// </summary>
    void refreshPinButton();

    // UI Refreshments
    void refreshRotationSlidersAndSpinners();
    void refreshPositionSlidersAndSpinners();
    void refreshScaleSlidersAndSpinners();
    void refreshTrackpadCursor();
    void enableOrDisableRedoAndUndoButton();

    /// <summary>
    /// Gets the selected joints which are being posed: those undo and redo act on.
    /// </summary>
    std::vector<const FSPoserAnimator::FSPoserJoint*> getPosedSelectedJoints(LLVOAvatar* avatar);

    /// <summary>
    /// Makes the tool-tip for the undo or redo button.
    /// </summary>
    std::string describeHistoryEntry(const FSPoseHistoryEntry* entry, const std::string& stringPrefix);


    /// <summary>
    /// Determines if we have permission to animate the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to animate.</param>
    /// <returns>True if we have permission to animate, otherwise false.</returns>
    bool havePermissionToAnimateOtherAvatar(LLVOAvatar* avatar) const;

    /// <summary>
    /// Determines if we have permission to animate the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to animate.</param>
    /// <returns>True if we have permission to animate, otherwise false.</returns>
    bool havePermissionToAnimateAvatar(LLVOAvatar* avatar) const;

    /// <summary>
    /// Determines if we could animate the supplied avatar.
    /// </summary>
    /// <param name="avatar">The avatar to animate.</param>
    /// <returns>True if the avatar is non-null, not dead, in the same region as self, otherwise false.</returns>
    bool couldAnimateAvatar(LLVOAvatar* avatar) const;

    /// <summary>
    /// Our instance of the class which lets us do the business of manipulating the avatar.
    /// This separates that business from the code-behind the UI.
    /// </summary>
    FSPoserAnimator mPoserAnimator;

    /// <summary>
    /// The supplied Joint name has a quaternion describing its rotation.
    /// This gets the kind of axial transformation required for 'easy' consumption of the joint's Euler angles on our UI.
    /// This facilitates 'conceptual' conversion of Euler frame to up/down, left/right and roll and is rather subjective.
    /// Thus, many of these 'conversions' are backed by values in the XML.
    /// </summary>
    /// <param name="frame">The reference frame for the change.</param>
    /// <param name="jointName">The well-known name of the joint, eg: mChest.</param>
    /// <returns>The axial translation so the oily angles make better sense in terms of up/down/left/right/roll.</returns>
    /// <remarks>
    /// Euler angles aren't cartesian; they're one of 12 possible orderings or something, yes, yes.
    /// No the translation isn't untangling all of that, it's not needed until it is.
    /// We're not landing on Mars with this code, just offering a user reasonable thumb-twiddlings.
    /// </remarks>
    E_BoneAxisTranslation getJointTranslation(E_PoserReferenceFrame frame, const std::string& jointName) const;

    /// <summary>
    /// Gets the collection of E_BoneAxisNegation values for the supplied joint.
    /// </summary>
    /// <param name="frame">The reference frame for the change.</param>
    /// <param name="jointName">The name of the joind to get the axis transformation for.</param>
    /// <returns>The kind of axis transformation to perform.</returns>
    S32 getJointNegation(E_PoserReferenceFrame frame, const std::string& jointName) const;

    /// <summary>
    /// Gets the reference frame for the rotation/position/scale change.
    /// </summary>
    /// <returns>The reference frame for the change.</returns>
    E_PoserReferenceFrame getReferenceFrame() const;

    /// <summary>
    /// Gets the axial translation required for joints when saving to BVH.
    /// </summary>
    /// <param name="jointName">The name of the joint to get the transformation for.</param>
    /// <returns>The axial translation required.</returns>
    E_BoneAxisTranslation getBvhJointTranslation(const std::string& jointName) const;

    S32 getBvhJointNegation(const std::string& jointName) const;

    /// <summary>
    /// Refreshes the text on the avatars scroll list based on their state.
    /// </summary>
    void refreshTextHighlightingOnAvatarScrollList();

    /// <summary>
    /// Gets an appropriate icon for the supplied avatar, based on sharing permission.
    /// </summary>
    /// <param name="avatar">The avatar to get an icon for.</param>
    /// <returns>A string with the name of an icon.</returns>
    std::string getIconNameForAvatar(LLVOAvatar* avatar);

    /// <summary>
    /// Refreshes the text on all joints scroll lists based on their state.
    /// </summary>
    void refreshTextHighlightingOnJointScrollLists();

    /// <summary>
    /// Sets the text of the save pose button.
    /// </summary>
    /// <param name="setAsSaveDiff">Whether to indicate a diff will be saved, instead of a pose.</param>
    void setSavePosesButtonText(bool setAsSaveDiff);

    /// <summary>
    /// Applies the appropriate font-face (such as bold) to the text of the supplied list, to indicate use.
    /// </summary>
    /// <param name="listName">The name of the list to adjust text-face for.</param>
    /// <param name="avatar">The avatar to whom the list is relevant.</param>
    void addBoldToScrollList(LLScrollListCtrl* list, LLVOAvatar* avatar);

    /// <summary>
    /// Gets a string for a joint on a scroll-list.
    /// </summary>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint to query.</param>
    /// <returns>A string naming an icon to present with the joint.</returns>
    std::string getScrollListIconForJoint(LLVOAvatar* avatar, FSPoserAnimator::FSPoserJoint joint);

    /// <summary>
    /// Tries to get the named string from the XUI.
    /// </summary>
    /// <param name="name">The name of the string.</param>
    /// <returns>The named string, if it exists, otherwise an empty string.</returns>
    std::string tryGetString(std::string_view name);

    /// <summary>
    /// Gets the name of an item from the supplied object ID.
    /// </summary>
    /// <param name="avatar">The control avatar to get the name for.</param>
    /// <returns>The name of the supplied object.</returns>
    /// <remarks>
    /// The name of an object which is not an attachment is only known to the sim. It is asked for once, and until it replies
    /// a placeholder is returned; onObjectNameReceived() then puts the name in the avatar list.
    /// </remarks>
    std::string getControlAvatarName(const LLControlAvatar* avatar);

    /// Names the sim has given objects, by the ID of the object.
    static std::map<LLUUID, std::string> sObjectNames;

    /// Objects the poser has asked the sim the name of, by the time it asked; removed when answered.
    static std::map<LLUUID, F64> sObjectNameRequests;

    /// <summary>
    /// Sets the name of the animesh with the supplied root object in the avatar list.
    /// </summary>
    void setAnimeshNameInList(const LLUUID& objectId, const std::string& name);

    /// Gets whether the pose should also write a BVH file when saved.
    /// </summary>
    /// <returns>True if the user wants to additionally save a BVH file, otherwise false.</returns>
    bool getSavingToBvh() const;

    /// <summary>
    /// Writes the current pose in BVH-format to the supplied stream.
    /// </summary>
    /// <param name="fileStream">The stream to write the pose to.</param>
    /// <param name="avatar">The avatar whose pose should be saved.</param>
    /// <returns>True if the pose saved successfully as a BVH, otherwise false.</returns>
    /// <remarks>
    /// Only joints with a zero base-rotation should export to BVH.
    /// </remarks>
    bool writePoseAsBvh(llofstream* fileStream, LLVOAvatar* avatar);

    /// <summary>
    /// Recursively writes a fragment of a BVH file format representation of the supplied joint, then that joints BVH child(ren).
    /// None of what is written here matters a jot; it's just here so it parses on read.
    /// </summary>
    /// <param name="fileStream">The stream to write the fragment to.</param>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint whose fragment should be written, and whose child(ren) will also be written.</param>
    /// <param name="tabStops">The number of tab-stops to include for formatting purpose.</param>
    void writeBvhFragment(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint* joint, S32 tabStops);

    /// <summary>
    /// Writes a fragment of the 'single line' representing an animation frame within the BVH file respresenting the positions and/or
    /// rotations.
    /// </summary>
    /// <param name="fileStream">The stream to write the position and/or rotation to.</param>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint whose position and/or rotation should be written.</param>
    /// <param name="skeleton">The default skeleton, from which collision volume values are built.</param>
    void writeBvhMotion(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint* joint,
                        const std::vector<LLJointData>& skeleton);

    /// <summary>
    /// Writes a fragment of the 'single line' representing the first animation frame within the BVH file respresenting the positions and/or
    /// rotations.
    /// </summary>
    /// <param name="fileStream">The stream to write the position and/or rotation to.</param>
    /// <param name="avatar">The avatar owning the supplied joint.</param>
    /// <param name="joint">The joint whose position and/or rotation should be written.</param>
    /// <param name="skeleton">The default skeleton, from which collision volume values are built.</param>
    void writeFirstFrameOfBvhMotion(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint* joint,
                                    const std::vector<LLJointData>& skeleton);

    /// <summary>
    /// Writes the position and rotation of a collision volume for one frame of a BVH file.
    /// </summary>
    /// <param name="fileStream">The stream to write the position and rotation to.</param>
    /// <param name="avatar">The avatar owning the supplied collision volume.</param>
    /// <param name="joint">The collision volume whose position and rotation should be written.</param>
    /// <param name="skeleton">The default skeleton, from which collision volume values are built.</param>
    /// <param name="includeUserChanges">Whether to apply the poser's changes to the default values.</param>
    void writeBvhCollisionVolumeMotion(llofstream* fileStream, LLVOAvatar* avatar, const FSPoserAnimator::FSPoserJoint& joint,
                                       const std::vector<LLJointData>& skeleton, bool includeUserChanges);

    /// <summary>
    /// Generates a string with the supplied number of tab-chars.
    /// </summary>
    std::string static getTabs(S32 numOfTabstops);

    /// <summary>
    /// Transforms a rotation such that llbvhloader.cpp can resolve it to something vaguely approximating the supplied angle.
    /// When I say vague, I mean, it's numbers, buuuuut.
    /// </summary>
    std::string static rotationToString(const LLVector3& val);

    /// <summary>
    /// Transforms the supplied vector into a string of three numbers, format suiting to writing into a BVH file.
    /// </summary>
    std::string static positionToString(const LLVector3& val);

    /// <summary>
    /// As positionToString, but keeping the viewer's axis order.
    /// llbvhloader.cpp has no translation for collision volumes, so reads their values without changing axes.
    /// </summary>
    std::string static collisionVolumePositionToString(const LLVector3& val);

    /// <summary>
    /// Performs an angle module of the supplied value to between -180 & 180 (degrees).
    /// </summary>
    /// <param name="value">The value to modulo.</param>
    /// <returns>The modulo value.</returns>
    /// <remarks>
    /// If the trackpad is in 'infinite scroll' mode, it can produce normalized-values outside the range of the spinners.
    /// This method ensures whatever value the trackpad produces, they work with the spinners.
    /// </remarks>
    static F32 clipRange(F32 value);

    LLToolset* mLastToolset{ nullptr };
    LLTool*    mJointRotTool{ nullptr };

    LLVector3 mLastSliderRotation;
    LLVector3 mLastSliderPosition;
    const FSPoserAnimator::FSPoserJoint* mLastSelectedJoint{ nullptr };
    U64                            timeFadeStartedMicrosec;

    FSVirtualTrackpad* mAvatarTrackball{ nullptr };

    LLSliderCtrl* mTrackpadSensitivitySlider{ nullptr };
    LLSliderCtrl* mPosXSlider{ nullptr };
    LLSliderCtrl* mPosYSlider{ nullptr };
    LLSliderCtrl* mPosZSlider{ nullptr };
    LLSliderCtrl* mAdvRotXSlider{ nullptr };
    LLSliderCtrl* mAdvRotYSlider{ nullptr };
    LLSliderCtrl* mAdvRotZSlider{ nullptr };
    LLSliderCtrl* mAdvPosXSlider{ nullptr };
    LLSliderCtrl* mAdvPosYSlider{ nullptr };
    LLSliderCtrl* mAdvPosZSlider{ nullptr };
    LLSliderCtrl* mAdvScaleXSlider{ nullptr };
    LLSliderCtrl* mAdvScaleYSlider{ nullptr };
    LLSliderCtrl* mAdvScaleZSlider{ nullptr };

    LLTabContainer* mJointsTabs{ nullptr };
    LLTabContainer* mHandsTabs{ nullptr };
    LLTabContainer* mFaceTabs{ nullptr };
    LLTabContainer* mSettingsTabs{ nullptr };
    // The joints selected on the last joint tab shown, for the gimbal while the marker settings are open
    mutable std::vector<const FSPoserAnimator::FSPoserJoint*> mLastTabSelectedJoints;

    LLScrollListCtrl* mAvatarSelectionScrollList{ nullptr };
    LLScrollListCtrl* mBodyJointsScrollList{ nullptr };
    LLScrollListCtrl* mFaceJointsScrollList{ nullptr };
    LLScrollListCtrl* mHandJointsScrollList{ nullptr };
    LLScrollListCtrl* mMiscJointsScrollList{ nullptr };
    LLScrollListCtrl* mCollisionVolumesScrollList{ nullptr };
    LLScrollListCtrl* mEntireAvJointScroll{ nullptr };
    LLScrollListCtrl* mPosesScrollList{ nullptr };
    LLScrollListCtrl* mHandPresetsScrollList{ nullptr };
    LLScrollListCtrl* mFacePresetsScrollList{ nullptr };
    LLSliderCtrl*     mFacePresetStrengthSlider{ nullptr };
    LLUICtrl*         mFacePresetStrengthSpnr{ nullptr };

    // The face preset last applied, as saved (joint name to its values), the joints it was applied to, and to whom;
    // so that changing the strength rescales the expression showing, rather than loading the one selected in the list.
    std::map<std::string, LLSD> mAppliedFacePreset;
    LLUUID                      mAppliedFacePresetAvatarId;

    LLButton* mToggleVisualManipulators{ nullptr };
    LLButton* mStartStopPosingBtn{ nullptr };
    LLButton* mToggleLoadSavePanelBtn{ nullptr };
    LLButton* mBrowserFolderBtn{ nullptr };
    LLButton* mLoadPosesBtn{ nullptr };
    LLButton* mSavePosesBtn{ nullptr };
    LLButton* mFlipPoseBtn{ nullptr };
    LLButton* mFlipJointBtn{ nullptr };
    LLButton* mRecaptureBtn{ nullptr };
    LLButton* mTogglePosingBonesBtn{ nullptr };
    LLButton* mToggleLockWorldRotBtn{ nullptr };
    LLButton* mTogglePinJointBtn{ nullptr };
    LLButton* mToggleMirrorRotationBtn{ nullptr };
    LLButton* mToggleSympatheticRotationBtn{ nullptr };
    LLButton* mToggleDeltaModeBtn{ nullptr };
    LLButton* mRedoChangeBtn{ nullptr };
    LLButton* mUndoChangeBtn{ nullptr };
    LLButton* mSetToTposeButton{ nullptr };
    LLButton* mBtnJointRotate{ nullptr };
    LLButton* mBtnJointReset{ nullptr };
    LLButton* mBtnWorldFrame{ nullptr };
    LLButton* mBtnAvatarFrame{ nullptr };
    LLButton* mBtnScreenFrame{ nullptr };

    LLLineEditor* mPoseSaveNameEditor{ nullptr };

    FSLoadPoseTimer* mLoadPoseTimer;

    LLPanel* mJointsParentPnl{ nullptr };
    LLPanel* mTrackballPnl{ nullptr };
    LLPanel* mPositionRotationPnl{ nullptr };
    LLPanel* mBodyJointsPnl{ nullptr };
    LLPanel* mFaceJointsPnl{ nullptr };
    LLPanel* mHandsJointsPnl{ nullptr };
    LLPanel* mMiscJointsPnl{ nullptr };
    LLPanel* mCollisionVolumesPnl{ nullptr };
    LLPanel* mMarkerSettingsPnl{ nullptr };
    LLPanel* mPosesLoadSavePnl{ nullptr };
    LLPanel* mPositionPnl{ nullptr };
    LLPanel* mMoveTabPnl{ nullptr };
    LLPanel* mTrackballButtonPnl{ nullptr };

    LLCheckBoxCtrl* mAlsoSaveBvhCbx{ nullptr };
    LLCheckBoxCtrl* mUnlockPelvisInBvhSaveCbx{ nullptr };

    LLUICtrl* mTrackpadSensitivitySpnr{ nullptr };
    LLUICtrl* mYawSpnr{ nullptr };
    LLUICtrl* mPitchSpnr{ nullptr };
    LLUICtrl* mRollSpnr{ nullptr };
    LLUICtrl* mUpDownSpnr{ nullptr };
    LLUICtrl* mLeftRightSpnr{ nullptr };
    LLUICtrl* mInOutSpnr{ nullptr };
    LLUICtrl* mAdvPosXSpnr{ nullptr };
    LLUICtrl* mAdvPosYSpnr{ nullptr };
    LLUICtrl* mAdvPosZSpnr{ nullptr };
    LLUICtrl* mScaleXSpnr{ nullptr };
    LLUICtrl* mScaleYSpnr{ nullptr };
    LLUICtrl* mScaleZSpnr{ nullptr };
};

class FSLoadPoseTimer : public LLEventTimer
{
public:
    typedef std::function<void()> callback_t;

    FSLoadPoseTimer(callback_t callback);
    /*virtual*/ bool tick();

    void              tryLoading(std::string filePath, E_LoadPoseMethods loadMethod);
    bool              loadCompleteOrFailed() const { return !mAttemptLoading && mLoadAttempts > 0; }
    void              completeLoading() { mAttemptLoading = false; }
    std::string       getPosePath() { return mPoseFullPath; };
    E_LoadPoseMethods getLoadMethod() const { return mLoadType; };

private:
    callback_t        mCallback;
    bool              mAttemptLoading = false;
    E_LoadPoseMethods mLoadType       = ROT_POS_AND_SCALES;
    std::string       mPoseFullPath;
    int               mLoadAttempts = 0;
    const int         mMaxLoadAttempts = 5;
};

#endif
