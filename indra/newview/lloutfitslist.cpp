/**
 * @file lloutfitslist.cpp
 * @brief List of agent's outfits for My Appearance side panel.
 *
 * $LicenseInfo:firstyear=2010&license=viewerlgpl$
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

#include "lloutfitslist.h"

// llcommon
#include "llcommonutils.h"

#include "llaccordionctrl.h"
#include "llaccordionctrltab.h"
#include "llagentwearables.h"
#include "llaisapi.h"
#include "llappearancemgr.h"
#include "llappviewer.h"
#include "llfloaterreg.h"
#include "llfloatersidepanelcontainer.h"
// <FS:JJ> Outfit folders support
#include "llfocusmgr.h"
#include "llframetimer.h"
// </FS:JJ>
#include "llinspecttexture.h"
#include "llinventorymodelbackgroundfetch.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "llmenubutton.h"
// <FS:JJ> Outfit folders support
#include "llmenugl.h"
// </FS:JJ>
#include "llnotificationsutil.h"
#include "lloutfitobserver.h"
// <FS:JJ> Outfit folders support
#include "llpaneloutfitsinventory.h"
// </FS:JJ>
#include "lltoggleablemenu.h"
// <FS:JJ> Outfit folders support
#include "lltooldraganddrop.h"
#include "lltrans.h"
// </FS:JJ>
#include "lltransutil.h"
#include "llviewercontrol.h"
// <FS:JJ> Outfit folders support
#include "llviewerfoldertype.h"
// </FS:JJ>
#include "llviewermenu.h"
#include "llvoavatar.h"
#include "llvoavatarself.h"
#include "llwearableitemslist.h"

#include "llviewercontrol.h" // <FS:ND/> for gSavedSettings
#include "llresmgr.h"
#include "lltextbox.h"
#include "lleconomy.h"

#include "rlvactions.h"
#include "rlvlocks.h"

static bool is_tab_header_clicked(LLOutfitAccordionCtrlTab* tab, S32 y);

static const LLOutfitTabNameComparator OUTFIT_TAB_NAME_COMPARATOR;
static const LLOutfitTabFavComparator OUTFIT_TAB_FAV_COMPARATOR;
// <FS:TP> [FIRE-36105] Add date-based outfit sort comparators
static const LLOutfitTabDateComparator OUTFIT_TAB_DATE_COMPARATOR;
static const LLOutfitTabFavDateComparator OUTFIT_TAB_FAV_DATE_COMPARATOR;

// <FS:TP> [FIRE-36105] Memoization cache for get_outfit_tab_creation_date(),
// live only for the duration of a single LLOutfitsList::sortOutfits() call.
// LLAccordionCtrl::sort() calls each comparator's compare() O(n log n)
// times; without this, every single comparison would re-walk every item
// in both outfits from scratch instead of once per outfit. Scoping the
// cache to one sort pass (primed/cleared in sortOutfits(), below) means it
// can never go stale - it simply doesn't exist outside of an in-progress
// sort, so there's no invalidation logic to get wrong.
static std::unordered_map<LLUUID, time_t>* sOutfitDateCache = nullptr;
// </FS:TP>

// <FS:TP> [FIRE-36105] Bits of the "FSOutfitListSortOrder" saved setting.
// This is a Firestorm-specific setting, not LL's own "OutfitListSortOrder"
// (which stays a simple 0/1 toggle so LL's own code keeps reading it as
// before) - see FSOutfitListSortOrder in settings.xml.
static constexpr S32 OUTFIT_SORT_FAVORITES_TO_TOP = 0x1;
static constexpr S32 OUTFIT_SORT_NEWEST_FIRST     = 0x2;
// </FS:TP>

// <FS:JJ> Outfit folders support
static constexpr S32 OUTFIT_FOLDER_INDENT_STEP = 8;
static constexpr S32 OUTFIT_FOLDER_INDENT_MAX  = 80;
static constexpr F32 OUTFIT_FOLDER_AUTO_OPEN_SEC = 0.8f;

// Per-sort memoization cache for ancestor paths inside LLOutfitsList::sortOutfits().
static std::unordered_map<LLUUID, uuid_vec_t>* sAncestorPathCache = nullptr;

static const uuid_vec_t& get_cached_ancestor_path(const LLUUID& cat_id, const LLUUID& root_id)
{
    static thread_local uuid_vec_t sTempPath;
    if (sAncestorPathCache)
    {
        auto it = sAncestorPathCache->find(cat_id);
        if (it != sAncestorPathCache->end())
        {
            return it->second;
        }
        uuid_vec_t& stored = (*sAncestorPathCache)[cat_id];
        LLOutfitListBase::buildAncestorPath(cat_id, root_id, stored);
        return stored;
    }
    LLOutfitListBase::buildAncestorPath(cat_id, root_id, sTempPath);
    return sTempPath;
}

// </FS:JJ>
// <FS:TP> [FIRE-36105] Entirely custom helper. approximates an outfit folders creation date from its contents, with a per-sort cache (sOutfitDateCache) to avoid re-walking items on every comparator call.
// Returns the creation date of the outfit folder backing this tab, or 0
// if the folder can't be found for some reason.
// LLViewerInventoryCategory has no reliable creation date of its own - the
// inventory protocol only ever tracks CreationDate for items, not folders
// (see LLInventoryObject::setCreationDate()'s own comment: "only stored
// for items" - LLViewerInventoryCategory doesn't even override
// getCreationDate(), so it always reads back the default-constructed 0).
// Approximate "when was this outfit made" instead using the newest
// creation date among the outfit's direct contents: saving/updating an
// outfit creates fresh link items inside its folder, and those links get
// a real, server-tracked creation date.
static time_t get_outfit_tab_creation_date(const LLAccordionCtrlTab* tab)
{
    LLOutfitAccordionCtrlTab* outfit_tab = (LLOutfitAccordionCtrlTab*)tab;
    const LLUUID folder_id = outfit_tab->getFolderID();

    // Serve from the active sort's cache, if any
    if (sOutfitDateCache)
    {
        std::unordered_map<LLUUID, time_t>::const_iterator cached = sOutfitDateCache->find(folder_id);
        if (cached != sOutfitDateCache->end())
        {
            return cached->second;
        }
    }

    LLInventoryModel::cat_array_t* cats = nullptr;
    LLInventoryModel::item_array_t* items = nullptr;
    gInventory.getDirectDescendentsOf(folder_id, cats, items);

    time_t newest = 0;
    if (items)
    {
        for (const LLViewerInventoryItem* item : *items)
        {
            if (item && item->getCreationDate() > newest)
            {
                newest = item->getCreationDate();
            }
        }
    }

    // Populate the active sort's cache, if any
    if (sOutfitDateCache)
    {
        (*sOutfitDateCache)[folder_id] = newest;
    }

    return newest;
}
// </FS:TP>

/*virtual*/
bool LLOutfitTabNameComparator::compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const
{
    return (LLStringUtil::compareDict(tab1->getTitle(), tab2->getTitle()) < 0);
}

bool LLOutfitTabFavComparator::compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const
{
    LLOutfitAccordionCtrlTab* taba = (LLOutfitAccordionCtrlTab*)tab1;
    LLOutfitAccordionCtrlTab* tabb = (LLOutfitAccordionCtrlTab*)tab2;
    if (taba->getFavorite() != tabb->getFavorite())
    {
        return taba->getFavorite();
    }

    return (LLStringUtil::compareDict(tab1->getTitle(), tab2->getTitle()) < 0);
}

// <FS:TP> [FIRE-36105] Add date-based outfit sort comparators
bool LLOutfitTabDateComparator::compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const
{
    time_t date1 = get_outfit_tab_creation_date(tab1);
    time_t date2 = get_outfit_tab_creation_date(tab2);
    if (date1 != date2)
    {
        return date1 > date2; // newest first
    }

    // Stable fallback when dates are equal (or unknown for both).
    return (LLStringUtil::compareDict(tab1->getTitle(), tab2->getTitle()) < 0);
}

bool LLOutfitTabFavDateComparator::compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const
{
    LLOutfitAccordionCtrlTab* taba = (LLOutfitAccordionCtrlTab*)tab1;
    LLOutfitAccordionCtrlTab* tabb = (LLOutfitAccordionCtrlTab*)tab2;
    if (taba->getFavorite() != tabb->getFavorite())
    {
        return taba->getFavorite();
    }

    time_t date1 = get_outfit_tab_creation_date(tab1);
    time_t date2 = get_outfit_tab_creation_date(tab2);
    if (date1 != date2)
    {
        return date1 > date2; // newest first
    }

    return (LLStringUtil::compareDict(tab1->getTitle(), tab2->getTitle()) < 0);
}
// </FS:TP>

// <FS:JJ> Outfit folders support
bool LLOutfitTreeTabComparator::compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const
{
    const LLOutfitAccordionCtrlTab* t1 = static_cast<const LLOutfitAccordionCtrlTab*>(tab1);
    const LLOutfitAccordionCtrlTab* t2 = static_cast<const LLOutfitAccordionCtrlTab*>(tab2);

    if (!t1 || !t2 || t1 == t2)
    {
        return false;
    }

    if (!mShowFolders)
    {
        if (t1->isOrgFolder() != t2->isOrgFolder())
        {
            return t2->isOrgFolder();
        }
        if (t1->isOrgFolder())
        {
            return LLStringUtil::compareDict(t1->getFolderBaseName(), t2->getFolderBaseName()) < 0;
        }
        return mOutfitComparator ? mOutfitComparator->compare(tab1, tab2) : false;
    }

    const LLUUID id1 = t1->getFolderID();
    const LLUUID id2 = t2->getFolderID();
    if (id1 == id2)
    {
        return false;
    }

    const uuid_vec_t& path1 = get_cached_ancestor_path(id1, mRootID);
    const uuid_vec_t& path2 = get_cached_ancestor_path(id2, mRootID);

    const size_t min_len = llmin(path1.size(), path2.size());
    for (size_t i = 0; i < min_len; ++i)
    {
        const LLUUID& a = path1[i];
        const LLUUID& b = path2[i];
        if (a != b)
        {
            const LLViewerInventoryCategory* cat_a = gInventory.getCategory(a);
            const LLViewerInventoryCategory* cat_b = gInventory.getCategory(b);

            // <FS:Trish> a and b are siblings: compare them by their own tabs, never by the
            // tabs being sorted. Those can be descendants (a category nested inside an outfit),
            // const bool is_folder_a = (a == id1) ? t1->isOrgFolder() : (cat_a && !LLOutfitListBase::isOutfitFolder(cat_a));
            // const bool is_folder_b = (b == id2) ? t2->isOrgFolder() : (cat_b && !LLOutfitListBase::isOutfitFolder(cat_b));
            const LLOutfitAccordionCtrlTab* tab_a = (a == id1) ? t1 : (mTabLookup ? mTabLookup(a) : nullptr);
            const LLOutfitAccordionCtrlTab* tab_b = (b == id2) ? t2 : (mTabLookup ? mTabLookup(b) : nullptr);

            const bool is_folder_a = tab_a ? tab_a->isOrgFolder() : (cat_a && !LLOutfitListBase::isOutfitFolder(cat_a));
            const bool is_folder_b = tab_b ? tab_b->isOrgFolder() : (cat_b && !LLOutfitListBase::isOutfitFolder(cat_b));
            // </FS:Trish>

            if (is_folder_a != is_folder_b)
            {
                return is_folder_a;
            }

            if (is_folder_a && is_folder_b)
            {
                if (mFavoritesToTop && cat_a && cat_b && (cat_a->getIsFavorite() != cat_b->getIsFavorite()))
                {
                    return cat_a->getIsFavorite();
                }
                if (cat_a && cat_b)
                {
                    const S32 cmp = LLStringUtil::compareDict(cat_a->getName(), cat_b->getName());
                    if (cmp != 0)
                    {
                        return cmp < 0;
                    }
                }
                return a < b;
            }

            // <FS:Trish> Compare the siblings
            // return mOutfitComparator ? mOutfitComparator->compare(tab1, tab2) : (a < b);
            if ((tab_a != nullptr) != (tab_b != nullptr))
            {
                return tab_a != nullptr;
            }
            if (tab_a && tab_b && mOutfitComparator)
            {
                if (mOutfitComparator->compare(tab_a, tab_b))
                {
                    return true;
                }
                if (mOutfitComparator->compare(tab_b, tab_a))
                {
                    return false;
                }
            }
            // Outfits that compare equal (same name) still need a fixed order,
            // otherwise their descendants would not stay grouped with them.
            return a < b;
            // </FS:Trish>
        }
    }

    // Strict ancestor always sorts before its descendants.
    return path1.size() < path2.size();
}

// </FS:JJ>
struct outfit_accordion_tab_params : public LLInitParam::Block<outfit_accordion_tab_params, LLOutfitAccordionCtrlTab::Params>
{
    Mandatory<LLWearableItemsList::Params> wearable_list;

    outfit_accordion_tab_params()
    :   wearable_list("wearable_items_list")
    {}
};

const outfit_accordion_tab_params& get_accordion_tab_params()
{
    static outfit_accordion_tab_params tab_params;
    static bool initialized = false;
    if (!initialized)
    {
        initialized = true;

        LLOutfitAccordionCtrlTab::sFavoriteIcon = LLUI::getUIImage("Inv_Favorite_Star_Full");
        // <FS:JJ> Outfit folders support
        LLOutfitAccordionCtrlTab::sFolderOpenIcon = LLUI::getUIImage("Inv_FolderOpen");
        LLOutfitAccordionCtrlTab::sFolderClosedIcon = LLUI::getUIImage("Inv_FolderClosed");
        // </FS:JJ>
        LLOutfitAccordionCtrlTab::sFgColor = LLUIColorTable::instance().getColor("MenuItemEnabledColor", LLColor4U(255, 255, 255));

        LLXMLNodePtr xmlNode;
        if (LLUICtrlFactory::getLayeredXMLNode("outfit_accordion_tab.xml", xmlNode))
        {
            LLXUIParser parser;
            parser.readXUI(xmlNode, tab_params, "outfit_accordion_tab.xml");
        }
        else
        {
            LL_WARNS() << "Failed to read xml of Outfit's Accordion Tab from outfit_accordion_tab.xml" << LL_ENDL;
        }
    }

    return tab_params;
}


static LLPanelInjector<LLOutfitsList> t_outfits_list("outfits_list");

LLOutfitsList::LLOutfitsList()
    :   LLOutfitListBase()
    ,   mAccordion(NULL)
    ,   mListCommands(NULL)
    ,   mItemSelected(false)
    ,   mSortMenu(nullptr)
{
    LLControlVariable* ctrl = gSavedSettings.getControl("InventoryFavoritesColorText");
    if (ctrl)
    {
        mSavedSettingInvFavColor = ctrl->getSignal()->connect(boost::bind(&LLOutfitsList::handleInvFavColorChange, this));
    }
    // <FS:JJ> Outfit folders support
    LLControlVariable* show_folders_ctrl = gSavedSettings.getControl("FSOutfitsShowFolders");
    if (show_folders_ctrl)
    {
        mSavedSettingShowFolders = show_folders_ctrl->getSignal()->connect(boost::bind(&LLOutfitsList::handleShowFoldersChanged, this));
    }
    mFolderMenu = new LLOutfitFolderContextMenu(this, false);
    // </FS:JJ>
}

LLOutfitsList::~LLOutfitsList()
{
    // <FS:JJ> Outfit folders support
    delete mFolderMenu;
    // </FS:JJ>
    delete mSortMenu;
    mSavedSettingInvFavColor.disconnect();
    // <FS:JJ> Outfit folders support
    mSavedSettingShowFolders.disconnect();
    // </FS:JJ>
    mGearMenuConnection.disconnect();
}

bool LLOutfitsList::postBuild()
{
    mAccordion = getChild<LLAccordionCtrl>("outfits_accordion");
    // <FS:JJ> Outfit folders support
    // mAccordion->setComparator(&OUTFIT_TAB_NAME_COMPARATOR);
    mAccordion->setComparator(&mTreeComparator);
    // </FS:JJ>

    initComparator();

    return LLOutfitListBase::postBuild();
}

