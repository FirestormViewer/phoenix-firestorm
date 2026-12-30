/**
 * @file lloutfitgallery.cpp
 * @author Pavlo Kryvych
 * @brief Visual gallery of agent's outfits for My Appearance side panel
 *
 * $LicenseInfo:firstyear=2015&license=viewerlgpl$
 * Second Life Viewer Source Code
 * Copyright (C) 2015, Linden Research, Inc.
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

#include "llviewerprecompiledheaders.h" // must be first include
#include "lloutfitgallery.h"

// llcommon
#include "llcommonutils.h"
#include "llfilesystem.h"

#include "llaccordionctrltab.h"
#include "llappearancemgr.h"
#include "llerror.h"
#include "llfilepicker.h"
#include "llfloaterperms.h"
#include "llfloaterreg.h"
#include "llfloatersimplesnapshot.h"
#include "llimagedimensionsinfo.h"
#include "llinventoryfunctions.h"
#include "llinventorymodel.h"
#include "lllocalbitmaps.h"
#include "llnotificationsutil.h"
#include "llpaneloutfitsinventory.h"
#include "lltabcontainer.h"
#include "lltexturectrl.h"
#include "lltrans.h"
#include "llviewercontrol.h"
#include "llviewermenufile.h"
#include "llviewertexturelist.h"
#include "llwearableitemslist.h"

// <FS:JJ> Outfit folders support
#include "llbutton.h"
#include "llcallbacklist.h"
#include "llfocusmgr.h"
#include "llframetimer.h"
#include "llresmgr.h"
#include "lltooldraganddrop.h"
// </FS:JJ>

static LLPanelInjector<LLOutfitGallery> t_outfit_gallery("outfit_gallery");

// The maximum resolution at which to load the outfit photo. If the given
// texture has a higher resolution, tell the texture streaming system to
// only load the resolution needed. An in-world object may request to load
// the texture at a higher resolution, but that won't affect textures
// loaded with LLViewerTexture::FETCHED_TEXTURE. (see
// LLOutfitGalleryItem::setImageAssetId and also
// LLViewerTexture::LOD_TEXTURE)
#define MAX_OUTFIT_PHOTO_LOAD_WIDTH 256
#define MAX_OUTFIT_PHOTO_LOAD_HEIGHT 256

const S32 GALLERY_ITEMS_PER_ROW_MIN = 2;
// <FS:JJ> Outfit folders support
const S32 GALLERY_NAV_BAR_HEIGHT = 26;

// Breadcrumb button that navigates on click and accepts dropped outfits/subfolders.
class LLGalleryBreadcrumbButton : public LLButton
{
public:
    struct Params : public LLInitParam::Block<Params, LLButton::Params>
    {};

    LLGalleryBreadcrumbButton(const Params& p)
        : LLButton(p)
    {}

    void setFolderID(const LLUUID& id) { mFolderID = id; }

    /*virtual*/ void draw()
    {
        LLButton::draw();
        if (mDragHoverFrame + 1 >= LLFrameTimer::getFrameCount())
        {
            gl_rect_2d(getLocalRect(), LLUIColorTable::instance().getColor("OutfitGalleryItemSelected", LLColor4::white), false);
        }
    }

    /*virtual*/ bool handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                       EDragAndDropType cargo_type,
                                       void* cargo_data,
                                       EAcceptance* accept,
                                       std::string& tooltip_msg)
    {
        if (cargo_type == DAD_CATEGORY && cargo_data && mFolderID.notNull())
        {
            LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
            if (cat && LLOutfitListBase::canMoveCategoryToFolder(cat->getUUID(), mFolderID, tooltip_msg))
            {
                mDragHoverFrame = LLFrameTimer::getFrameCount();
                *accept = ACCEPT_YES_SINGLE;
                if (drop)
                {
                    LLOutfitListBase::moveCategoryToFolder(cat->getUUID(), mFolderID);
                }
                return true;
            }
            *accept = ACCEPT_NO;
            return true;
        }
        return LLButton::handleDragAndDrop(x, y, mask, drop, cargo_type, cargo_data, accept, tooltip_msg);
    }

private:
    LLUUID mFolderID;
    U32 mDragHoverFrame = 0;
};
// </FS:JJ>

LLOutfitGallery::LLOutfitGallery(const LLOutfitGallery::Params& p)
    : LLOutfitListBase(),
      mScrollPanel(NULL),
      mGalleryPanel(NULL),
      mLastRowPanel(NULL),
      mGalleryCreated(false),
      mRowCount(0),
      mItemsAddedCount(0),
      mOutfitLinkPending(NULL),
      mOutfitRenamePending(NULL),
      mSnapshotFolderID(NULL),
      mRowPanelHeight(p.row_panel_height),
      mVerticalGap(p.vertical_gap),
      mHorizontalGap(p.horizontal_gap),
      mItemWidth(p.item_width),
      mItemHeight(p.item_height),
      mItemHorizontalGap(p.item_horizontal_gap),
      mItemsInRow(p.items_in_row),
      mRowPanWidthFactor(p.row_panel_width_factor),
      mGalleryWidthFactor(p.gallery_width_factor),
      mTextureSelected(NULL),
      mSortMenu(nullptr)
{
    updateGalleryWidth();

    LLControlVariable* ctrl = gSavedSettings.getControl("InventoryFavoritesColorText");
    if (ctrl)
    {
        mSavedSettingInvFavColor = ctrl->getSignal()->connect(boost::bind(&LLOutfitGallery::handleInvFavColorChange, this));
    }
    // <FS:JJ> Outfit folders support
    LLControlVariable* show_folders_ctrl = gSavedSettings.getControl("FSOutfitsShowFolders");
    if (show_folders_ctrl)
    {
        mSavedSettingShowFolders = show_folders_ctrl->getSignal()->connect(boost::bind(&LLOutfitGallery::handleShowFoldersChanged, this));
    }
    // </FS:JJ>
}

LLOutfitGallery::Params::Params()
    // <FS:JJ> Outfit folders support
    // : row_panel_height("row_panel_height", 180),
    : row_panel_height("row_panel_height", 190),
    // </FS:JJ>
      vertical_gap("vertical_gap", 10),
      horizontal_gap("horizontal_gap", 10),
      item_width("item_width", 150),
      // <FS:JJ> Outfit folders support
      // item_height("item_height", 175),
      item_height("item_height", 184),
      // </FS:JJ>
      item_horizontal_gap("item_horizontal_gap", 16),
      items_in_row("items_in_row", GALLERY_ITEMS_PER_ROW_MIN),
      row_panel_width_factor("row_panel_width_factor", 166),
      gallery_width_factor("gallery_width_factor", 163)
{
    addSynonym(row_panel_height, "row_height");
}

const LLOutfitGallery::Params& LLOutfitGallery::getDefaultParams()
{
    return LLUICtrlFactory::getDefaultParams<LLOutfitGallery>();
}

bool LLOutfitGallery::postBuild()
{
    bool rv = LLOutfitListBase::postBuild();
    mScrollPanel = getChild<LLScrollContainer>("gallery_scroll_panel");
    mMessageTextBox = getChild<LLTextBox>("no_outfits_txt");
    // <FS:JJ> Outfit folders support
    mFolderNavPanel = findChild<LLPanel>("folder_nav_panel");
    mUpBtn = findChild<LLButton>("gallery_up_btn");
    mBreadcrumbsPanel = findChild<LLPanel>("gallery_breadcrumbs_panel");
    mNewFolderBtn = findChild<LLButton>("gallery_new_folder_btn");
    if (mUpBtn)
    {
        mUpBtn->setCommitCallback([this](LLUICtrl*, const LLSD&) { navigateUp(); });
    }
    if (mNewFolderBtn)
    {
        mNewFolderBtn->setCommitCallback([this](LLUICtrl*, const LLSD&)
        {
            promptCreateFolder(getCurrentFolderUUID());
        });
    }
    // </FS:JJ>
    mOutfitGalleryMenu = new LLOutfitGalleryContextMenu(this);
    // <FS:JJ> Outfit folders support
    mFolderMenu = new LLOutfitFolderContextMenu(this, true,
        [this](const LLUUID& folder_id) { navigateToFolder(folder_id); });
    updateNavBarLayout();
    // </FS:JJ>
    return rv;
}

void LLOutfitGallery::onOpen(const LLSD& info)
{
    // <FS:JJ> Outfit folders support
    ensureValidCurrentFolder();
    // </FS:JJ>
    LLOutfitListBase::onOpen(info);
    if (!mGalleryCreated)
    {
        // <FS:JJ> Outfit folders support
        // uuid_vec_t cats;
        // getCurrentCategories(cats);
        // int n = static_cast<int>(cats.size());
        // buildGalleryPanel(n);
        // mScrollPanel->addChild(mGalleryPanel);
        // for (int i = 0; i < n; i++)
        // {
        //     addToGallery(getItem(cats[i]));
        // }
        // reArrangeRows();
        // mGalleryCreated = true;
        buildGalleryPanel(0);
        mScrollPanel->addChild(mGalleryPanel);
        mGalleryCreated = true;
        reArrangeRows();
    }
    else
    {
        updateNavBarLayout();
        rebuildBreadcrumbs();
        // </FS:JJ>
    }
}

void LLOutfitGallery::draw()
{
    LLPanel::draw();
    if (mGalleryCreated)
    {
        updateRowsIfNeeded();
    }
}

bool LLOutfitGallery::handleKeyHere(KEY key, MASK mask)
{
    bool handled = false;
    switch (key)
    {
        // <FS:JJ> Outfit folders support
//        case KEY_RETURN:
//            // Open selected items if enter key hit on the inventory panel
//            if (mask == MASK_NONE && mSelectedOutfitUUID.notNull())
//            {
//                // Or should it wearSelectedOutfit?
//                getSelectedItem()->openOutfitsContent();
//            }
//            handled = true;
//            break;
//        case KEY_DELETE:
//#if LL_DARWIN
//        case KEY_BACKSPACE:
//#endif
//            // Delete selected items if delete or backspace key hit on the inventory panel
//            // Note: on Mac laptop keyboards, backspace and delete are one and the same
//            if (mSelectedOutfitUUID.notNull())
//            {
//                onRemoveOutfit(mSelectedOutfitUUID);
//            }
//            handled = true;
//            break;
//
//        case KEY_F2:
//            LLAppearanceMgr::instance().renameOutfit(mSelectedOutfitUUID);
//            handled = true;
//            break;
        case KEY_RETURN:
            if (mask == MASK_NONE)
            {
                if (mSelectedFolderUUID.notNull())
                {
                    navigateToFolder(mSelectedFolderUUID);
                }
                else if (mSelectedOutfitUUID.notNull())
                {
                    if (LLOutfitGalleryItem* selected = getSelectedItem())
                    {
                        selected->openOutfitsContent();
                    }
                }
            }
            handled = true;
            break;

        case KEY_BACKSPACE:
#if LL_DARWIN
            if (mSelectedFolderUUID.notNull())
            {
                promptDeleteFolder(mSelectedFolderUUID);
            }
            else if (mSelectedOutfitUUID.notNull())
            {
                onRemoveOutfit(mSelectedOutfitUUID);
            }
            handled = true;
#else
            if (getShowFolders() && mCurrentFolderUUID.notNull() && mCurrentFolderUUID != getMyOutfitsUUID())
            {
                navigateUp();
                handled = true;
            }
#endif
            break;

        case KEY_DELETE:
            if (mSelectedFolderUUID.notNull())
            {
                promptDeleteFolder(mSelectedFolderUUID);
            }
            else if (mSelectedOutfitUUID.notNull())
            {
                onRemoveOutfit(mSelectedOutfitUUID);
            }
            handled = true;
            break;

        case KEY_F2:
            if (mSelectedFolderUUID.notNull())
            {
                promptRenameFolder(mSelectedFolderUUID);
            }
            else if (mSelectedOutfitUUID.notNull())
            {
                LLAppearanceMgr::instance().renameOutfit(mSelectedOutfitUUID);
            }
            handled = true;
            break;
        // </FS:JJ>

        case KEY_PAGE_UP:
            if (mScrollPanel)
            {
                mScrollPanel->pageUp(30);
            }
            handled = true;
            break;

        case KEY_PAGE_DOWN:
            if (mScrollPanel)
            {
                mScrollPanel->pageDown(30);
            }
            handled = true;
            break;

        case KEY_HOME:
            if (mScrollPanel)
            {
                mScrollPanel->goToTop();
            }
            handled = true;
            break;

        case KEY_END:
            if (mScrollPanel)
            {
                mScrollPanel->goToBottom();
            }
            handled = true;
            break;

        case KEY_LEFT:
            moveLeft();
            handled = true;
            break;

        case KEY_RIGHT:
            moveRight();
            handled = true;
            break;

        case KEY_UP:
            moveUp();
            handled = true;
            break;

        case KEY_DOWN:
            moveDown();
            handled = true;
            break;

        default:
            break;
    }

    if (handled)
    {
        mOutfitGalleryMenu->hide();
    }

    return handled;
}

