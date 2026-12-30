/**
 * @file lloutfitslist.h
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

#ifndef LL_LLOUTFITSLIST_H
#define LL_LLOUTFITSLIST_H

#include "llaccordionctrl.h"
#include "llpanel.h"

// newview
#include "llaccordionctrltab.h"
#include "llinventorymodel.h"
#include "lllistcontextmenu.h"
#include "llpanelappearancetab.h"
#include "lltoggleablemenu.h"
#include "llviewermenu.h"

class LLOutfitAccordionCtrlTab;
// <FS:JJ> Outfit folders support
class LLOutfitsList;
// </FS:JJ>
class LLInventoryCategoriesObserver;
class LLOutfitListGearMenuBase;
class LLOutfitListSortMenuBase;
// <FS:JJ> Outfit folders support
class LLOutfitFolderContextMenu;
// </FS:JJ>
class LLWearableItemsList;
class LLListContextMenu;
// <FS:JJ> Outfit folders support
class LLMenuGL;
// </FS:JJ>
class LLTextBox;

/**
 * @class LLOutfitTabNameComparator
 *
 * Comparator of outfit tabs.
 */
class LLOutfitTabNameComparator : public LLAccordionCtrl::LLTabComparator
{
    LOG_CLASS(LLOutfitTabNameComparator);

public:
    LLOutfitTabNameComparator() {};
    virtual ~LLOutfitTabNameComparator() {};

    /*virtual*/ bool compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const;
};

class LLOutfitTabFavComparator : public LLAccordionCtrl::LLTabComparator
{
    LOG_CLASS(LLOutfitTabFavComparator);

public:
    LLOutfitTabFavComparator() {};
    virtual ~LLOutfitTabFavComparator() {};

    /*virtual*/ bool compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const;
};

// <FS:TP> [FIRE-36105] Add date-based outfit sort comparators
/**
 * @class LLOutfitTabDateComparator
 *
 * Comparator of outfit tabs sorting newest-created outfit first.
 */
class LLOutfitTabDateComparator : public LLAccordionCtrl::LLTabComparator
{
    LOG_CLASS(LLOutfitTabDateComparator);

public:
    LLOutfitTabDateComparator() = default;
    virtual ~LLOutfitTabDateComparator() = default;

    /*virtual*/ bool compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const;
};

/**
 * @class LLOutfitTabFavDateComparator
 *
 * Comparator of outfit tabs: favorites first, newest-created first within
 * each group.
 */
class LLOutfitTabFavDateComparator : public LLAccordionCtrl::LLTabComparator
{
    LOG_CLASS(LLOutfitTabFavDateComparator);

public:
    LLOutfitTabFavDateComparator() = default;
    virtual ~LLOutfitTabFavDateComparator() = default;

    /*virtual*/ bool compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const;
};
// </FS:TP>

// <FS:JJ> Outfit folders support
/**
 * @class LLOutfitTreeTabComparator
 *
 * Wraps an outfit comparator with hierarchical tree-path comparison so
 * organization subfolders stay grouped with their descendants and sort
 * before sibling outfits.
 */
class LLOutfitTreeTabComparator : public LLAccordionCtrl::LLTabComparator
{
    LOG_CLASS(LLOutfitTreeTabComparator);

public:
    // <FS:Trish> Order siblings by their own tabs
    // Returns the tab showing the given category, or nullptr if it has none.
    typedef std::function<const LLOutfitAccordionCtrlTab*(const LLUUID&)> tab_lookup_t;
    // </FS:Trish>

    LLOutfitTreeTabComparator() = default;
    virtual ~LLOutfitTreeTabComparator() = default;

    // <FS:Trish> Order siblings by their own tabs; the root id is set separately before each sort
    // void configure(const LLAccordionCtrl::LLTabComparator* outfit_comp, bool show_folders, bool favorites_to_top, const LLUUID& root_id)
    void configure(const LLAccordionCtrl::LLTabComparator* outfit_comp, bool show_folders, bool favorites_to_top, tab_lookup_t tab_lookup)
    {
        mOutfitComparator = outfit_comp;
        mShowFolders = show_folders;
        mFavoritesToTop = favorites_to_top;
        // mRootID = root_id;
        mTabLookup = std::move(tab_lookup);
    }

    void setRootID(const LLUUID& root_id) { mRootID = root_id; }
    // </FS:Trish>