void LLOutfitsList::initComparator()
{
    S32 mode = gSavedSettings.getS32("FSOutfitListSortOrder");
    // <FS:TP> [FIRE-36105] FSOutfitListSortOrder is a bitmask so
    // favorites-to-top and newest-first can be combined independently
    // if (mode == 0)
    // {
    //     mAccordion->setComparator(&OUTFIT_TAB_NAME_COMPARATOR);
    // }
    // else
    // {
    //     mAccordion->setComparator(&OUTFIT_TAB_FAV_COMPARATOR);
    // }
    bool favorites_to_top = (mode & OUTFIT_SORT_FAVORITES_TO_TOP) != 0;
    bool newest_first = (mode & OUTFIT_SORT_NEWEST_FIRST) != 0;

    // <FS:JJ> Outfit folders support
    const LLAccordionCtrl::LLTabComparator* outfit_comp = &OUTFIT_TAB_NAME_COMPARATOR;
    if (newest_first && favorites_to_top)
    {
        outfit_comp = &OUTFIT_TAB_FAV_DATE_COMPARATOR;
    }
    else if (newest_first)
    {
        outfit_comp = &OUTFIT_TAB_DATE_COMPARATOR;
    }
    else if (favorites_to_top)
    {
        outfit_comp = &OUTFIT_TAB_FAV_COMPARATOR;
    }

    // <FS:Trish> Order siblings by their own tabs
    mTreeComparator.configure(outfit_comp, getShowFolders(), favorites_to_top,
        [this](const LLUUID& cat_id) -> const LLOutfitAccordionCtrlTab*
        {
            auto folder_it = mFoldersMap.find(cat_id);
            if (folder_it != mFoldersMap.end())
            {
                return folder_it->second;
            }
            auto outfit_it = mOutfitsMap.find(cat_id);
            if (outfit_it != mOutfitsMap.end())
            {
                return outfit_it->second;
            }
            return nullptr;
        });
    // </FS:Trish>
    mAccordion->setComparator(&mTreeComparator);
    // </FS:JJ>
    // </FS:TP>
    sortOutfits();
}

// <FS:JJ> Outfit folders support
bool LLOutfitsList::handleKeyHere(KEY key, MASK mask)
{
    if (getShowFolders() && mSelectedFolderUUID.notNull() && mask == MASK_NONE)
    {
        if (key == KEY_F2)
        {
            promptRenameFolder(mSelectedFolderUUID);
            return true;
        }
        if (key == KEY_DELETE)
        {
            promptDeleteFolder(mSelectedFolderUUID);
            return true;
        }
    }
    return LLOutfitListBase::handleKeyHere(key, mask);
}

bool LLOutfitsList::handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                      EDragAndDropType cargo_type,
                                      void* cargo_data,
                                      EAcceptance* accept,
                                      std::string& tooltip_msg)
{
    bool handled = LLOutfitListBase::handleDragAndDrop(x, y, mask, drop, cargo_type, cargo_data, accept, tooltip_msg);
    if (*accept != ACCEPT_NO)
    {
        return handled;
    }

    if (cargo_type == DAD_CATEGORY && cargo_data && mAccordion && getShowFolders())
    {
        // Only offer moving to root My Outfits when hovering empty space inside the accordion.
        S32 ax = 0, ay = 0;
        localPointToOtherView(x, y, &ax, &ay, mAccordion);
        if (mAccordion->getLocalRect().pointInRect(ax, ay))
        {
            bool over_any_tab = false;
            for (const auto& [folder_id, tab] : mFoldersMap)
            {
                if (tab && tab->getVisible())
                {
                    S32 tx = 0, ty = 0;
                    mAccordion->localPointToOtherView(ax, ay, &tx, &ty, tab);
                    if (tab->getLocalRect().pointInRect(tx, ty))
                    {
                        over_any_tab = true;
                        break;
                    }
                }
            }
            if (!over_any_tab)
            {
                for (const auto& [outfit_id, tab] : mOutfitsMap)
                {
                    if (tab && tab->getVisible())
                    {
                        S32 tx = 0, ty = 0;
                        mAccordion->localPointToOtherView(ax, ay, &tx, &ty, tab);
                        if (tab->getLocalRect().pointInRect(tx, ty))
                        {
                            over_any_tab = true;
                            break;
                        }
                    }
                }
            }
            if (!over_any_tab)
            {
                LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
                const LLUUID root_id = getMyOutfitsUUID();
                if (cat && canMoveCategoryToFolder(cat->getUUID(), root_id, tooltip_msg))
                {
                    *accept = ACCEPT_YES_SINGLE;
                    if (drop)
                    {
                        moveCategoryToFolder(cat->getUUID(), root_id);
                    }
                    return true;
                }
            }
        }
    }

    return handled;
}

bool LLOutfitsList::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    if (LLOutfitListBase::handleRightMouseDown(x, y, mask))
    {
        return true;
    }

    const LLUUID root_id = getMyOutfitsUUID();
    if (getShowFolders() && mFolderMenu && root_id.notNull() && mAccordion)
    {
        S32 ax = 0, ay = 0;
        localPointToOtherView(x, y, &ax, &ay, mAccordion);
        if (mAccordion->getLocalRect().pointInRect(ax, ay))
        {
            uuid_vec_t ids = { root_id };
            mFolderMenu->show(this, ids, x, y);
            return true;
        }
    }

    return false;
}

LLUUID LLOutfitsList::getCurrentFolderUUID() const
{
    if (!getShowFolders())
    {
        return getMyOutfitsUUID();
    }
    if (mSelectedFolderUUID.notNull())
    {
        const LLViewerInventoryCategory* folder_cat = gInventory.getCategory(mSelectedFolderUUID);
        if (folder_cat && isOutfitSubfolder(folder_cat))
        {
            return mSelectedFolderUUID;
        }
    }
    return LLOutfitListBase::getCurrentFolderUUID();
}
// </FS:JJ>

//virtual
void LLOutfitsList::onOpen(const LLSD& info)
{
    if (!mIsInitialized)
    {
        // Start observing changes in Current Outfit category.
        LLOutfitObserver::instance().addCOFChangedCallback(boost::bind(&LLOutfitsList::onCOFChanged, this));
    }

    LLOutfitListBase::onOpen(info);

    LLAccordionCtrlTab* selected_tab = mAccordion->getSelectedTab();
    if (!selected_tab) return;

    // Pass focus to the selected outfit tab.
    selected_tab->showAndFocusHeader();
}


void LLOutfitsList::updateAddedCategory(LLUUID cat_id)
{
    LL_PROFILE_ZONE_SCOPED;
    LLViewerInventoryCategory *cat = gInventory.getCategory(cat_id);
    if (!cat) return;

    if (!isOutfitFolder(cat))
    {
        // <FS:JJ> Outfit folders support
        // // Assume a subfolder that contains or will contain outfits, track it
        // const LLUUID outfits = gInventory.findCategoryUUIDForType(LLFolderType::FT_MY_OUTFITS);
        // mCategoriesObserver->addCategory(cat_id, [this, outfits]()
        // {
        //     observerCallback(outfits);
        // });
        const LLUUID outfits = getMyOutfitsUUID();
        if (mFoldersMap.find(cat_id) != mFoldersMap.end())
        {
            return;
        }

        outfit_accordion_tab_params tab_params(get_accordion_tab_params());
        tab_params.cat_id = cat_id;
        LLOutfitAccordionCtrlTab* folder_tab = LLUICtrlFactory::create<LLOutfitAccordionCtrlTab>(tab_params);
        if (!folder_tab)
        {
            return;
        }

        folder_tab->setOwnerList(this);
        folder_tab->setIsOrgFolder(true);
        folder_tab->setFolderBaseName(cat->getName());
        folder_tab->setName(cat->getName());
        folder_tab->setTitle(cat->getName());
        folder_tab->setFavorite(cat->getIsFavorite());
        folder_tab->setDisplayChildren(mCollapsedFolders.find(cat_id) == mCollapsedFolders.end());
        folder_tab->reshape(folder_tab->getRect().getWidth(), folder_tab->getHeaderHeight(), false);
        folder_tab->mExpandedHeight = folder_tab->getHeaderHeight();

        mAccordion->addCollapsibleCtrl(folder_tab);

        if (!mCategoriesObserver->addCategory(cat_id, [this, outfits]()
        {
            observerCallback(outfits);
        }))
        {
            mAccordion->removeCollapsibleCtrl(folder_tab);
            folder_tab->die();
            return;
        }

        mFoldersMap.insert(outfits_map_value_t(cat_id, folder_tab));

        folder_tab->setRightMouseDownCallback(boost::bind(&LLOutfitListBase::outfitRightClickCallBack, this,
            _1, _2, _3, cat_id));
        folder_tab->setFocusReceivedCallback([this, cat_id](LLFocusableElement*)
        {
            selectOrgFolder(cat_id);
        });
        folder_tab->setDropDownStateChangedCallback([this, cat_id](LLUICtrl*, const LLSD& val)
        {
            onOrgFolderToggled(cat_id, val.asBoolean());
        });

        folder_tab->setVisible(getShowFolders());
        if (!gInventory.isCategoryComplete(cat_id))
        {
            cat->fetch();
        }
        return;
    }

    if (mOutfitsMap.find(cat_id) != mOutfitsMap.end())
    {
        return;
        // </FS:JJ>
    }

    std::string name = cat->getName();

    outfit_accordion_tab_params tab_params(get_accordion_tab_params());
    tab_params.cat_id = cat_id;
    LLOutfitAccordionCtrlTab *tab = LLUICtrlFactory::create<LLOutfitAccordionCtrlTab>(tab_params);
    if (!tab) return;
    // <FS:JJ> Outfit folders support
    tab->setOwnerList(this);
    // </FS:JJ>
    LLWearableItemsList* wearable_list = LLUICtrlFactory::create<LLWearableItemsList>(tab_params.wearable_list);
    wearable_list->setDoubleClickCallback(boost::bind(&LLOutfitsList::onDoubleClick, this, wearable_list)); // <FS:Ansariel> FIRE-22484: Double-click wear in outfits list
    // <FS:JJ> Outfit folders support
    // wearable_list->setShape(tab->getLocalRect());
    // Use compact initial height instead of LLAccordionCtrlTab's default 200px ctor height
    // so expanding an empty outfit does not leave a large blank gap.
    LLRect list_rect = tab->getLocalRect();
    list_rect.mBottom = list_rect.mTop - 20;
    wearable_list->setShape(list_rect);
    // </FS:JJ>
    tab->addChild(wearable_list);

    tab->setName(name);
    tab->setTitle(name);
    tab->setFavorite(cat->getIsFavorite());

    // *TODO: LLUICtrlFactory::defaultBuilder does not use "display_children" from xml. Should be investigated.
    tab->setDisplayChildren(false);
    mAccordion->addCollapsibleCtrl(tab);

    // Start observing the new outfit category.
    LLWearableItemsList* list = tab->getChild<LLWearableItemsList>("wearable_items_list");
    // <FS:TP> [FIRE-36105] Also resort when this outfit's contents change, not
    // just refresh its item list. A brand new outfit has no items (and so no
    // known creation date, see get_outfit_tab_creation_date()) at the moment
    // its tab is added here; this is what actually gives it a date once its
    // items arrive, so it needs to trigger a fresh sort itself rather than
    // waiting for some unrelated outfit-list change to do it.
    // if (!mCategoriesObserver->addCategory(cat_id, boost::bind(&LLWearableItemsList::updateList, list, cat_id)))
    if (!mCategoriesObserver->addCategory(cat_id, [this, list, cat_id]()
    {
        list->updateList(cat_id);
        onOutfitItemsChanged(cat_id);
    }))
    // </FS:TP>
    {
        // Remove accordion tab if category could not be added to observer.
        mAccordion->removeCollapsibleCtrl(tab);

        // kill removed tab
        tab->die();
        return;
    }

    // Map the new tab with outfit category UUID.
    mOutfitsMap.insert(LLOutfitsList::outfits_map_value_t(cat_id, tab));

    tab->setRightMouseDownCallback(boost::bind(&LLOutfitListBase::outfitRightClickCallBack, this,
        _1, _2, _3, cat_id));

    // Setting tab focus callback to monitor currently selected outfit.
    tab->setFocusReceivedCallback(boost::bind(&LLOutfitListBase::ChangeOutfitSelection, this, list, cat_id));

    // Setting callback to reset items selection inside outfit on accordion collapsing and expanding (EXT-7875)
    tab->setDropDownStateChangedCallback(boost::bind(&LLOutfitsList::resetItemSelection, this, list, cat_id));

    // Depending on settings, force showing list items that don't match current filter(EXT-7158)
    static LLCachedControl<bool> list_filter(gSavedSettings, "OutfitListFilterFullList");
    list->setForceShowingUnmatchedItems(list_filter(), false);

    // Setting list commit callback to monitor currently selected wearable item.
    list->setCommitCallback(boost::bind(&LLOutfitsList::onListSelectionChange, this, _1));

    // Setting list refresh callback to apply filter on list change.
    list->setRefreshCompleteCallback([this, tab](LLUICtrl* ctrl, const LLSD& sd)
    {
        onRefreshComplete(ctrl, tab);
    });

    list->setRightMouseDownCallback(boost::bind(&LLOutfitsList::onWearableItemsListRightClick, this, _1, _2, _3));

    if (AISAPI::isAvailable() && LLInventoryModelBackgroundFetch::instance().folderFetchActive())
    {
        // For reliability just fetch it whole, linked items included
        // Todo: list is not warrantied to exist once callback arrives
        // Fix it!
        LLInventoryModelBackgroundFetch::instance().fetchFolderAndLinks(cat_id, [cat_id, list]
        {
            if (list)
            {
                list->updateList(cat_id);
                list->setForceRefresh(true);
            }
        });
    }
    else
    {
        // Fetch the new outfit contents.
        cat->fetch();
        // Refresh the list of outfit items after fetch().
        // Further list updates will be triggered by the category observer.
        list->updateList(cat_id);
        list->setForceRefresh(true);
    }

    // If filter is currently applied we store the initial tab state.
    if (!getFilterSubString().empty())
    {
        tab->notifyChildren(LLSD().with("action", "store_state"));

        // Setting mForceRefresh flag will make the list refresh its contents
        // even if it is not currently visible. This is required to apply the
        // filter to the newly added list.
        list->setForceRefresh(true);

        list->setFilterSubString(getFilterSubString(), false);
    }
}

void LLOutfitsList::updateRemovedCategory(LLUUID cat_id)
{
    outfits_map_t::iterator outfits_iter = mOutfitsMap.find(cat_id);
    if (outfits_iter != mOutfitsMap.end())
    {
        const LLUUID& outfit_id = outfits_iter->first;
        LLOutfitAccordionCtrlTab* tab = outfits_iter->second;

        // An outfit is removed from the list. Do the following:
        // 1. Remove outfit category from observer to stop monitoring its changes.
        mCategoriesObserver->removeCategory(outfit_id);

        // 2. Remove the outfit from selection.
        deselectOutfit(outfit_id);

        // 3. Remove category UUID to accordion tab mapping.
        mOutfitsMap.erase(outfits_iter);

        // 4. Remove outfit tab from accordion.
        mAccordion->removeCollapsibleCtrl(tab);

        // kill removed tab
        if (tab != NULL)
        {
            tab->die();
        }
        // <FS:JJ> Outfit folders support
        return;
    }

    outfits_map_t::iterator folder_iter = mFoldersMap.find(cat_id);
    if (folder_iter != mFoldersMap.end())
    {
        const LLUUID& folder_id = folder_iter->first;
        LLOutfitAccordionCtrlTab* tab = folder_iter->second;

        mCategoriesObserver->removeCategory(folder_id);
        mCollapsedFolders.erase(folder_id);
        if (mSelectedFolderUUID == folder_id)
        {
            mSelectedFolderUUID.setNull();
        }
        mFoldersMap.erase(folder_iter);
        mAccordion->removeCollapsibleCtrl(tab);
        if (tab != NULL)
        {
            tab->die();
        }
        // </FS:JJ>
    }
}

// <FS:Ansariel> Arrange accordions after all have been added
//virtual
void LLOutfitsList::arrange()
{
    if (mAccordion)
    {
        mAccordion->arrange();
    }
}
// </FS:Ansariel>

// <FS:Ansariel> FIRE-22484: Double-click wear in outfits list
void LLOutfitsList::onDoubleClick(LLWearableItemsList* list)
{
    if (!list)
    {
        return;
    }

    LLUUID selected_item_id = list->getSelectedUUID();
    if (selected_item_id.notNull())
    {
        uuid_vec_t ids;
        ids.push_back(selected_item_id);
        LLViewerInventoryItem* item = gInventory.getItem(selected_item_id);

        if (get_is_item_worn(selected_item_id))
        {
            if ((item->getType() == LLAssetType::AT_CLOTHING && (!RlvActions::isRlvEnabled() || gRlvWearableLocks.canRemove(item))) ||
                ((item->getType() == LLAssetType::AT_OBJECT) && (!RlvActions::isRlvEnabled() || gRlvAttachmentLocks.canDetach(item))))
            {
                LLAppearanceMgr::instance().removeItemsFromAvatar(ids);
            }
        }
        else
        {
            if (item->getType() == LLAssetType::AT_BODYPART && (!RlvActions::isRlvEnabled() || (gRlvWearableLocks.canWear(item) & RLV_WEAR_REPLACE) == RLV_WEAR_REPLACE))
            {
                wear_multiple(ids, true);
            }
            else if (item->getType() == LLAssetType::AT_CLOTHING && LLAppearanceMgr::instance().canAddWearables(ids) && (!RlvActions::isRlvEnabled() || (gRlvWearableLocks.canWear(item) & RLV_WEAR_ADD) == RLV_WEAR_ADD))
            {
                wear_multiple(ids, false);
            }
            else if (item->getType() == LLAssetType::AT_OBJECT && LLAppearanceMgr::instance().canAddWearables(ids) && (!RlvActions::isRlvEnabled() || (gRlvAttachmentLocks.canAttach(item) & RLV_WEAR_ADD) == RLV_WEAR_ADD))
            {
                wear_multiple(ids, false);
            }
        }
    }
}
// </FS:Ansariel>