// <FS:JJ> Outfit folders support
//void LLOutfitGallery::moveUp()
//{
//    if (mSelectedOutfitUUID.notNull() && mItemsAddedCount > 1)
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            S32 n = mItemIndexMap[item];
//            n -= mItemsInRow;
//            if (n >= 0)
//            {
//                item = mIndexToItemMap[n];
//                LLUUID item_id = item->getUUID();
//                ChangeOutfitSelection(nullptr, item_id);
//                item->setFocus(true);
//
//                scrollToShowItem(mSelectedOutfitUUID);
//            }
//        }
//    }
//}
//
//void LLOutfitGallery::moveDown()
//{
//    if (mSelectedOutfitUUID.notNull() && mItemsAddedCount > 1)
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            S32 n = mItemIndexMap[item];
//            n += mItemsInRow;
//            if (n < mItemsAddedCount)
//            {
//                item = mIndexToItemMap[n];
//                LLUUID item_id = item->getUUID();
//                ChangeOutfitSelection(nullptr, item_id);
//                item->setFocus(true);
//
//                scrollToShowItem(mSelectedOutfitUUID);
//            }
//        }
//    }
//}
//
//void LLOutfitGallery::moveLeft()
//{
//    if (mSelectedOutfitUUID.notNull() && mItemsAddedCount > 1)
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            // Might be better to get item from panel
//            S32 n = mItemIndexMap[item];
//            n--;
//            if (n < 0)
//            {
//                n = mItemsAddedCount - 1;
//            }
//            item = mIndexToItemMap[n];
//            LLUUID item_id = item->getUUID();
//            ChangeOutfitSelection(nullptr, item_id);
//            item->setFocus(true);
//
//            scrollToShowItem(mSelectedOutfitUUID);
//        }
//    }
//}
//
//void LLOutfitGallery::moveRight()
//{
//    if (mSelectedOutfitUUID.notNull() && mItemsAddedCount > 1)
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            S32 n = mItemIndexMap[item];
//            n++;
//            if (n == mItemsAddedCount)
//            {
//                n = 0;
//            }
//            item = mIndexToItemMap[n];
//            LLUUID item_id = item->getUUID();
//            ChangeOutfitSelection(nullptr, item_id);
//            item->setFocus(true);
//
//            scrollToShowItem(mSelectedOutfitUUID);
//        }
//    }
//}
//
//void LLOutfitGallery::onFocusLost()
//{
//    LLOutfitListBase::onFocusLost();
//
//    if (mSelectedOutfitUUID.notNull())
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            item->setSelected(false);
//        }
//    }
//}
//
//void LLOutfitGallery::onFocusReceived()
//{
//    LLOutfitListBase::onFocusReceived();
//
//    if (mSelectedOutfitUUID.notNull())
//    {
//        LLOutfitGalleryItem* item = getSelectedItem();
//        if (item)
//        {
//            item->setSelected(true);
//        }
//    }
//}

void LLOutfitGallery::moveUp()
{
    LLOutfitGalleryItem* item = getSelectedItem();
    if (item && mItemsAddedCount > 1)
    {
        auto idx_it = mItemIndexMap.find(item);
        if (idx_it != mItemIndexMap.end())
        {
            S32 n = idx_it->second - mItemsInRow;
            if (n >= 0)
            {
                item = mIndexToItemMap[n];
                if (item)
                {
                    if (item->isFolder())
                    {
                        selectFolderTile(item->getUUID());
                    }
                    else
                    {
                        ChangeOutfitSelection(nullptr, item->getUUID());
                    }
                    item->setFocus(true);
                    scrollToShowItem(item->getUUID());
                }
            }
        }
    }
}

void LLOutfitGallery::moveDown()
{
    LLOutfitGalleryItem* item = getSelectedItem();
    if (item && mItemsAddedCount > 1)
    {
        auto idx_it = mItemIndexMap.find(item);
        if (idx_it != mItemIndexMap.end())
        {
            S32 n = idx_it->second + mItemsInRow;
            if (n < mItemsAddedCount)
            {
                item = mIndexToItemMap[n];
                if (item)
                {
                    if (item->isFolder())
                    {
                        selectFolderTile(item->getUUID());
                    }
                    else
                    {
                        ChangeOutfitSelection(nullptr, item->getUUID());
                    }
                    item->setFocus(true);
                    scrollToShowItem(item->getUUID());
                }
            }
        }
    }
}

void LLOutfitGallery::moveLeft()
{
    LLOutfitGalleryItem* item = getSelectedItem();
    if (item && mItemsAddedCount > 1)
    {
        auto idx_it = mItemIndexMap.find(item);
        if (idx_it != mItemIndexMap.end())
        {
            S32 n = idx_it->second - 1;
            if (n < 0)
            {
                n = mItemsAddedCount - 1;
            }
            item = mIndexToItemMap[n];
            if (item)
            {
                if (item->isFolder())
                {
                    selectFolderTile(item->getUUID());
                }
                else
                {
                    ChangeOutfitSelection(nullptr, item->getUUID());
                }
                item->setFocus(true);
                scrollToShowItem(item->getUUID());
            }
        }
    }
}

void LLOutfitGallery::moveRight()
{
    LLOutfitGalleryItem* item = getSelectedItem();
    if (item && mItemsAddedCount > 1)
    {
        auto idx_it = mItemIndexMap.find(item);
        if (idx_it != mItemIndexMap.end())
        {
            S32 n = idx_it->second + 1;
            if (n == mItemsAddedCount)
            {
                n = 0;
            }
            item = mIndexToItemMap[n];
            if (item)
            {
                if (item->isFolder())
                {
                    selectFolderTile(item->getUUID());
                }
                else
                {
                    ChangeOutfitSelection(nullptr, item->getUUID());
                }
                item->setFocus(true);
                scrollToShowItem(item->getUUID());
            }
        }
    }
}

void LLOutfitGallery::onFocusLost()
{
    LLOutfitListBase::onFocusLost();

    if (LLOutfitGalleryItem* item = getSelectedItem())
    {
        item->setSelected(false);
    }
}

void LLOutfitGallery::onFocusReceived()
{
    LLOutfitListBase::onFocusReceived();

    if (LLOutfitGalleryItem* item = getSelectedItem())
    {
        item->setSelected(true);
    }
}
// </FS:JJ>

void LLOutfitGallery::onRemoveOutfit(const LLUUID& outfit_cat_id)
{
    LLNotificationsUtil::add("DeleteOutfits", LLSD(), LLSD(), boost::bind(onOutfitsRemovalConfirmation, _1, _2, outfit_cat_id));
}

void LLOutfitGallery::onOutfitsRemovalConfirmation(const LLSD& notification, const LLSD& response, const LLUUID& outfit_cat_id)
{
    S32 option = LLNotificationsUtil::getSelectedOption(notification, response);
    if (option != 0) return; // canceled

    if (outfit_cat_id.notNull())
    {
        gInventory.removeCategory(outfit_cat_id);
    }
}

void LLOutfitGallery::scrollToShowItem(const LLUUID& item_id)
{
    LLOutfitGalleryItem* item = getItem(item_id);
    if (item)
    {
        const LLRect visible_content_rect = mScrollPanel->getVisibleContentRect();

        LLRect item_rect;
        item->localRectToOtherView(item->getLocalRect(), &item_rect, mScrollPanel);
        LLRect overlap_rect(item_rect);
        overlap_rect.intersectWith(visible_content_rect);

        //Scroll when the selected item is outside the visible area
        if (overlap_rect.getHeight() + 5 < item->getRect().getHeight())
        {
            LLRect content_rect = mScrollPanel->getContentWindowRect();
            LLRect constraint_rect;
            constraint_rect.setOriginAndSize(0, 0, content_rect.getWidth(), content_rect.getHeight());

            LLRect item_doc_rect;
            item->localRectToOtherView(item->getLocalRect(), &item_doc_rect, mGalleryPanel);

            mScrollPanel->scrollToShowRect(item_doc_rect, constraint_rect);
        }
    }
}

void LLOutfitGallery::updateRowsIfNeeded()
{
    if(((getRect().getWidth() - mRowPanelWidth) > mItemWidth) && mRowCount > 1)
    {
        reArrangeRows(1);
    }
    else if((mRowPanelWidth > (getRect().getWidth() + mItemHorizontalGap)) && mItemsInRow > GALLERY_ITEMS_PER_ROW_MIN)
    {
        reArrangeRows(-1);
    }
}

bool compareGalleryItem(LLOutfitGalleryItem* item1, LLOutfitGalleryItem* item2)
{
    // <FS:JJ> Outfit folders support
    if (item1->isFolder() != item2->isFolder())
    {
        return item1->isFolder();
    }
    // </FS:JJ>

    static LLCachedControl<S32> sort_by_name(gSavedSettings, "OutfitGallerySortOrder", 0);
    // <FS:JJ> Outfit folders support
    if (item1->isFolder())
    {
        if (sort_by_name() == 2 && item1->isFavorite() != item2->isFavorite())
        {
            return item1->isFavorite();
        }
        return (LLStringUtil::compareDict(item1->getItemName(), item2->getItemName()) < 0);
    }
    // </FS:JJ>

    switch (sort_by_name())
    {
    case 2:
        // Sort by favorites - favorite items first, then alphabetically
        if (item1->isFavorite() != item2->isFavorite())
        {
            return item1->isFavorite();
        }
        break;
    case 1:
        // Sort by images - items with non-default images first, then alphabetically
        if (item1->isDefaultImage() != item2->isDefaultImage())
        {
            return item2->isDefaultImage();
        }
        break;
    default:
        // Sort alphabetically only
        break;
    }

    // Final comparison is always alphabetical by name
    std::string name1 = item1->getItemName();
    std::string name2 = item2->getItemName();
    return (LLStringUtil::compareDict(name1, name2) < 0);
}