    /*virtual*/ bool compare(const LLAccordionCtrlTab* tab1, const LLAccordionCtrlTab* tab2) const;

private:
    const LLAccordionCtrl::LLTabComparator* mOutfitComparator = nullptr;
    bool mShowFolders = true;
    bool mFavoritesToTop = false;
    LLUUID mRootID;
    tab_lookup_t mTabLookup; // <FS:Trish/> Order siblings by their own tabs
};

// </FS:JJ>
class LLOutfitListBase : public LLPanelAppearanceTab
{
public:
    typedef std::function<void(const LLUUID&)>           selection_change_callback_t;
    typedef boost::signals2::signal<void(const LLUUID&)> selection_change_signal_t;

    LLOutfitListBase();
    virtual ~LLOutfitListBase();

    /*virtual*/ bool postBuild();
    /*virtual*/ void onOpen(const LLSD& info);

    void refreshList(const LLUUID& category_id);
    void computeDifference(const LLInventoryModel::cat_array_t& vcats, uuid_vec_t& vadded, uuid_vec_t& vremoved);
    // highlights currently worn outfit in list and unhighlights previously worn
    void highlightBaseOutfit();
    void ChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id);


    virtual void getCurrentCategories(uuid_vec_t& vcur) = 0;
    // <FS:JJ> Outfit folders support
    virtual void collectReclassifiedCategories(uuid_vec_t& reclassified) const {}
    virtual bool reclassifyCategory(const LLUUID& cat_id) { return false; }
    // </FS:JJ>
    virtual void updateAddedCategory(LLUUID cat_id) = 0;
    virtual void updateRemovedCategory(LLUUID cat_id) = 0;
    virtual void updateChangedCategoryName(LLViewerInventoryCategory *cat, std::string name) = 0;

    /*
     * Optional hook for derived classes to perform additional processing.
     * This is called by the outfit list update logic after the core
     * bookkeeping for an outfit has been handled.
     *
     * @return true if update processing should continue,
     *         false if no additional work is required.
     *         The base implementation returns false.
     */
    virtual bool updateOneOutfit() { return false; };
    virtual void sortOutfits();
    virtual void arrange() {} // <FS:Ansariel> Arrange accordions after all have been added

    void removeSelected();
    void setSelectedOutfitByUUID(const LLUUID& outfit_uuid);
    const LLUUID& getSelectedOutfitUUID() const { return mSelectedOutfitUUID; }
    // <FS:JJ> Outfit folders support
    virtual const LLUUID& getSelectedFolderUUID() const { return LLUUID::null; }
    virtual LLUUID getCurrentFolderUUID() const;
    // </FS:JJ>
    boost::signals2::connection setSelectionChangeCallback(selection_change_callback_t cb);
    void outfitRightClickCallBack(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id);

    // <FS:JJ> Outfit folders support
    // Shared helpers for My Outfits organization subfolders (FT_NONE)
    static LLUUID getMyOutfitsUUID();
    static bool isOutfitFolder(const LLViewerInventoryCategory* cat);
    static bool isOutfitSubfolder(const LLViewerInventoryCategory* cat);
    static bool isUnderMyOutfits(const LLUUID& cat_id);
    static void buildAncestorPath(const LLUUID& cat_id, const LLUUID& root_id, uuid_vec_t& path);
    static S32  getFolderDepth(const LLUUID& cat_id, const LLUUID& root_id);
    static std::string getFolderPathLabel(const LLUUID& cat_id, const LLUUID& root_id);
    static void countFolderContents(const LLUUID& folder_id, S32& out_outfits, S32& out_subfolders);
    static bool isFolderKnownEmpty(const LLUUID& folder_id);
    static bool areSubfoldersComplete(const LLUUID& folder_id);
    static bool canMoveCategoryToFolder(const LLUUID& src_cat_id, const LLUUID& dest_folder_id, std::string& tooltip_msg);
    static bool moveCategoryToFolder(const LLUUID& src_cat_id, const LLUUID& dest_folder_id);
    static bool getCanRemoveOutfitFolder(const LLUUID& folder_id);
    static void promptCreateFolder(const LLUUID& parent_id, const LLUUID& move_cat_id = LLUUID::null);
    static void promptRenameFolder(const LLUUID& folder_id);
    static void promptDeleteFolder(const LLUUID& folder_id);
    static void populateMoveToFolderMenu(LLMenuGL* menu, const LLUUID& src_cat_id);
    static bool getShowFolders();

    // </FS:JJ>
    void onAction(const LLSD& userdata);
    virtual bool isActionEnabled(const LLSD& userdata);
    virtual void performAction(std::string action);
    virtual bool hasItemSelected() = 0;
    virtual bool canWearSelected() = 0;

    virtual void deselectOutfit(const LLUUID& category_id);

    void signalSelectionOutfitUUID(const LLUUID& category_id);

    void collapseAllFolders();
    virtual void onCollapseAllFolders() = 0;

    void expandAllFolders();
    virtual void onExpandAllFolders() = 0;

    virtual bool getHasExpandableFolders() = 0;

    virtual void onChangeSortOrder(const LLSD& userdata) = 0;

    virtual void updateMenuItemsVisibility();
    virtual LLToggleableMenu* getGearMenu();
    virtual bool getTrashMenuVisible() { return true; };

    // <FS:Ansariel> Show avatar complexity in appearance floater
    void updateAvatarComplexity(U32 complexity);