//virtual
void LLOutfitsList::onHighlightBaseOutfit(LLUUID base_id, LLUUID prev_id)
{
    if (mOutfitsMap[prev_id])
    {
        mOutfitsMap[prev_id]->setOutfitSelected(false);
    }
    if (mOutfitsMap[base_id])
    {
        mOutfitsMap[base_id]->setOutfitSelected(true);
    }
    // <FS:JJ> Outfit folders support
    updateActiveOutfitFolderHighlight();
    // </FS:JJ>
}

void LLOutfitsList::onListSelectionChange(LLUICtrl* ctrl)
{
    LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(ctrl);
    if (!list) return;

    LLViewerInventoryItem *item = gInventory.getItem(list->getSelectedUUID());
    if (!item) return;

    ChangeOutfitSelection(list, item->getParentUUID());
}

void LLOutfitListBase::performAction(std::string action)
{
    if (mSelectedOutfitUUID.isNull()) return;

    LLViewerInventoryCategory* cat = gInventory.getCategory(mSelectedOutfitUUID);
    if (!cat) return;

    if ("replaceoutfit" == action)
    {
        LLAppearanceMgr::instance().wearInventoryCategory( cat, false, false );
    }
    if ("replaceitems" == action)
    {
        LLAppearanceMgr::instance().wearInventoryCategory( cat, false, true );
    }
    else if ("addtooutfit" == action)
    {
        LLAppearanceMgr::instance().wearInventoryCategory( cat, false, true );
    }
    else if ("rename_outfit" == action)
    {
        LLAppearanceMgr::instance().renameOutfit(mSelectedOutfitUUID);
    }
}

void LLOutfitsList::onSetSelectedOutfitByUUID(const LLUUID& outfit_uuid)
{
    // <FS:JJ> Outfit folders support
    // for (outfits_map_t::iterator iter = mOutfitsMap.begin();
    //         iter != mOutfitsMap.end();
    //         ++iter)
    // {
    //     if (outfit_uuid == iter->first)
    //     {
    //         LLOutfitAccordionCtrlTab* tab = iter->second;
    //         if (!tab) continue;
    //
    //         LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
    //         if (!list) continue;
    //
    //         tab->setFocus(true);
    //         ChangeOutfitSelection(list, outfit_uuid);
    //
    //         tab->changeOpenClose(false);
    //     }
    // }
    auto iter = mOutfitsMap.find(outfit_uuid);
    if (iter == mOutfitsMap.end())
    {
        return;
    }

    LLOutfitAccordionCtrlTab* tab = iter->second;
    if (!tab)
    {
        return;
    }

    LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
    if (!list)
    {
        return;
    }

    expandAncestorFolders(outfit_uuid);
    updateFolderVisibility();

    tab->setFocus(true);
    ChangeOutfitSelection(list, outfit_uuid);

    tab->changeOpenClose(false);
    // </FS:JJ>
}

void LLOutfitListBase::onAction(const LLSD& userdata)
{
    performAction(userdata.asString());
}

// virtual
bool LLOutfitListBase::isActionEnabled(const LLSD& userdata)
{
    if (mSelectedOutfitUUID.isNull()) return false;

    const std::string command_name = userdata.asString();
    if (command_name == "delete")
    {
        return !hasItemSelected() && LLAppearanceMgr::instance().getCanRemoveOutfit(mSelectedOutfitUUID);
    }
    if (command_name == "rename")
    {
        return get_is_category_renameable(&gInventory, mSelectedOutfitUUID);
    }
    if (command_name == "save_outfit")
    {
        bool outfit_locked = LLAppearanceMgr::getInstance()->isOutfitLocked();
        bool outfit_dirty = LLAppearanceMgr::getInstance()->isOutfitDirty();
        // allow save only if outfit isn't locked and is dirty
        return !outfit_locked && outfit_dirty;
    }
    if (command_name == "wear")
    {
        if (gAgentWearables.isCOFChangeInProgress())
        {
            return false;
        }

        if (hasItemSelected())
        {
            return canWearSelected();
        }

        // outfit selected
        return LLAppearanceMgr::instance().getCanReplaceCOF(mSelectedOutfitUUID);
    }
    if (command_name == "take_off")
    {
        // Enable "Take Off" if any of selected items can be taken off
        // or the selected outfit contains items that can be taken off.
        return ( hasItemSelected() && canTakeOffSelected() )
                || ( !hasItemSelected() && LLAppearanceMgr::getCanRemoveFromCOF(mSelectedOutfitUUID) );
    }

    if (command_name == "wear_add")
    {
        // *TODO: do we ever get here?
        return LLAppearanceMgr::getCanAddToCOF(mSelectedOutfitUUID);
    }

    return false;
}

void LLOutfitsList::getSelectedItemsUUIDs(uuid_vec_t& selected_uuids) const
{
    // Collect selected items from all selected lists.
    for (wearables_lists_map_t::const_iterator iter = mSelectedListsMap.begin();
            iter != mSelectedListsMap.end();
            ++iter)
    {
        uuid_vec_t uuids;
        (*iter).second->getSelectedUUIDs(uuids);

        auto prev_size = selected_uuids.size();
        selected_uuids.resize(prev_size + uuids.size());
        std::copy(uuids.begin(), uuids.end(), selected_uuids.begin() + prev_size);
    }
}

void LLOutfitsList::onCollapseAllFolders()
{
    // <FS:JJ> Outfit folders support
    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        mCollapsedFolders.insert(folder_id);
        if (tab && tab->isExpanded())
        {
            tab->setFolderDisplayExpanded(false);
        }
    }
    // </FS:JJ>
    for (outfits_map_t::iterator iter = mOutfitsMap.begin();
            iter != mOutfitsMap.end();
            ++iter)
    {
        LLOutfitAccordionCtrlTab* tab = iter->second;
        if(tab && tab->isExpanded())
        {
            tab->changeOpenClose(true);
        }
    }
    // <FS:JJ> Outfit folders support
    updateFolderVisibility();
    // </FS:JJ>
}

void LLOutfitsList::onExpandAllFolders()
{
    // <FS:JJ> Outfit folders support
    mCollapsedFolders.clear();
    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        if (tab && !tab->isExpanded())
        {
            tab->setFolderDisplayExpanded(true);
        }
    }
    // </FS:JJ>
    for (outfits_map_t::iterator iter = mOutfitsMap.begin();
            iter != mOutfitsMap.end();
            ++iter)
    {
        LLOutfitAccordionCtrlTab* tab = iter->second;
        if(tab && !tab->isExpanded())
        {
            tab->changeOpenClose(false);
        }
    }
    // <FS:JJ> Outfit folders support
    updateFolderVisibility();
    // </FS:JJ>
}

bool LLOutfitsList::hasItemSelected()
{
    return mItemSelected;
}

//////////////////////////////////////////////////////////////////////////
// Private methods
//////////////////////////////////////////////////////////////////////////

void LLOutfitsList::updateChangedCategoryName(LLViewerInventoryCategory *cat, std::string name)
{
    // <FS:JJ> Outfit folders support
    if (!cat)
    {
        return;
    }

    // Reclassify legacy FT_NONE categories if fetching their contents flipped isOutfitFolder().
    if (reclassifyCategory(cat->getUUID()))
    {
        return;
    }
    // </FS:JJ>

    outfits_map_t::iterator outfits_iter = mOutfitsMap.find(cat->getUUID());
    if (outfits_iter != mOutfitsMap.end())
    {
        // Update tab name with the new category name.
        LLOutfitAccordionCtrlTab* tab = outfits_iter->second;
        if (tab)
        {
            tab->setName(name);
            tab->setTitle(name);
            tab->setFavorite(cat->getIsFavorite());
        }
        // <FS:JJ> Outfit folders support
        return;
    }

    outfits_map_t::iterator folder_iter = mFoldersMap.find(cat->getUUID());
    if (folder_iter != mFoldersMap.end())
    {
        LLOutfitAccordionCtrlTab* tab = folder_iter->second;
        if (tab)
        {
            tab->setFolderBaseName(name);
            tab->setName(name);
            tab->setFavorite(cat->getIsFavorite());
        }
        // </FS:JJ>
    }
}

void LLOutfitsList::resetItemSelection(LLWearableItemsList* list, const LLUUID& category_id)
{
    list->resetSelection();
    mItemSelected = false;
    signalSelectionOutfitUUID(category_id);

    // If filtering was applied while tab was collapsed, item visibility is updated but the parent tab height might not be updated.
    // Force rearrange to recompute the height, when tab is expanded.
    static LLCachedControl<bool> show_all_items(gSavedSettings, "OutfitListFilterFullList", 1);
    // <FS:JJ> Outfit folders support
    // if (!show_all_items)
    if (!show_all_items || list->size() == 0)
    // </FS:JJ>
    {
        outfits_map_t::const_iterator tab_iter = mOutfitsMap.find(category_id);
        if (tab_iter != mOutfitsMap.end())
        {
            LLOutfitAccordionCtrlTab* tab = tab_iter->second;
            if (tab && tab->getDisplayChildren())
            {
                list->notify(LLSD().with("rearrange", true));
            }
        }
    }
}

void LLOutfitsList::onChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id)
{
    MASK mask = gKeyboard->currentMask(true);

    // Reset selection in all previously selected tabs except for the current
    // if new selection is started.
    if (list && !(mask & MASK_CONTROL))
    {
        for (wearables_lists_map_t::iterator iter = mSelectedListsMap.begin();
                iter != mSelectedListsMap.end();
                ++iter)
        {
            LLWearableItemsList* selected_list = (*iter).second;
            if (selected_list != list)
            {
                selected_list->resetSelection();
            }
        }

        // Clear current selection.
        mSelectedListsMap.clear();
    }

    mItemSelected = list && (list->getSelectedItem() != NULL);

    // <FS:JJ> Outfit folders support
    clearOrgFolderSelection();
    // </FS:JJ>
    mSelectedListsMap.insert(wearables_lists_map_value_t(category_id, list));
}

void LLOutfitsList::deselectOutfit(const LLUUID& category_id)
{
    // Remove selected lists map entry.
    mSelectedListsMap.erase(category_id);

    LLOutfitListBase::deselectOutfit(category_id);
}

void LLOutfitsList::restoreOutfitSelection(LLOutfitAccordionCtrlTab* tab, const LLUUID& category_id)
{
    // Try restoring outfit selection after filtering.
    if (mAccordion->getSelectedTab() == tab)
    {
        signalSelectionOutfitUUID(category_id);
    }
}

void LLOutfitsList::onRefreshComplete(LLUICtrl* ctrl, LLOutfitAccordionCtrlTab* tab)
{
    if (!ctrl || getFilterSubString().empty())
        return;

    LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
    if (list != ctrl)
    {
        llassert(false);
        LL_WARNS() << "LLOutfitsList::onRefreshComplete: ctrl does not match tab's list!" << LL_ENDL;
        return;
    }
    if (tab->getFilterGeneration() != getFilterGeneration())
    {
        applyFilterToTab(tab->getFolderID(), tab, getFilterSubString());
        // <FS:JJ> Outfit folders support
        if (getShowFolders())
        {
            updateFolderVisibility();
        }
        // </FS:JJ>
    }
}

// virtual
void LLOutfitsList::onFilterSubStringChanged(const std::string& new_string, const std::string& old_string)
{
    mAccordion->setFilterSubString(new_string);

    outfits_map_t::iterator iter = mOutfitsMap.begin(), iter_end = mOutfitsMap.end();
    while (iter != iter_end)
    {
        const LLUUID& category_id = iter->first;
        LLOutfitAccordionCtrlTab* tab = iter++->second;
        if (!tab) continue;

        LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
        if (list)
        {
            list->setFilterSubString(new_string, tab->getDisplayChildren());
        }

        if (old_string.empty())
        {
            // Store accordion tab state when filter is not empty
            tab->notifyChildren(LLSD().with("action", "store_state"));
        }

        if (!new_string.empty())
        {
            applyFilterToTab(category_id, tab, new_string);
        }
        else
        {
            tab->setVisible(true);

            // Restore tab title when filter is empty
            tab->setTitle(tab->getTitle());

            // Restore accordion state after all those accodrion tab manipulations
            tab->notifyChildren(LLSD().with("action", "restore_state"));

            // Try restoring the tab selection.
            restoreOutfitSelection(tab, category_id);
        }
    }

    // <FS:JJ> Outfit folders support
    // mAccordion->arrange();
    if (new_string.empty())
    {
        for (const auto& [folder_id, folder_tab] : mFoldersMap)
        {
            if (folder_tab)
            {
                const bool expanded = (mCollapsedFolders.find(folder_id) == mCollapsedFolders.end());
                folder_tab->setFolderDisplayExpanded(expanded);
            }
        }
    }

    updateFolderCountsAndLabels();
    updateFolderVisibility();
    // </FS:JJ>
}

void LLOutfitsList::applyFilterToTab(
    const LLUUID&       category_id,
    LLOutfitAccordionCtrlTab* tab,
    const std::string&  filter_substring)
{
    LL_PROFILE_ZONE_SCOPED;
    if (!tab) return;
    LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
    if (!list) return;

    std::string title = tab->getTitle();
    LLStringUtil::toUpper(title);

    std::string cur_filter = filter_substring;
    LLStringUtil::toUpper(cur_filter);

    tab->setTitle(tab->getTitle(), cur_filter);
    tab->setFilterGeneration(getFilterGeneration());

    if (std::string::npos == title.find(cur_filter))
    {
        // Hide tab if its title doesn't pass filter
        // and it has no matched items
        tab->setVisible(list->hasMatchedItems());

        // Remove title highlighting because it might
        // have been previously highlighted by less restrictive filter
        tab->setTitle(tab->getTitle());

        // Remove the tab from selection.
        deselectOutfit(category_id);
    }
    else
    {
        // We got a match
        tab->setVisible(true);
        // Try restoring the tab selection.
        restoreOutfitSelection(tab, category_id);
    }
}

bool LLOutfitsList::canWearSelected()
{
    if (!isAgentAvatarValid())
    {
        return false;
    }

    uuid_vec_t selected_items;
    getSelectedItemsUUIDs(selected_items);
    S32 nonreplacable_objects = 0;

    for (uuid_vec_t::const_iterator it = selected_items.begin(); it != selected_items.end(); ++it)
    {
        const LLUUID& id = *it;

        // Check whether the item is worn.
        if (!get_can_item_be_worn(id))
        {
            return false;
        }

        const LLViewerInventoryItem* item = gInventory.getItem(id);
        if (!item)
        {
            return false;
        }

        if (item->getType() == LLAssetType::AT_OBJECT)
        {
            nonreplacable_objects++;
        }
    }

    // All selected items can be worn. But do we have enough space for them?
    return nonreplacable_objects == 0 || gAgentAvatarp->canAttachMoreObjects(nonreplacable_objects);
}

void LLOutfitsList::wearSelectedItems()
{
    uuid_vec_t selected_uuids;
    getSelectedItemsUUIDs(selected_uuids);

    if(selected_uuids.empty())
    {
        return;
    }

    wear_multiple(selected_uuids, false);
}

void LLOutfitsList::onWearableItemsListRightClick(LLUICtrl* ctrl, S32 x, S32 y)
{
    LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(ctrl);
    if (!list) return;

    uuid_vec_t selected_uuids;

    getSelectedItemsUUIDs(selected_uuids);

    LLWearableItemsList::ContextMenu::instance().show(list, selected_uuids, x, y);
}