// <FS:Trish> Show categories nested inside an outfit
static LLUUID get_gallery_parent_id(const LLViewerInventoryCategory* cat, const LLUUID& root_id)
{
    LLUUID parent_id = cat ? cat->getParentUUID() : LLUUID::null;
    uuid_set_t visited;
    while (parent_id.notNull() && parent_id != root_id && visited.insert(parent_id).second)
    {
        const LLViewerInventoryCategory* parent = gInventory.getCategory(parent_id);
        if (!parent || LLOutfitListBase::isOutfitSubfolder(parent))
        {
            break;
        }
        parent_id = parent->getParentUUID();
    }
    return parent_id;
}
// </FS:Trish>

// <FS:JJ> Outfit folders support
//void LLOutfitGallery::reArrangeRows(S32 row_diff)
//{
//    std::vector<LLOutfitGalleryItem*> buf_items = mItems;
//    for (std::vector<LLOutfitGalleryItem*>::const_reverse_iterator it = buf_items.rbegin(); it != buf_items.rend(); ++it)
//    {
//        removeFromGalleryLast(*it);
//    }
//    for (std::vector<LLOutfitGalleryItem*>::const_reverse_iterator it = mHiddenItems.rbegin(); it != mHiddenItems.rend(); ++it)
//    {
//        buf_items.push_back(*it);
//    }
//    mHiddenItems.clear();
//
//    mItemsInRow += row_diff;
//    updateGalleryWidth();
//    std::sort(buf_items.begin(), buf_items.end(), compareGalleryItem);
//
//    std::string cur_filter = getFilterSubString();
//    LLStringUtil::toUpper(cur_filter);
//
//    for (std::vector<LLOutfitGalleryItem*>::const_iterator it = buf_items.begin(); it != buf_items.end(); ++it)
//    {
//        std::string outfit_name = (*it)->getItemName();
//        LLStringUtil::toUpper(outfit_name);
//
//        bool hidden = (std::string::npos == outfit_name.find(cur_filter));
//        (*it)->setHidden(hidden);
//
//        addToGallery(*it);
//    }
//
//    updateMessageVisibility();
//}

void LLOutfitGallery::reArrangeRows(S32 row_diff)
{
    if (!mGalleryCreated)
    {
        return;
    }

    ensureValidCurrentFolder();
    updateNavBarLayout();
    rebuildBreadcrumbs();

    while (!mItems.empty())
    {
        removeFromGalleryLast(mItems.back());
    }
    mHiddenItems.clear();
    mItemIndexMap.clear();
    mIndexToItemMap.clear();

    mItemsInRow += row_diff;
    if (mItemsInRow < GALLERY_ITEMS_PER_ROW_MIN)
    {
        mItemsInRow = GALLERY_ITEMS_PER_ROW_MIN;
    }
    updateGalleryWidth();

    const bool show_folders = getShowFolders();
    const LLUUID root_id = getMyOutfitsUUID();
    std::string cur_filter = getFilterSubString();
    LLStringUtil::toUpper(cur_filter);
    const bool filtering = !cur_filter.empty();

    std::vector<LLOutfitGalleryItem*> buf_items;
    buf_items.reserve(mFoldersMap.size() + mOutfitMap.size());

    updateFolderTileCounts();
    updateActiveOutfitFolderHighlight();

    // Folder tiles
    for (const auto& [folder_id, item] : mFoldersMap)
    {
        if (!item) continue;

        const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
        bool hidden = true;
        if (show_folders && cat)
        {
            if (filtering)
            {
                std::string upper_name = item->getItemName();
                LLStringUtil::toUpper(upper_name);
                hidden = (upper_name.find(cur_filter) == std::string::npos);
                if (!hidden)
                {
                    const std::string path_label = getFolderPathLabel(folder_id, root_id);
                    item->setItemToolTip(path_label.empty() ? item->getItemName() : (path_label + " / " + item->getItemName()));
                }
            }
            else
            {
                // <FS:Trish> Show categories nested inside an outfit
                // hidden = (cat->getParentUUID() != mCurrentFolderUUID);
                hidden = (get_gallery_parent_id(cat, root_id) != mCurrentFolderUUID);
                // </FS:Trish>
                item->setItemToolTip(item->getItemName());
            }
        }
        item->setHidden(hidden);
        buf_items.push_back(item);
    }

    // Outfit tiles
    S32 visible_outfits_for_count = 0;
    for (const auto& [outfit_id, item] : mOutfitMap)
    {
        if (!item) continue;

        const LLViewerInventoryCategory* cat = gInventory.getCategory(outfit_id);
        bool hidden = true;
        if (filtering)
        {
            std::string outfit_name = item->getItemName();
            LLStringUtil::toUpper(outfit_name);
            hidden = (outfit_name.find(cur_filter) == std::string::npos);
            if (!hidden)
            {
                ++visible_outfits_for_count;
                if (show_folders)
                {
                    const std::string path_label = getFolderPathLabel(outfit_id, root_id);
                    item->setItemToolTip(path_label.empty() ? item->getItemName() : (path_label + " / " + item->getItemName()));
                }
                else
                {
                    item->setItemToolTip(item->getItemName());
                }
            }
        }
        else if (show_folders)
        {
            // <FS:Trish> Show categories nested inside an outfit
            // hidden = (!cat || cat->getParentUUID() != mCurrentFolderUUID);
            hidden = (!cat || get_gallery_parent_id(cat, root_id) != mCurrentFolderUUID);
            // </FS:Trish>
            item->setItemToolTip(item->getItemName());
        }
        else
        {
            hidden = false;
            item->setItemToolTip(item->getItemName());
        }
        item->setHidden(hidden);
        buf_items.push_back(item);
    }

    std::sort(buf_items.begin(), buf_items.end(), compareGalleryItem);

    for (LLOutfitGalleryItem* item : buf_items)
    {
        addToGallery(item);
    }

    if (filtering)
    {
        updateOutfitCountDisplay(visible_outfits_for_count);
    }
    else if (show_folders && mCurrentFolderUUID.notNull() && mCurrentFolderUUID != root_id)
    {
        S32 outfit_count = 0;
        S32 subfolder_count = 0;
        countFolderContents(mCurrentFolderUUID, outfit_count, subfolder_count);
        updateOutfitCountDisplay(outfit_count);
    }
    else
    {
        updateOutfitCountDisplay(static_cast<S32>(mOutfitMap.size()));
    }

    updateMessageVisibility();
}
// </FS:JJ>

void LLOutfitGallery::updateGalleryWidth()
{
    mRowPanelWidth = mRowPanWidthFactor * mItemsInRow - mItemHorizontalGap;
    mGalleryWidth = mGalleryWidthFactor * mItemsInRow - mItemHorizontalGap;
}

void LLOutfitGallery::handleInvFavColorChange()
{
    for (outfit_map_t::iterator iter = mOutfitMap.begin();
        iter != mOutfitMap.end();
        ++iter)
    {
        if (!iter->second) continue;
        LLOutfitGalleryItem* item = (LLOutfitGalleryItem*)iter->second;

        // refresh font color
        item->setOutfitFavorite(item->isFavorite());
    }
    // <FS:JJ> Outfit folders support
    for (const auto& [folder_id, item] : mFoldersMap)
    {
        if (item)
        {
            item->setOutfitFavorite(item->isFavorite());
        }
    }
    // </FS:JJ>
}

// <FS:JJ> Outfit folders support
void LLOutfitGallery::handleShowFoldersChanged()
{
    if (!getShowFolders())
    {
        clearFolderSelection();
    }
    updateNavBarLayout();
    if (mGalleryCreated)
    {
        reArrangeRows();
    }
}

void LLOutfitGallery::ensureValidCurrentFolder()
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (root_id.isNull())
    {
        mCurrentFolderUUID.setNull();
        return;
    }

    if (mCurrentFolderUUID.isNull() || mCurrentFolderUUID == root_id)
    {
        mCurrentFolderUUID = root_id;
        return;
    }

    const LLViewerInventoryCategory* cat = gInventory.getCategory(mCurrentFolderUUID);
    if (!cat || !isOutfitSubfolder(cat))
    {
        mCurrentFolderUUID = root_id;
    }
}

LLUUID LLOutfitGallery::getCurrentFolderUUID() const
{
    if (!getShowFolders())
    {
        return getMyOutfitsUUID();
    }
    if (mSelectedFolderUUID.notNull())
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(mSelectedFolderUUID);
        if (cat && isOutfitSubfolder(cat))
        {
            return mSelectedFolderUUID;
        }
    }
    if (mCurrentFolderUUID.notNull())
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(mCurrentFolderUUID);
        if (cat && isOutfitSubfolder(cat))
        {
            return mCurrentFolderUUID;
        }
    }
    return getMyOutfitsUUID();
}

void LLOutfitGallery::navigateToFolder(const LLUUID& folder_id)
{
    const LLUUID root_id = getMyOutfitsUUID();
    LLUUID target = folder_id.notNull() ? folder_id : root_id;
    if (target != root_id)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(target);
        if (!cat || !isOutfitSubfolder(cat))
        {
            target = root_id;
        }
    }

    if (mCurrentFolderUUID == target)
    {
        return;
    }

    clearFolderSelection();
    if (mSelectedOutfitUUID.notNull())
    {
        if (LLOutfitGalleryItem* prev = getItem(mSelectedOutfitUUID))
        {
            prev->setSelected(false);
        }
        deselectOutfit(mSelectedOutfitUUID);
    }

    mCurrentFolderUUID = target;
    if (mScrollPanel)
    {
        mScrollPanel->goToTop();
    }
    reArrangeRows();
}

void LLOutfitGallery::navigateUp()
{
    const LLUUID root_id = getMyOutfitsUUID();
    if (mCurrentFolderUUID.isNull() || mCurrentFolderUUID == root_id)
    {
        return;
    }

    const LLViewerInventoryCategory* cat = gInventory.getCategory(mCurrentFolderUUID);
    // <FS:Trish> Go up to the folder that shows this one, which skips outfits in between
    // const LLUUID parent_id = cat ? cat->getParentUUID() : root_id;
    const LLUUID parent_id = cat ? get_gallery_parent_id(cat, root_id) : root_id;
    // </FS:Trish>
    navigateToFolder(isOutfitSubfolder(gInventory.getCategory(parent_id)) ? parent_id : root_id);
}

void LLOutfitGallery::updateNavBarLayout()
{
    const bool show_folders = getShowFolders();
    if (mFolderNavPanel)
    {
        mFolderNavPanel->setVisible(show_folders);
    }

    if (mNavBarShowingFolders == show_folders)
    {
        return;
    }
    mNavBarShowingFolders = show_folders;

    const S32 top_offset = show_folders ? GALLERY_NAV_BAR_HEIGHT : 0;
    const S32 my_height = getRect().getHeight();

    if (mScrollPanel)
    {
        LLRect rect = mScrollPanel->getRect();
        rect.mTop = my_height - top_offset;
        mScrollPanel->setRect(rect);
        mScrollPanel->reshape(rect.getWidth(), llmax(0, rect.getHeight()));
    }
    if (mMessageTextBox)
    {
        LLRect rect = mMessageTextBox->getRect();
        const S32 msg_h = rect.getHeight();
        rect.mTop = my_height - top_offset - (show_folders ? 2 : 0);
        rect.mBottom = rect.mTop - msg_h;
        mMessageTextBox->setRect(rect);
    }
}

