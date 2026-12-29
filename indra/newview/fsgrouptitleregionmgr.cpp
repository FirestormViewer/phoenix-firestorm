/**
 * @file fsgrouptitleregionmgr.cpp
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

#include "llviewerprecompiledheaders.h"

#include "fsgrouptitleregionmgr.h"

#include "fslslbridge.h"
#include "llagent.h"
#include "llagentwearables.h"
#include "llaisapi.h"
#include "llappearancemgr.h"
#include "llattachmentsmgr.h"
#include "lldir.h"
#include "llgroupactions.h"
#include "llgroupmgr.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llinventorymodelbackgroundfetch.h"
#include "llnotificationsutil.h"
#include "llsdserialize.h"
#include "llviewercontrol.h"
#include "llviewerdisplay.h"
#include "llviewerinventory.h"
#include "llviewerjointattachment.h"
#include "llviewernetwork.h"
#include "llviewerobjectlist.h"
#include "llviewerregion.h"
#include "llvoavatarself.h"
#include "llworldmap.h"
#include "llworldmapmessage.h"
#include "rlvactions.h"
#include "rlvhandler.h"

static constexpr char   REGION_GROUP_TITLES_FILE[] = "region_group_titles.xml";
static constexpr S32    MAX_REGION_NAME_LENGTH     = 63;
static constexpr F32    REGION_VALIDATION_TIMEOUT  = 10.f;
static constexpr F32    TITLE_CHECK_TIMEOUT        = 10.f;
static constexpr F32    ACTIVATION_WAIT_LIMIT      = 30.f;
static constexpr F32    OUTFIT_SETTLE_DELAY        = 10.f;
static constexpr F32    OUTFIT_RETRY_DELAY         = 0.5f;
static constexpr F32    ATTACHMENTS_REFRESH_DELAY  = 7.f;
static constexpr F32    ATTACHMENTS_WAIT_LIMIT     = 60.f;
static constexpr F32    MAX_VEHICLE_SPEED          = 1.f; // m/s

// Title list of a group, nullptr as long as it is not loaded
static const std::vector<LLGroupTitle>* getTitles(const LLUUID& group_id)
{
    const auto* group_data = LLGroupMgr::getInstance()->getGroupData(group_id);
    return (group_data && !group_data->mTitles.empty()) ? &group_data->mTitles : nullptr;
}

// Title of a role, nullptr if the title list is not loaded or does not hold it
static const LLGroupTitle* findTitle(const LLUUID& group_id, const LLUUID& role_id)
{
    if (const auto* titles = getTitles(group_id))
    {
        for (const auto& title : *titles)
        {
            if (title.mRoleID == role_id)
            {
                return &title;
            }
        }
    }
    return nullptr;
}

// A title list that is still on its way does not know a title selected now, so it is asked for again
static void reloadTitlesIfLoading(const LLUUID& group_id)
{
    auto* group_data = LLGroupMgr::getInstance()->getGroupData(group_id);
    if (group_data && group_data->mTitles.empty() && group_data->isGroupTitlePending())
    {
        LLGroupMgr::getInstance()->sendGroupTitlesRequest(group_id);
    }
}

// ---------------------------------------------------------------------------
// Construction / destruction
// ---------------------------------------------------------------------------

FSGroupTitleRegionMgr::FSGroupTitleRegionMgr()
{
    mRegionChangedConnection = gAgent.addRegionChangedCallback([this]() { onRegionChanged(); });
}

FSGroupTitleRegionMgr::~FSGroupTitleRegionMgr()
{
    cancelPendingValidation();
    cancelOutfitRequest();
    cancelTitleCheck();

    if (mLoginRetryTimer)
    {
        delete mLoginRetryTimer;
        mLoginRetryTimer = nullptr;
    }

    if (mRegionChangedConnection.connected())
    {
        gAgent.removeRegionChangedCallback(mRegionChangedConnection);
        mRegionChangedConnection.disconnect();
    }
}

// ---------------------------------------------------------------------------
// Persistence
// ---------------------------------------------------------------------------

std::string FSGroupTitleRegionMgr::getFilename() const
{
    auto path = gDirUtilp->getExpandedFilename(LL_PATH_PER_SL_ACCOUNT, "");
    if (!path.empty())
    {
        path = gDirUtilp->getExpandedFilename(LL_PATH_PER_SL_ACCOUNT, REGION_GROUP_TITLES_FILE);
    }
    return path;
}

void FSGroupTitleRegionMgr::loadFromDisk()
{
    if (mLoginRetryTimer)
    {
        delete mLoginRetryTimer;
        mLoginRetryTimer = nullptr;
    }
    cancelOutfitRequest();
    cancelTitleCheck();

    mAssignments.clear();
    mTitleOutfits.clear();
    mEnabled = false;
    mDefaultGroupID.setNull();
    mDefaultRoleID.setNull();
    mLastAppliedRegion.clear();

    const auto filename = getFilename();
    if (filename.empty())
    {
        LL_WARNS() << "Could not determine per-account path for region group titles" << LL_ENDL;
        mDataLoaded = true;
        return;
    }

    llifstream file(filename.c_str());
    if (!file.is_open())
    {
        LL_INFOS() << "No region group titles file found at: " << filename << LL_ENDL;
        mDataLoaded = true;
        return;
    }

    LLSD data;
    if (LLSDSerialize::fromXML(data, file) == LLSDParser::PARSE_FAILURE)
    {
        LL_WARNS() << "Failed to parse region group titles file: " << filename << LL_ENDL;
        mDataLoaded = true;
        return;
    }
    file.close();

    if (data.has("none_on_unassigned"))
    {
        mEnabled = data["none_on_unassigned"].asBoolean();
    }

    if (data.has("default_group_id"))
    {
        mDefaultGroupID = data["default_group_id"].asUUID();
    }

    if (data.has("default_role_id"))
    {
        mDefaultRoleID = data["default_role_id"].asUUID();
    }

    if (data.has("assignments") && data["assignments"].isMap())
    {
        const auto& assignments = data["assignments"];
        for (auto it = assignments.beginMap(); it != assignments.endMap(); ++it)
        {
            FSRegionTitleAssignment assignment;
            assignment.mGroupID     = it->second["group_id"].asUUID();
            assignment.mRoleID      = it->second["role_id"].asUUID();
            assignment.mDisplayName = it->second["display_name"].asString();
            if (assignment.mDisplayName.empty())
            {
                assignment.mDisplayName = it->first;
            }
            mAssignments[it->first] = assignment;
        }
    }

    if (data.has("title_outfits") && data["title_outfits"].isArray())
    {
        const auto& outfits = data["title_outfits"];
        for (auto it = outfits.beginArray(); it != outfits.endArray(); ++it)
        {
            const auto outfit_id = (*it)["outfit_id"].asUUID();
            if (outfit_id.notNull() && it->has("group_id") && it->has("role_id"))
            {
                mTitleOutfits[{ (*it)["group_id"].asUUID(), (*it)["role_id"].asUUID() }] = outfit_id;
            }
        }
    }

    mDataLoaded = true;
    LL_INFOS() << "Loaded " << mAssignments.size() << " region group title assignments" << LL_ENDL;

    // The region changed callback likely already fired during login before data was loaded (and was ignored via the mDataLoaded guard).
    // Try now and schedule a deferred retry in case the region handshake hasn't finished yet (region name would be empty, causing an early return).
    // Titles switched here belong to the login, the outfit of the last session stays on.
    mLoginDone = false;
    onRegionChanged();

    static constexpr F32 LOGIN_RETRY_DELAY = 5.f;
    mLoginRetryTimer = LLEventTimer::run_after(LOGIN_RETRY_DELAY, [this]()
    {
        mLoginRetryTimer = nullptr;
        mLastAppliedRegion.clear();
        onRegionChanged();
        mLoginDone = true;
    });
}

void FSGroupTitleRegionMgr::saveToDisk()
{
    const auto filename = getFilename();
    if (filename.empty())
    {
        LL_WARNS() << "Could not determine per-account path for saving region group titles" << LL_ENDL;
        return;
    }

    LLSD assignments;
    for (const auto& [region, assignment] : mAssignments)
    {
        LLSD entry;
        entry["group_id"]     = assignment.mGroupID;
        entry["role_id"]      = assignment.mRoleID;
        entry["display_name"] = assignment.mDisplayName;
        assignments[region] = entry;
    }

    LLSD outfits = LLSD::emptyArray();
    for (const auto& [title, outfit_id] : mTitleOutfits)
    {
        LLSD entry;
        entry["group_id"]  = title.first;
        entry["role_id"]   = title.second;
        entry["outfit_id"] = outfit_id;
        outfits.append(entry);
    }

    LLSD data;
    data["none_on_unassigned"] = mEnabled;
    data["default_group_id"]   = mDefaultGroupID;
    data["default_role_id"]    = mDefaultRoleID;
    data["assignments"]        = assignments;
    data["title_outfits"]      = outfits;

    llofstream file(filename.c_str());
    if (!file.is_open())
    {
        LL_WARNS() << "Could not open file for writing: " << filename << LL_ENDL;
        return;
    }
    LLSDSerialize::toPrettyXML(data, file);
    file.close();
}

// ---------------------------------------------------------------------------
// Assignment CRUD
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::setAssignment(const LLUUID& group_id, const LLUUID& role_id, const std::string& region_name)
{
    const auto normalized = normalizeRegionName(region_name);
    if (normalized.empty())
    {
        return;
    }

    if (auto it = mAssignments.find(normalized); it != mAssignments.end())
    {
        if (it->second.mGroupID == group_id && it->second.mRoleID == role_id)
        {
            return;
        }
        mAssignments.erase(it);
    }

    mAssignments[normalized] = { group_id, role_id, sanitizeRegionName(region_name) };
    saveToDisk();
    mAssignmentsChangedSignal();
}

void FSGroupTitleRegionMgr::setAssignmentForCurrentRegion(const LLUUID& group_id, const LLUUID& role_id)
{
    const auto* region = gAgent.getRegion();
    if (!region)
    {
        return;
    }
    setAssignment(group_id, role_id, region->getName());
}

void FSGroupTitleRegionMgr::clearAssignment(const LLUUID& group_id, const LLUUID& role_id)
{
    bool changed = false;
    for (auto it = mAssignments.begin(); it != mAssignments.end(); )
    {
        if (it->second.mGroupID == group_id && it->second.mRoleID == role_id)
        {
            it = mAssignments.erase(it);
            changed = true;
        }
        else
        {
            ++it;
        }
    }
    if (changed)
    {
        saveToDisk();
        mAssignmentsChangedSignal();
    }
}

void FSGroupTitleRegionMgr::clearAssignmentByRegion(const std::string& region_name)
{
    if (auto it = mAssignments.find(normalizeRegionName(region_name)); it != mAssignments.end())
    {
        mAssignments.erase(it);
        saveToDisk();
        mAssignmentsChangedSignal();
    }
}

void FSGroupTitleRegionMgr::setOutfitForTitle(const LLUUID& group_id, const LLUUID& role_id, const LLUUID& outfit_id)
{
    if (getOutfitForTitle(group_id, role_id) == outfit_id)
    {
        return;
    }

    if (outfit_id.notNull())
    {
        mTitleOutfits[{ group_id, role_id }] = outfit_id;
    }
    else
    {
        mTitleOutfits.erase({ group_id, role_id });
    }
    saveToDisk();
    mAssignmentsChangedSignal();
}

// ---------------------------------------------------------------------------
// Lookups
// ---------------------------------------------------------------------------

std::string FSGroupTitleRegionMgr::getRegionForTitle(const LLUUID& group_id, const LLUUID& role_id) const
{
    std::string result;
    for (const auto& [region, assignment] : mAssignments)
    {
        if (assignment.mGroupID == group_id && assignment.mRoleID == role_id)
        {
            if (!result.empty())
            {
                result += ", ";
            }
            result += assignment.mDisplayName;
        }
    }
    return result;
}

std::vector<std::string> FSGroupTitleRegionMgr::getRegionDisplayNamesForTitle(const LLUUID& group_id, const LLUUID& role_id) const
{
    std::vector<std::string> result;
    for (const auto& [region, assignment] : mAssignments)
    {
        if (assignment.mGroupID == group_id && assignment.mRoleID == role_id)
        {
            result.push_back(assignment.mDisplayName);
        }
    }
    return result;
}

bool FSGroupTitleRegionMgr::getAssignmentForRegion(const std::string& region_name, LLUUID& group_id, LLUUID& role_id) const
{
    if (auto it = mAssignments.find(normalizeRegionName(region_name)); it != mAssignments.end())
    {
        group_id = it->second.mGroupID;
        role_id  = it->second.mRoleID;
        return true;
    }
    return false;
}

LLUUID FSGroupTitleRegionMgr::getOutfitForTitle(const LLUUID& group_id, const LLUUID& role_id) const
{
    const auto it = mTitleOutfits.find({ group_id, role_id });
    return it != mTitleOutfits.end() ? it->second : LLUUID::null;
}

bool FSGroupTitleRegionMgr::hasOutfitInGroup(const LLUUID& group_id) const
{
    for (const auto& [title, outfit_id] : mTitleOutfits)
    {
        if (title.first == group_id)
        {
            return true;
        }
    }
    return false;
}

const LLViewerInventoryCategory* FSGroupTitleRegionMgr::findOutfit(const LLUUID& outfit_id)
{
    const auto* category = gInventory.getCategory(outfit_id);
    if (!category || category->getPreferredType() != LLFolderType::FT_OUTFIT ||
        gInventory.isObjectDescendentOf(outfit_id, gInventory.findCategoryUUIDForType(LLFolderType::FT_TRASH)))
    {
        return nullptr;
    }
    return category;
}

// ---------------------------------------------------------------------------
// Preferences
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::setEnabled(bool enabled)
{
    if (enabled == mEnabled)
    {
        return;
    }
    mEnabled = enabled;
    saveToDisk();
}

void FSGroupTitleRegionMgr::setDefaultTitle(const LLUUID& group_id, const LLUUID& role_id)
{
    if (group_id == mDefaultGroupID && role_id == mDefaultRoleID)
    {
        return;
    }
    mDefaultGroupID = group_id;
    mDefaultRoleID  = role_id;
    saveToDisk();
}

boost::signals2::connection FSGroupTitleRegionMgr::setAssignmentsChangedCallback(const assignments_changed_signal_t::slot_type& cb)
{
    return mAssignmentsChangedSignal.connect(cb);
}

// ---------------------------------------------------------------------------
// Input sanitization / normalization
// ---------------------------------------------------------------------------

std::string FSGroupTitleRegionMgr::sanitizeRegionName(const std::string& input)
{
    std::string result = input;
    LLStringUtil::trim(result);
    std::string collapsed;
    collapsed.reserve(result.size());
    bool prev_space = false;
    for (const auto c : result)
    {
        if (c == ' ')
        {
            if (!prev_space)
            {
                collapsed += c;
            }
            prev_space = true;
        }
        else if (static_cast<unsigned char>(c) >= 32)
        {
            collapsed += c;
            prev_space = false;
        }
    }

    if (static_cast<S32>(collapsed.size()) > MAX_REGION_NAME_LENGTH)
    {
        collapsed.resize(MAX_REGION_NAME_LENGTH);
    }

    return collapsed;
}

std::string FSGroupTitleRegionMgr::normalizeRegionName(const std::string& name)
{
    auto normalized = sanitizeRegionName(name);
    LLStringUtil::toLower(normalized);
    return normalized;
}

// ---------------------------------------------------------------------------
// Region input dialog (offloaded from floater)
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::showRegionInputDialog(const LLUUID& group_id, const LLUUID& role_id)
{
    LLSD payload;
    payload["group_id"] = group_id;
    payload["role_id"]  = role_id;
    LLNotificationsUtil::add("FSSetTitleRegion", LLSD(), payload, &FSGroupTitleRegionMgr::onRegionInputCallback);
}

bool FSGroupTitleRegionMgr::onRegionInputCallback(const LLSD& notification, const LLSD& response)
{
    if (LLNotificationsUtil::getSelectedOption(notification, response) != 0)
    {
        return false;
    }

    const auto region_name = sanitizeRegionName(response["region_name"].asString());
    if (region_name.empty())
    {
        return false;
    }

    const auto group_id = notification["payload"]["group_id"].asUUID();
    const auto role_id  = notification["payload"]["role_id"].asUUID();
    FSGroupTitleRegionMgr::getInstance()->validateAndSetAssignment(group_id, role_id, region_name);
    return false;
}

// ---------------------------------------------------------------------------
// Async region name validation
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::validateAndSetAssignment(const LLUUID& group_id, const LLUUID& role_id, const std::string& region_name)
{
    const auto sanitized = sanitizeRegionName(region_name);
    if (sanitized.empty())
    {
        return;
    }

    cancelPendingValidation();
    mPendingGroupID  = group_id;
    mPendingRoleID   = role_id;
    mPendingRegionName = sanitized;
    mHasPendingValidation = true;
    LLWorldMapMessage::getInstance()->sendNamedRegionRequest(
        sanitized,
        [this](U64 region_handle, const std::string&, const LLUUID&, bool)
        {
            onValidationResult(region_handle);
        },
        "",
        false
    );

    mValidationTimer = LLEventTimer::run_after(REGION_VALIDATION_TIMEOUT, [this]()
    {
        mValidationTimer = nullptr;
        onValidationTimeout();
    });
}

void FSGroupTitleRegionMgr::cancelPendingValidation()
{
    mHasPendingValidation = false;
    if (mValidationTimer)
    {
        delete mValidationTimer;
        mValidationTimer = nullptr;
    }
}

void FSGroupTitleRegionMgr::onValidationResult(U64 region_handle)
{
    if (!mHasPendingValidation)
    {
        return;
    }

    auto* sim_info = LLWorldMap::getInstance()->simInfoFromHandle(region_handle);
    if (!sim_info)
    {
        cancelPendingValidation();
        LLSD args;
        args["REGION"] = mPendingRegionName;
        LLNotificationsUtil::add("FSSetTitleRegionNotFound", args);
        return;
    }

    const auto canonical_name = sim_info->getName();
    if (normalizeRegionName(canonical_name) != normalizeRegionName(mPendingRegionName))
    {
        cancelPendingValidation();
        LLSD args;
        args["REGION"] = mPendingRegionName;
        LLNotificationsUtil::add("FSSetTitleRegionNotFound", args);
        return;
    }

    const auto group_id = mPendingGroupID;
    const auto role_id  = mPendingRoleID;
    cancelPendingValidation();
    setAssignment(group_id, role_id, canonical_name);
}

void FSGroupTitleRegionMgr::onValidationTimeout()
{
    if (!mHasPendingValidation)
    {
        return;
    }
    mHasPendingValidation = false;
    LLSD args;
    args["REGION"] = mPendingRegionName;
    LLNotificationsUtil::add("FSSetTitleRegionNotFound", args);
}

// ---------------------------------------------------------------------------
// Region change handler
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::applyGroupTitle(const LLUUID& group_id, const LLUUID& role_id, bool wait_for_titles)
{
    if (group_id.notNull() && !gAgent.isInGroup(group_id))
    {
        LL_WARNS() << "Requested group title belongs to a group we are no longer in, skipping" << LL_ENDL;
        return;
    }

    cancelTitleCheck();

    // The outfit only follows a title that the region really switches, and never at login.
    // The title list of the group tells, the server is asked for it first if need be.
    const auto state = getTitleState(group_id, role_id);
    if (state == ETitleState::Unknown && wait_for_titles && mLoginDone && getOutfitForTitle(group_id, role_id).notNull())
    {
        startTitleCheck(group_id, role_id);
        return;
    }

    sendTitle(group_id, role_id, false);

    if (state == ETitleState::Inactive && mLoginDone)
    {
        requestOutfit(group_id, role_id, false);
    }
    else if (state != ETitleState::Active)
    {
        // Switched without its outfit, and the outfit of the title before it is no longer wanted
        cancelOutfitRequest();
    }
}

void FSGroupTitleRegionMgr::sendTitle(const LLUUID& group_id, const LLUUID& role_id, bool always_update)
{
    // "No group" has no title to select
    if (group_id.notNull())
    {
        const auto* title = findTitle(group_id, role_id);
        if (always_update || !title || !title->mSelected)
        {
            LLGroupMgr::getInstance()->sendGroupTitleUpdate(group_id, role_id);
            reloadTitlesIfLoading(group_id);
        }
    }

    if (gAgent.getGroupID() != group_id)
    {
        mOwnActivation = true; // Keeps onGroupActivated() out of it
        LLGroupActions::activate(group_id);
        mOwnActivation = false;
    }
}

FSGroupTitleRegionMgr::ETitleState FSGroupTitleRegionMgr::getTitleState(const LLUUID& group_id, const LLUUID& role_id) const
{
    // Asked for a moment ago, the server may not have confirmed it yet
    if (mOutfitRequest && mOutfitRequest->mRoleKnown && mOutfitRequest->mGroupID == group_id && mOutfitRequest->mRoleID == role_id)
    {
        return ETitleState::Active;
    }

    const bool group_active = gAgent.getGroupID() == group_id;
    if (group_id.isNull())
    {
        return group_active ? ETitleState::Active : ETitleState::Inactive;
    }

    if (const auto* title = findTitle(group_id, role_id))
    {
        return (group_active && title->mSelected) ? ETitleState::Active : ETitleState::Inactive;
    }
    return ETitleState::Unknown;
}

void FSGroupTitleRegionMgr::startTitleCheck(const LLUUID& group_id, const LLUUID& role_id)
{
    mTitleCheck = TitleCheck{ group_id, role_id };
    LLGroupMgr::getInstance()->addObserver(group_id, this);
    LLGroupMgr::getInstance()->sendGroupTitlesRequest(group_id);

    mTitleCheckTimer = LLEventTimer::run_after(TITLE_CHECK_TIMEOUT, [this]()
    {
        mTitleCheckTimer = nullptr;
        finishTitleCheck();
    });
}

void FSGroupTitleRegionMgr::cancelTitleCheck()
{
    if (mTitleCheck)
    {
        if (LLGroupMgr::instanceExists())
        {
            LLGroupMgr::getInstance()->removeObserver(mTitleCheck->mGroupID, this);
        }
        mTitleCheck.reset();
    }

    if (mTitleCheckTimer)
    {
        delete mTitleCheckTimer;
        mTitleCheckTimer = nullptr;
    }
}

void FSGroupTitleRegionMgr::finishTitleCheck()
{
    if (!mTitleCheck)
    {
        return;
    }
    const auto check = *mTitleCheck;
    cancelTitleCheck();

    if (RlvActions::isRlvEnabled() && !RlvActions::canChangeActiveGroup())
    {
        return;
    }

    // Without an answer the title is switched as before and the outfit stays
    applyGroupTitle(check.mGroupID, check.mRoleID, false);
}

void FSGroupTitleRegionMgr::changed(const LLUUID& group_id, LLGroupChange)
{
    if (mTitleCheck && mTitleCheck->mGroupID == group_id && getTitles(group_id))
    {
        finishTitleCheck();
    }
}

void FSGroupTitleRegionMgr::onRegionChanged()
{
    mArrivalTimer.reset();

    if (!mDataLoaded)
    {
        return;
    }

    const auto* region = gAgent.getRegion();
    if (!region)
    {
        return;
    }

    if (RlvActions::isRlvEnabled() && !RlvActions::canChangeActiveGroup())
    {
        LL_DEBUGS() << "Skipping region-based group title switch: RLVa @setgroup lock active" << LL_ENDL;
        return;
    }

    const auto region_name = normalizeRegionName(region->getName());
    if (region_name.empty())
    {
        return;
    }

    if (region_name == mLastAppliedRegion)
    {
        return;
    }
    mLastAppliedRegion = region_name;

    LLUUID group_id;
    LLUUID role_id;
    if (getAssignmentForRegion(region_name, group_id, role_id))
    {
        LL_DEBUGS() << "Region '" << region->getName() << "' has an assigned group title, applying it" << LL_ENDL;
        applyGroupTitle(group_id, role_id);
        return;
    }

    if (!mEnabled)
    {
        return;
    }

    LL_DEBUGS() << "Region '" << region->getName() << "' is unassigned, applying default group title" << LL_ENDL;
    applyGroupTitle(mDefaultGroupID, mDefaultRoleID);
}

// ---------------------------------------------------------------------------
// Titles activated by the user
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::activateTitle(const LLUUID& group_id, const LLUUID& role_id)
{
    // Same test as in LLGroupActions::activate(), RLVa can keep the active group
    const bool group_locked = gAgent.getGroupID() != group_id && !RlvActions::canChangeActiveGroup() &&
        gRlvHandler.getAgentGroup() != group_id;

    sendTitle(group_id, role_id, true);

    if (!group_locked)
    {
        cancelTitleCheck();
        requestOutfit(group_id, role_id, true);
    }
}

void FSGroupTitleRegionMgr::onGroupActivated(const LLUUID& group_id)
{
    if (mOwnActivation)
    {
        return;
    }
    cancelTitleCheck();

    if (!hasOutfitInGroup(group_id))
    {
        cancelOutfitRequest();
        return;
    }

    // The selected title of the group becomes the active one, checkOutfitRequest() looks it up
    OutfitRequest request{ group_id, LLUUID::null, group_id.isNull(), true };
    if (!request.mRoleKnown && !getTitles(group_id))
    {
        if (mOutfitRequest && mOutfitRequest->mRoleKnown && mOutfitRequest->mGroupID == group_id)
        {
            // Selected a moment ago
            request.mRoleID    = mOutfitRequest->mRoleID;
            request.mRoleKnown = true;
        }
        else
        {
            LLGroupMgr::getInstance()->sendGroupTitlesRequest(group_id);
        }
    }
    startOutfitRequest(request);
}

void FSGroupTitleRegionMgr::onTitleSelected(const LLUUID& group_id, const LLUUID& role_id)
{
    reloadTitlesIfLoading(group_id);

    // Only the active group shows its title, or the group that is being activated
    if (gAgent.getGroupID() == group_id || (mOutfitRequest && mOutfitRequest->mGroupID == group_id))
    {
        // A region that is about to switch to a title of another group still does
        if (mTitleCheck && mTitleCheck->mGroupID == group_id)
        {
            cancelTitleCheck();
        }
        requestOutfit(group_id, role_id, true);
    }
}

// ---------------------------------------------------------------------------
// Outfit switching
// ---------------------------------------------------------------------------

void FSGroupTitleRegionMgr::requestOutfit(const LLUUID& group_id, const LLUUID& role_id, bool by_hand)
{
    if (getOutfitForTitle(group_id, role_id).isNull())
    {
        // A title without an outfit changes nothing, and the outfit of the title before it is no longer wanted
        cancelOutfitRequest();
        return;
    }

    startOutfitRequest({ group_id, role_id, true, by_hand });
}

void FSGroupTitleRegionMgr::startOutfitRequest(const OutfitRequest& request)
{
    mOutfitRequest = request;
    mWearablesPending = !gAgentWearables.areWearablesLoaded();
    mRequestTimer.reset();
    mInactiveTimer.reset();
    mAttachmentsTimer.reset();
    checkOutfitRequest();
}

void FSGroupTitleRegionMgr::cancelOutfitRequest()
{
    mOutfitRequest.reset();

    if (mOutfitTimer)
    {
        delete mOutfitTimer;
        mOutfitTimer = nullptr;
    }
}

void FSGroupTitleRegionMgr::scheduleOutfitCheck()
{
    mOutfitTimer = LLEventTimer::run_after(OUTFIT_RETRY_DELAY, [this]()
    {
        mOutfitTimer = nullptr;
        checkOutfitRequest();
    });
}

void FSGroupTitleRegionMgr::checkOutfitRequest()
{
    if (mOutfitTimer)
    {
        delete mOutfitTimer;
        mOutfitTimer = nullptr;
    }

    if (!mOutfitRequest)
    {
        return;
    }
    auto& request = *mOutfitRequest;

    // The wait for pending attachments is limited, and counts from the moment everything else is ready
    const auto retry = [this]()
    {
        mAttachmentsTimer.reset();
        scheduleOutfitCheck();
    };

    // A region is about to switch the title, which replaces or cancels this request
    if (mTitleCheck)
    {
        retry();
        return;
    }

    // RLVa can have locked the active group to another one since the request
    if (!RlvActions::canChangeActiveGroup() && gRlvHandler.getAgentGroup() != request.mGroupID)
    {
        cancelOutfitRequest();
        return;
    }

    const auto* titles = getTitles(request.mGroupID);
    if (!request.mRoleKnown && titles)
    {
        for (const auto& title : *titles)
        {
            if (title.mSelected)
            {
                request.mRoleID    = title.mRoleID;
                request.mRoleKnown = true;
                break;
            }
        }
    }

    // The title has to be the active one, an activation can be refused
    if (!request.mRoleKnown || gAgent.getGroupID() != request.mGroupID)
    {
        if (mInactiveTimer.getElapsedTimeF32() < ACTIVATION_WAIT_LIMIT)
        {
            retry();
        }
        else
        {
            LL_INFOS() << "Group title is not active, keeping the current outfit" << LL_ENDL;
            cancelOutfitRequest();
        }
        return;
    }
    mInactiveTimer.reset();

    // Another title of the group can have been selected meanwhile, a loaded title list shows it
    const auto* title = findTitle(request.mGroupID, request.mRoleID);
    const auto outfit_id = getOutfitForTitle(request.mGroupID, request.mRoleID);
    if (outfit_id.isNull() || (titles && (!title || !title->mSelected)))
    {
        cancelOutfitRequest();
        return;
    }

    // The appearance of the last session has to be complete first, loading it is not a change made by the user
    if (!gAgentWearables.areWearablesLoaded())
    {
        mWearablesPending = true;
        retry();
        return;
    }
    if (mWearablesPending)
    {
        mWearablesPending = false;
        mRequestTimer.reset();
    }

    if (mRequestTimer.getElapsedTimeF32() > gAgentWearables.getCOFChangeTime() ||
        (isAgentAvatarValid() && gAgentAvatarp->isEditingAppearance()))
    {
        LL_INFOS() << "Outfit was changed or is being edited since the group title was activated, keeping it" << LL_ENDL;
        cancelOutfitRequest();
        return;
    }

    // Nothing is changed while an arrival settles
    if (mArrivalTimer.getElapsedTimeF32() < OUTFIT_SETTLE_DELAY || !isReadyForOutfitChange())
    {
        retry();
        return;
    }

    // Pending attachments would end up in the new outfit, and the LSL bridge must stay attached while it is created
    const bool attachments_pending = !LLAttachmentsMgr::instance().isAttachmentStateComplete() || FSLSLBridge::instance().getBridgeCreating();
    // The region has to know the attachments as well, which is waited for until the same limit after the arrival
    const bool give_up = mArrivalTimer.getElapsedTimeF32() >= ATTACHMENTS_WAIT_LIMIT;
    if ((attachments_pending && mAttachmentsTimer.getElapsedTimeF32() < ATTACHMENTS_WAIT_LIMIT) || !areAttachmentsSettled(give_up))
    {
        scheduleOutfitCheck();
        return;
    }

    const bool by_hand = request.mByHand;
    cancelOutfitRequest();

    if (const auto* outfit = findOutfit(outfit_id))
    {
        wearOutfit(*outfit, by_hand);
    }
    else
    {
        LL_WARNS() << "Outfit of the group title no longer exists, keeping the current one" << LL_ENDL;
    }
}

bool FSGroupTitleRegionMgr::isReadyForOutfitChange() const
{
    const auto* region = gAgent.getRegion();
    if (!region || !region->capabilitiesReceived())
    {
        return false;
    }

    // Second Life needs AIS to remove the links of the old outfit
    if (LLGridManager::getInstance()->isInSecondLife() && !AISAPI::isAvailable())
    {
        return false;
    }

    // Attachments detached right after a teleport are kept and requested again, see FIRE-12004
    static LLCachedControl<F32> kill_delay(gSavedSettings, "FSExperimentalLostAttachmentsFixKillDelay");
    if (gAgent.getTeleportState() != LLAgent::TELEPORT_NONE ||
        gPostTeleportFinishKillObjectDelayTimer.getElapsedTimeF32() < kill_delay() + ATTACHMENTS_REFRESH_DELAY)
    {
        return false;
    }

    if (!LLInventoryModelBackgroundFetch::instance().isEverythingFetched())
    {
        return false;
    }

    if (!isAgentAvatarValid() || !gAgentAvatarp->isFullyLoaded() || gAgentAvatarp->isCrossingRegion())
    {
        return false;
    }

    // Attachments detached during a region crossing are kept as well, so wait until the vehicle stops
    if (gAgentAvatarp->isSitting() && gAgentAvatarp->getRootEdit()->getVelocity().length() > MAX_VEHICLE_SPEED)
    {
        return false;
    }

    return !gAgentWearables.isCOFChangeInProgress();
}

// After a region change the new region does not know the attachments that the viewer kept until it has announced them,
// and cannot detach them. Attachments that the viewer dropped and that are not back yet are not seen here: the settle
// delay has to do for them.
bool FSGroupTitleRegionMgr::areAttachmentsSettled(bool give_up)
{
    if (!isAgentAvatarValid())
    {
        return false;
    }

    // What is still missing at the limit is noted and not waited for again
    const auto is_awaited = [this, give_up](const LLUUID& id)
    {
        if (give_up)
        {
            mUnsettledAttachments.insert(id);
        }
        return !mUnsettledAttachments.contains(id);
    };

    // Detaching goes by the local id that an object has in the region of the agent
    const auto host = gAgent.getRegionHost();
    for (const auto& [point, attachment] : gAgentAvatarp->mAttachmentPoints)
    {
        if (!attachment)
        {
            continue;
        }

        for (const auto& object : attachment->mAttachedObjects)
        {
            // Temporary attachments are not part of an outfit
            if (object.isNull() || object->isTempAttachment())
            {
                continue;
            }

            LLUUID object_id;
            gObjectList.getUUIDFromLocal(object_id, object->getLocalID(), host.getAddress(), host.getPort());
            if (object_id != object->getID() && is_awaited(object->getID()))
            {
                return false;
            }
        }
    }

    // Everything that the current outfit lists as attached has to be on the avatar
    const auto cof_id = LLAppearanceMgr::instance().getCOF();
    if (cof_id.notNull())
    {
        LLInventoryModel::cat_array_t cats;
        LLInventoryModel::item_array_t items;
        LLIsType is_object(LLAssetType::AT_OBJECT);
        gInventory.collectDescendentsIf(cof_id, cats, items, LLInventoryModel::EXCLUDE_TRASH, is_object);
        for (const auto& item : items)
        {
            if (!gAgentAvatarp->isWearingAttachment(item->getLinkedUUID()) && is_awaited(item->getLinkedUUID()))
            {
                return false;
            }
        }
    }
    return true;
}

void FSGroupTitleRegionMgr::wearOutfit(const LLViewerInventoryCategory& outfit, bool by_hand)
{
    auto& appearance_mgr = LLAppearanceMgr::instance();
    const auto outfit_id = outfit.getUUID();

    // A region leaves an outfit alone that is worn already, with whatever was added to it or taken off
    if (!by_hand && outfit_id == appearance_mgr.getBaseOutfitUUID())
    {
        return;
    }

    // RLVa offers no outfits either while it hides the inventory
    if (RlvActions::hasBehaviour(RLV_BHVR_SHOWINV))
    {
        LL_INFOS() << "Inventory is hidden by RLVa, keeping the current outfit" << LL_ENDL;
        return;
    }

    if (!appearance_mgr.getCanReplaceCOF(outfit_id))
    {
        LL_WARNS() << "Outfit '" << outfit.getName() << "' cannot be worn (locked or without wearables), skipping" << LL_ENDL;
        return;
    }

    LL_INFOS() << "Wearing outfit '" << outfit.getName() << "' of the active group title" << LL_ENDL;
    appearance_mgr.replaceCurrentOutfit(outfit_id);
}