void LLOutfitsList::onCOFChanged()
{
    LLInventoryModel::cat_array_t cat_array;
    LLInventoryModel::item_array_t item_array;

    // Collect current COF items
    gInventory.collectDescendents(
        LLAppearanceMgr::instance().getCOF(),
        cat_array,
        item_array,
        LLInventoryModel::EXCLUDE_TRASH);

    uuid_vec_t vnew;
    uuid_vec_t vadded;
    uuid_vec_t vremoved;

    // From gInventory we get the UUIDs of links that are currently in COF.
    // These links UUIDs are not the same UUIDs that we have in each wearable items list.
    // So we collect base items' UUIDs to find them or links that point to them in wearable
    // items lists and update their worn state there.
    LLInventoryModel::item_array_t::const_iterator array_iter = item_array.begin(), array_end = item_array.end();
    while (array_iter < array_end)
    {
        vnew.push_back((*(array_iter++))->getLinkedUUID());
    }

    // We need to update only items that were added or removed from COF.
    LLCommonUtils::computeDifference(vnew, mCOFLinkedItems, vadded, vremoved);

    // Store the ids of items currently linked from COF.
    mCOFLinkedItems = vnew;

    // Append removed ids to added ids because we should update all of them.
    vadded.reserve(vadded.size() + vremoved.size());
    vadded.insert(vadded.end(), vremoved.begin(), vremoved.end());
    vremoved.clear();

    outfits_map_t::iterator map_iter = mOutfitsMap.begin(), map_end = mOutfitsMap.end();
    while (map_iter != map_end)
    {
        LLOutfitAccordionCtrlTab* tab = (map_iter++)->second;
        if (!tab) continue;

        LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
        if (!list) continue;

        // Every list updates the labels of changed items  or
        // the links that point to these items.
        list->updateChangedItems(vadded);
    }
}

void LLOutfitsList::getCurrentCategories(uuid_vec_t& vcur)
{
    // Creating a vector of currently displayed sub-categories UUIDs.
    for (outfits_map_t::const_iterator iter = mOutfitsMap.begin();
        iter != mOutfitsMap.end();
        iter++)
    {
        vcur.push_back((*iter).first);
    }
    // <FS:JJ> Outfit folders support
    // Include organization subfolders so refreshList() tracks their additions/removals.
    for (outfits_map_t::const_iterator iter = mFoldersMap.begin();
        iter != mFoldersMap.end();
        ++iter)
    {
        vcur.push_back((*iter).first);
    }
    // </FS:JJ>
}


void LLOutfitsList::sortOutfits()
{
    // <FS:TP> [FIRE-36105] Prime the per-sort outfit-date cache so a
    // date-based comparator only walks each outfit's items once.
    std::unordered_map<LLUUID, time_t> date_cache;
    // <FS:JJ> Outfit folders support
    std::unordered_map<LLUUID, uuid_vec_t> path_cache;
    // </FS:JJ>
    sOutfitDateCache = &date_cache;
    // <FS:JJ> Outfit folders support
    sAncestorPathCache = &path_cache;
    // </FS:JJ>
    // <FS:Trish> My Outfits may not have been known yet when the comparator was configured
    mTreeComparator.setRootID(getMyOutfitsUUID());
    // </FS:Trish>
    mAccordion->sort();
    // <FS:JJ> Outfit folders support
    sAncestorPathCache = nullptr;
    // </FS:JJ>
    sOutfitDateCache = nullptr;
    // </FS:TP>
    // <FS:JJ> Outfit folders support
    refreshHierarchy();
    // </FS:JJ>
}

// <FS:TP> [FIRE-36105] Called whenever a tracked outfit's contents change
// (see updateAddedCategory(), above). Only matters for newest-first sorting:
// that's the only comparator whose result for a given tab can change after
// the tab was added, since a newly created outfit doesn't have a resolvable
// creation date (see get_outfit_tab_creation_date()) until it actually has
// items in it. Alphabetical/favorite-based sorting is settled the moment the
// tab is added and doesn't need a resort here.
void LLOutfitsList::onOutfitItemsChanged(const LLUUID& cat_id)
{
    S32 mode = gSavedSettings.getS32("FSOutfitListSortOrder");
    if (mode & OUTFIT_SORT_NEWEST_FIRST)
    {
        // Many outfits can change at once: sort once for all of them, in draw()
        mResortNeeded = true;
    }
}

void LLOutfitsList::draw()
{
    if (mResortNeeded)
    {
        mResortNeeded = false;
        sortOutfits();
    }
    LLOutfitListBase::draw();
}
// </FS:TP>

void LLOutfitsList::onOutfitRightClick(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id)
{
    LLOutfitAccordionCtrlTab* tab = dynamic_cast<LLOutfitAccordionCtrlTab*>(ctrl);
    // <FS:JJ> Outfit folders support
    // if (mOutfitMenu && is_tab_header_clicked(tab, y) && cat_id.notNull())
    if (!tab || !is_tab_header_clicked(tab, y) || cat_id.isNull())
    {
        return;
    }

    // Focus tab header to trigger tab selection change.
    LLUICtrl* header = tab->findChild<LLUICtrl>("dd_header");
    if (header)
    {
        header->setFocus(true);
    }

    uuid_vec_t selected_uuids;
    selected_uuids.push_back(cat_id);
    if (tab->isOrgFolder() && mFolderMenu)
    {
        selectOrgFolder(cat_id);
        mFolderMenu->show(ctrl, selected_uuids, x, y);
    }
    else if (mOutfitMenu)
    {
        mOutfitMenu->show(ctrl, selected_uuids, x, y);
    }
    // </FS:JJ>
}

void LLOutfitsList::handleInvFavColorChange()
{
    for (outfits_map_t::iterator iter = mOutfitsMap.begin();
        iter != mOutfitsMap.end();
        ++iter)
    {
        if (!iter->second) continue;
        LLOutfitAccordionCtrlTab* tab = iter->second;

        // refresh font color
        tab->setFavorite(tab->getFavorite());
    }
    // <FS:JJ> Outfit folders support
    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        if (tab)
        {
            tab->setFavorite(tab->getFavorite());
        }
    }
    // </FS:JJ>
}

void LLOutfitsList::onChangeSortOrder(const LLSD& userdata)
{
    std::string sort_data = userdata.asString();
    if (sort_data == "favorites_to_top")
    {
        // <FS:TP> [FIRE-36105] FSOutfitListSortOrder is a bitmask so
        // favorites-to-top and newest-first can be combined independently
        // at the moment this is a toggle
        // S32 val = gSavedSettings.getS32("OutfitListSortOrder");
        // gSavedSettings.setS32("OutfitListSortOrder", (val ? 0 : 1));
        // this one's a toggle, independent of the alphabetical/newest-first choice
        S32 val = gSavedSettings.getS32("FSOutfitListSortOrder");
        gSavedSettings.setS32("FSOutfitListSortOrder", val ^ OUTFIT_SORT_FAVORITES_TO_TOP);

        initComparator();
    }
    else if (sort_data == "alphabetical" || sort_data == "newest_first")
    {
        // these two are mutually exclusive, so set/clear the bit rather than toggling it
        S32 val = gSavedSettings.getS32("FSOutfitListSortOrder");
        if (sort_data == "newest_first")
        {
            val |= OUTFIT_SORT_NEWEST_FIRST;
        }
        else
        {
            val &= ~OUTFIT_SORT_NEWEST_FIRST;
        }
        gSavedSettings.setS32("FSOutfitListSortOrder", val);

        initComparator();
    }
    // </FS:TP>
    else if (sort_data == "show_entire_outfit")
    {
        bool new_val = !gSavedSettings.getBOOL("OutfitListFilterFullList");
        gSavedSettings.setBOOL("OutfitListFilterFullList", new_val);

        if (!getFilterSubString().empty())
        {
            for (outfits_map_t::value_type& outfit : mOutfitsMap)
            {
                LLOutfitAccordionCtrlTab* tab = outfit.second;
                const LLUUID& category_id = outfit.first;
                if (!tab) continue;

                LLWearableItemsList* list = dynamic_cast<LLWearableItemsList*>(tab->getAccordionView());
                if (list)
                {
                    list->setForceRefresh(true);
                    list->setForceShowingUnmatchedItems(new_val, tab->getDisplayChildren());
                }
                applyFilterToTab(category_id, tab, getFilterSubString());
            }
            mAccordion->arrange();
        }
    }
    // <FS:JJ> Outfit folders support
    else if (sort_data == "show_folders")
    {
        gSavedSettings.setBOOL("FSOutfitsShowFolders", !gSavedSettings.getBOOL("FSOutfitsShowFolders"));
    }
    // </FS:JJ>
}

// <FS:JJ> Outfit folders support
void LLOutfitsList::collectReclassifiedCategories(uuid_vec_t& reclassified) const
{
    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
        if (cat && isOutfitFolder(cat))
        {
            reclassified.push_back(folder_id);
        }
    }
    for (const auto& [outfit_id, tab] : mOutfitsMap)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(outfit_id);
        if (cat && cat->getPreferredType() == LLFolderType::FT_NONE && !isOutfitFolder(cat))
        {
            reclassified.push_back(outfit_id);
        }
    }
}

bool LLOutfitsList::reclassifyCategory(const LLUUID& cat_id)
{
    const LLViewerInventoryCategory* cat = gInventory.getCategory(cat_id);
    if (!cat || !isUnderMyOutfits(cat_id))
    {
        return false;
    }

    const bool is_outfit = isOutfitFolder(cat);
    const bool in_folders = (mFoldersMap.find(cat_id) != mFoldersMap.end());
    const bool in_outfits = (mOutfitsMap.find(cat_id) != mOutfitsMap.end());
    if ((is_outfit && in_folders)
        || (!is_outfit && cat->getPreferredType() == LLFolderType::FT_NONE && in_outfits))
    {
        updateRemovedCategory(cat_id);
        updateAddedCategory(cat_id);
        if (cat_id == mHighlightedOutfitUUID)
        {
            mHighlightedOutfitUUID.setNull();
        }
        return true;
    }
    return false;
}

void LLOutfitsList::refreshHierarchy()
{
    updateActiveOutfitFolderHighlight();
    updateFolderCountsAndLabels();
    updateFolderVisibility();
}

void LLOutfitsList::updateActiveOutfitFolderHighlight()
{
    uuid_set_t active_ancestors;
    const LLUUID base_id = LLAppearanceMgr::getInstance()->getBaseOutfitUUID();
    const LLUUID root_id = getMyOutfitsUUID();
    if (base_id.notNull() && root_id.notNull())
    {
        uuid_vec_t path;
        buildAncestorPath(base_id, root_id, path);
        // Exclude the active outfit itself (path.back()) so only ancestor folders are highlighted.
        for (size_t i = 0; i + 1 < path.size(); ++i)
        {
            active_ancestors.insert(path[i]);
        }
    }

    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        if (tab)
        {
            tab->setContainsActiveOutfit(active_ancestors.find(folder_id) != active_ancestors.end());
        }
    }
}

void LLOutfitsList::updateFolderCountsAndLabels()
{
    const LLUUID root_id = getMyOutfitsUUID();
    std::unordered_map<LLUUID, S32> counts;

    if (root_id.notNull())
    {
        uuid_vec_t path;
        for (const auto& [outfit_id, tab] : mOutfitsMap)
        {
            buildAncestorPath(outfit_id, root_id, path);
            // Exclude the outfit itself (path.back()) so only ancestor folders accumulate counts.
            for (size_t i = 0; i + 1 < path.size(); ++i)
            {
                counts[path[i]]++;
            }
        }
    }

    std::string cur_filter = getFilterSubString();
    LLStringUtil::toUpper(cur_filter);

    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        if (!tab) continue;

        S32 count = 0;
        auto cit = counts.find(folder_id);
        if (cit != counts.end())
        {
            count = cit->second;
        }

        const std::string label = llformat("%s (%d)", tab->getFolderBaseName().c_str(), count);
        if (!cur_filter.empty())
        {
            std::string upper_name = tab->getFolderBaseName();
            LLStringUtil::toUpper(upper_name);
            if (upper_name.find(cur_filter) != std::string::npos)
            {
                tab->setTitle(label, cur_filter);
                continue;
            }
        }
        tab->setTitle(label);
    }
}

void LLOutfitsList::updateFolderVisibility()
{
    if (!mAccordion)
    {
        return;
    }

    const bool show_folders = getShowFolders();
    const LLUUID root_id = getMyOutfitsUUID();
    std::string cur_filter = getFilterSubString();
    LLStringUtil::toUpper(cur_filter);
    const bool filtering = !cur_filter.empty();

    if (!show_folders)
    {
        for (const auto& [folder_id, tab] : mFoldersMap)
        {
            if (tab)
            {
                tab->setVisible(false);
            }
        }
        for (const auto& [outfit_id, tab] : mOutfitsMap)
        {
            if (tab)
            {
                tab->setHeaderIndent(0);
                if (!filtering)
                {
                    tab->setVisible(true);
                }
            }
        }
        mAccordion->arrange();
        return;
    }

    uuid_set_t visible_folders;
    uuid_vec_t path;

    for (const auto& [outfit_id, tab] : mOutfitsMap)
    {
        if (!tab) continue;

        buildAncestorPath(outfit_id, root_id, path);
        const S32 depth = path.empty() ? 0 : static_cast<S32>(path.size() - 1);
        tab->setHeaderIndent(llmin(depth * OUTFIT_FOLDER_INDENT_STEP, OUTFIT_FOLDER_INDENT_MAX));

        if (filtering)
        {
            if (tab->getVisible())
            {
                for (size_t i = 0; i + 1 < path.size(); ++i)
                {
                    visible_folders.insert(path[i]);
                }
            }
        }
        else
        {
            bool hidden_by_ancestor = false;
            for (size_t i = 0; i + 1 < path.size(); ++i)
            {
                if (mCollapsedFolders.find(path[i]) != mCollapsedFolders.end())
                {
                    hidden_by_ancestor = true;
                    break;
                }
            }
            tab->setVisible(!hidden_by_ancestor);
        }
    }

    if (filtering)
    {
        for (const auto& [folder_id, tab] : mFoldersMap)
        {
            if (!tab) continue;

            std::string upper_name = tab->getFolderBaseName();
            LLStringUtil::toUpper(upper_name);
            if (upper_name.find(cur_filter) != std::string::npos)
            {
                buildAncestorPath(folder_id, root_id, path);
                for (const LLUUID& id : path)
                {
                    visible_folders.insert(id);
                }
            }
        }
    }

    for (const auto& [folder_id, tab] : mFoldersMap)
    {
        if (!tab) continue;

        buildAncestorPath(folder_id, root_id, path);
        const S32 depth = path.empty() ? 0 : static_cast<S32>(path.size() - 1);
        tab->setHeaderIndent(llmin(depth * OUTFIT_FOLDER_INDENT_STEP, OUTFIT_FOLDER_INDENT_MAX));

        if (filtering)
        {
            const bool is_vis = (visible_folders.find(folder_id) != visible_folders.end());
            tab->setVisible(is_vis);
            if (is_vis)
            {
                tab->setFolderDisplayExpanded(true);
            }
        }
        else
        {
            bool hidden_by_ancestor = false;
            for (size_t i = 0; i + 1 < path.size(); ++i)
            {
                if (mCollapsedFolders.find(path[i]) != mCollapsedFolders.end())
                {
                    hidden_by_ancestor = true;
                    break;
                }
            }
            tab->setVisible(!hidden_by_ancestor);
            tab->setFolderDisplayExpanded(mCollapsedFolders.find(folder_id) == mCollapsedFolders.end());
        }
    }

    mAccordion->arrange();
}

void LLOutfitsList::handleShowFoldersChanged()
{
    if (!getShowFolders())
    {
        clearOrgFolderSelection();
    }
    initComparator();
}

void LLOutfitsList::selectOrgFolder(const LLUUID& folder_id)
{
    if (mSelectedOutfitUUID.notNull())
    {
        for (const auto& [cat_id, list] : mSelectedListsMap)
        {
            if (list)
            {
                list->resetSelection();
            }
        }
        mSelectedListsMap.clear();
        mItemSelected = false;
        deselectOutfit(mSelectedOutfitUUID);
    }

    clearOrgFolderSelection();
    mSelectedFolderUUID = folder_id;
    auto it = mFoldersMap.find(folder_id);
    if (it != mFoldersMap.end() && it->second)
    {
        it->second->setFolderSelected(true);
    }
    signalSelectionOutfitUUID(LLUUID::null);
}

void LLOutfitsList::clearOrgFolderSelection()
{
    if (mSelectedFolderUUID.notNull())
    {
        auto it = mFoldersMap.find(mSelectedFolderUUID);
        if (it != mFoldersMap.end() && it->second)
        {
            it->second->setFolderSelected(false);
        }
        mSelectedFolderUUID.setNull();
    }
}

void LLOutfitsList::onOrgFolderToggled(const LLUUID& folder_id, bool is_expanded)
{
    if (!getFilterSubString().empty())
    {
        return;
    }

    if (is_expanded)
    {
        mCollapsedFolders.erase(folder_id);
    }
    else
    {
        mCollapsedFolders.insert(folder_id);
    }
    updateFolderVisibility();
}