void LLOutfitGallery::rebuildBreadcrumbs()
{
    if (!mBreadcrumbsPanel)
    {
        return;
    }

    mBreadcrumbsPanel->deleteAllChildren();

    const LLUUID root_id = getMyOutfitsUUID();
    const bool at_root = (mCurrentFolderUUID.isNull() || mCurrentFolderUUID == root_id);
    if (mUpBtn)
    {
        mUpBtn->setEnabled(!at_root);
    }

    if (root_id.isNull())
    {
        return;
    }

    struct Crumb
    {
        LLUUID id;
        std::string label;
    };
    std::vector<Crumb> crumbs;
    crumbs.push_back({ root_id, getString("my_outfits_root_label") });

    if (!at_root)
    {
        uuid_vec_t path;
        buildAncestorPath(mCurrentFolderUUID, root_id, path);
        for (const LLUUID& id : path)
        {
            // <FS:Trish> Leave out outfits, they can't be navigated to
            // if (const LLViewerInventoryCategory* cat = gInventory.getCategory(id))
            const LLViewerInventoryCategory* cat = gInventory.getCategory(id);
            if (cat && isOutfitSubfolder(cat))
            // </FS:Trish>
            {
                crumbs.push_back({ id, cat->getName() });
            }
        }
    }

    const LLFontGL* font = LLFontGL::getFontSansSerifSmall();
    const S32 panel_w = mBreadcrumbsPanel->getRect().getWidth();
    const S32 panel_h = mBreadcrumbsPanel->getRect().getHeight();
    const S32 sep_w = 12;
    const S32 btn_pad = 12;

    std::vector<S32> widths;
    widths.reserve(crumbs.size());
    S32 total_w = 0;
    for (size_t i = 0; i < crumbs.size(); ++i)
    {
        S32 w = font->getWidth(crumbs[i].label) + btn_pad;
        w = llclamp(w, 28, 140);
        widths.push_back(w);
        total_w += w + (i > 0 ? sep_w : 0);
    }

    // If the trail is wider than available space, drop intermediate folders while keeping the rightmost trail visible.
    size_t start_idx = 0;
    while (start_idx + 1 < crumbs.size() && total_w > panel_w)
    {
        total_w -= (widths[start_idx] + sep_w);
        ++start_idx;
    }

    S32 cur_x = 0;
    for (size_t i = start_idx; i < crumbs.size(); ++i)
    {
        if (i > start_idx)
        {
            LLTextBox::Params sep_params;
            sep_params.name("crumb_sep_" + std::to_string(i));
            sep_params.initial_value(">");
            sep_params.font(font);
            sep_params.text_valign(LLFontGL::BASELINE);
            sep_params.rect(LLRect(cur_x, panel_h - 1, cur_x + sep_w, 1));
            sep_params.follows.flags(FOLLOWS_LEFT | FOLLOWS_TOP);
            if (LLTextBox* sep_tb = LLUICtrlFactory::create<LLTextBox>(sep_params, mBreadcrumbsPanel))
            {
                sep_tb->setHAlign(LLFontGL::HCENTER);
            }
            cur_x += sep_w;
        }

        const S32 avail_w = llmax(28, llmin(widths[i], panel_w - cur_x));
        LLGalleryBreadcrumbButton::Params bp;
        bp.name("crumb_" + crumbs[i].id.asString());
        bp.label(crumbs[i].label);
        bp.font(font);
        bp.rect(LLRect(cur_x, panel_h - 1, cur_x + avail_w, 1));
        bp.follows.flags(FOLLOWS_LEFT | FOLLOWS_TOP);
        bp.tool_tip(crumbs[i].label);
        if (i + 1 == crumbs.size())
        {
            bp.enabled(true);
        }
        LLGalleryBreadcrumbButton* btn = LLUICtrlFactory::create<LLGalleryBreadcrumbButton>(bp, mBreadcrumbsPanel);
        if (btn)
        {
            const LLUUID dest_id = crumbs[i].id;
            btn->setFolderID(dest_id);
            btn->setCommitCallback([this, dest_id](LLUICtrl*, const LLSD&)
            {
                navigateToFolder(dest_id);
            });
        }
        cur_x += avail_w;
        if (cur_x >= panel_w)
        {
            break;
        }
    }
}

void LLOutfitGallery::updateFolderTileCounts()
{
    const LLUUID root_id = getMyOutfitsUUID();
    std::unordered_map<LLUUID, S32> outfit_counts;
    if (root_id.notNull())
    {
        uuid_vec_t path;
        for (const auto& [outfit_id, item] : mOutfitMap)
        {
            buildAncestorPath(outfit_id, root_id, path);
            for (size_t i = 0; i + 1 < path.size(); ++i)
            {
                outfit_counts[path[i]]++;
            }
        }
    }

    for (const auto& [folder_id, item] : mFoldersMap)
    {
        if (!item) continue;

        S32 count = 0;
        auto it = outfit_counts.find(folder_id);
        if (it != outfit_counts.end())
        {
            count = it->second;
        }

        if (count == 0)
        {
            item->setSubtitle(getString("folder_count_empty"));
        }
        else if (count == 1)
        {
            item->setSubtitle(getString("folder_count_outfit_single"));
        }
        else
        {
            LLStringUtil::format_map_t args;
            std::string count_str;
            LLLocale locale("");
            LLResMgr::getInstance()->getIntegerString(count_str, count);
            args["COUNT"] = count_str;
            item->setSubtitle(getString("folder_count_outfits", args));
        }
    }
}

void LLOutfitGallery::updateActiveOutfitFolderHighlight()
{
    uuid_set_t active_ancestors;
    const LLUUID base_id = LLAppearanceMgr::getInstance()->getBaseOutfitUUID();
    const LLUUID root_id = getMyOutfitsUUID();
    if (base_id.notNull() && root_id.notNull())
    {
        uuid_vec_t path;
        buildAncestorPath(base_id, root_id, path);
        for (size_t i = 0; i + 1 < path.size(); ++i)
        {
            active_ancestors.insert(path[i]);
        }
    }

    for (const auto& [folder_id, item] : mFoldersMap)
    {
        if (item)
        {
            const bool is_active_ancestor = (active_ancestors.find(folder_id) != active_ancestors.end());
            if (item->isWorn() != is_active_ancestor)
            {
                item->setOutfitWorn(is_active_ancestor);
            }
        }
    }
}

void LLOutfitGallery::updateOutfitCountDisplay(S32 count)
{
    if (LLTextBox* count_box = findChild<LLTextBox>("OutfitcountText"))
    {
        std::string count_string;
        LLLocale locale("");
        LLResMgr::getInstance()->getIntegerString(count_string, count);
        count_box->setTextArg("COUNT", count_string);
    }
}

void LLOutfitGallery::selectFolderTile(const LLUUID& folder_id)
{
    if (mSelectedOutfitUUID.notNull())
    {
        if (LLOutfitGalleryItem* prev_outfit = getItem(mSelectedOutfitUUID))
        {
            prev_outfit->setSelected(false);
        }
        deselectOutfit(mSelectedOutfitUUID);
    }

    if (mSelectedFolderUUID != folder_id)
    {
        clearFolderSelection();
        mSelectedFolderUUID = folder_id;
    }

    auto it = mFoldersMap.find(folder_id);
    if (it != mFoldersMap.end() && it->second)
    {
        it->second->setSelected(true);
    }
    signalSelectionOutfitUUID(LLUUID::null);
}

void LLOutfitGallery::clearFolderSelection()
{
    if (mSelectedFolderUUID.notNull())
    {
        auto it = mFoldersMap.find(mSelectedFolderUUID);
        if (it != mFoldersMap.end() && it->second)
        {
            it->second->setSelected(false);
        }
        mSelectedFolderUUID.setNull();
    }
}

void LLOutfitGallery::sortOutfits()
{
    if (mGalleryCreated && !LLApp::isExiting())
    {
        reArrangeRows();
    }
}

void LLOutfitGallery::collectReclassifiedCategories(uuid_vec_t& reclassified) const
{
    for (const auto& [folder_id, item] : mFoldersMap)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(folder_id);
        if (cat && isOutfitFolder(cat))
        {
            reclassified.push_back(folder_id);
        }
    }
    for (const auto& [outfit_id, item] : mOutfitMap)
    {
        const LLViewerInventoryCategory* cat = gInventory.getCategory(outfit_id);
        if (cat && cat->getPreferredType() == LLFolderType::FT_NONE && !isOutfitFolder(cat))
        {
            reclassified.push_back(outfit_id);
        }
    }
}

bool LLOutfitGallery::reclassifyCategory(const LLUUID& cat_id)
{
    const LLViewerInventoryCategory* cat = gInventory.getCategory(cat_id);
    if (!cat || !isUnderMyOutfits(cat_id))
    {
        return false;
    }

    const bool is_outfit = isOutfitFolder(cat);
    const bool in_folders = (mFoldersMap.find(cat_id) != mFoldersMap.end());
    const bool in_outfits = (mOutfitMap.find(cat_id) != mOutfitMap.end());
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

bool LLOutfitGallery::handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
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

    // <FS:Trish> Search results come from every folder, so a drop next to them has no clear
    // destination. Without this, dragging a result slightly moved it to the folder that was open.
    // if (cargo_type == DAD_CATEGORY && cargo_data && getShowFolders() && mScrollPanel)
    if (cargo_type == DAD_CATEGORY && cargo_data && getShowFolders() && mScrollPanel && getFilterSubString().empty())
    // </FS:Trish>
    {
        S32 sx = 0, sy = 0;
        localPointToOtherView(x, y, &sx, &sy, mScrollPanel);
        if (mScrollPanel->getLocalRect().pointInRect(sx, sy))
        {
            // Respect explicit rejections when hovering directly over a folder tile (e.g., self/descendant).
            bool over_folder_tile = false;
            for (const auto& [folder_id, tile] : mFoldersMap)
            {
                if (tile && tile->getVisible() && !tile->isHidden())
                {
                    S32 tx = 0, ty = 0;
                    localPointToOtherView(x, y, &tx, &ty, tile);
                    if (tile->getLocalRect().pointInRect(tx, ty))
                    {
                        over_folder_tile = true;
                        break;
                    }
                }
            }
            if (!over_folder_tile)
            {
                const LLUUID dest_id = mCurrentFolderUUID.notNull() ? mCurrentFolderUUID : getMyOutfitsUUID();
                LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
                // <FS:Trish> Ignore tiles already shown here. canMoveCategoryToFolder() only rejects direct
                // children, so a category nested inside an outfit would be moved out by a small drag.
                // if (cat && canMoveCategoryToFolder(cat->getUUID(), dest_id, tooltip_msg))
                if (cat
                    && get_gallery_parent_id(gInventory.getCategory(cat->getUUID()), getMyOutfitsUUID()) != dest_id
                    && canMoveCategoryToFolder(cat->getUUID(), dest_id, tooltip_msg))
                // </FS:Trish>
                {
                    *accept = ACCEPT_YES_SINGLE;
                    if (drop)
                    {
                        moveCategoryToFolder(cat->getUUID(), dest_id);
                    }
                    return true;
                }
            }
        }
    }

    return handled;
}

bool LLOutfitGallery::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    if (LLOutfitListBase::handleRightMouseDown(x, y, mask))
    {
        return true;
    }

    if (getShowFolders() && mFolderMenu && mScrollPanel)
    {
        S32 sx = 0, sy = 0;
        localPointToOtherView(x, y, &sx, &sy, mScrollPanel);
        if (mScrollPanel->getLocalRect().pointInRect(sx, sy))
        {
            ensureValidCurrentFolder();
            const LLUUID dest_id = mCurrentFolderUUID.notNull() ? mCurrentFolderUUID : getMyOutfitsUUID();
            if (dest_id.notNull())
            {
                uuid_vec_t ids = { dest_id };
                mFolderMenu->show(this, ids, x, y);
                return true;
            }
        }
    }

    return false;
}
// </FS:JJ>

LLPanel* LLOutfitGallery::addLastRow()
{
    mRowCount++;
    int row = 0;
    int vgap = mVerticalGap * row;
    LLPanel* result = buildRowPanel(0, row * mRowPanelHeight + vgap);
    mGalleryPanel->addChild(result);
    return result;
}