protected:
    void observerCallback(const LLUUID& category_id);
    virtual LLOutfitListGearMenuBase* createGearMenu() = 0;
    virtual void onHighlightBaseOutfit(LLUUID base_id, LLUUID prev_id) = 0;
    virtual void onSetSelectedOutfitByUUID(const LLUUID& outfit_uuid) = 0;
    virtual void onOutfitRightClick(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id) = 0;
    void onOutfitsRemovalConfirmation(const LLSD& notification, const LLSD& response);
    virtual void onChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id) = 0;

    // <FS:JJ> Outfit folders support
    // bool isOutfitFolder(LLViewerInventoryCategory* cat) const;
    //
    // </FS:JJ>
    void startIdleLoop(const LLUUID cat_id);
    static void onIdle(void* userdata);
    void onIdleRefreshList();

    struct
    {
        LLUUID                      CategoryUUID;
        uuid_vec_t                  Added;
        uuid_vec_t                  Removed;
        // <FS:JJ> Outfit folders support
        uuid_vec_t                  Reclassified;
        // </FS:JJ>
        uuid_vec_t::const_iterator  AddedIterator;
        uuid_vec_t::const_iterator  RemovedIterator;
        // <FS:JJ> Outfit folders support
        uuid_vec_t::const_iterator  ReclassifiedIterator;
        // </FS:JJ>
    } mRefreshListState;
    std::set<LLUUID>                mChangedItems;
    std::set<LLUUID>                mPendingOutfitRefreshes;

    bool                            mIsInitialized;
    LLInventoryCategoriesObserver*  mCategoriesObserver;
    LLUUID                          mSelectedOutfitUUID;
    // id of currently highlited outfit
    LLUUID                          mHighlightedOutfitUUID;
    selection_change_signal_t       mSelectionChangeSignal;
    LLListContextMenu*              mOutfitMenu;
    LLOutfitListGearMenuBase*       mGearMenu;
    boost::signals2::connection     mGearMenuConnection;
    // <FS:Ansariel> Show avatar complexity in appearance floater
    LLTextBox*                      mAvatarComplexityLabel;
};

//////////////////////////////////////////////////////////////////////////

class LLOutfitContextMenu : public LLListContextMenu
{
public:

    LLOutfitContextMenu(LLOutfitListBase* outfit_list)
        : LLListContextMenu(),
        mOutfitList(outfit_list)
    {}
protected:
    /* virtual */ LLContextMenu* createMenu();

    bool onEnable(LLSD::String param);
    bool onVisible(LLSD::String param);

    static void editOutfit();

    static void renameOutfit(const LLUUID& outfit_cat_id);

    void onThumbnail(const LLUUID &outfit_cat_id);
    void onFavorite(const LLUUID& outfit_cat_id);
    void onSave(const LLUUID &outfit_cat_id);

private:
    LLOutfitListBase*   mOutfitList;
};

// <FS:JJ> Outfit folders support
class LLOutfitFolderContextMenu : public LLListContextMenu
{
public:
    typedef std::function<void(const LLUUID&)> open_folder_callback_t;

    LLOutfitFolderContextMenu(LLOutfitListBase* outfit_list, bool show_open_item = false, open_folder_callback_t open_cb = nullptr)
        : LLListContextMenu(),
          mOutfitList(outfit_list),
          mShowOpenItem(show_open_item),
          mOpenCallback(open_cb)
    {}

protected:
    /* virtual */ LLContextMenu* createMenu();