void LLOutfitsList::expandAncestorFolders(const LLUUID& cat_id)
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (root_id.isNull())
    {
        return;
    }
    uuid_vec_t path;
    buildAncestorPath(cat_id, root_id, path);
    for (size_t i = 0; i + 1 < path.size(); ++i)
    {
        mCollapsedFolders.erase(path[i]);
        auto it = mFoldersMap.find(path[i]);
        if (it != mFoldersMap.end() && it->second)
        {
            it->second->setFolderDisplayExpanded(true);
        }
    }
}
// </FS:JJ>

LLToggleableMenu* LLOutfitsList::getSortMenu()
{
    if (!mSortMenu)
    {
        mSortMenu = new LLOutfitListSortMenu(this);
    }
    return mSortMenu->getMenu();
}

void LLOutfitsList::updateMenuItemsVisibility()
{
    if (mSortMenu)
    {
        mSortMenu->updateItemsVisibility();
    }
    LLOutfitListBase::updateMenuItemsVisibility();
}

LLOutfitListGearMenuBase* LLOutfitsList::createGearMenu()
{
    return new LLOutfitListGearMenu(this);
}


bool is_tab_header_clicked(LLOutfitAccordionCtrlTab* tab, S32 y)
{
    if(!tab || !tab->getHeaderVisible()) return false;

    S32 header_bottom = tab->getLocalRect().getHeight() - tab->getHeaderHeight();
    return y >= header_bottom;
}

LLOutfitListBase::LLOutfitListBase()
    :   LLPanelAppearanceTab()
    ,   mIsInitialized(false)
    ,   mGearMenu(nullptr)
    ,   mAvatarComplexityLabel(NULL) // <FS:Ansariel> Show avatar complexity in appearance floater
{
    mCategoriesObserver = new LLInventoryCategoriesObserver();
    mOutfitMenu = new LLOutfitContextMenu(this);
    // <FS:JJ> Outfit folders support
    mRefreshListState.AddedIterator = mRefreshListState.Added.end();
    mRefreshListState.RemovedIterator = mRefreshListState.Removed.end();
    mRefreshListState.ReclassifiedIterator = mRefreshListState.Reclassified.end();
    // </FS:JJ>
}

LLOutfitListBase::~LLOutfitListBase()
{
    delete mOutfitMenu;
    delete mGearMenu;

    if (gInventory.containsObserver(mCategoriesObserver))
    {
        gInventory.removeObserver(mCategoriesObserver);
    }
    delete mCategoriesObserver;
}

void LLOutfitListBase::onOpen(const LLSD& info)
{
    if (!mIsInitialized)
    {
        // *TODO: I'm not sure is this check necessary but it never match while developing.
        if (!gInventory.isInventoryUsable())
            return;

        const LLUUID outfits = gInventory.findCategoryUUIDForType(LLFolderType::FT_MY_OUTFITS);

        // *TODO: I'm not sure is this check necessary but it never match while developing.
        LLViewerInventoryCategory* category = gInventory.getCategory(outfits);
        if (!category)
            return;

        gInventory.addObserver(mCategoriesObserver);

        // Start observing changes in "My Outfits" category.
        mCategoriesObserver->addCategory(outfits,
            boost::bind(&LLOutfitListBase::observerCallback, this, outfits));

        //const LLUUID cof = gInventory.findCategoryUUIDForType(LLFolderType::FT_CURRENT_OUTFIT);
        // Start observing changes in Current Outfit category.
        //mCategoriesObserver->addCategory(cof, boost::bind(&LLOutfitsList::onCOFChanged, this));

        LLOutfitObserver::instance().addBOFChangedCallback(boost::bind(&LLOutfitListBase::highlightBaseOutfit, this));
        LLOutfitObserver::instance().addBOFReplacedCallback(boost::bind(&LLOutfitListBase::highlightBaseOutfit, this));

        // Fetch "My Outfits" contents and refresh the list to display
        // initially fetched items. If not all items are fetched now
        // the observer will refresh the list as soon as the new items
        // arrive.
        category->fetch();
        refreshList(outfits);

        mIsInitialized = true;
    }
}

void LLOutfitListBase::observerCallback(const LLUUID& category_id)
{
    const LLInventoryModel::changed_items_t& changed_items = gInventory.getChangedIDs();
    mChangedItems.insert(changed_items.begin(), changed_items.end());
    refreshList(category_id);
}

// <FS:JJ> Outfit folders support
// bool LLOutfitListBase::isOutfitFolder(LLViewerInventoryCategory* cat) const
bool LLOutfitListBase::isOutfitFolder(const LLViewerInventoryCategory* cat)
// </FS:JJ>
{
    if (!cat)
    {
        return false;
    }
    if (cat->getPreferredType() == LLFolderType::FT_OUTFIT)
    {
        return true;
    }
    // assumes that folder is somewhere inside MyOutfits
    if (cat->getPreferredType() == LLFolderType::FT_NONE)
    {
        if (cat->getDescendentCount() > 3)
        {
            LLInventoryModel::cat_array_t* cats = nullptr;
            LLInventoryModel::item_array_t* items = nullptr;
            gInventory.getDirectDescendentsOf(cat->getUUID(), cats, items);
            if (cats && items
                && cats->empty() // protection against outfits inside
                && items->size() > 3) // arbitrary, if doesn't have at least base parts, not an outfit
            {
                // For now assume this to be an old style outfit, not a subfolder
                // but ideally no such 'outfits' should be left in My Outfits
                // Todo: stop counting FT_NONE as outfits,
                // convert obvious outfits into FT_OUTFIT
                return true;
            }
        }
    }
    return false;
}

// <FS:JJ> Outfit folders support
LLUUID LLOutfitListBase::getMyOutfitsUUID()
{
    return gInventory.findCategoryUUIDForType(LLFolderType::FT_MY_OUTFITS);
}

LLUUID LLOutfitListBase::getCurrentFolderUUID() const
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (!getShowFolders())
    {
        return root_id;
    }
    if (mSelectedOutfitUUID.notNull())
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(mSelectedOutfitUUID);
        if (cat && cat->getParentUUID().notNull())
        {
            const LLViewerInventoryCategory* parent = gInventory.getCategory(cat->getParentUUID());
            if (parent && isOutfitSubfolder(parent))
            {
                return parent->getUUID();
            }
        }
    }
    return root_id;
}

bool LLOutfitListBase::getShowFolders()
{
    return gSavedSettings.getBOOL("FSOutfitsShowFolders");
}

bool LLOutfitListBase::isUnderMyOutfits(const LLUUID& cat_id)
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (cat_id.isNull() || root_id.isNull())
    {
        return false;
    }
    return gInventory.isObjectDescendentOf(cat_id, root_id);
}

bool LLOutfitListBase::isOutfitSubfolder(const LLViewerInventoryCategory* cat)
{
    if (!cat)
    {
        return false;
    }
    const LLUUID root_id = getMyOutfitsUUID();
    if (cat->getUUID() == root_id || !isUnderMyOutfits(cat->getUUID()))
    {
        return false;
    }
    return cat->getPreferredType() == LLFolderType::FT_NONE && !isOutfitFolder(cat);
}

void LLOutfitListBase::buildAncestorPath(const LLUUID& cat_id, const LLUUID& root_id, uuid_vec_t& path)
{
    path.clear();
    if (cat_id.isNull() || root_id.isNull() || cat_id == root_id)
    {
        return;
    }

    uuid_set_t visited;
    LLUUID cur_id = cat_id;
    while (cur_id.notNull() && cur_id != root_id)
    {
        if (!visited.insert(cur_id).second)
        {
            break; // Cycle protection
        }
        const LLViewerInventoryCategory* cat = gInventory.getCategory(cur_id);
        if (!cat)
        {
            break;
        }
        path.push_back(cur_id);
        cur_id = cat->getParentUUID();
    }
    std::reverse(path.begin(), path.end());
}

S32 LLOutfitListBase::getFolderDepth(const LLUUID& cat_id, const LLUUID& root_id)
{
    uuid_vec_t path;
    buildAncestorPath(cat_id, root_id, path);
    return path.empty() ? 0 : static_cast<S32>(path.size() - 1);
}

std::string LLOutfitListBase::getFolderPathLabel(const LLUUID& cat_id, const LLUUID& root_id)
{
    uuid_vec_t path;
    buildAncestorPath(cat_id, root_id, path);
    std::string label;
    for (size_t i = 0; i + 1 < path.size(); ++i)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(path[i]);
        if (!cat) continue;
        if (!label.empty())
        {
            label += " / ";
        }
        label += cat->getName();
    }
    return label;
}

void LLOutfitListBase::countFolderContents(const LLUUID& folder_id, S32& out_outfits, S32& out_subfolders)
{
    out_outfits = 0;
    out_subfolders = 0;
    if (folder_id.isNull())
    {
        return;
    }

    LLInventoryModel::cat_array_t cats;
    LLInventoryModel::item_array_t items;
    LLIsType is_category(LLAssetType::AT_CATEGORY);
    gInventory.collectDescendentsIf(folder_id, cats, items, LLInventoryModel::EXCLUDE_TRASH, is_category);

    for (const auto& cat : cats)
    {
        if (isOutfitFolder(cat))
        {
            ++out_outfits;
        }
        else if (cat && cat->getPreferredType() == LLFolderType::FT_NONE)
        {
            ++out_subfolders;
        }
    }
}

bool LLOutfitListBase::isFolderKnownEmpty(const LLUUID& folder_id)
{
    if (folder_id.isNull() || !gInventory.isCategoryComplete(folder_id))
    {
        return false;
    }
    LLInventoryModel::cat_array_t* cats = nullptr;
    LLInventoryModel::item_array_t* items = nullptr;
    gInventory.getDirectDescendentsOf(folder_id, cats, items);
    return (!cats || cats->empty()) && (!items || items->empty());
}

bool LLOutfitListBase::areSubfoldersComplete(const LLUUID& folder_id)
{
    if (folder_id.isNull() || !gInventory.isCategoryComplete(folder_id))
    {
        return false;
    }

    LLInventoryModel::cat_array_t cats;
    LLInventoryModel::item_array_t items;
    LLIsType is_category(LLAssetType::AT_CATEGORY);
    gInventory.collectDescendentsIf(folder_id, cats, items, LLInventoryModel::EXCLUDE_TRASH, is_category);

    for (const auto& cat : cats)
    {
        if (cat && cat->getPreferredType() == LLFolderType::FT_NONE && !gInventory.isCategoryComplete(cat->getUUID()))
        {
            return false;
        }
    }
    return true;
}

bool LLOutfitListBase::canMoveCategoryToFolder(const LLUUID& src_cat_id, const LLUUID& dest_folder_id, std::string& tooltip_msg)
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (root_id.isNull() || src_cat_id.isNull() || dest_folder_id.isNull())
    {
        return false;
    }

    if (src_cat_id == root_id || !isUnderMyOutfits(src_cat_id))
    {
        return false;
    }

    LLViewerInventoryCategory* src_cat = gInventory.getCategory(src_cat_id);
    if (!src_cat || LLFolderType::lookupIsProtectedType(src_cat->getPreferredType()))
    {
        return false;
    }

    if (src_cat->getPreferredType() != LLFolderType::FT_NONE && src_cat->getPreferredType() != LLFolderType::FT_OUTFIT)
    {
        return false;
    }

    const bool dest_is_root = (dest_folder_id == root_id);
    if (!dest_is_root)
    {
        const LLViewerInventoryCategory* dest_cat = gInventory.getCategory(dest_folder_id);
        if (!dest_cat || !isOutfitSubfolder(dest_cat))
        {
            tooltip_msg = LLTrans::getString("TooltipCantMoveOutfitIntoOutfit");
            return false;
        }
    }

    if (src_cat_id == dest_folder_id)
    {
        tooltip_msg = LLTrans::getString("TooltipDragOntoSelf");
        return false;
    }

    if (gInventory.isObjectDescendentOf(dest_folder_id, src_cat_id))
    {
        tooltip_msg = LLTrans::getString("TooltipDragOntoOwnChild");
        return false;
    }

    if (src_cat->getParentUUID() == dest_folder_id)
    {
        return false;
    }

    return true;
}

bool LLOutfitListBase::moveCategoryToFolder(const LLUUID& src_cat_id, const LLUUID& dest_folder_id)
{
    std::string tooltip_msg;
    if (!canMoveCategoryToFolder(src_cat_id, dest_folder_id, tooltip_msg))
    {
        return false;
    }

    LLViewerInventoryCategory* src_cat = gInventory.getCategory(src_cat_id);
    if (!src_cat)
    {
        return false;
    }

    gInventory.changeCategoryParent(src_cat, dest_folder_id, false);
    return true;
}

bool LLOutfitListBase::getCanRemoveOutfitFolder(const LLUUID& folder_id)
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (folder_id.isNull() || folder_id == root_id || !isUnderMyOutfits(folder_id))
    {
        return false;
    }

    const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
    if (!cat || !isOutfitSubfolder(cat))
    {
        return false;
    }

    if (!get_is_category_removable(&gInventory, folder_id))
    {
        return false;
    }

    const LLUUID base_outfit_id = LLAppearanceMgr::getInstance()->getBaseOutfitUUID();
    if (base_outfit_id.notNull()
        && (base_outfit_id == folder_id || gInventory.isObjectDescendentOf(base_outfit_id, folder_id)))
    {
        return false;
    }

    LLFindNonRemovableObjects filter_non_removable;
    LLInventoryModel::cat_array_t cats;
    LLInventoryModel::item_array_t items;
    gInventory.collectDescendentsIf(folder_id, cats, items, false, filter_non_removable);
    if (!cats.empty() || !items.empty())
    {
        return false;
    }

    return true;
}

void LLOutfitListBase::promptCreateFolder(const LLUUID& parent_id, const LLUUID& move_cat_id)
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (root_id.isNull())
    {
        return;
    }

    LLUUID target_parent_id = root_id;
    if (parent_id.notNull() && parent_id != root_id)
    {
        const LLViewerInventoryCategory* parent_cat = gInventory.getCategory(parent_id);
        if (parent_cat && isOutfitSubfolder(parent_cat))
        {
            target_parent_id = parent_id;
        }
    }

    LLSD args;
    args["NAME"] = LLViewerFolderType::lookupNewCategoryName(LLFolderType::FT_NONE);

    LLSD payload;
    payload["parent_id"] = target_parent_id;
    if (move_cat_id.notNull())
    {
        payload["move_cat_id"] = move_cat_id;
    }

    LLNotificationsUtil::add("FSNewOutfitFolder", args, payload,
        [](const LLSD& notification, const LLSD& response)
        {
            if (LLNotificationsUtil::getSelectedOption(notification, response) != 0)
            {
                return;
            }
            std::string folder_name = response["new_name"].asString();
            LLStringUtil::trim(folder_name);
            if (folder_name.empty())
            {
                return;
            }
            const LLUUID dest_parent_id = notification["payload"]["parent_id"].asUUID();
            const LLUUID cat_to_move = notification["payload"].has("move_cat_id")
                ? notification["payload"]["move_cat_id"].asUUID()
                : LLUUID::null;

            gInventory.createNewCategory(dest_parent_id, LLFolderType::FT_NONE, folder_name,
                [cat_to_move](const LLUUID& new_folder_id)
                {
                    if (new_folder_id.notNull() && cat_to_move.notNull())
                    {
                        LLOutfitListBase::moveCategoryToFolder(cat_to_move, new_folder_id);
                    }
                });
        });
}

void LLOutfitListBase::promptRenameFolder(const LLUUID& folder_id)
{
    const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
    if (!cat || !isOutfitSubfolder(cat) || !get_is_category_renameable(&gInventory, folder_id))
    {
        return;
    }

    LLSD args;
    args["NAME"] = cat->getName();

    LLSD payload;
    payload["cat_id"] = folder_id;

    LLNotificationsUtil::add("FSRenameOutfitFolder", args, payload,
        [](const LLSD& notification, const LLSD& response)
        {
            if (LLNotificationsUtil::getSelectedOption(notification, response) != 0)
            {
                return;
            }
            std::string new_name = response["new_name"].asString();
            LLStringUtil::trim(new_name);
            if (!new_name.empty())
            {
                const LLUUID cat_id = notification["payload"]["cat_id"].asUUID();
                rename_category(&gInventory, cat_id, new_name);
            }
        });
}