void LLOutfitGallery::moveRowUp(int row)
{
    moveRow(row, mRowCount - 1 - row + 1);
}

void LLOutfitGallery::moveRowDown(int row)
{
    moveRow(row, mRowCount - 1 - row - 1);
}

void LLOutfitGallery::moveRow(int row, int pos)
{
    int vgap = mVerticalGap * pos;
    moveRowPanel(mRowPanels[row], 0, pos * mRowPanelHeight + vgap);
}

void LLOutfitGallery::removeLastRow()
{
    mRowCount--;
    mGalleryPanel->removeChild(mLastRowPanel);
    mUnusedRowPanels.push_back(mLastRowPanel);
    mRowPanels.pop_back();
    if (mRowPanels.size() > 0)
    {
        // Just removed last row
        mLastRowPanel = mRowPanels.back();
    }
    else
    {
        mLastRowPanel = NULL;
    }
}

LLPanel* LLOutfitGallery::addToRow(LLPanel* row_stack, LLOutfitGalleryItem* item, int pos, int hgap)
{
    LLPanel* lpanel = buildItemPanel(pos * mItemWidth + hgap);
    lpanel->addChild(item);
    row_stack->addChild(lpanel);
    mItemPanels.push_back(lpanel);
    return lpanel;
}

void LLOutfitGallery::addToGallery(LLOutfitGalleryItem* item)
{
    if (!item)
    {
        return;
    }
    if(item->isHidden())
    {
        mHiddenItems.push_back(item);
        return;
    }
    mItemIndexMap[item] = mItemsAddedCount;
    mIndexToItemMap[mItemsAddedCount] = item;
    mItemsAddedCount++;
    int n = mItemsAddedCount;
    int row_count = (n % mItemsInRow) == 0 ? n / mItemsInRow : n / mItemsInRow + 1;
    int n_prev = n - 1;
    int row_count_prev = (n_prev % mItemsInRow) == 0 ? n_prev / mItemsInRow : n_prev / mItemsInRow + 1;

    bool add_row = row_count != row_count_prev;
    int pos = 0;
    if (add_row)
    {
        for (int i = 0; i < row_count_prev; i++)
        {
            moveRowUp(i);
        }
        mLastRowPanel = addLastRow();
        mRowPanels.push_back(mLastRowPanel);
    }
    pos = (n - 1) % mItemsInRow;
    mItems.push_back(item);
    addToRow(mLastRowPanel, item, pos, mHorizontalGap * pos);
    reshapeGalleryPanel(row_count);
}


void LLOutfitGallery::removeFromGalleryLast(LLOutfitGalleryItem* item)
{
    if(item->isHidden())
    {
        mHiddenItems.pop_back();
        return;
    }
    int n_prev = mItemsAddedCount;
    int n = mItemsAddedCount - 1;
    int row_count = (n % mItemsInRow) == 0 ? n / mItemsInRow : n / mItemsInRow + 1;
    int row_count_prev = (n_prev % mItemsInRow) == 0 ? n_prev / mItemsInRow : n_prev / mItemsInRow + 1;
    mItemsAddedCount--;
    mIndexToItemMap.erase(mItemsAddedCount);

    bool remove_row = row_count != row_count_prev;
    removeFromLastRow(mItems[mItemsAddedCount]);
    mItems.pop_back();
    if (remove_row)
    {
        for (int i = 0; i < row_count_prev - 1; i++)
        {
            moveRowDown(i);
        }
        removeLastRow();
    }
    reshapeGalleryPanel(row_count);
}


void LLOutfitGallery::removeFromGalleryMiddle(LLOutfitGalleryItem* item)
{
    if(item->isHidden())
    {
        mHiddenItems.erase(std::remove(mHiddenItems.begin(), mHiddenItems.end(), item), mHiddenItems.end());
        return;
    }
    int n = mItemIndexMap[item];
    mItemIndexMap.erase(item);
    mIndexToItemMap.erase(n);
    std::vector<LLOutfitGalleryItem*> saved;
    for (int i = mItemsAddedCount - 1; i > n; i--)
    {
        saved.push_back(mItems[i]);
        removeFromGalleryLast(mItems[i]);
    }
    removeFromGalleryLast(mItems[n]);
    auto saved_count = saved.size();
    for (size_t i = 0; i < saved_count; i++)
    {
        addToGallery(saved.back());
        saved.pop_back();
    }
}

void LLOutfitGallery::removeFromLastRow(LLOutfitGalleryItem* item)
{
    mItemPanels.back()->removeChild(item);
    mLastRowPanel->removeChild(mItemPanels.back());
    mUnusedItemPanels.push_back(mItemPanels.back());
    mItemPanels.pop_back();
}

LLOutfitGalleryItem* LLOutfitGallery::buildGalleryItem(std::string name, LLUUID outfit_id, bool is_favorite)
{
    LLOutfitGalleryItem::Params giparams;
    LLOutfitGalleryItem* gitem = LLUICtrlFactory::create<LLOutfitGalleryItem>(giparams);
    gitem->reshape(mItemWidth, mItemHeight);
    gitem->setVisible(true);
    gitem->setFollowsLeft();
    gitem->setFollowsTop();
    gitem->setOutfitName(name);
    gitem->setOutfitFavorite(is_favorite);
    gitem->setUUID(outfit_id);
    gitem->setGallery(this);
    return gitem;
}

LLOutfitGalleryItem* LLOutfitGallery::getSelectedItem() const
{
    // <FS:JJ> Outfit folders support
    if (mSelectedFolderUUID.notNull())
    {
        return getItem(mSelectedFolderUUID);
    }
    // </FS:JJ>
    return getItem(mSelectedOutfitUUID);
}

LLOutfitGalleryItem* LLOutfitGallery::getItem(const LLUUID& id) const
{
    auto it = mOutfitMap.find(id);
    if (it != mOutfitMap.end())
    {
        return it->second;
    }
    // <FS:JJ> Outfit folders support
    auto fit = mFoldersMap.find(id);
    if (fit != mFoldersMap.end())
    {
        return fit->second;
    }
    // </FS:JJ>
    return nullptr;
}

void LLOutfitGallery::buildGalleryPanel(int row_count)
{
    LLPanel::Params params;
    mGalleryPanel = LLUICtrlFactory::create<LLPanel>(params);
    reshapeGalleryPanel(row_count);
}

void LLOutfitGallery::reshapeGalleryPanel(int row_count)
{
    int bottom = 0;
    int left = 0;
    int height = row_count * (mRowPanelHeight + mVerticalGap);
    LLRect rect = LLRect(left, bottom + height, left + mGalleryWidth, bottom);
    mGalleryPanel->setRect(rect);
    mGalleryPanel->reshape(mGalleryWidth, height);
    mGalleryPanel->setVisible(true);
    mGalleryPanel->setFollowsLeft();
    mGalleryPanel->setFollowsTop();
}

LLPanel* LLOutfitGallery::buildItemPanel(int left)
{
    LLPanel::Params lpparams;
    int top = 0;
    LLPanel* lpanel = NULL;
    if(mUnusedItemPanels.empty())
    {
        lpanel = LLUICtrlFactory::create<LLPanel>(lpparams);
    }
    else
    {
        lpanel = mUnusedItemPanels.back();
        mUnusedItemPanels.pop_back();
    }
    LLRect rect = LLRect(left, top + mItemHeight, left + mItemWidth + mItemHorizontalGap, top);
    lpanel->setRect(rect);
    lpanel->reshape(mItemWidth + mItemHorizontalGap, mItemHeight);
    lpanel->setVisible(true);
    lpanel->setFollowsLeft();
    lpanel->setFollowsTop();
    return lpanel;
}

LLPanel* LLOutfitGallery::buildRowPanel(int left, int bottom)
{
    LLPanel::Params sparams;
    LLPanel* stack = NULL;
    if(mUnusedRowPanels.empty())
    {
        stack = LLUICtrlFactory::create<LLPanel>(sparams);
    }
    else
    {
        stack = mUnusedRowPanels.back();
        mUnusedRowPanels.pop_back();
    }
    moveRowPanel(stack, left, bottom);
    return stack;
}

void LLOutfitGallery::moveRowPanel(LLPanel* stack, int left, int bottom)
{
    LLRect rect = LLRect(left, bottom + mRowPanelHeight, left + mRowPanelWidth, bottom);
    stack->setRect(rect);
    stack->reshape(mRowPanelWidth, mRowPanelHeight);
    stack->setVisible(true);
    stack->setFollowsLeft();
    stack->setFollowsTop();
}

LLOutfitGallery::~LLOutfitGallery()
{
    delete mOutfitGalleryMenu;
    // <FS:JJ> Outfit folders support
    delete mFolderMenu;
    delete mSortMenu;
    mSavedSettingInvFavColor.disconnect();
    mSavedSettingShowFolders.disconnect();
    // </FS:JJ>

    while (!mUnusedRowPanels.empty())
    {
        LLPanel* panelp = mUnusedRowPanels.back();
        mUnusedRowPanels.pop_back();
        panelp->die();
    }
    while (!mUnusedItemPanels.empty())
    {
        LLPanel* panelp = mUnusedItemPanels.back();
        mUnusedItemPanels.pop_back();
        panelp->die();
    }
}

// virtual
void LLOutfitGallery::onFilterSubStringChanged(const std::string& new_string, const std::string& old_string)
{
    reArrangeRows();
}

void LLOutfitGallery::onHighlightBaseOutfit(LLUUID base_id, LLUUID prev_id)
{
    auto base_it = mOutfitMap.find(base_id);
    if (base_it != mOutfitMap.end())
    {
        base_it->second->setOutfitWorn(true);
    }

    auto prev_it = mOutfitMap.find(prev_id);
    if (prev_it != mOutfitMap.end())
    {
        prev_it->second->setOutfitWorn(false);
    }

    // <FS:JJ> Outfit folders support
    updateActiveOutfitFolderHighlight();
    // </FS:JJ>
}

void LLOutfitGallery::onSetSelectedOutfitByUUID(const LLUUID& outfit_uuid)
{
}

void LLOutfitGallery::getCurrentCategories(uuid_vec_t& vcur)
{
    for (outfit_map_t::const_iterator iter = mOutfitMap.begin();
        iter != mOutfitMap.end();
        iter++)
    {
        if ((*iter).second != NULL)
        {
            vcur.push_back((*iter).first);
        }
    }
    // <FS:JJ> Outfit folders support
    for (outfit_map_t::const_iterator iter = mFoldersMap.begin();
        iter != mFoldersMap.end();
        ++iter)
    {
        if ((*iter).second != NULL)
        {
            vcur.push_back((*iter).first);
        }
    }
    // </FS:JJ>
}

