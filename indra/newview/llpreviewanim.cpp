/**
 * @file llpreviewanim.cpp
 * @brief LLPreviewAnim class implementation
 *
 * $LicenseInfo:firstyear=2004&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2010, Linden Research, Inc.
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

#include "llviewerprecompiledheaders.h"

#include "llpreviewanim.h"
#include "llbutton.h"
#include "llresmgr.h"
#include "llinventory.h"
#include "llvoavatarself.h"
#include "llagent.h"          // gAgent
#include "llkeyframemotion.h"
#include "llfilepicker.h"
#include "lllineeditor.h"
#include "lltrans.h"
#include "lluictrlfactory.h"
#include "lluictrlfactory.h"
#include "lldatapacker.h"

#include "llviewercontrol.h"    // <FS:Zi> Make advanced animation preview optional
#include "llslider.h"           // <FS:AR/> [FIRE-33029] Animation preview playback controls

extern LLAgent gAgent;
//const S32 ADVANCED_VPAD = 3; // <FS:Ansariel> Improved animation preview

// <FS:AR> [FIRE-33029] Animation preview playback controls
namespace
{
    const F32 PLAYBACK_SPEEDS[] = { 0.1f, 0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 4.f };
    const S32 NORMAL_SPEED_INDEX = 4;
    const F32 MAX_STATIC_POSE_DURATION = 0.1f; // anything this short has nothing to play through
}
// </FS:AR> [FIRE-33029]

LLPreviewAnim::LLPreviewAnim(const LLSD& key)
    : LLPreview( key )
    // <FS:AR> [FIRE-33029] Animation preview playback controls
    , mDidStart(false)
    , mSpeedIndex(NORMAL_SPEED_INDEX)
    , mRepeat(true)
    , mDuration(0.f)
    // </FS:AR> [FIRE-33029]
{
    // <FS:AR> [FIRE-33029] Animation preview playback controls
    mCommitCallbackRegistrar.add("PreviewAnim.PlayPause", boost::bind(&LLPreviewAnim::onPlayPause, this));
    mCommitCallbackRegistrar.add("PreviewAnim.Loop", boost::bind(&LLPreviewAnim::onToggleLoop, this));
    mCommitCallbackRegistrar.add("PreviewAnim.Scrub", boost::bind(&LLPreviewAnim::onScrub, this));
    mCommitCallbackRegistrar.add("PreviewAnim.Speed", boost::bind(&LLPreviewAnim::stepSpeed, this, _2));
    // </FS:AR> [FIRE-33029]
    mCommitCallbackRegistrar.add("PreviewAnim.Play", boost::bind(&LLPreviewAnim::play, this, _2));
    // <FS:Zi> Make advanced animation preview optional
    mCommitCallbackRegistrar.add("PreviewAnim.Expand", boost::bind(&LLPreviewAnim::expand, this, _2));
    // </FS:Zi>
}

// virtual
bool LLPreviewAnim::postBuild()
{
    childSetCommitCallback("desc", LLPreview::onText, this);
    getChild<LLLineEditor>("desc")->setPrevalidate(&LLTextValidate::validateASCIIPrintableNoPipe);
    // <FS:Ansariel> Improved animation preview
    //getChild<LLTextBox>("adv_trigger")->setClickedCallback(boost::bind(&LLPreviewAnim::showAdvanced, this));
    //pAdvancedStatsTextBox = getChild<LLTextBox>("AdvancedStats");

    //// Assume that advanced stats start visible (for XUI preview tool's purposes)
    //pAdvancedStatsTextBox->setVisible(false);
    //LLRect rect = getRect();
    //reshape(rect.getWidth(), rect.getHeight() - pAdvancedStatsTextBox->getRect().getHeight() - ADVANCED_VPAD, false);
    // </FS:Ansariel>

    // <FS:Zi> Make advanced animation preview optional
    bool expanded = gSavedSettings.getBOOL("FSAnimationPreviewExpanded");

    getChild<LLView>("advanced_info_panel")->setVisible(!expanded);
    getChild<LLButton>("btn_expand")->setToggleState(expanded);

    expand(LLSD());
    // </FS:Zi>

    return LLPreview::postBuild();
}

// llinventorybridge also calls into here
void LLPreviewAnim::play(const LLSD& param)
{
    const LLInventoryItem *item = getItem();

    if(item)
    {
        LLUUID itemID=item->getAssetUUID();

        std::string btn_name = param.asString();
        LLButton* btn_inuse;
        LLButton* btn_other;

        if ("Inworld" == btn_name)
        {
            btn_inuse = getChild<LLButton>("Inworld");
            btn_other = getChild<LLButton>("Locally");
        }
        else if ("Locally" == btn_name)
        {
            btn_inuse = getChild<LLButton>("Locally");
            btn_other = getChild<LLButton>("Inworld");
        }
        else
        {
            return;
        }

        if (btn_inuse)
        {
            btn_inuse->toggleState();
        }

        if (btn_other)
        {
            btn_other->setEnabled(false);
        }

        if (getChild<LLUICtrl>(btn_name)->getValue().asBoolean() )
        {
            if("Inworld" == btn_name)
            {
                gAgent.sendAnimationRequest(itemID, ANIM_REQUEST_START);
            }
            else
            {
                gAgentAvatarp->startMotion(item->getAssetUUID());
            }

            LLMotion* motion = gAgentAvatarp->findMotion(itemID);
            if (motion)
            {
                mItemID = itemID;
                mDidStart = false;

                // <FS:AR> [FIRE-33029] Animation preview playback controls
                if ("Locally" == btn_name)
                {
                    mControlledID = itemID;
                    gAgentAvatarp->getMotionController().startPlaybackControl(itemID, PLAYBACK_SPEEDS[mSpeedIndex]);
                    gAgentAvatarp->getMotionController().setPlaybackLoop(mRepeat);
                }
                // </FS:AR> [FIRE-33029]
            }
        }
        else
        {
            releasePlaybackControl(); // <FS:AR/> [FIRE-33029] Animation preview playback controls
            gAgentAvatarp->stopMotion(itemID);
            gAgent.sendAnimationRequest(itemID, ANIM_REQUEST_STOP);

            if (btn_other)
            {
                btn_other->setEnabled(true);
            }
        }
    }
}

// virtual
void LLPreviewAnim::draw()
{
    updatePlaybackControls(); // <FS:AR/> [FIRE-33029] Animation preview playback controls
    updateStats(); // <FS:AR/> [FIRE-33029] Fill in the values once the asset has arrived
    LLPreview::draw();
    if (!this->mItemID.isNull())
    {
        LLMotion* motion = gAgentAvatarp->findMotion(this->mItemID);
        if (motion)
        {
            if (motion->isStopped() && this->mDidStart)
            {
                cleanup();
            }
            if(gAgentAvatarp->isMotionActive(this->mItemID) && !this->mDidStart)
            {
                const LLInventoryItem *item = getItem();
                LLMotion* motion = gAgentAvatarp->findMotion(this->mItemID);
                if (item && motion)
                {
                    motion->setName(item->getName());
                }
                this->mDidStart = true;
            }
        }
    }
}

// virtual
void LLPreviewAnim::refreshFromItem()
{
    const LLInventoryItem* item = getItem();
    if (!item)
    {
        return;
    }

    // Preload motion
    // <FS:Ansariel> Improved animation preview
    //gAgentAvatarp->createMotion(item->getAssetUUID());
    // <FS:AR> [FIRE-33029] The asset may still be downloading, so fill in the values once it has arrived
    //LLMotion *motion = gAgentAvatarp->createMotion(item->getAssetUUID());
    //if (motion)
    //{
    //    LLTextBox* stats_box_left = getChild<LLTextBox>("AdvancedStatsLeft");
    //    LLTextBox* stats_box_right = getChild<LLTextBox>("AdvancedStatsRight");
    //    stats_box_left->setTextArg("[PRIORITY]", llformat("%d", motion->getPriority()));
    //    stats_box_left->setTextArg("[DURATION]", llformat("%.2f", motion->getDuration()));
    //    stats_box_left->setTextArg("[IS_LOOP]", (motion->getLoop() ? LLTrans::getString("PermYes") : LLTrans::getString("PermNo")));
    //    stats_box_right->setTextArg("[EASE_IN]", llformat("%.2f", motion->getEaseInDuration()));
    //    stats_box_right->setTextArg("[EASE_OUT]", llformat("%.2f", motion->getEaseOutDuration()));
    //    stats_box_right->setTextArg("[NUM_JOINTS]", llformat("%d", motion->getNumJointMotions()));
    //}
    gAgentAvatarp->createMotion(item->getAssetUUID());
    mStatsID = item->getAssetUUID();
    mDuration = 0.f;

    const std::string loading("...");
    setStats(loading, loading, loading, loading, loading, loading);
    updateStats();
    // </FS:AR> [FIRE-33029]
    // </FS:Ansariel>

    LLPreview::refreshFromItem();
}

void LLPreviewAnim::cleanup()
{
    releasePlaybackControl(); // <FS:AR/> [FIRE-33029] Animation preview playback controls
    this->mItemID = LLUUID::null;
    this->mDidStart = false;
    getChild<LLUICtrl>("Inworld")->setValue(false);
    getChild<LLUICtrl>("Locally")->setValue(false);
    getChild<LLUICtrl>("Inworld")->setEnabled(true);
    getChild<LLUICtrl>("Locally")->setEnabled(true);
}

// virtual
void LLPreviewAnim::onClose(bool app_quitting)
{
    releasePlaybackControl(); // <FS:AR/> [FIRE-33029] Animation preview playback controls

    const LLInventoryItem *item = getItem();

    if(item)
    {
        gAgentAvatarp->stopMotion(item->getAssetUUID());
        gAgent.sendAnimationRequest(item->getAssetUUID(), ANIM_REQUEST_STOP);
    }
}

// <FS:AR> [FIRE-33029] Fill in the animation values once the asset has arrived
void LLPreviewAnim::updateStats()
{
    if (mStatsID.isNull() || !isAgentAvatarValid()) return;

    LLMotion* motion = gAgentAvatarp->findMotion(mStatsID);
    if (motion && gAgentAvatarp->getMotionController().isMotionLoading(motion))
    {
        return;
    }

    if (motion)
    {
        mDuration = motion->getDuration();
        setStats(llformat("%d", motion->getPriority()),
                 llformat("%.2f", motion->getDuration()),
                 motion->getLoop() ? LLTrans::getString("PermYes") : LLTrans::getString("PermNo"),
                 llformat("%.2f", motion->getEaseInDuration()),
                 llformat("%.2f", motion->getEaseOutDuration()),
                 llformat("%d", motion->getNumJointMotions()));
    }
    else
    {
        // the motion is discarded if it fails to load
        const std::string unknown("-");
        setStats(unknown, unknown, unknown, unknown, unknown, unknown);
    }
    mStatsID.setNull();
}

void LLPreviewAnim::setStats(const std::string& priority, const std::string& duration, const std::string& is_loop,
                             const std::string& ease_in, const std::string& ease_out, const std::string& num_joints)
{
    LLTextBox* stats_box_left = getChild<LLTextBox>("AdvancedStatsLeft");
    LLTextBox* stats_box_right = getChild<LLTextBox>("AdvancedStatsRight");
    stats_box_left->setTextArg("[PRIORITY]", priority);
    stats_box_left->setTextArg("[DURATION]", duration);
    stats_box_left->setTextArg("[IS_LOOP]", is_loop);
    stats_box_right->setTextArg("[EASE_IN]", ease_in);
    stats_box_right->setTextArg("[EASE_OUT]", ease_out);
    stats_box_right->setTextArg("[NUM_JOINTS]", num_joints);
}
// </FS:AR> [FIRE-33029]

// <FS:AR> [FIRE-33029] Animation preview playback controls
void LLPreviewAnim::releasePlaybackControl()
{
    if (mControlledID.notNull() && isAgentAvatarValid())
    {
        gAgentAvatarp->getMotionController().stopPlaybackControl(mControlledID);
    }
    mControlledID.setNull();
}

void LLPreviewAnim::onPlayPause()
{
    if (!isAgentAvatarValid()) return;

    LLMotionController& controller = gAgentAvatarp->getMotionController();
    if (controller.hasPlaybackControl(mControlledID))
    {
        controller.setPlaybackPaused(!controller.isPlaybackPaused());
    }
}

void LLPreviewAnim::onToggleLoop()
{
    mRepeat = getChild<LLButton>("btn_loop")->getToggleState();

    if (isAgentAvatarValid() && gAgentAvatarp->getMotionController().hasPlaybackControl(mControlledID))
    {
        gAgentAvatarp->getMotionController().setPlaybackLoop(mRepeat);
    }
}

void LLPreviewAnim::onScrub()
{
    if (!isAgentAvatarValid()) return;

    LLMotionController& controller = gAgentAvatarp->getMotionController();
    if (controller.hasPlaybackControl(mControlledID))
    {
        controller.setPlaybackTime(getChild<LLSlider>("playback_slider")->getValueF32());
    }
}

void LLPreviewAnim::stepSpeed(const LLSD& param)
{
    S32 last_index = static_cast<S32>(LL_ARRAY_SIZE(PLAYBACK_SPEEDS)) - 1;
    mSpeedIndex = llclamp(mSpeedIndex + (param.asString() == "faster" ? 1 : -1), 0, last_index);

    if (isAgentAvatarValid() && gAgentAvatarp->getMotionController().hasPlaybackControl(mControlledID))
    {
        gAgentAvatarp->getMotionController().setPlaybackSpeed(PLAYBACK_SPEEDS[mSpeedIndex]);
    }
}

void LLPreviewAnim::updatePlaybackControls()
{
    F32 time = 0.f;
    F32 end = 0.f;
    bool paused = false;
    bool enabled = false;
    bool loops = false;
    LLSlider* slider = getChild<LLSlider>("playback_slider");
    bool scrubbing = slider->hasMouseCapture();

    if (isAgentAvatarValid())
    {
        LLMotionController& controller = gAgentAvatarp->getMotionController();
        LLMotion* motion = gAgentAvatarp->findMotion(mControlledID);
        // the motion is not active while its asset is still loading
        if (controller.hasPlaybackControl(mControlledID) && motion && gAgentAvatarp->isMotionActive(mControlledID))
        {
            end = motion->getDuration();
            loops = motion->getLoop();
            controller.setPlaybackScrubbing(scrubbing);
            paused = controller.isPlaybackPaused();
            enabled = end > MAX_STATIC_POSE_DURATION;
            time = enabled ? llmin(controller.getPlaybackTime(), end) : 0.f;
        }
    }

    LLButton* play_pause_btn = getChild<LLButton>("btn_play_pause");
    play_pause_btn->setEnabled(enabled);
    play_pause_btn->setImageOverlay(enabled && !paused ? "Pause_Off" : "Play_Off");

    // only a looping animation has a loop to turn off
    LLButton* loop_btn = getChild<LLButton>("btn_loop");
    loop_btn->setEnabled(enabled && loops);
    loop_btn->setToggleState(enabled && loops && mRepeat);

    slider->setEnabled(enabled);
    slider->setMaxValue(enabled ? end : 1.f);
    if (scrubbing && enabled)
    {
        time = slider->getValueF32(); // leave the thumb under the mouse
    }
    else
    {
        slider->setValue(time);
    }

    LLUIString time_text = getString("PlaybackTime");
    time_text.setArg("[TIME]", llformat("%.2f", time));
    time_text.setArg("[DURATION]", llformat("%.2f", mDuration));
    // only set text that changed, this runs every frame
    auto update_text = [this](const std::string& name, const std::string& text)
    {
        LLTextBox* text_box = getChild<LLTextBox>(name);
        if (text_box->getText() != text)
        {
            text_box->setText(text);
        }
    };
    update_text("playback_time", time_text.getString());
    update_text("speed_value", llformat("%.2fx", PLAYBACK_SPEEDS[mSpeedIndex]));
    getChild<LLView>("btn_slower")->setEnabled(enabled && mSpeedIndex > 0);
    getChild<LLView>("btn_faster")->setEnabled(enabled && mSpeedIndex < static_cast<S32>(LL_ARRAY_SIZE(PLAYBACK_SPEEDS)) - 1);
}
// </FS:AR> [FIRE-33029]

// <FS:Ansariel> Improved animation preview
//void LLPreviewAnim::showAdvanced()
//{
//    bool was_visible =  pAdvancedStatsTextBox->getVisible();
//
//    if (was_visible)
//    {
//        pAdvancedStatsTextBox->setVisible(false);
//        LLRect rect = getRect();
//        reshape(rect.getWidth(), rect.getHeight() - pAdvancedStatsTextBox->getRect().getHeight() - ADVANCED_VPAD, false);
//    }
//    else
//    {
//        pAdvancedStatsTextBox->setVisible(true);
//        LLRect rect = getRect();
//        reshape(rect.getWidth(), rect.getHeight() + pAdvancedStatsTextBox->getRect().getHeight() + ADVANCED_VPAD, false);
//
//        LLMotion *motion = NULL;
//        const LLInventoryItem* item = getItem();
//        if (item)
//        {
//            // if motion exists, will return existing one.
//            // Needed because viewer can purge motions
//            motion = gAgentAvatarp->createMotion(item->getAssetUUID());
//        }
//
//        // set text
//        if (motion)
//        {
//            pAdvancedStatsTextBox->setTextArg("[PRIORITY]", llformat("%d", pMotion->getPriority()));
//            pAdvancedStatsTextBox->setTextArg("[DURATION]", llformat("%.2f", pMotion->getDuration()));
//            pAdvancedStatsTextBox->setTextArg("[EASE_IN]", llformat("%.2f", pMotion->getEaseInDuration()));
//            pAdvancedStatsTextBox->setTextArg("[EASE_OUT]", llformat("%.2f", pMotion->getEaseOutDuration()));
//            pAdvancedStatsTextBox->setTextArg("[IS_LOOP]", (pMotion->getLoop() ? LLTrans::getString("PermYes") : LLTrans::getString("PermNo")));
//            pAdvancedStatsTextBox->setTextArg("[NUM_JOINTS]", llformat("%d", pMotion->getNumJointMotions()));
//        }
//    }
//}
// </FS:Ansariel>

// <FS:Zi> Make advanced animation preview optional
void LLPreviewAnim::expand(const LLSD& param)
{
    LLView* basic_info_panel = getChild<LLView>("basic_info_panel");
    LLView* advanced_info_panel = getChild<LLView>("advanced_info_panel");

    // I don't get why we can't use getLocalRect().mTop or something similar to get the .top from the XML -Zi
    S32 height = getRect().getHeight() - basic_info_panel->getRect().mTop;
    S32 basic_info_height = basic_info_panel->getRect().getHeight();
    S32 advanced_info_height = advanced_info_panel->getRect().getHeight();

    bool was_expanded = advanced_info_panel->getVisible();
    advanced_info_panel->setVisible(!was_expanded);

    height += basic_info_height;
    if (!was_expanded)
    {
        height += advanced_info_height;
    }

    LLRect rect = getRect();

    rect.setLeftTopAndSize(rect.mLeft, rect.mTop, rect.getWidth(), height);
    reshape(rect.getWidth(), rect.getHeight(), false);

    setRect(rect);

    if(getHost())
    {
        getHost()->growToFit(rect.getWidth(), height);
    }
}
// </FS:Zi>
