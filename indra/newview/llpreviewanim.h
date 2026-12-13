/**
 * @file llpreviewanim.h
 * @brief LLPreviewAnim class definition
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

#ifndef LL_LLPREVIEWANIM_H
#define LL_LLPREVIEWANIM_H

#include "llpreview.h"
#include "llcharacter.h"

class LLMotion;
class LLTextBox;

class LLPreviewAnim : public LLPreview
{
public:

    LLPreviewAnim(const LLSD& key);
    bool postBuild() override;
    void onClose(bool app_quitting) override;
    void draw() override;
    void refreshFromItem() override;

    void cleanup(); // cleanup 'playing' state
    void play(const LLSD& param);
    // <FS:Ansariel> Improved animation preview
    //void showAdvanced();

protected:

    void expand(const LLSD& param);     // <FS:Zi> Make advanced animation preview optional

    // <FS:AR> [FIRE-33029] Animation preview playback controls
    void onPlayPause();
    void onScrub();
    void onToggleLoop();
    void stepSpeed(const LLSD& param);
    void updatePlaybackControls();
    void releasePlaybackControl();

    LLUUID  mControlledID;      // asset this window asked to control
    S32     mSpeedIndex;
    bool    mRepeat;            // state of the loop button
    // </FS:AR> [FIRE-33029]

    // <FS:AR> [FIRE-33029] Fill in the animation values once the asset has arrived
    void updateStats();
    void setStats(const std::string& priority, const std::string& duration, const std::string& is_loop,
                  const std::string& ease_in, const std::string& ease_out, const std::string& num_joints);

    LLUUID  mStatsID;           // asset whose values are not shown yet
    F32     mDuration;          // zero until the asset has arrived
    // </FS:AR> [FIRE-33029]

    LLUUID  mItemID; // Not an item id, but a playing asset id
    bool    mDidStart;
    // <FS:Ansariel> Improved animation preview
    //LLTextBox* pAdvancedStatsTextBox;
};

#endif  // LL_LLPREVIEWANIM_H