void LLOutfitGallery::updateAddedCategory(LLUUID cat_id)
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
        if (mFoldersMap.find(cat_id) != mFoldersMap.end())
        {
            return;
        }
        const LLUUID outfits = getMyOutfitsUUID();
        LLOutfitGalleryItem* folder_item = buildGalleryItem(cat->getName(), cat_id, cat->getIsFavorite());
        folder_item->setIsFolder(true);
        if (cat->getThumbnailUUID().notNull())
        {
            folder_item->setImageAssetId(cat->getThumbnailUUID());
        }
        mFoldersMap.insert(outfit_map_value_t(cat_id, folder_item));
        folder_item->setRightMouseDownCallback(boost::bind(&LLOutfitListBase::outfitRightClickCallBack, this,
            _1, _2, _3, cat_id));
        folder_item->setFocusReceivedCallback([this, cat_id](LLFocusableElement*)
        {
            selectFolderTile(cat_id);
        });
        mCategoriesObserver->addCategory(cat_id, [this, outfits]()
        {
            observerCallback(outfits);
        });
        if (!gInventory.isCategoryComplete(cat_id))
        {
            cat->fetch();
        }
        if (mGalleryCreated && mRefreshListState.CategoryUUID.isNull())
        {
            reArrangeRows();
        }
        return;
    }

    if (mOutfitMap.find(cat_id) != mOutfitMap.end())
    {
        return;
        // </FS:JJ>
    }

    LLOutfitGalleryItem* item = buildGalleryItem(cat->getName(), cat_id, cat->getIsFavorite());
    mOutfitMap.insert(LLOutfitGallery::outfit_map_value_t(cat_id, item));
    item->setRightMouseDownCallback(boost::bind(&LLOutfitListBase::outfitRightClickCallBack, this,
        _1, _2, _3, cat_id));
    LLWearableItemsList* list = NULL;
    item->setFocusReceivedCallback(boost::bind(&LLOutfitListBase::ChangeOutfitSelection, this, list, cat_id));
    // <FS:JJ> Outfit folders support
    // if (mGalleryCreated)
    // {
    //     addToGallery(item);
    // }
    // </FS:JJ>

    LLViewerInventoryCategory* outfit_category = gInventory.getCategory(cat_id);
    if (!outfit_category)
        return;

    // <FS:JJ> Outfit folders support
    // // Start observing changes in "My Outfits" category.
    // Start observing changes in this outfit category.
    // </FS:JJ>
    mCategoriesObserver->addCategory(cat_id,
        [this, cat_id]()
        {
            mPendingOutfitRefreshes.insert(cat_id);
            startIdleLoop(cat_id);
        },
        true);

    outfit_category->fetch();
    refreshOutfit(cat_id);
    // <FS:JJ> Outfit folders support
    if (mGalleryCreated && mRefreshListState.CategoryUUID.isNull())
    {
        reArrangeRows();
    }
    // </FS:JJ>
}

void LLOutfitGallery::updateRemovedCategory(LLUUID cat_id)
{
    outfit_map_t::iterator outfits_iter = mOutfitMap.find(cat_id);
    if (outfits_iter != mOutfitMap.end())
    {
        // 0. Remove category from observer.
        mCategoriesObserver->removeCategory(cat_id);

        //const LLUUID& outfit_id = outfits_iter->first;
        LLOutfitGalleryItem* item = outfits_iter->second;

        // An outfit is removed from the list. Do the following:
        // 2. Remove the outfit from selection.
        deselectOutfit(cat_id);

        // 3. Remove category UUID to accordion tab mapping.
        mOutfitMap.erase(outfits_iter);

        // 4. Remove outfit from gallery.
        // <FS:JJ> Outfit folders support
        // removeFromGalleryMiddle(item);
        if (item && !item->isHidden() && mItemIndexMap.find(item) != mItemIndexMap.end())
        {
            removeFromGalleryMiddle(item);
        }
        else if (item)
        {
            mHiddenItems.erase(std::remove(mHiddenItems.begin(), mHiddenItems.end(), item), mHiddenItems.end());
        }
        // </FS:JJ>

        // kill removed item
        if (item != NULL)
        {
            item->die();
        }
        // <FS:JJ> Outfit folders support
        if (mGalleryCreated && mRefreshListState.CategoryUUID.isNull())
        {
            reArrangeRows();
        }
        return;
        // </FS:JJ>
    }

    // <FS:JJ> Outfit folders support
    outfit_map_t::iterator folder_iter = mFoldersMap.find(cat_id);
    if (folder_iter != mFoldersMap.end())
    {
        mCategoriesObserver->removeCategory(cat_id);
        LLOutfitGalleryItem* item = folder_iter->second;
        if (mSelectedFolderUUID == cat_id)
        {
            mSelectedFolderUUID.setNull();
        }
        const LLUUID root_id = getMyOutfitsUUID();
        if (mCurrentFolderUUID == cat_id || gInventory.isObjectDescendentOf(mCurrentFolderUUID, cat_id))
        {
            mCurrentFolderUUID = root_id;
        }
        mFoldersMap.erase(folder_iter);

        if (item && !item->isHidden() && mItemIndexMap.find(item) != mItemIndexMap.end())
        {
            removeFromGalleryMiddle(item);
        }
        else if (item)
        {
            mHiddenItems.erase(std::remove(mHiddenItems.begin(), mHiddenItems.end(), item), mHiddenItems.end());
        }

        if (item != NULL)
        {
            item->die();
        }
        if (mGalleryCreated && mRefreshListState.CategoryUUID.isNull())
        {
            reArrangeRows();
        }
    }
    // </FS:JJ>
}

void LLOutfitGallery::updateChangedCategoryName(LLViewerInventoryCategory *cat, std::string name)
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

    outfit_map_t::iterator outfit_iter = mOutfitMap.find(cat->getUUID());
    if (outfit_iter != mOutfitMap.end())
    {
        // Update name of outfit in gallery
        LLOutfitGalleryItem* item = outfit_iter->second;
        if (item)
        {
            item->setOutfitName(name);
            item->setOutfitFavorite(cat->getIsFavorite());
        }
        // <FS:JJ> Outfit folders support
        return;
    }

    outfit_map_t::iterator folder_iter = mFoldersMap.find(cat->getUUID());
    if (folder_iter != mFoldersMap.end())
    {
        LLOutfitGalleryItem* item = folder_iter->second;
        if (item)
        {
            item->setOutfitName(name);
            item->setOutfitFavorite(cat->getIsFavorite());
            if (cat->getThumbnailUUID().notNull())
            {
                item->setImageAssetId(cat->getThumbnailUUID());
            }
            else if (!item->isDefaultImage())
            {
                item->setDefaultImage();
            }
        }
        // </FS:JJ>
    }
}

bool LLOutfitGallery::updateOneOutfit()
{
    if (mPendingOutfitRefreshes.empty())
        return false;

    auto it = mPendingOutfitRefreshes.begin();
    LLUUID outfit_id = *it;
    mPendingOutfitRefreshes.erase(it);
    refreshOutfit(outfit_id);
    return true;
}

void LLOutfitGallery::onOutfitRightClick(LLUICtrl* ctrl, S32 x, S32 y, const LLUUID& cat_id)
{
    // <FS:JJ> Outfit folders support
    if (cat_id.isNull())
    {
        return;
    }

    uuid_vec_t selected_uuids;
    selected_uuids.push_back(cat_id);
    if (mFoldersMap.find(cat_id) != mFoldersMap.end())
    {
        if (mFolderMenu)
        {
            selectFolderTile(cat_id);
            mFolderMenu->show(ctrl, selected_uuids, x, y);
        }
        return;
    }

    if (mOutfitGalleryMenu)
    {
        mOutfitGalleryMenu->show(ctrl, selected_uuids, x, y);
    }
    // </FS:JJ>
}

void LLOutfitGallery::onChangeOutfitSelection(LLWearableItemsList* list, const LLUUID& category_id)
{
    // <FS:JJ> Outfit folders support
    clearFolderSelection();
    // </FS:JJ>
    if (mSelectedOutfitUUID == category_id)
        return;

    auto selected_it = mOutfitMap.find(mSelectedOutfitUUID);
    if (selected_it != mOutfitMap.end())
    {
        selected_it->second->setSelected(false);
    }
    auto category_it = mOutfitMap.find(category_id);
    if (category_it != mOutfitMap.end())
    {
        category_it->second->setSelected(true);
    }
    // mSelectedOutfitUUID will be set in LLOutfitListBase::ChangeOutfitSelection
}

void LLOutfitGallery::wearSelectedOutfit()
{
    LLAppearanceMgr::instance().replaceCurrentOutfit(getSelectedOutfitUUID());
}

bool LLOutfitGallery::hasItemSelected()
{
    return false;
}

bool LLOutfitGallery::canWearSelected()
{
    return false;
}

bool LLOutfitGallery::hasDefaultImage(const LLUUID& outfit_cat_id)
{
    auto outfit_it = mOutfitMap.find(outfit_cat_id);
    if (outfit_it != mOutfitMap.end())
    {
        return outfit_it->second->isDefaultImage();
    }
    return false;
}

void LLOutfitGallery::updateMessageVisibility()
{
    if (mItems.empty())
    {
        mMessageTextBox->setVisible(true);
        mScrollPanel->setVisible(false);
        // <FS:JJ> Outfit folders support
        // std::string message = getString(getFilterSubString().empty() ? "no_outfits_msg" : "no_matched_outfits_msg");
        // mMessageTextBox->setValue(message);
        std::string msg_key = "no_outfits_msg";
        if (!getFilterSubString().empty())
        {
            msg_key = "no_matched_outfits_msg";
        }
        else if (getShowFolders() && mCurrentFolderUUID.notNull() && mCurrentFolderUUID != getMyOutfitsUUID())
        {
            msg_key = "empty_folder_msg";
        }
        mMessageTextBox->setValue(getString(msg_key));
        // </FS:JJ>
    }
    else
    {
        mScrollPanel->setVisible(true);
        mMessageTextBox->setVisible(false);
    }
}

LLOutfitListGearMenuBase* LLOutfitGallery::createGearMenu()
{
    return new LLOutfitGalleryGearMenu(this);
}

static LLDefaultChildRegistry::Register<LLOutfitGalleryItem> r("outfit_gallery_item");

bool LLOutfitGalleryItem::sColorSetInitialized = false;
LLUIColor LLOutfitGalleryItem::sDefaultTextColor;
LLUIColor LLOutfitGalleryItem::sDefaultFavoriteColor;
// <FS:JJ> Outfit folders support
LLUIImage* LLOutfitGalleryItem::sFolderIcon = nullptr;
// </FS:JJ>

LLOutfitGalleryItem::LLOutfitGalleryItem(const Params& p)
    : LLPanel(p),
    mGallery(nullptr),
    mTexturep(nullptr),
    mSelected(false),
    mWorn(false),
    mDefaultImage(true),
    mHidden(false),
    mFavorite(false),
    mOutfitName(""),
    mUUID(LLUUID())
{
    buildFromFile("panel_outfit_gallery_item.xml");
    if (!sColorSetInitialized)
    {
        sDefaultTextColor = LLUIColorTable::instance().getColor("White", LLColor4::white);
        sDefaultFavoriteColor = LLUIColorTable::instance().getColor("InventoryFavoriteColor", LLColor4::white);
        // <FS:JJ> Outfit folders support
        sFolderIcon = LLUI::getUIImage("Outfit_Gallery_Folder");
        // </FS:JJ>
        sColorSetInitialized = true;
    }
}

LLOutfitGalleryItem::~LLOutfitGalleryItem()
{

}

bool LLOutfitGalleryItem::postBuild()
{
    mPreviewIcon = getChild<LLIconCtrl>("preview_outfit");
    setDefaultImage();

    mOutfitNameText = getChild<LLTextBox>("outfit_name");
    mOutfitWornText = getChild<LLTextBox>("outfit_worn_text");
    mTextBgPanel = getChild<LLPanel>("text_bg_panel");
    setOutfitWorn(false);
    mHidden = false;
    return true;
}