void LLOutfitListBase::promptDeleteFolder(const LLUUID& folder_id)
{
    if (!getCanRemoveOutfitFolder(folder_id))
    {
        return;
    }

    const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
    if (!cat)
    {
        return;
    }

    S32 outfit_count = 0;
    S32 subfolder_count = 0;
    countFolderContents(folder_id, outfit_count, subfolder_count);

    LLSD args;
    args["NAME"] = cat->getName();
    args["OUTFITS"] = outfit_count;
    args["FOLDERS"] = subfolder_count;

    std::string notif_name;
    if (isFolderKnownEmpty(folder_id))
    {
        notif_name = "FSDeleteOutfitFolderEmpty";
    }
    else if (areSubfoldersComplete(folder_id) && (outfit_count > 0 || subfolder_count > 0))
    {
        notif_name = "FSDeleteOutfitFolder";
    }
    else
    {
        notif_name = "FSDeleteOutfitFolderUnknown";
    }

    LLNotificationsUtil::add(notif_name, args, LLSD(),
        [folder_id](const LLSD& notification, const LLSD& response)
        {
            if (LLNotificationsUtil::getSelectedOption(notification, response) != 0)
            {
                return;
            }
            if (LLOutfitListBase::getCanRemoveOutfitFolder(folder_id))
            {
                gInventory.removeCategory(folder_id);
            }
        });
}

void LLOutfitListBase::populateMoveToFolderMenu(LLMenuGL* menu, const LLUUID& src_cat_id)
{
    if (!menu)
    {
        return;
    }

    menu->empty();
    const LLUUID root_id = getMyOutfitsUUID();
    if (root_id.isNull() || src_cat_id.isNull())
    {
        return;
    }

    auto add_destination = [menu, src_cat_id](const LLUUID& dest_id, const std::string& label, const std::string& name)
    {
        std::string tooltip_msg;
        const bool enabled = canMoveCategoryToFolder(src_cat_id, dest_id, tooltip_msg);
        LLMenuItemCallGL::Params p;
        p.name = name;
        p.label = label;
        p.enabled = enabled;
        LLMenuItemCallGL* item = LLUICtrlFactory::create<LLMenuItemCallGL>(p, menu);
        if (item)
        {
            item->setClickCallback([src_cat_id, dest_id](LLUICtrl*, const LLSD&)
            {
                LLOutfitListBase::moveCategoryToFolder(src_cat_id, dest_id);
            });
        }
    };

    add_destination(root_id, LLTrans::getString("FSOutfitFolderMoveToRoot"), "move_to_my_outfits_root");

    // Collect all organization subfolders recursively and sort them alphabetically by tree path.
    struct FolderEntry
    {
        LLUUID id;
        std::string name;
        S32 depth;
    };
    std::vector<FolderEntry> entries;

    std::function<void(const LLUUID&, S32)> collect = [&](const LLUUID& parent_id, S32 depth)
    {
        LLInventoryModel::cat_array_t* cats = nullptr;
        LLInventoryModel::item_array_t* items = nullptr;
        gInventory.getDirectDescendentsOf(parent_id, cats, items);
        if (!cats)
        {
            return;
        }
        std::vector<LLViewerInventoryCategory*> child_folders;
        for (const auto& cat : *cats)
        {
            if (cat && isOutfitSubfolder(cat))
            {
                child_folders.push_back(cat);
            }
        }
        std::sort(child_folders.begin(), child_folders.end(),
            [](const LLViewerInventoryCategory* a, const LLViewerInventoryCategory* b)
            {
                return LLStringUtil::compareDict(a->getName(), b->getName()) < 0;
            });
        for (const LLViewerInventoryCategory* cat : child_folders)
        {
            entries.push_back({ cat->getUUID(), cat->getName(), depth });
            collect(cat->getUUID(), depth + 1);
        }
    };
    collect(root_id, 0);

    if (!entries.empty())
    {
        LLMenuItemSeparatorGL::Params sep;
        LLUICtrlFactory::create<LLMenuItemSeparatorGL>(sep, menu);

        for (const FolderEntry& entry : entries)
        {
            const std::string indent(entry.depth * 2, ' ');
            add_destination(entry.id, indent + entry.name, "move_to_" + entry.id.asString());
        }
    }

    LLMenuItemSeparatorGL::Params sep_new;
    LLUICtrlFactory::create<LLMenuItemSeparatorGL>(sep_new, menu);

    const LLViewerInventoryCategory* src_cat = gInventory.getCategory(src_cat_id);
    const LLUUID create_parent_id = (src_cat && isOutfitSubfolder(gInventory.getCategory(src_cat->getParentUUID())))
        ? src_cat->getParentUUID()
        : root_id;

    LLMenuItemCallGL::Params new_params;
    new_params.name = "move_to_new_folder";
    new_params.label = LLTrans::getString("FSOutfitFolderNewFolder");
    LLMenuItemCallGL* new_item = LLUICtrlFactory::create<LLMenuItemCallGL>(new_params, menu);
    if (new_item)
    {
        new_item->setClickCallback([create_parent_id, src_cat_id](LLUICtrl*, const LLSD&)
        {
            LLOutfitListBase::promptCreateFolder(create_parent_id, src_cat_id);
        });
    }

    menu->arrangeAndClear();
}
// </FS:JJ>

void LLOutfitListBase::refreshList(const LLUUID& category_id)
{
    if (LLAppViewer::instance()->quitRequested())
    {
        return;
    }
    bool wasNull = mRefreshListState.CategoryUUID.isNull();

    // <FS:PP> FIRE-36116 (saving a second outfit freezes Firestorm indefinitely)
    static LLCachedControl<bool> fsExperimentalOutfitsReturn(gSavedSettings, "FSExperimentalOutfitsReturn");
    if (fsExperimentalOutfitsReturn && !wasNull && mRefreshListState.CategoryUUID == category_id)
    {
        return;
    }
    // </FS:PP>

    mRefreshListState.CategoryUUID.setNull();

    LLInventoryModel::cat_array_t cat_array;
    LLInventoryModel::item_array_t item_array;

    // Collect all sub-categories of a given category.
    LLIsType is_category(LLAssetType::AT_CATEGORY);
    gInventory.collectDescendentsIf(
        category_id,
        cat_array,
        item_array,
        LLInventoryModel::EXCLUDE_TRASH,
        is_category);

    // Memorize item names for each UUID
    std::map<LLUUID, std::string> names;
    for (const LLPointer<LLViewerInventoryCategory>& cat : cat_array)
    {
        names.emplace(std::make_pair(cat->getUUID(), cat->getName()));
    }

    // Fill added and removed items vectors.
    mRefreshListState.Added.clear();
    mRefreshListState.Removed.clear();
    // <FS:JJ> Outfit folders support
    mRefreshListState.Reclassified.clear();
    // </FS:JJ>
    computeDifference(cat_array, mRefreshListState.Added, mRefreshListState.Removed);
    // <FS:JJ> Outfit folders support
    collectReclassifiedCategories(mRefreshListState.Reclassified);
    // </FS:JJ>
    // Sort added items vector by item name.
    std::sort(mRefreshListState.Added.begin(), mRefreshListState.Added.end(),
        [names](const LLUUID& a, const LLUUID& b)
        {
            return LLStringUtil::compareDict(names.at(a), names.at(b)) < 0;
        });
    // Initialize iterators for added and removed items vectors.
    mRefreshListState.AddedIterator = mRefreshListState.Added.begin();
    mRefreshListState.RemovedIterator = mRefreshListState.Removed.begin();
    // <FS:JJ> Outfit folders support
    mRefreshListState.ReclassifiedIterator = mRefreshListState.Reclassified.begin();
    // </FS:JJ>

    LL_INFOS() << "added: " << mRefreshListState.Added.size() <<
        ", removed: " << mRefreshListState.Removed.size() <<
        ", changed: " << gInventory.getChangedIDs().size() <<
        LL_ENDL;

    mRefreshListState.CategoryUUID = category_id;
    if (wasNull)
    {
        gIdleCallbacks.addFunction(onIdle, this);
    }

    // <FS:ND> FIRE-6958/VWR-2862; Handle large amounts of outfits, write a least a warning into the logs.
    S32 currentOutfitsAmount = (S32)mRefreshListState.Added.size();
    constexpr S32 maxSuggestedOutfits = 1000;
    if (currentOutfitsAmount > maxSuggestedOutfits)
    {
        LL_WARNS() << "Large amount of outfits found: " << currentOutfitsAmount << " this may cause hangs and disconnects" << LL_ENDL;
        static LLCachedControl<bool> fsLargeOutfitsWarningInThisSession(gSavedSettings, "FSLargeOutfitsWarningInThisSession");
        if (!fsLargeOutfitsWarningInThisSession)
        {
            gSavedSettings.setBOOL("FSLargeOutfitsWarningInThisSession", true);
            LLSD args;
            args["AMOUNT"] = currentOutfitsAmount;
            args["MAX"] = maxSuggestedOutfits;
            LLNotificationsUtil::add("FSLargeOutfitsWarningInThisSession", args);
        }
    }
    // </FS:ND>

    // <FS:Ansariel> FIRE-12939: Add outfit count to outfits list
    {
        S32 outfit_count = 0;
        for (const auto& cat : cat_array)
        {
            if (isOutfitFolder(cat))
            {
                ++outfit_count;
            }
        }
        std::string count_string;
        LLLocale locale("");
        LLResMgr::getInstance()->getIntegerString(count_string, outfit_count);
        getChild<LLTextBox>("OutfitcountText")->setTextArg("COUNT", count_string);
    }
    // </FS:Ansariel>
}

void LLOutfitListBase::startIdleLoop(const LLUUID cat_id)
{
    if (mRefreshListState.CategoryUUID.isNull())
    {
        mRefreshListState.CategoryUUID = cat_id;
        gIdleCallbacks.addFunction(onIdle, this);
    }
}

// static
void LLOutfitListBase::onIdle(void* userdata)
{
    LLOutfitListBase* self = (LLOutfitListBase*)userdata;

    self->onIdleRefreshList();
}

void LLOutfitListBase::onIdleRefreshList()
{
    LL_PROFILE_ZONE_SCOPED;
    if (LLAppViewer::instance()->quitRequested())
    {
        mRefreshListState.CategoryUUID.setNull();
        gIdleCallbacks.deleteFunction(onIdle, this);
        return;
    }
    if (mRefreshListState.CategoryUUID.isNull())
    {
        LL_WARNS() << "Called onIdleRefreshList without id" << LL_ENDL;
        gIdleCallbacks.deleteFunction(onIdle, this);
        return;
    }

    // <FS:PP> Scale MAX_TIME with FPS to avoid overloading the viewer with function calls at low frame rates
    // const F64 MAX_TIME = 0.005f;
    F64 MAX_TIME = 0.005f;
    constexpr F64 min_time = 0.001f;
    constexpr F64 threshold_fps = 30.0;
    const auto current_fps = LLTrace::get_frame_recording().getPeriodMedianPerSec(LLStatViewer::FPS,10);
    if (current_fps < threshold_fps)
    {
        MAX_TIME = min_time + (current_fps / threshold_fps) * (MAX_TIME - min_time);
    }
    // </FS:PP>

    F64 curent_time = LLTimer::getTotalSeconds();
    const F64 end_time = curent_time + MAX_TIME;

    // Handle added tabs.
    while (mRefreshListState.AddedIterator < mRefreshListState.Added.end())
    {
        const LLUUID cat_id = (*mRefreshListState.AddedIterator++);
        updateAddedCategory(cat_id);

        curent_time = LLTimer::getTotalSeconds();
        if (curent_time >= end_time)
            return;
    }
    mRefreshListState.Added.clear();
    mRefreshListState.AddedIterator = mRefreshListState.Added.end();

    // Handle removed tabs.
    while (mRefreshListState.RemovedIterator < mRefreshListState.Removed.end())
    {
        const LLUUID cat_id = (*mRefreshListState.RemovedIterator++);
        updateRemovedCategory(cat_id);

        curent_time = LLTimer::getTotalSeconds();
        if (curent_time >= end_time)
            return;
    }
    mRefreshListState.Removed.clear();
    mRefreshListState.RemovedIterator = mRefreshListState.Removed.end();

    // <FS:JJ> Outfit folders support
    // Reclassify categories whose outfit/subfolder state changed after contents loaded.
    while (mRefreshListState.ReclassifiedIterator < mRefreshListState.Reclassified.end())
    {
        const LLUUID cat_id = (*mRefreshListState.ReclassifiedIterator++);
        reclassifyCategory(cat_id);

        curent_time = LLTimer::getTotalSeconds();
        if (curent_time >= end_time)
            return;
    }
    mRefreshListState.Reclassified.clear();
    mRefreshListState.ReclassifiedIterator = mRefreshListState.Reclassified.end();
    // </FS:JJ>

    // Get changed items from inventory model and update outfit tabs
    // which might have been renamed.
    while (!mChangedItems.empty())
    {
        std::set<LLUUID>::const_iterator items_iter = mChangedItems.begin();
        LLViewerInventoryCategory *cat = gInventory.getCategory(*items_iter);
        mChangedItems.erase(items_iter);

        // Links aren't supposed to be allowed here, check only cats
        if (cat)
        {
            std::string name = cat->getName();
            updateChangedCategoryName(cat, name);
        }

        curent_time = LLTimer::getTotalSeconds();
        if (curent_time >= end_time)
            return;
    }

    // Let derived classes process their own updates.
    while (updateOneOutfit())
    {
        curent_time = LLTimer::getTotalSeconds();
        if (curent_time >= end_time)
            return;
    }

    sortOutfits();
    highlightBaseOutfit();

    gIdleCallbacks.deleteFunction(onIdle, this);
    mRefreshListState.CategoryUUID.setNull();

    LL_INFOS() << "done" << LL_ENDL;
}

void LLOutfitListBase::computeDifference(
    const LLInventoryModel::cat_array_t& vcats,
    uuid_vec_t& vadded,
    uuid_vec_t& vremoved)
{
    uuid_vec_t vnew;
    // Creating a vector of newly collected sub-categories UUIDs.
    for (LLInventoryModel::cat_array_t::const_iterator iter = vcats.begin();
        iter != vcats.end();
        iter++)
    {
        vnew.push_back((*iter)->getUUID());
    }

    uuid_vec_t vcur;
    getCurrentCategories(vcur);

    LLCommonUtils::computeDifference(vnew, vcur, vadded, vremoved);
}

void LLOutfitListBase::sortOutfits()
{
}

void LLOutfitListBase::highlightBaseOutfit()
{
    // id of base outfit
    LLUUID base_id = LLAppearanceMgr::getInstance()->getBaseOutfitUUID();
    if (base_id != mHighlightedOutfitUUID)
    {
        LLUUID prev_id = mHighlightedOutfitUUID;
        mHighlightedOutfitUUID = base_id;
        onHighlightBaseOutfit(base_id, prev_id);
    }
}

void LLOutfitListBase::removeSelected()
{
    // <FS:Ansariel> FIRE-15888: Include outfit name in delete outfit confirmation dialog
    LLViewerInventoryCategory* cat = gInventory.getCategory(mSelectedOutfitUUID);
    if (cat)
    {
        LLSD args;
        args["NAME"] = cat->getName();
        LLNotificationsUtil::add("DeleteOutfitsWithName", args, LLSD(), boost::bind(&LLOutfitsList::onOutfitsRemovalConfirmation, this, _1, _2));
    }
    else
    // </FS:Ansariel>
    LLNotificationsUtil::add("DeleteOutfits", LLSD(), LLSD(), boost::bind(&LLOutfitListBase::onOutfitsRemovalConfirmation, this, _1, _2));
}

void LLOutfitListBase::onOutfitsRemovalConfirmation(const LLSD& notification, const LLSD& response)
{
    S32 option = LLNotificationsUtil::getSelectedOption(notification, response);
    if (option != 0) return; // canceled

    if (mSelectedOutfitUUID.notNull())
    {
        gInventory.removeCategory(mSelectedOutfitUUID);
    }
}

void LLOutfitListBase::setSelectedOutfitByUUID(const LLUUID& outfit_uuid)
{
    onSetSelectedOutfitByUUID(outfit_uuid);
}

boost::signals2::connection LLOutfitListBase::setSelectionChangeCallback(selection_change_callback_t cb)
{
    return mSelectionChangeSignal.connect(cb);
}

void LLOutfitListBase::signalSelectionOutfitUUID(const LLUUID& category_id)
{
    mSelectionChangeSignal(category_id);
}

void LLOutfitListBase::outfitRightClickCallBack(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id)
{
    onOutfitRightClick(ctrl, x, y, cat_id);
}

void LLOutfitListBase::ChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id)
{
    onChangeOutfitSelection(list, category_id);
    mSelectedOutfitUUID = category_id;
    signalSelectionOutfitUUID(category_id);
}

bool LLOutfitListBase::postBuild()
{
    // <FS:Ansariel> Show avatar complexity in appearance floater
    mAvatarComplexityLabel = getChild<LLTextBox>("avatar_complexity_label");
    return true;
}