    bool onEnable(LLSD::String param);
    bool onVisible(LLSD::String param);
    void onOpenFolder(const LLUUID& folder_id);
    void onNewSubfolder(const LLUUID& folder_id);
    void onSaveHere(const LLUUID& folder_id);
    void onRenameFolder(const LLUUID& folder_id);
    void onDeleteFolder(const LLUUID& folder_id);

private:
    LLOutfitListBase*       mOutfitList;
    bool                    mShowOpenItem;
    open_folder_callback_t  mOpenCallback;
};

// </FS:JJ>
class LLOutfitListGearMenuBase
{
public:
    LLOutfitListGearMenuBase(LLOutfitListBase* olist);
    virtual ~LLOutfitListGearMenuBase();

    void updateItemsVisibility();

    LLToggleableMenu* getMenu();

protected:
    virtual void onUpdateItemsVisibility();
    virtual void onThumbnail();
    virtual void onFavorite();
    virtual void onChangeSortOrder();

    const LLUUID& getSelectedOutfitID();

    LLOutfitListBase*       mOutfitList;
    LLToggleableMenu*       mMenu;
private:

    LLViewerInventoryCategory* getSelectedOutfit();

    void onWear();
    void onAdd();
    void onTakeOff();
    void onRename();
    void onSave();
    // <FS:JJ> Outfit folders support
    void onNewFolder();
    // </FS:JJ>
    void onCreate(const LLSD& data);
    bool onEnable(LLSD::String param);
    bool onVisible(LLSD::String param);
};

class LLOutfitListSortMenu
{
public:
    LLOutfitListSortMenu(LLOutfitListBase* parent_panel);

    LLToggleableMenu* getMenu();
    void updateItemsVisibility();

private:
    void onUpdateItemsVisibility();
    bool onEnable(LLSD::String param);

    LLToggleableMenu* mMenu;
    LLHandle<LLPanel> mPanelHandle;
};


class LLOutfitListGearMenu : public LLOutfitListGearMenuBase
{
public:
    LLOutfitListGearMenu(LLOutfitListBase* olist);
    virtual ~LLOutfitListGearMenu();

protected:
    /*virtual*/ void onUpdateItemsVisibility();
};

class LLOutfitAccordionCtrlTab : public LLAccordionCtrlTab
{
public:
    struct Params : public LLInitParam::Block<Params, LLAccordionCtrlTab::Params>
    {
        Optional<LLUUID> cat_id;
        Params() : cat_id("cat_id") {}
    };

    virtual void draw();
    virtual bool handleToolTip(S32 x, S32 y, MASK mask);
    // <FS:JJ> Outfit folders support
    virtual void reshape(S32 width, S32 height, bool called_from_parent = true);
    virtual bool handleMouseDown(S32 x, S32 y, MASK mask);
    virtual bool handleHover(S32 x, S32 y, MASK mask);
    virtual bool handleMouseUp(S32 x, S32 y, MASK mask);
    virtual bool handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                   EDragAndDropType cargo_type,
                                   void* cargo_data,
                                   EAcceptance* accept,
                                   std::string& tooltip_msg);
    // </FS:JJ>

    void setFavorite(bool is_favorite);
    bool getFavorite() const { return mIsFavorite; }
    LLUUID getFolderID() const { return mFolderID; }
    void setOutfitSelected(bool val);
    U32 getFilterGeneration() const { return mFilterGeneration; }
    void setFilterGeneration(U32 generation) { mFilterGeneration = generation; }

    // <FS:JJ> Outfit folders support
    void setIsOrgFolder(bool is_folder);
    bool isOrgFolder() const { return mIsOrgFolder; }
    void setDepth(S32 depth);
    S32  getDepth() const { return mDepth; }
    void setFolderBaseName(const std::string& name) { mFolderBaseName = name; }
    const std::string& getFolderBaseName() const { return mFolderBaseName; }
    void setOwnerList(LLOutfitsList* owner) { mOwnerList = owner; }
    void setFolderSelected(bool val);
    void setContainsActiveOutfit(bool val);
    void setFolderDisplayExpanded(bool expanded);

    // </FS:JJ>
    static LLUIImage* sFavoriteIcon;
    // <FS:JJ> Outfit folders support
    static LLUIImage* sFolderOpenIcon;
    static LLUIImage* sFolderClosedIcon;
    // </FS:JJ>
    static LLUIColor sFgColor;

 protected:
    LLOutfitAccordionCtrlTab(const LLOutfitAccordionCtrlTab::Params &p)
        : LLAccordionCtrlTab(p),
          mFolderID(p.cat_id)
    // <FS:JJ> Outfit folders support
    {
        mAutoOpenTimer.stop();
    }
    // </FS:JJ>
    friend class LLUICtrlFactory;

    void updateTitleColor();
    void drawFavoriteIcon();
    // <FS:JJ> Outfit folders support
    void drawFolderIcon();
    // </FS:JJ>

    LLUUID mFolderID;
    // <FS:JJ> Outfit folders support
    LLOutfitsList* mOwnerList = nullptr;
    std::string mFolderBaseName;
    // </FS:JJ>
    bool mIsFavorite = false;
    bool mIsSelected = false;
    // <FS:JJ> Outfit folders support
    // U32 mFilterGeneration = 0;
    bool mIsOrgFolder = false;
    bool mFolderSelected = false;
    bool mContainsActiveOutfit = false;
    bool mDragStartPending = false;
    bool mDidDrag = false;
    S32  mDragStartX = 0;
    S32  mDragStartY = 0;
    S32  mDepth = 0;
    U32  mDragHoverFrame = 0;
    U32  mAutoOpenHoverFrame = 0;
    U32  mFilterGeneration = 0;
    LLFrameTimer mAutoOpenTimer;
    // </FS:JJ>
};
  /**
 * @class LLOutfitsList
 *
 * A list of agents's outfits from "My Outfits" inventory category
 * which displays each outfit in an accordion tab with a flat list
 * of items inside it.
 *
 * Starts fetching necessary inventory content on first opening.
 */