void LLOutfitGalleryItem::draw()
{
    LLPanel::draw();

    // Draw border
    static LLUIColor selected_color = LLUIColorTable::instance().getColor("OutfitGalleryItemSelected", LLColor4::white);
    static LLUIColor unselected_color = LLUIColorTable::instance().getColor("OutfitGalleryItemUnselected", LLColor4::white);
    // <FS:JJ> Outfit folders support
    // const LLColor4& border_color = mSelected ? selected_color : unselected_color;
    const bool is_drag_target = (mIsFolder && mDragHoverFrame + 1 >= LLFrameTimer::getFrameCount());
    const LLColor4& border_color = (mSelected || is_drag_target) ? selected_color : unselected_color;
    // </FS:JJ>
    LLRect border = mPreviewIcon->getRect();
    border.mRight = border.mRight + 1;
    // <FS:JJ> Outfit folders support
    const F32 alpha = getTransparencyType() == TT_ACTIVE ? 1.0f : getCurrentTransparency();

    if (mIsFolder && !mTexturep)
    {
        LLRect interior = border;
        interior.stretch(-1);
        gl_rect_2d(interior, LLColor4(0.0f, 0.0f, 0.0f, alpha), true);
        if (sFolderIcon)
        {
            gl_draw_scaled_image(interior.mLeft - 1, interior.mBottom, interior.getWidth(), interior.getHeight(), sFolderIcon->getImage(), UI_VERTEX_COLOR % alpha);
        }
    }
    // </FS:JJ>
    gl_rect_2d(border, border_color, false);

    if (mTexturep)
    {
        LLRect interior = border;
        interior.stretch(-1);

        // Pump the priority
        const F32 stats = (F32)llmin(interior.getWidth() * interior.getHeight(), MAX_OUTFIT_PHOTO_LOAD_WIDTH * MAX_OUTFIT_PHOTO_LOAD_HEIGHT);
        mTexturep->addTextureStats(stats);

        // If the floater is focused, don't apply its alpha to the texture (STORM-677).
        // <FS:JJ> Outfit folders support
        // const F32 alpha = getTransparencyType() == TT_ACTIVE ? 1.0f : getCurrentTransparency();
        // </FS:JJ>
        gl_draw_scaled_image(interior.mLeft - 1, interior.mBottom, interior.getWidth(), interior.getHeight(), mTexturep, UI_VERTEX_COLOR % alpha);
// <FS:JJ> Outfit folders support

        // Draw a small folder badge so folders with custom thumbnails stay distinguishable from outfits.
        if (mIsFolder && sFolderIcon)
        {
            const S32 badge_size = 24;
            gl_draw_scaled_image(interior.mLeft + 3, interior.mTop - badge_size - 3, badge_size, badge_size, sFolderIcon->getImage(), UI_VERTEX_COLOR % alpha);
        }
// </FS:JJ>
    }

    static LLUICachedControl<bool> draw_star("InventoryFavoritesUseStar", true);
    if(mFavorite && draw_star())
    {
        const S32 HPAD = 3;
        // <FS:JJ> Outfit folders support
        // const S32 VPAD = 6; // includes padding for text and for the image
        const S32 VPAD = 4;
        // </FS:JJ>
        const S32 image_size = 14;
        static LLPointer<LLUIImage> fav_img = LLRender2D::getInstance()->getUIImage("Inv_Favorite_Star_Full");

        // <FS:JJ> Outfit folders support
        // const F32 alpha = getTransparencyType() == TT_ACTIVE ? 1.0f : getCurrentTransparency();
        // </FS:JJ>
        gl_draw_scaled_image(
            // <FS:JJ> Outfit folders support
            // border.getWidth() - image_size - HPAD, image_size + VPAD + mOutfitNameText->getRect().getHeight(),
            border.getWidth() - image_size - HPAD, border.mBottom + VPAD,
            // </FS:JJ>
            image_size, image_size, fav_img->getImage(), UI_VERTEX_COLOR % alpha);
     }
}

// <FS:JJ> Outfit folders support
void LLOutfitGalleryItem::setIsFolder(bool is_folder)
{
    mIsFolder = is_folder;
    if (mIsFolder)
    {
        if (!mTexturep && mPreviewIcon)
        {
            mPreviewIcon->setVisible(false);
        }
        mOutfitNameText->setFont(mWorn ? LLFontGL::getFontSansSerifBold() : LLFontGL::getFontSansSerifSmall());
        mOutfitNameText->setText(mOutfitName);
    }
}

void LLOutfitGalleryItem::setSubtitle(const std::string& text)
{
    mSubtitle = text;
    if (mIsFolder && mOutfitWornText)
    {
        mOutfitWornText->setReadOnlyColor(sDefaultTextColor.get());
        mOutfitWornText->setFont(LLFontGL::getFontSansSerifSmall());
        mOutfitWornText->setValue(mSubtitle);
    }
}

void LLOutfitGalleryItem::setItemToolTip(const std::string& tip)
{
    if (mOutfitNameText)
    {
        mOutfitNameText->setToolTip(tip);
    }
    setToolTip(tip);
}

// </FS:JJ>
void LLOutfitGalleryItem::setOutfitName(std::string name)
{
    mOutfitNameText->setText(name);
    mOutfitNameText->setToolTip(name);
    mOutfitName = name;
}

void LLOutfitGalleryItem::setOutfitFavorite(bool is_favorite)
{
    mFavorite = is_favorite;

    static LLCachedControl<bool> use_color(gSavedSettings, "InventoryFavoritesColorText");
    mOutfitNameText->setReadOnlyColor((mFavorite && use_color()) ? sDefaultFavoriteColor : sDefaultTextColor);
}

void LLOutfitGalleryItem::setOutfitWorn(bool value)
{
    mWorn = value;
    mOutfitWornText->setReadOnlyColor(sDefaultTextColor.get());
    mOutfitNameText->setReadOnlyColor(sDefaultTextColor.get());
    // <FS:JJ> Outfit folders support
    if (mIsFolder)
    {
        mOutfitWornText->setFont(LLFontGL::getFontSansSerifSmall());
        mOutfitWornText->setValue(mSubtitle);
        mOutfitNameText->setFont(value ? LLFontGL::getFontSansSerifBold() : LLFontGL::getFontSansSerifSmall());
    }
    else
    {
        LLStringUtil::format_map_t worn_string_args;
        std::string worn_string = getString("worn_string", worn_string_args);
        mOutfitWornText->setFont(value ? LLFontGL::getFontSansSerifBold() : LLFontGL::getFontSansSerifSmall());
        mOutfitNameText->setFont(value ? LLFontGL::getFontSansSerifBold() : LLFontGL::getFontSansSerifSmall());
        mOutfitWornText->setValue(value ? worn_string : "");
    }
    // </FS:JJ>
    mOutfitNameText->setText(mOutfitName); // refresh LLTextViewModel to pick up font changes

    static LLCachedControl<bool> use_color(gSavedSettings, "InventoryFavoritesColorText");
    mOutfitNameText->setReadOnlyColor((mFavorite && use_color()) ? sDefaultFavoriteColor : sDefaultTextColor);
}

void LLOutfitGalleryItem::setSelected(bool value)
{
    mSelected = value;
    mTextBgPanel->setBackgroundVisible(value);
    setOutfitWorn(mWorn);
}

bool LLOutfitGalleryItem::handleMouseDown(S32 x, S32 y, MASK mask)
{
    setFocus(true);
    // <FS:JJ> Outfit folders support
    // return LLUICtrl::handleMouseDown(x, y, mask);
    mDragStartPending = true;
    mDidDrag = false;
    localPointToScreen(x, y, &mDragStartX, &mDragStartY);
    LLToolDragAndDrop::getInstance()->setDragStart(mDragStartX, mDragStartY);
    gFocusMgr.setMouseCapture(this);
    return true;
}

bool LLOutfitGalleryItem::handleHover(S32 x, S32 y, MASK mask)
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
                mUUID,
                LLToolDragAndDrop::SOURCE_AGENT);
            return LLToolDragAndDrop::getInstance()->handleHover(x, y, mask);
        }
        return true;
    }
    return LLPanel::handleHover(x, y, mask);
}

bool LLOutfitGalleryItem::handleMouseUp(S32 x, S32 y, MASK mask)
{
    if (hasMouseCapture() && mDragStartPending)
    {
        mDragStartPending = false;
        mDidDrag = false;
        gFocusMgr.setMouseCapture(nullptr);
        return true;
    }
    return LLPanel::handleMouseUp(x, y, mask);
}

bool LLOutfitGalleryItem::handleDragAndDrop(S32 x, S32 y, MASK mask, bool drop,
                                            EDragAndDropType cargo_type,
                                            void* cargo_data,
                                            EAcceptance* accept,
                                            std::string& tooltip_msg)
{
    if (mIsFolder && cargo_type == DAD_CATEGORY && cargo_data)
    {
        LLInventoryCategory* cat = static_cast<LLInventoryCategory*>(cargo_data);
        if (cat && LLOutfitListBase::canMoveCategoryToFolder(cat->getUUID(), mUUID, tooltip_msg))
        {
            mDragHoverFrame = LLFrameTimer::getFrameCount();
            *accept = ACCEPT_YES_SINGLE;
            if (drop)
            {
                LLOutfitListBase::moveCategoryToFolder(cat->getUUID(), mUUID);
            }
            return true;
        }
        *accept = ACCEPT_NO;
        return true;
    }
    return LLPanel::handleDragAndDrop(x, y, mask, drop, cargo_type, cargo_data, accept, tooltip_msg);
    // </FS:JJ>
}

bool LLOutfitGalleryItem::handleRightMouseDown(S32 x, S32 y, MASK mask)
{
    setFocus(true);
    return LLUICtrl::handleRightMouseDown(x, y, mask);
}

bool LLOutfitGalleryItem::handleDoubleClick(S32 x, S32 y, MASK mask)
{
    // <FS:JJ> Outfit folders support
    if (mIsFolder && mGallery)
    {
        // Defer navigation until double-click unwinding finishes so detaching this tile is safe.
        LLHandle<LLPanel> gallery_handle = mGallery->getHandle();
        const LLUUID folder_id = mUUID;
        doOnIdleOneTime([gallery_handle, folder_id]()
        {
            if (LLOutfitGallery* gallery = dynamic_cast<LLOutfitGallery*>(gallery_handle.get()))
            {
                gallery->navigateToFolder(folder_id);
            }
        });
        return true;
    }
    // </FS:JJ>
    return openOutfitsContent() || LLPanel::handleDoubleClick(x, y, mask);
}

bool LLOutfitGalleryItem::handleKeyHere(KEY key, MASK mask)
{
    if (!mGallery)
    {
        return false;
    }

    bool handled = false;
    switch (key)
    {
        case KEY_LEFT:
            mGallery->moveLeft();
            handled = true;
            break;

        case KEY_RIGHT:
            mGallery->moveRight();
            handled = true;
            break;

        case KEY_UP:
            mGallery->moveUp();
            handled = true;
            break;

        case KEY_DOWN:
            mGallery->moveDown();
            handled = true;
            break;

        default:
            break;
    }
    return handled;
}

void LLOutfitGalleryItem::onFocusLost()
{
    setSelected(false);

    LLPanel::onFocusLost();
}

void LLOutfitGalleryItem::onFocusReceived()
{
    setSelected(true);

    LLPanel::onFocusReceived();
}

bool LLOutfitGalleryItem::openOutfitsContent()
{
    LLTabContainer* appearence_tabs = LLPanelOutfitsInventory::findInstance()->getChild<LLTabContainer>("appearance_tabs");
    if (appearence_tabs && mUUID.notNull())
    {
        appearence_tabs->selectTabByName("outfitslist_tab");
        LLPanel* panel = appearence_tabs->getCurrentPanel();
        if (panel)
        {
            LLAccordionCtrl* accordion = panel->getChild<LLAccordionCtrl>("outfits_accordion");
            LLOutfitsList* outfit_list = dynamic_cast<LLOutfitsList*>(panel);
            if (accordion != NULL && outfit_list != NULL)
            {
                outfit_list->setSelectedOutfitByUUID(mUUID);
                LLAccordionCtrlTab* tab = accordion->getSelectedTab();
                if (tab)
                {
                    tab->showAndFocusHeader();
                    return true;
                }
            }
        }
    }
    return false;
}