void LLOutfitListBase::collapseAllFolders()
{
    onCollapseAllFolders();
}

void LLOutfitListBase::expandAllFolders()
{
    onExpandAllFolders();
}

void LLOutfitListBase::updateMenuItemsVisibility()
{
    mGearMenu->updateItemsVisibility();
}

LLToggleableMenu* LLOutfitListBase::getGearMenu()
{
    if (!mGearMenu)
    {
        mGearMenu = createGearMenu();
    }
    return mGearMenu->getMenu();
};

void LLOutfitListBase::deselectOutfit(const LLUUID& category_id)
{
    // Reset selection if the outfit is selected.
    if (category_id == mSelectedOutfitUUID)
    {
        mSelectedOutfitUUID = LLUUID::null;
        signalSelectionOutfitUUID(mSelectedOutfitUUID);
    }
}

// <FS:Ansariel> Show avatar complexity in appearance floater
void LLOutfitListBase::updateAvatarComplexity(U32 complexity)
{
    std::string complexity_string;
    LLLocale locale("");
    LLResMgr::getInstance()->getIntegerString(complexity_string, complexity);

    mAvatarComplexityLabel->setTextArg("[WEIGHT]", complexity_string);
}
// </FS:Ansariel>

LLContextMenu* LLOutfitContextMenu::createMenu()
{
    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;
    LLUUID selected_id = mUUIDs.front();

    registrar.add("Outfit.WearReplace",
        boost::bind(&LLAppearanceMgr::replaceCurrentOutfit, &LLAppearanceMgr::instance(), selected_id));
    registrar.add("Outfit.WearAdd",
        boost::bind(&LLAppearanceMgr::addCategoryToCurrentOutfit, &LLAppearanceMgr::instance(), selected_id));
    registrar.add("Outfit.TakeOff",
        boost::bind(&LLAppearanceMgr::takeOffOutfit, &LLAppearanceMgr::instance(), selected_id));
    registrar.add("Outfit.Edit", boost::bind(editOutfit));
    registrar.add("Outfit.Rename", boost::bind(renameOutfit, selected_id));
    registrar.add("Outfit.Delete", boost::bind(&LLOutfitListBase::removeSelected, mOutfitList));
    registrar.add("Outfit.Thumbnail", boost::bind(&LLOutfitContextMenu::onThumbnail, this, selected_id));
    registrar.add("Outfit.Favorite", boost::bind(&LLOutfitContextMenu::onFavorite, this, selected_id));
    registrar.add("Outfit.Save", boost::bind(&LLOutfitContextMenu::onSave, this, selected_id));

    enable_registrar.add("Outfit.OnEnable", boost::bind(&LLOutfitContextMenu::onEnable, this, _2));
    enable_registrar.add("Outfit.OnVisible", boost::bind(&LLOutfitContextMenu::onVisible, this, _2));

    // <FS:JJ> Outfit folders support
    // return createFromFile("menu_outfit_tab.xml");
    LLContextMenu* menu = createFromFile("menu_outfit_tab.xml");
    if (menu)
    {
        const bool show_folders = LLOutfitListBase::getShowFolders();
        if (show_folders)
        {
            LLOutfitListBase::populateMoveToFolderMenu(menu->findChildMenuByName("Move to Folder", true), selected_id);
        }
        menu->setItemVisible("Move to Folder", show_folders);
    }
    return menu;
    // </FS:JJ>

}

bool LLOutfitContextMenu::onEnable(LLSD::String param)
{
    LLUUID outfit_cat_id = mUUIDs.back();

    if ("rename" == param)
    {
        return get_is_category_renameable(&gInventory, outfit_cat_id);
    }
    else if ("wear_replace" == param)
    {
        return LLAppearanceMgr::instance().getCanReplaceCOF(outfit_cat_id);
    }
    else if ("wear_add" == param)
    {
        return LLAppearanceMgr::getCanAddToCOF(outfit_cat_id);
    }
    else if ("take_off" == param)
    {
        return LLAppearanceMgr::getCanRemoveFromCOF(outfit_cat_id);
    }

    return true;
}

bool LLOutfitContextMenu::onVisible(LLSD::String param)
{
    LLUUID outfit_cat_id = mUUIDs.back();

    if ("edit" == param)
    {
        bool is_worn = LLAppearanceMgr::instance().getBaseOutfitUUID() == outfit_cat_id;
        return is_worn;
    }
    else if ("wear_replace" == param)
    {
        return true;
    }
    else if ("delete" == param)
    {
        return LLAppearanceMgr::instance().getCanRemoveOutfit(outfit_cat_id);
    }
    else if ("favorites_add" == param)
    {
        LLViewerInventoryCategory* cat = gInventory.getCategory(outfit_cat_id);
        return cat && !cat->getIsFavorite();
    }
    else if ("favorites_remove" == param)
    {
        LLViewerInventoryCategory* cat = gInventory.getCategory(outfit_cat_id);
        return cat && cat->getIsFavorite();
    }

    return true;
}

//static
void LLOutfitContextMenu::editOutfit()
{
    LLFloaterSidePanelContainer::showPanel("appearance", LLSD().with("type", "edit_outfit"));
}

void LLOutfitContextMenu::renameOutfit(const LLUUID& outfit_cat_id)
{
    LLAppearanceMgr::instance().renameOutfit(outfit_cat_id);
}

void LLOutfitContextMenu::onThumbnail(const LLUUID &outfit_cat_id)
{
    if (outfit_cat_id.notNull())
    {
        LLSD data(outfit_cat_id);
        LLFloaterReg::showInstance("change_item_thumbnail", data);
    }
}

void LLOutfitContextMenu::onFavorite(const LLUUID& outfit_cat_id)
{
    if (outfit_cat_id.notNull())
    {
        toggle_favorite(outfit_cat_id);
    }
}

void LLOutfitContextMenu::onSave(const LLUUID &outfit_cat_id)
{
    if (outfit_cat_id.notNull())
    {
        LLNotificationsUtil::add("ConfirmOverwriteOutfit", LLSD(), LLSD(),
            [outfit_cat_id](const LLSD &notif, const LLSD &resp)
        {
            S32 opt = LLNotificationsUtil::getSelectedOption(notif, resp);
            if (opt == 0)
            {
                LLAppearanceMgr::getInstance()->onOutfitFolderCreated(outfit_cat_id, true);
            }
        });
    }
}

// <FS:JJ> Outfit folders support
LLContextMenu* LLOutfitFolderContextMenu::createMenu()
{
    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;
    LLUUID selected_id = mUUIDs.front();

    registrar.add("OutfitFolder.Open", boost::bind(&LLOutfitFolderContextMenu::onOpenFolder, this, selected_id));
    registrar.add("OutfitFolder.NewSubfolder", boost::bind(&LLOutfitFolderContextMenu::onNewSubfolder, this, selected_id));
    registrar.add("OutfitFolder.SaveHere", boost::bind(&LLOutfitFolderContextMenu::onSaveHere, this, selected_id));
    registrar.add("OutfitFolder.Rename", boost::bind(&LLOutfitFolderContextMenu::onRenameFolder, this, selected_id));
    registrar.add("OutfitFolder.Delete", boost::bind(&LLOutfitFolderContextMenu::onDeleteFolder, this, selected_id));

    enable_registrar.add("OutfitFolder.OnEnable", boost::bind(&LLOutfitFolderContextMenu::onEnable, this, _2));
    enable_registrar.add("OutfitFolder.OnVisible", boost::bind(&LLOutfitFolderContextMenu::onVisible, this, _2));

    LLContextMenu* menu = createFromFile("menu_outfit_folder.xml");
    if (menu)
    {
        const bool is_root = (selected_id == LLOutfitListBase::getMyOutfitsUUID());
        if (LLMenuItemGL* new_item = menu->findChild<LLMenuItemGL>("new_folder"))
        {
            new_item->setLabel(LLStringExplicit(LLTrans::getString(
                is_root ? "FSOutfitFolderNewFolder" : "FSOutfitFolderNewSubfolder")));
        }
        if (!is_root)
        {
            LLOutfitListBase::populateMoveToFolderMenu(menu->findChildMenuByName("Move to Folder", true), selected_id);
        }
    }
    return menu;
}

bool LLOutfitFolderContextMenu::onEnable(LLSD::String param)
{
    LLUUID folder_id = mUUIDs.front();
    if ("rename_folder" == param)
    {
        return get_is_category_renameable(&gInventory, folder_id);
    }
    else if ("delete_folder" == param)
    {
        return LLOutfitListBase::getCanRemoveOutfitFolder(folder_id);
    }
    return true;
}

bool LLOutfitFolderContextMenu::onVisible(LLSD::String param)
{
    LLUUID folder_id = mUUIDs.front();
    const bool is_root = (folder_id == LLOutfitListBase::getMyOutfitsUUID());
    if ("open_folder" == param)
    {
        return mShowOpenItem && !is_root;
    }
    else if ("not_root" == param)
    {
        return !is_root;
    }
    return true;
}

void LLOutfitFolderContextMenu::onOpenFolder(const LLUUID& folder_id)
{
    if (mOpenCallback && folder_id.notNull())
    {
        mOpenCallback(folder_id);
    }
}

void LLOutfitFolderContextMenu::onNewSubfolder(const LLUUID& folder_id)
{
    LLOutfitListBase::promptCreateFolder(folder_id);
}

void LLOutfitFolderContextMenu::onSaveHere(const LLUUID& folder_id)
{
    if (LLPanelOutfitsInventory* panel = LLPanelOutfitsInventory::findInstance())
    {
        panel->onSaveToFolder(folder_id);
    }
}

void LLOutfitFolderContextMenu::onRenameFolder(const LLUUID& folder_id)
{
    LLOutfitListBase::promptRenameFolder(folder_id);
}

void LLOutfitFolderContextMenu::onDeleteFolder(const LLUUID& folder_id)
{
    LLOutfitListBase::promptDeleteFolder(folder_id);
}

// </FS:JJ>
LLOutfitListGearMenuBase::LLOutfitListGearMenuBase(LLOutfitListBase* olist)
    :   mOutfitList(olist),
        mMenu(NULL)
{
    llassert_always(mOutfitList);

    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;

    registrar.add("Gear.Wear", boost::bind(&LLOutfitListGearMenuBase::onWear, this));
    registrar.add("Gear.TakeOff", boost::bind(&LLOutfitListGearMenuBase::onTakeOff, this));
    registrar.add("Gear.Rename", boost::bind(&LLOutfitListGearMenuBase::onRename, this));
    registrar.add("Gear.Delete", boost::bind(&LLOutfitListBase::removeSelected, mOutfitList));
    registrar.add("Gear.Create", boost::bind(&LLOutfitListGearMenuBase::onCreate, this, _2));

    registrar.add("Gear.WearAdd", boost::bind(&LLOutfitListGearMenuBase::onAdd, this));
    registrar.add("Gear.Save", boost::bind(&LLOutfitListGearMenuBase::onSave, this));
    // <FS:JJ> Outfit folders support
    registrar.add("Gear.NewFolder", boost::bind(&LLOutfitListGearMenuBase::onNewFolder, this));
    // </FS:JJ>

    registrar.add("Gear.Thumbnail", boost::bind(&LLOutfitListGearMenuBase::onThumbnail, this));
    registrar.add("Gear.Favorite", boost::bind(&LLOutfitListGearMenuBase::onFavorite, this));
    registrar.add("Gear.SortByImage", boost::bind(&LLOutfitListGearMenuBase::onChangeSortOrder, this));

    enable_registrar.add("Gear.OnEnable", boost::bind(&LLOutfitListGearMenuBase::onEnable, this, _2));
    enable_registrar.add("Gear.OnVisible", boost::bind(&LLOutfitListGearMenuBase::onVisible, this, _2));

    mMenu = LLUICtrlFactory::getInstance()->createFromFile<LLToggleableMenu>(
        "menu_outfit_gear.xml", gMenuHolder, LLViewerMenuHolderGL::child_registry_t::instance());
    llassert(mMenu);
}

LLOutfitListGearMenuBase::~LLOutfitListGearMenuBase()
{}

void LLOutfitListGearMenuBase::updateItemsVisibility()
{
    onUpdateItemsVisibility();
}

void LLOutfitListGearMenuBase::onUpdateItemsVisibility()
{
    if (!mMenu) return;

    // <FS:JJ> Outfit folders support
    // bool have_selection = getSelectedOutfitID().notNull();
    const bool show_folders = LLOutfitListBase::getShowFolders();
    const LLUUID selected_outfit_id = getSelectedOutfitID();
    const LLUUID move_target_id = selected_outfit_id.notNull()
        ? selected_outfit_id
        : mOutfitList->getSelectedFolderUUID();
    const bool can_move = show_folders && move_target_id.notNull() && move_target_id != LLOutfitListBase::getMyOutfitsUUID();
    if (LLMenuGL* move_menu = mMenu->findChildMenuByName("Move to Folder", true))
    {
        if (can_move)
        {
            LLOutfitListBase::populateMoveToFolderMenu(move_menu, move_target_id);
        }
        else
        {
            move_menu->empty();
        }
    }
    mMenu->setItemVisible("new_folder", show_folders);
    mMenu->setItemVisible("Move to Folder", can_move);

    bool have_selection = selected_outfit_id.notNull();
    // </FS:JJ>
    mMenu->setItemVisible("wear_separator", have_selection);
    mMenu->arrangeAndClear(); // update menu height
}

LLToggleableMenu* LLOutfitListGearMenuBase::getMenu()
{
    return mMenu;
}
const LLUUID& LLOutfitListGearMenuBase::getSelectedOutfitID()
{
    return mOutfitList->getSelectedOutfitUUID();
}

LLViewerInventoryCategory* LLOutfitListGearMenuBase::getSelectedOutfit()
{
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    if (selected_outfit_id.isNull())
    {
        return NULL;
    }

    LLViewerInventoryCategory* cat = gInventory.getCategory(selected_outfit_id);
    return cat;
}

void LLOutfitListGearMenuBase::onWear()
{
    LLViewerInventoryCategory* selected_outfit = getSelectedOutfit();
    if (selected_outfit)
    {
        LLAppearanceMgr::instance().wearInventoryCategory(
            selected_outfit, /*copy=*/ false, /*append=*/ false);
    }
}

void LLOutfitListGearMenuBase::onAdd()
{
    const LLUUID& selected_id = getSelectedOutfitID();

    if (selected_id.notNull())
    {
        LLAppearanceMgr::getInstance()->addCategoryToCurrentOutfit(selected_id);
    }
}

void LLOutfitListGearMenuBase::onSave()
{
    const LLUUID &selected_id = getSelectedOutfitID();
    LLNotificationsUtil::add("ConfirmOverwriteOutfit", LLSD(), LLSD(),
        [selected_id](const LLSD &notif, const LLSD &resp)
    {
        S32 opt = LLNotificationsUtil::getSelectedOption(notif, resp);
        if (opt == 0)
        {
            LLAppearanceMgr::getInstance()->onOutfitFolderCreated(selected_id, true);
        }
    });
}

// <FS:JJ> Outfit folders support
void LLOutfitListGearMenuBase::onNewFolder()
{
    LLOutfitListBase::promptCreateFolder(mOutfitList->getCurrentFolderUUID());
}

// </FS:JJ>
void LLOutfitListGearMenuBase::onTakeOff()
{
    // Take off selected outfit.
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    if (selected_outfit_id.notNull())
    {
        LLAppearanceMgr::instance().takeOffOutfit(selected_outfit_id);
    }
}

void LLOutfitListGearMenuBase::onRename()
{
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    if (selected_outfit_id.notNull())
    {
        LLAppearanceMgr::instance().renameOutfit(selected_outfit_id);
    }
}

void LLOutfitListGearMenuBase::onCreate(const LLSD& data)
{
    LLWearableType::EType type = LLWearableType::getInstance()->typeNameToType(data.asString());
    if (type == LLWearableType::WT_NONE)
    {
        LL_WARNS() << "Invalid wearable type" << LL_ENDL;
        return;
    }

    LLAgentWearables::createWearable(type, true);
}

bool LLOutfitListGearMenuBase::onEnable(LLSD::String param)
{
    // Handle the "Wear - Replace Current Outfit" menu option specially
    // because LLOutfitList::isActionEnabled() checks whether it's allowed
    // to wear selected outfit OR selected items, while we're only
    // interested in the outfit (STORM-183).
    if ("wear" == param)
    {
        return LLAppearanceMgr::instance().getCanReplaceCOF(mOutfitList->getSelectedOutfitUUID());
    }

    return mOutfitList->isActionEnabled(param);
}