class LLOutfitsList : public LLOutfitListBase
{
public:

    LLOutfitsList();
    virtual ~LLOutfitsList();

    /*virtual*/ bool postBuild();
    // <FS:JJ> Outfit folders support
    /*virtual*/ bool handleKeyHere(KEY key, MASK mask);
    /*virtual*/ bool handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                       EDragAndDropType cargo_type,
                                       void* cargo_data,
                                       EAcceptance* accept,
                                       std::string& tooltip_msg);
    /*virtual*/ bool handleRightMouseDown(S32 x, S32 y, MASK mask);
    // </FS:JJ>
    void initComparator();

    // <FS:JJ> Outfit folders support
    void selectOrgFolder(const LLUUID& folder_id);
    void onOrgFolderToggled(const LLUUID& folder_id, bool is_expanded);
    /*virtual*/ const LLUUID& getSelectedFolderUUID() const { return mSelectedFolderUUID; }
    /*virtual*/ LLUUID getCurrentFolderUUID() const;

    // </FS:JJ>
    /*virtual*/ void onOpen(const LLSD& info);


    //virtual void refreshList(const LLUUID& category_id);

    /*virtual*/ void updateAddedCategory(LLUUID cat_id);
    /*virtual*/ void updateRemovedCategory(LLUUID cat_id);

    // highlits currently worn outfit tab text and unhighlights previously worn
    /*virtual*/ void onHighlightBaseOutfit(LLUUID base_id, LLUUID prev_id);

    //void performAction(std::string action);


    /*virtual*/ void onFilterSubStringChanged(const std::string& new_string, const std::string& old_string);

    /*virtual*/ void getSelectedItemsUUIDs(uuid_vec_t& selected_uuids) const;

    // Collects selected items from all selected lists and wears them(if possible- adds, else replaces)
    void wearSelectedItems();

    /**
     * Returns true if there is a selection inside currently selected outfit
     */
    /*virtual*/ bool hasItemSelected();

    /**
    Collapses all outfit accordions.
    */
    /*virtual*/ void onCollapseAllFolders();
    /**
    Expands all outfit accordions.
    */
    void onExpandAllFolders();

    /*virtual*/ bool getHasExpandableFolders() { return true; }

    /*virtual*/ void onChangeSortOrder(const LLSD& userdata);
    virtual LLToggleableMenu* getSortMenu();
    void updateMenuItemsVisibility();

protected:
    LLOutfitListGearMenuBase* createGearMenu();