bool LLOutfitGalleryItem::setImageAssetId(LLUUID image_asset_id)
{
    LLPointer<LLViewerFetchedTexture> texture = LLViewerTextureManager::getFetchedTexture(image_asset_id, FTT_DEFAULT, MIPMAP_YES, LLGLTexture::BOOST_NONE, LLViewerTexture::FETCHED_TEXTURE);
    if (texture)
    {
        mImageAssetId = image_asset_id;
        mTexturep = texture;
        // *TODO: There was previously logic which attempted to toggle
        // visibility of the preview icon based on certain conditions,
        // however these conditions either did not make sense or were not
        // applicable due to texture streaming. Maybe we should only hide
        // the preview icon if the texture has at least one mip loaded.
        mPreviewIcon->setVisible(false);
        mDefaultImage = false;
        return true;
    }
    return false;
}

LLUUID LLOutfitGalleryItem::getImageAssetId()
{
    return mImageAssetId;
}

void LLOutfitGalleryItem::setDefaultImage()
{
    mTexturep = NULL;
    mImageAssetId.setNull();
    // <FS:JJ> Outfit folders support
    // mPreviewIcon->setVisible(true);
    mPreviewIcon->setVisible(!mIsFolder);
    // </FS:JJ>
    mDefaultImage = true;
}

LLContextMenu* LLOutfitGalleryContextMenu::createMenu()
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
    registrar.add("Outfit.Delete", boost::bind(LLOutfitGallery::onRemoveOutfit, selected_id));
    registrar.add("Outfit.Create", boost::bind(&LLOutfitGalleryContextMenu::onCreate, this, _2));
    registrar.add("Outfit.Thumbnail", boost::bind(&LLOutfitGalleryContextMenu::onThumbnail, this, selected_id));
    registrar.add("Outfit.Favorite", boost::bind(&LLOutfitGalleryContextMenu::onFavorite, this, selected_id));
    registrar.add("Outfit.Save", boost::bind(&LLOutfitGalleryContextMenu::onSave, this, selected_id));
    enable_registrar.add("Outfit.OnEnable", boost::bind(&LLOutfitGalleryContextMenu::onEnable, this, _2));
    enable_registrar.add("Outfit.OnVisible", boost::bind(&LLOutfitGalleryContextMenu::onVisible, this, _2));

    // <FS:JJ> Outfit folders support
    // return createFromFile("menu_gallery_outfit_tab.xml");
    LLContextMenu* menu = createFromFile("menu_gallery_outfit_tab.xml");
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

void LLOutfitGalleryContextMenu::onCreate(const LLSD& data)
{
    LLWearableType::EType type = LLWearableType::getInstance()->typeNameToType(data.asString());
    if (type == LLWearableType::WT_NONE)
    {
        LL_WARNS() << "Invalid wearable type" << LL_ENDL;
        return;
    }

    LLAgentWearables::createWearable(type, true);
}

bool LLOutfitGalleryContextMenu::onEnable(LLSD::String param)
{
    return LLOutfitContextMenu::onEnable(param);
}

bool LLOutfitGalleryContextMenu::onVisible(LLSD::String param)
{
    return LLOutfitContextMenu::onVisible(param);
}

LLOutfitGalleryGearMenu::LLOutfitGalleryGearMenu(LLOutfitListBase* olist)
    : LLOutfitListGearMenuBase(olist)
{
}

void LLOutfitGalleryGearMenu::onUpdateItemsVisibility()
{
    if (!mMenu) return;
    bool have_selection = getSelectedOutfitID().notNull();
    mMenu->setItemVisible("thumbnail", have_selection);
    mMenu->setItemVisible("sort_folders_by_name", true);
    LLOutfitListGearMenuBase::onUpdateItemsVisibility();
}

bool LLOutfitGalleryGearMenu::hasDefaultImage()
{
    LLOutfitGallery* gallery = dynamic_cast<LLOutfitGallery*>(mOutfitList);
    LLUUID selected_outfit_id = getSelectedOutfitID();
    if (gallery && selected_outfit_id.notNull())
    {
        return gallery->hasDefaultImage(selected_outfit_id);
    }
    return true;
}

void LLOutfitGallery::onTextureSelectionChanged(LLInventoryItem* itemp)
{
}

void LLOutfitGallery::refreshOutfit(const LLUUID& category_id)
{
    LLViewerInventoryCategory* category = gInventory.getCategory(category_id);
    if (category)
    {
        bool photo_loaded = false;
        LLUUID asset_id = category->getThumbnailUUID();
        if (asset_id.isNull())
        {
            LLInventoryModel::cat_array_t sub_cat_array;
            LLInventoryModel::item_array_t outfit_item_array;
            // Collect all sub-categories of a given category.
            gInventory.collectDescendents(
                category->getUUID(),
                sub_cat_array,
                outfit_item_array,
                LLInventoryModel::EXCLUDE_TRASH);
            for (LLViewerInventoryItem* outfit_item : outfit_item_array)
            {
                LLViewerInventoryItem* linked_item = outfit_item->getLinkedItem();
                LLUUID asset_id, inv_id;
                std::string item_name;
                if (linked_item != NULL)
                {
                    if (linked_item->getActualType() == LLAssetType::AT_TEXTURE)
                    {
                        asset_id = linked_item->getAssetUUID();
                        inv_id = linked_item->getUUID();
                        item_name = linked_item->getName();
                    }
                }
                else if (outfit_item->getActualType() == LLAssetType::AT_TEXTURE)
                {
                    asset_id = outfit_item->getAssetUUID();
                    inv_id = outfit_item->getUUID();
                    item_name = outfit_item->getName();
                }
                if (category->getThumbnailUUID().notNull())
                {
                    asset_id = category->getThumbnailUUID();
                }
                if (asset_id.notNull())
                {
                    LLOutfitGalleryItem* item = getItem(category_id);
                    if (item)
                    {
                        photo_loaded |= item->setImageAssetId(asset_id);
                    }
                    else
                    {
                        photo_loaded = true;
                    }
                    // Rename links
                    if (!mOutfitRenamePending.isNull() && mOutfitRenamePending.asString() == item_name)
                    {
                        LLViewerInventoryCategory *outfit_cat = gInventory.getCategory(mOutfitRenamePending);
                        LLStringUtil::format_map_t photo_string_args;
                        photo_string_args["OUTFIT_NAME"] = outfit_cat->getName();
                        std::string new_name = getString("outfit_photo_string", photo_string_args);
                        LLSD updates;
                        updates["name"] = new_name;
                        update_inventory_item(inv_id, updates, NULL);
                        mOutfitRenamePending.setNull();
                        LLFloater* appearance_floater = LLFloaterReg::getInstance("appearance");
                        if (appearance_floater)
                        {
                            appearance_floater->setFocus(true);
                        }
                    }
                    if (item_name == LLAppearanceMgr::sExpectedTextureName)
                    {
                        // Images with "appropriate" name take priority
                        break;
                    }
                }
                if (!photo_loaded)
                {
                    LLOutfitGalleryItem* item = getItem(category_id);
                    if (item)
                    {
                        item->setDefaultImage();
                    }
                }
            }
        }
        else
        {
            LLOutfitGalleryItem* item = getItem(category_id);
            if (item)
            {
                item->setImageAssetId(asset_id);
            }
        }
    }

    // <FS:JJ> Outfit folders support
    // if (mGalleryCreated && !LLApp::isExiting())
    if (mGalleryCreated && !LLApp::isExiting() && mRefreshListState.CategoryUUID.isNull())
    // </FS:JJ>
    {
        reArrangeRows();
    }
}

LLToggleableMenu* LLOutfitGallery::getSortMenu()
{
    if (!mSortMenu)
    {
        mSortMenu = new LLOutfitGallerySortMenu(this);
    }
    return mSortMenu->getMenu();
}

LLUUID LLOutfitGallery::getPhotoAssetId(const LLUUID& outfit_id)
{
    outfit_map_t::iterator outfit_it = mOutfitMap.find(outfit_id);
    if (outfit_it != mOutfitMap.end())
    {
        return outfit_it->second->getImageAssetId();
    }
    return LLUUID();
}

LLUUID LLOutfitGallery::getDefaultPhoto()
{
    return LLUUID();
}


//////////////////// LLOutfitGallerySortMenu ////////////////////

LLOutfitGallerySortMenu::LLOutfitGallerySortMenu(LLOutfitListBase* parent_panel)
    : mPanelHandle(parent_panel->getHandle())
{
    LLUICtrl::CommitCallbackRegistry::ScopedRegistrar registrar;
    LLUICtrl::EnableCallbackRegistry::ScopedRegistrar enable_registrar;

    registrar.add("Sort.OnSort", boost::bind(&LLOutfitGallerySortMenu::onSort, this, _2));
    enable_registrar.add("Sort.OnEnable", boost::bind(&LLOutfitGallerySortMenu::onEnable, this, _2));

    mMenu = LLUICtrlFactory::getInstance()->createFromFile<LLToggleableMenu>(
        "menu_outfit_gallery_sort.xml", gMenuHolder, LLViewerMenuHolderGL::child_registry_t::instance());
    llassert(mMenu);
}


LLToggleableMenu* LLOutfitGallerySortMenu::getMenu()
{
    return mMenu;
}

void LLOutfitGallerySortMenu::updateItemsVisibility()
{
    onUpdateItemsVisibility();
}

void LLOutfitGallerySortMenu::onUpdateItemsVisibility()
{
    if (!mMenu) return;
}

bool LLOutfitGallerySortMenu::onEnable(LLSD::String param)
{
    static LLCachedControl<S32> sort_order(gSavedSettings, "OutfitGallerySortOrder", 0);
    if ("favorites_to_top" == param)
    {
        return sort_order == 2;
    }
    else if ("images_to_top" == param)
    {
        return sort_order == 1;
    }
    else if ("by_name" == param)
    {
        return sort_order == 0;
    }
    // <FS:JJ> Outfit folders support
    else if ("show_folders" == param)
    {
        return LLOutfitListBase::getShowFolders();
    }
    // </FS:JJ>

    return false;
}

void LLOutfitGallerySortMenu::onSort(LLSD::String param)
{
    // <FS:JJ> Outfit folders support
    if ("show_folders" == param)
    {
        gSavedSettings.setBOOL("FSOutfitsShowFolders", !gSavedSettings.getBOOL("FSOutfitsShowFolders"));
        return;
    }

    // </FS:JJ>
    S32 sort_order = gSavedSettings.getS32("OutfitGallerySortOrder");
    S32 new_sort_order = 0;
    if ("favorites_to_top" == param)
    {
        new_sort_order = 2;
    }
    else if ("images_to_top" == param)
    {
        new_sort_order = 1;
    }
    else if ("by_name" == param)
    {
        new_sort_order = 0;
    }
    if (sort_order == new_sort_order)
    {
        new_sort_order = sort_order ? 0 : 1;
    }
    gSavedSettings.setS32("OutfitGallerySortOrder", new_sort_order);

    LLOutfitGallery* gallery = dynamic_cast<LLOutfitGallery*>(mPanelHandle.get());
    if (gallery)
    {
        gallery->reArrangeRows();
    }
}