bool LLOutfitListGearMenuBase::onVisible(LLSD::String param)
{
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    if (selected_outfit_id.isNull()) // no selection or invalid outfit selected
    {
        return false;
    }
    else if ("favorites_add" == param)
    {
        LLViewerInventoryCategory* cat = gInventory.getCategory(selected_outfit_id);
        return cat && !cat->getIsFavorite();
    }
    else if ("favorites_remove" == param)
    {
        LLViewerInventoryCategory* cat = gInventory.getCategory(selected_outfit_id);
        return cat && cat->getIsFavorite();
    }

    return true;
}

void LLOutfitListGearMenuBase::onThumbnail()
{
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    LLSD data(selected_outfit_id);
    LLFloaterReg::showInstance("change_item_thumbnail", data);
}

void LLOutfitListGearMenuBase::onFavorite()
{
    const LLUUID& selected_outfit_id = getSelectedOutfitID();
    toggle_favorite(selected_outfit_id);
}

void LLOutfitListGearMenuBase::onChangeSortOrder()
{

}

LLOutfitListGearMenu::LLOutfitListGearMenu(LLOutfitListBase* olist)
    : LLOutfitListGearMenuBase(olist)
{}

LLOutfitListGearMenu::~LLOutfitListGearMenu()
{}

void LLOutfitListGearMenu::onUpdateItemsVisibility()
{
    if (!mMenu) return;
    mMenu->setItemVisible("thumbnail", getSelectedOutfitID().notNull());
    mMenu->setItemVisible("favorite", getSelectedOutfitID().notNull());
    mMenu->setItemVisible("sepatator3", false);
    mMenu->setItemVisible("sort_folders_by_name", false);
    LLOutfitListGearMenuBase::onUpdateItemsVisibility();
}

//////////////////// LLOutfitListSortMenu ////////////////////

LLOutfitListSortMenu::LLOutfitListSortMenu(LLOutfitListBase* parent_panel)
    : mPanelHandle(parent_panel->getHandle())
{
    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;

    registrar.add("Sort.Collapse", boost::bind(&LLOutfitListBase::onCollapseAllFolders, parent_panel));
    registrar.add("Sort.Expand", boost::bind(&LLOutfitListBase::onExpandAllFolders, parent_panel));
    registrar.add("Sort.OnSort", boost::bind(&LLOutfitListBase::onChangeSortOrder, parent_panel, _2));
    enable_registrar.add("Sort.OnEnable", boost::bind(&LLOutfitListSortMenu::onEnable, this, _2));

    mMenu = LLUICtrlFactory::getInstance()->createFromFile<LLToggleableMenu>(
        "menu_outfit_list_sort.xml", gMenuHolder, LLViewerMenuHolderGL::child_registry_t::instance());
    llassert(mMenu);
}


LLToggleableMenu* LLOutfitListSortMenu::getMenu()
{
    return mMenu;
}

void LLOutfitListSortMenu::updateItemsVisibility()
{
    onUpdateItemsVisibility();
}

void LLOutfitListSortMenu::onUpdateItemsVisibility()
{
    if (!mMenu) return;
    mMenu->setItemVisible("expand", true);
    mMenu->setItemVisible("collapse", true);
    // <FS:TP> [FIRE-36105] new sort options
    mMenu->setItemVisible("sort_alphabetical", true);
    mMenu->setItemVisible("sort_newest_first", true);
    // </FS:TP>
    mMenu->setItemVisible("sort_favorites_to_top", true);
    mMenu->setItemVisible("show_entire_outfit_in_search", true);
    // <FS:JJ> Outfit folders support
    mMenu->setItemVisible("show_folders", true);
    // </FS:JJ>
}

bool LLOutfitListSortMenu::onEnable(LLSD::String param)
{
    // <FS:TP> [FIRE-36105] sort_order moved up so it's shared by the new
    // "newest_first"/"alphabetical" cases below too
    static LLCachedControl<S32> sort_order(gSavedSettings, "FSOutfitListSortOrder", 0);

    if ("favorites_to_top" == param)
    {
        // static LLCachedControl<S32> sort_order(gSavedSettings, "OutfitListSortOrder", 0);
        // return sort_order == 1;
        return (sort_order & OUTFIT_SORT_FAVORITES_TO_TOP) != 0;
    }
    else if ("newest_first" == param)
    {
        return (sort_order & OUTFIT_SORT_NEWEST_FIRST) != 0;
    }
    else if ("alphabetical" == param)
    {
        // the alphabetical/newest-first choice is mutually exclusive,
        // so "alphabetical" is simply "newest-first is off"
        return (sort_order & OUTFIT_SORT_NEWEST_FIRST) == 0;
    }
    // </FS:TP>
    else if ("show_entire_outfit" == param)
    {
        static LLCachedControl<bool> filter_mode(gSavedSettings, "OutfitListFilterFullList", 1);
        return filter_mode;
    }
    // <FS:JJ> Outfit folders support
    else if ("show_folders" == param)
    {
        return LLOutfitListBase::getShowFolders();
    }
    // </FS:JJ>

    return false;
}


//////////////////// LLOutfitAccordionCtrlTab ////////////////////

LLUIImage* LLOutfitAccordionCtrlTab::sFavoriteIcon;
// <FS:JJ> Outfit folders support
LLUIImage* LLOutfitAccordionCtrlTab::sFolderOpenIcon;
LLUIImage* LLOutfitAccordionCtrlTab::sFolderClosedIcon;
// </FS:JJ>
LLUIColor LLOutfitAccordionCtrlTab::sFgColor;

void LLOutfitAccordionCtrlTab::draw()
{
    LLAccordionCtrlTab::draw();
    // <FS:JJ> Outfit folders support
    drawFolderIcon();
    // </FS:JJ>
    drawFavoriteIcon();
    // <FS:JJ> Outfit folders support
    if (mIsOrgFolder && mDragHoverFrame + 1 >= LLFrameTimer::getFrameCount())
    {
        const S32 indent = getClampedHeaderIndent();
        const S32 h = getHeaderHeight();
        LLRect highlight_rect(indent, getRect().getHeight(), getRect().getWidth(), getRect().getHeight() - h);
        gl_rect_2d(highlight_rect, LLUIColorTable::instance().getColor("OutfitGalleryItemSelected", LLColor4::white), false);
    }
    // </FS:JJ>
}

// <FS:JJ> Outfit folders support
void LLOutfitAccordionCtrlTab::reshape(S32 width, S32 height, bool called_from_parent)
{
    if (mIsOrgFolder)
    {
        const S32 header_h = getHeaderHeight();
        mExpandedHeight = header_h;
        height = header_h;
    }
    LLAccordionCtrlTab::reshape(width, height, called_from_parent);
}

bool LLOutfitAccordionCtrlTab::handleMouseDown(S32 x, S32 y, MASK mask)
{
    const S32 indent = getClampedHeaderIndent();
    if (getHeaderVisible() && x >= indent && y >= (getRect().getHeight() - getHeaderHeight()))
    {
        mDragStartPending = true;
        mDidDrag = false;
        localPointToScreen(x, y, &mDragStartX, &mDragStartY);
        LLToolDragAndDrop::getInstance()->setDragStart(mDragStartX, mDragStartY);
        gFocusMgr.setMouseCapture(this);

        if (LLUICtrl* header = findChild<LLUICtrl>("dd_header"))
        {
            header->setFocus(true);
        }
        return true;
    }
    return LLAccordionCtrlTab::handleMouseDown(x, y, mask);
}

bool LLOutfitAccordionCtrlTab::handleHover(S32 x, S32 y, MASK mask)
{
    if (hasMouseCapture() && mDragStartPending)
    {
        S32 screen_x = 0, screen_y = 0;
        localPointToScreen(x, y, &screen_x, &screen_y);
        if (LLToolDragAndDrop::getInstance()->isOverThreshold(screen_x, screen_y))
        {
            mDragStartPending = false;
            mDidDrag = true;
            gFocusMgr.setMouseCapture(nullptr);
            LLToolDragAndDrop::getInstance()->beginDrag(
                DAD_CATEGORY,
                mFolderID,
                LLToolDragAndDrop::SOURCE_AGENT);
            return LLToolDragAndDrop::getInstance()->handleHover(x, y, mask);
        }
        return true;
    }
    return LLAccordionCtrlTab::handleHover(x, y, mask);
}

bool LLOutfitAccordionCtrlTab::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (hasMouseCapture() && mDragStartPending)
    {
        mDragStartPending = false;
        gFocusMgr.setMouseCapture(nullptr);
        if (!mDidDrag
            && getCollapsible()
            && getHeaderVisible()
            && canOpenClose()
            && x >= getClampedHeaderIndent()
            && y >= (getRect().getHeight() - getHeaderHeight()))
        {
            changeOpenClose(getDisplayChildren());
        }
        mDidDrag = false;
        return true;
    }
    return LLAccordionCtrlTab::handleMouseUp(x, y, mask);
}

bool LLOutfitAccordionCtrlTab::handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                                 EDragAndDropType cargo_type,
                                                 void* cargo_data,
                                                 EAcceptance* accept,
                                                 std::string& tooltip_msg)
{
    if (mIsOrgFolder
        && getVisible()
        && x >= getClampedHeaderIndent()
        && y >= (getRect().getHeight() - getHeaderHeight()))
    {
        if (!drop && !isExpanded())
        {
            const U32 cur_frame = LLFrameTimer::getFrameCount();
            if (!mAutoOpenTimer.getStarted() || mAutoOpenHoverFrame + 2 < cur_frame)
            {
                mAutoOpenTimer.reset();
                mAutoOpenTimer.start();
            }
            else if (mAutoOpenTimer.getElapsedTimeF32() >= OUTFIT_FOLDER_AUTO_OPEN_SEC)
            {
                mAutoOpenTimer.stop();
                changeOpenClose(false);
            }
            mAutoOpenHoverFrame = cur_frame;
        }

        if (cargo_type == DAD_CATEGORY && cargo_data)
        {
            LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
            if (cat && LLOutfitListBase::canMoveCategoryToFolder(cat->getUUID(), mFolderID, tooltip_msg))
            {
                mDragHoverFrame = LLFrameTimer::getFrameCount();
                *accept = ACCEPT_YES_SINGLE;
                if (drop)
                {
                    mAutoOpenTimer.stop();
                    LLOutfitListBase::moveCategoryToFolder(cat->getUUID(), mFolderID);
                }
                return true;
            }
            *accept = ACCEPT_NO;
            return true;
        }
    }
    else
    {
        mAutoOpenTimer.stop();
    }

    return LLAccordionCtrlTab::handleDragAndDrop(x, y, mask, drop, cargo_type, cargo_data, accept, tooltip_msg);
}

void LLOutfitAccordionCtrlTab::setIsOrgFolder(bool is_folder)
{
    mIsOrgFolder = is_folder;
    if (mIsOrgFolder)
    {
        mExpandedHeight = getHeaderHeight();
        setHeaderTitleOffset(20);
    }
}

void LLOutfitAccordionCtrlTab::setDepth(S32 depth)
{
    mDepth = depth;
    setHeaderIndent(llmin(depth * OUTFIT_FOLDER_INDENT_STEP, OUTFIT_FOLDER_INDENT_MAX));
}

void LLOutfitAccordionCtrlTab::setFolderSelected(bool val)
{
    mFolderSelected = val;
    setSelected(val);
    updateTitleColor();
}

void LLOutfitAccordionCtrlTab::setContainsActiveOutfit(bool val)
{
    if (mContainsActiveOutfit == val)
    {
        return;
    }
    mContainsActiveOutfit = val;
    setTitleFontStyle(mContainsActiveOutfit ? "BOLD" : "NORMAL");
    updateTitleColor();
}

void LLOutfitAccordionCtrlTab::setFolderDisplayExpanded(bool expanded)
{
    if (getDisplayChildren() != expanded)
    {
        setDisplayChildren(expanded);
        reshape(getRect().getWidth(), getHeaderHeight(), false);
    }
}

void LLOutfitAccordionCtrlTab::drawFolderIcon()
{
    if (!mIsOrgFolder)
    {
        return;
    }
    LLUIImage* icon = isExpanded() ? sFolderOpenIcon : sFolderClosedIcon;
    if (!icon)
    {
        return;
    }
    const S32 icon_size = 16;
    const S32 indent = getClampedHeaderIndent();
    const S32 h = getHeaderHeight();
    const S32 icon_x = indent + 26;
    const S32 icon_y = getRect().getHeight() - h + (h - icon_size) / 2;
    gl_draw_scaled_image(icon_x, icon_y, icon_size, icon_size, icon->getImage(), UI_VERTEX_COLOR);
}
// </FS:JJ>

bool LLOutfitAccordionCtrlTab::handleToolTip(S32 x, S32 y, MASK mask)
{
    // <FS:Ansariel> Make thumbnail tooltip work properly
    //if (y >= getLocalRect().getHeight() - getHeaderHeight())
    static LLCachedControl<bool> showInventoryThumbnailTooltips(gSavedSettings, "FSShowInventoryThumbnailTooltips");
    // <FS:JJ> Outfit folders support
    // if (showInventoryThumbnailTooltips && y >= getLocalRect().getHeight() - getHeaderHeight())
    if (showInventoryThumbnailTooltips && !mIsOrgFolder && y >= getLocalRect().getHeight() - getHeaderHeight())
    // </FS:JJ>
    {
        LLSD params;
        params["inv_type"] = LLInventoryType::IT_CATEGORY;
        LLViewerInventoryCategory* cat = gInventory.getCategory(mFolderID);
        // <FS:TJ> Make thumbnail tooltip work properly
        if (!cat || cat->getThumbnailUUID().isNull())
        {
            return LLAccordionCtrlTab::handleToolTip(x, y, mask);
        }
        // </FS:TJ>

        if (cat)
        {
            params["thumbnail_id"] = cat->getThumbnailUUID();
        }
        // else consider returning
        params["item_id"] = mFolderID;

        // <FS:Ansariel> Make thumbnail tooltip work properly
        static LLCachedControl<F32> inventoryThumbnailTooltipsDelay(gSavedSettings, "FSInventoryThumbnailTooltipsDelay");
        static LLCachedControl<F32> tooltip_fast_delay(gSavedSettings, "ToolTipFastDelay");
        F32 tooltipDelay = LLToolTipMgr::instance().toolTipVisible() ? tooltip_fast_delay() : inventoryThumbnailTooltipsDelay();
        // </FS:Ansariel>

        LLToolTipMgr::instance().show(LLToolTip::Params()
                                    // <FS:Ansariel> Make thumbnail tooltip work properly
                                    //.message(getToolTip())
                                    .message(gInventory.getCategory(mFolderID)->getName())
                                    .sticky_rect(calcScreenRect())
                                    // <FS:Ansariel> Make thumbnail tooltip work properly
                                    //.delay_time(LLView::getTooltipTimeout())
                                    .delay_time(tooltipDelay)
                                    .create_callback(boost::bind(&LLInspectTextureUtil::createInventoryToolTip, _1))
                                    .create_params(params));
        return true;
    }

    return LLAccordionCtrlTab::handleToolTip(x, y, mask);
}

void LLOutfitAccordionCtrlTab::setFavorite(bool is_favorite)
{
    mIsFavorite = is_favorite;
    updateTitleColor();
}

void LLOutfitAccordionCtrlTab::setOutfitSelected(bool val)
{
    mIsSelected = val;
    setTitleFontStyle(mIsSelected ? "BOLD" : "NORMAL");
    updateTitleColor();
    }

void LLOutfitAccordionCtrlTab::updateTitleColor()
    {
        static LLUICachedControl<bool> highlight_color("InventoryFavoritesColorText", true);
        if (mIsFavorite && highlight_color())
        {
            setTitleColor(LLUIColorTable::instance().getColor("InventoryFavoriteColor"));
        }
    // <FS:JJ> Outfit folders support
    // else if (mIsSelected)
    else if (mIsSelected || mFolderSelected)
    // </FS:JJ>
    {
        setTitleColor(LLUIColorTable::instance().getColor("SelectedOutfitTextColor"));
    }
        else
        {
            setTitleColor(LLUIColorTable::instance().getColor("AccordionHeaderTextColor"));
        }
    }

void LLOutfitAccordionCtrlTab::drawFavoriteIcon()
{
    if (!mIsFavorite)
    {
        return;
    }
    static LLUICachedControl<bool> draw_star("InventoryFavoritesUseStar", true);
    if (!draw_star)
    {
        return;
    }

    const S32 PAD = 2;
    const S32 image_size = 18;

    gl_draw_scaled_image(
        getRect().getWidth() - image_size - PAD, getRect().getHeight() - image_size - PAD,
        image_size, image_size, sFavoriteIcon->getImage(), sFgColor);
}
// EOF