private:

    /**
     * Wrapper for LLCommonUtils::computeDifference. @see LLCommonUtils::computeDifference
     */
    //void computeDifference(const LLInventoryModel::cat_array_t& vcats, uuid_vec_t& vadded, uuid_vec_t& vremoved);

    void getCurrentCategories(uuid_vec_t& vcur);
    // <FS:JJ> Outfit folders support
    /*virtual*/ void collectReclassifiedCategories(uuid_vec_t& reclassified) const;
    /*virtual*/ bool reclassifyCategory(const LLUUID& cat_id);
    // </FS:JJ>

    /**
     * Updates tab displaying outfit identified by category_id.
     */
    /*virtual*/ void updateChangedCategoryName(LLViewerInventoryCategory *cat, std::string name);

    /*virtual*/ void sortOutfits();
    /*virtual*/ void arrange(); // <FS:Ansariel> Arrange accordions after all have been added
    // <FS:JJ> Outfit folders support
    void refreshHierarchy();
    void updateActiveOutfitFolderHighlight();
    void updateFolderCountsAndLabels();
    void updateFolderVisibility();
    void handleShowFoldersChanged();
    void clearOrgFolderSelection();
    void expandAncestorFolders(const LLUUID& cat_id);
    // </FS:JJ>

    // <FS:TP> [FIRE-36105] Resort the accordion when a tracked outfit's
    // contents change, not just when the outfit tab is first added (see
    // updateAddedCategory() / onOutfitItemsChanged() in the .cpp)
    void onOutfitItemsChanged(const LLUUID& cat_id);
    /*virtual*/ void draw();
    bool mResortNeeded{ false };
    // </FS:TP>

    /*virtual*/ void onSetSelectedOutfitByUUID(const LLUUID& outfit_uuid);

    /**
     * Resets previous selection and stores newly selected list and outfit id.
     */
    /*virtual*/ void onChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id);

    /**
     *Resets items selection inside outfit
     */
    void resetItemSelection(LLWearableItemsList* list, const LLUUID& category_id);

    /**
     * Removes the outfit from selection.
     */
    /*virtual*/ void deselectOutfit(const LLUUID& category_id);

    /**
     * Try restoring selection for a temporary hidden tab.
     *
     * A tab may be hidden if it doesn't match current filter.
     */
    void restoreOutfitSelection(LLOutfitAccordionCtrlTab* tab, const LLUUID& category_id);

    /**
     * Called upon list refresh event to update tab visibility depending on
     * the results of applying filter to the title and list items of the tab.
     */
    void onRefreshComplete(LLUICtrl* ctrl, LLOutfitAccordionCtrlTab* tab);

    /**
     * Applies filter to the given tab
     *
     * @see applyFilter()
     */
    void applyFilterToTab(const LLUUID& category_id, LLOutfitAccordionCtrlTab* tab, const std::string& filter_substring);

    /**
     * Returns true if all selected items can be worn.
     */
    bool canWearSelected();

    void onWearableItemsListRightClick(LLUICtrl* ctrl, S32 x, S32 y);
    void onCOFChanged();

    void onListSelectionChange(LLUICtrl* ctrl);

    /*virtual*/ void onOutfitRightClick(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id);

    static void onOutfitRename(const LLSD& notification, const LLSD& response);

    void handleInvFavColorChange();

    // <FS:Ansariel> FIRE-22484: Double-click wear in outfits list
    void onDoubleClick(LLWearableItemsList* list);

    //LLInventoryCategoriesObserver*    mCategoriesObserver;

    LLAccordionCtrl*                mAccordion;
    LLPanel*                        mListCommands;

    typedef std::map<LLUUID, LLWearableItemsList*>      wearables_lists_map_t;
    typedef wearables_lists_map_t::value_type           wearables_lists_map_value_t;
    wearables_lists_map_t           mSelectedListsMap;

    typedef std::map<LLUUID, LLOutfitAccordionCtrlTab*>       outfits_map_t;
    typedef outfits_map_t::value_type                   outfits_map_value_t;
    outfits_map_t                   mOutfitsMap;
    // <FS:JJ> Outfit folders support
    outfits_map_t                   mFoldersMap;
    uuid_set_t                      mCollapsedFolders;
    LLUUID                          mSelectedFolderUUID;
    LLOutfitFolderContextMenu*      mFolderMenu = nullptr;
    LLOutfitTreeTabComparator       mTreeComparator;
    // </FS:JJ>

    // IDs of original items which are worn and linked in COF.
    // Used to monitor COF changes for updating items worn state. See EXT-8636.
    uuid_vec_t                      mCOFLinkedItems;

    LLOutfitListSortMenu*         mSortMenu;

    //bool                          mIsInitialized;
    /**
     * True if there is a selection inside currently selected outfit
     */
    bool                            mItemSelected;

    boost::signals2::connection                   mSavedSettingInvFavColor;
    // <FS:JJ> Outfit folders support
    boost::signals2::connection                   mSavedSettingShowFolders;
    // </FS:JJ>
};

#endif //LL_LLOUTFITSLIST_H
