/**
 * @file fsgrouptitleregionmgr.h
 * @brief Per-region automatic group title switching manager, with an outfit per group title
 *
 * $LicenseInfo:firstyear=2026&license=viewerlgpl$
 * Copyright (c) 2026 The Phoenix Firestorm Project, Inc.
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
 * http://www.firestormviewer.org
 * $/LicenseInfo$
 */

#ifndef FS_GROUPTITLEREGIONMGR_H
#define FS_GROUPTITLEREGIONMGR_H

#include "lleventtimer.h"
#include "llgroupmgr.h"
#include "llsingleton.h"
#include "lltimer.h"
#include "lluuid.h"

#include <boost/signals2.hpp>
#include <map>
#include <optional>
#include <string>
#include <utility>
#include <vector>

class LLViewerInventoryCategory;

struct FSRegionTitleAssignment
{
    LLUUID      mGroupID;
    LLUUID      mRoleID;
    std::string mDisplayName;
};

class FSGroupTitleRegionMgr : public LLSingleton<FSGroupTitleRegionMgr>, public LLParticularGroupObserver
{
    LOG_CLASS(FSGroupTitleRegionMgr);
    LLSINGLETON(FSGroupTitleRegionMgr);
    ~FSGroupTitleRegionMgr();

public:
    void loadFromDisk();
    void saveToDisk();
    void setAssignment(const LLUUID& group_id, const LLUUID& role_id, const std::string& region_name);
    void setAssignmentForCurrentRegion(const LLUUID& group_id, const LLUUID& role_id);
    void clearAssignment(const LLUUID& group_id, const LLUUID& role_id);
    void clearAssignmentByRegion(const std::string& region_name);
    std::string getRegionForTitle(const LLUUID& group_id, const LLUUID& role_id) const;
    std::vector<std::string> getRegionDisplayNamesForTitle(const LLUUID& group_id, const LLUUID& role_id) const;
    bool getAssignmentForRegion(const std::string& region_name, LLUUID& group_id, LLUUID& role_id) const;
    void setOutfitForTitle(const LLUUID& group_id, const LLUUID& role_id, const LLUUID& outfit_id);
    LLUUID getOutfitForTitle(const LLUUID& group_id, const LLUUID& role_id) const;
    void setEnabled(bool enabled);
    bool getEnabled() const { return mEnabled; }
    void setDefaultTitle(const LLUUID& group_id, const LLUUID& role_id);
    const LLUUID& getDefaultGroupID() const { return mDefaultGroupID; }
    const LLUUID& getDefaultRoleID() const { return mDefaultRoleID; }
    void showRegionInputDialog(const LLUUID& group_id, const LLUUID& role_id);
    static std::string sanitizeRegionName(const std::string& input);
    static const LLViewerInventoryCategory* findOutfit(const LLUUID& outfit_id); // nullptr if deleted or in trash

    // The user activates a title: in the group titles floater, through its group, in the group profile
    void activateTitle(const LLUUID& group_id, const LLUUID& role_id);
    void onGroupActivated(const LLUUID& group_id);
    void onTitleSelected(const LLUUID& group_id, const LLUUID& role_id);

    void changed(const LLUUID& group_id, LLGroupChange gc) override;

    using assignments_changed_signal_t = boost::signals2::signal<void()>;
    boost::signals2::connection setAssignmentsChangedCallback(const assignments_changed_signal_t::slot_type& cb);

private:
    // Unknown: the title list of the group is not loaded, or does not hold the title
    enum class ETitleState { Active, Inactive, Unknown };

    // Outfit of a title that was activated, waiting until it can be worn
    struct OutfitRequest
    {
        LLUUID mGroupID;
        LLUUID mRoleID;
        bool   mRoleKnown; // If not, the selected title of the group is looked up
        bool   mByHand;    // If not, a region switched the title
    };

    // Region switch waiting for the title list of the active group
    struct TitleCheck
    {
        LLUUID mGroupID;
        LLUUID mRoleID;
    };

    void validateAndSetAssignment(const LLUUID& group_id, const LLUUID& role_id, const std::string& region_name);
    void applyGroupTitle(const LLUUID& group_id, const LLUUID& role_id, bool wait_for_titles = true);
    void sendTitle(const LLUUID& group_id, const LLUUID& role_id, bool always_update);
    ETitleState getTitleState(const LLUUID& group_id, const LLUUID& role_id) const;
    void startTitleCheck(const LLUUID& group_id, const LLUUID& role_id);
    void cancelTitleCheck();
    void finishTitleCheck();
    void onRegionChanged();
    void cancelPendingValidation();
    void onValidationResult(U64 region_handle);
    void onValidationTimeout();
    void requestOutfit(const LLUUID& group_id, const LLUUID& role_id, bool by_hand);
    void startOutfitRequest(const OutfitRequest& request);
    void cancelOutfitRequest();
    void scheduleOutfitCheck();
    void checkOutfitRequest();
    bool isReadyForOutfitChange() const;
    bool areAttachmentsSettled(bool give_up);
    void wearOutfit(const LLViewerInventoryCategory& outfit, bool by_hand);
    bool hasOutfitInGroup(const LLUUID& group_id) const;
    std::string getFilename() const;
    static std::string normalizeRegionName(const std::string& name);
    static bool onRegionInputCallback(const LLSD& notification, const LLSD& response);
    bool mEnabled = false;
    LLUUID mDefaultGroupID;
    LLUUID mDefaultRoleID;
    bool mDataLoaded       = false;
    bool mLoginDone        = true;
    bool mOwnActivation    = false;
    bool mWearablesPending = false; // The outfit request had to wait for the appearance of the last session
    std::string mLastAppliedRegion;

    using assignment_map_t = std::map<std::string, FSRegionTitleAssignment>;
    assignment_map_t mAssignments;

    using title_key_t = std::pair<LLUUID, LLUUID>; // Group and role
    std::map<title_key_t, LLUUID> mTitleOutfits;   // Folder ids, outfits can be renamed

    std::optional<OutfitRequest> mOutfitRequest;
    std::optional<TitleCheck>    mTitleCheck;
    uuid_set_t                   mUnsettledAttachments; // Objects and items that were still missing at the limit

    bool            mHasPendingValidation = false;
    LLUUID          mPendingGroupID;
    LLUUID          mPendingRoleID;
    std::string     mPendingRegionName;
    LLEventTimer*   mValidationTimer  = nullptr;
    LLEventTimer*   mLoginRetryTimer  = nullptr;
    LLEventTimer*   mOutfitTimer      = nullptr;
    LLEventTimer*   mTitleCheckTimer  = nullptr;
    LLTimer         mRequestTimer;     // Since the outfit request
    LLTimer         mInactiveTimer;    // Since the title of the request was last seen active
    LLTimer         mArrivalTimer;     // Since the last arrival in a region
    LLTimer         mAttachmentsTimer; // Since everything but the attachments was ready

    boost::signals2::connection  mRegionChangedConnection;
    assignments_changed_signal_t mAssignmentsChangedSignal;
};

#endif // FS_GROUPTITLEREGIONMGR_H
