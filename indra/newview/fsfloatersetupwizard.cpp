/**
 * @file fsfloatersetupwizard.cpp
 * @brief Configuration wizard
 *
 * $LicenseInfo:firstyear=2026&license=fsviewerlgpl$
 * Phoenix Firestorm Viewer Source Code
 * Copyright (C) 2026, Trish @ The Phoenix Firestorm Project, Inc.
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

#include "fsfloatersetupwizard.h"

#include "llappviewer.h"
#include "llavatarnamecache.h"
#include "llbutton.h"
#include "llcheckboxctrl.h"
#include "llfloaterperms.h"
#include "llfloaterpreference.h"
#include "llfloaterreg.h"
#include "llradiogroup.h"
#include "llscrollcontainer.h"
#include "llscrolllistctrl.h"
#include "llscrolllistitem.h"
#include "llstartup.h"
#include "lltextbox.h"
#include "lluicolortable.h"
#include "lluictrlfactory.h"
#include "llviewercontrol.h"
#include "llvoavatar.h"
#include "llxmlnode.h"

// Content version constants
constexpr S32 FIRST_CONTENT_VERSION = 1;
constexpr S32 ASK_AGAIN = -1;
constexpr S32 NEVER_ASK = S32_MAX;

// UI Layout constants (TODO: Might need more room for translations)
constexpr S32 COMPARED_PER_ROW = 2;
constexpr S32 ANSWERS_PER_COLUMN = 6;
constexpr S32 ANSWER_HEIGHT = 20;
constexpr S32 ANSWER_PADDING = 40;
constexpr S32 QUESTION_SPACING = 14;

namespace
{
    std::string get_string(LLXMLNodePtr node, const char* name)
    {
        std::string value;
        node->getAttributeString(name, value);
        return value;
    }

    bool get_bool(LLXMLNodePtr node, const char* name)
    {
        return get_string(node, name) == "true";
    }

    S32 get_since(LLXMLNodePtr node)
    {
        return llmax(LLSD(get_string(node, "since")).asInteger(), FIRST_CONTENT_VERSION);
    }

    std::set<std::string> split_names(const std::string& list)
    {
        std::vector<std::string> names;
        LLStringUtil::getTokens(list, names, " ");
        return { names.begin(), names.end() };
    }

    std::set<std::string> get_names(LLXMLNodePtr node, const char* name)
    {
        return split_names(get_string(node, name));
    }

    template<typename T>
    void read_entry(LLXMLNodePtr node, T& entry)
    {
        entry.mName = get_string(node, "name");
        entry.mLabel = get_string(node, "label");
        entry.mDescription = get_string(node, "description");
    }

    // True if at least one name is in both sets
    bool overlaps(const std::set<std::string>& first, const std::set<std::string>& second)
    {
        for (const std::string& name : first)
        {
            if (second.contains(name))
            {
                return true;
            }
        }
        return false;
    }

    // True if at least one name has this text in it
    bool contains_part(const std::set<std::string>& names, const std::string& part)
    {
        for (const std::string& name : names)
        {
            if (name.find(part) != std::string::npos)
            {
                return true;
            }
        }
        return false;
    }

    // Adds a row at the bottom of a scrolling list
    LLPanel* add_row(LLPanel* list, const std::string& file)
    {
        LLPanel* row = LLUICtrlFactory::getInstance()->createFromFile<LLPanel>(file, list, LLPanel::child_registry_t::instance());
        if (row)
        {
            list->reshape(list->getRect().getWidth(), list->getRect().getHeight() + row->getRect().getHeight());
            row->setOrigin(0, 0);
        }
        return row;
    }

    bool is_logged_in()
    {
        return LLStartUp::getStartupState() == STATE_STARTED;
    }

    LLUIColor get_restart_color()
    {
        return LLUIColorTable::instance().getColor("LtRed");
    }

    void append_restart_mark(LLTextBox* text)
    {
        text->appendText("*", false, LLStyle::Params().color(get_restart_color()));
    }
}

///////////////////////////////////////////////////////////////////////////////
// Settings and answers

LLControlVariable* FSFloaterSetupWizard::Setting::getControl() const
{
    LLControlGroup& group = mPerAccount ? gSavedPerAccountSettings : gSavedSettings;
    return group.getControl(mName).get();
}

LLSD FSFloaterSetupWizard::Setting::getTypedValue() const
{
    const LLSD value(mValue);
    LLControlVariable* control = getControl();
    switch (control ? control->type() : TYPE_STRING)
    {
        case TYPE_BOOLEAN:
            return LLSD(value.asInteger() != 0);
        case TYPE_S32:
        case TYPE_U32:
            return LLSD(value.asInteger());
        case TYPE_F32:
            return LLSD(value.asReal());
        default:
            return value;
    }
}

bool FSFloaterSetupWizard::Setting::isCurrent() const
{
    LLControlVariable* control = getControl();
    if (!control)
    {
        return false;
    }

    const LLSD current = control->getValue();
    const LLSD value = getTypedValue();
    switch (control->type())
    {
        case TYPE_BOOLEAN:
            return current.asBoolean() == value.asBoolean();
        case TYPE_F32:
            return fabs(current.asReal() - value.asReal()) < 0.001;
        default:
            return current.asString() == value.asString();
    }
}

bool FSFloaterSetupWizard::Option::isCurrent() const
{
    for (const Setting& setting : mSettings)
    {
        if (setting.mCompare && !setting.isCurrent())
        {
            return false;
        }
    }
    return true;
}

const FSFloaterSetupWizard::Option* FSFloaterSetupWizard::Question::findOption(const std::string& name) const
{
    for (const Option& option : mOptions)
    {
        if (option.mName == name)
        {
            return &option;
        }
    }
    return nullptr;
}

const FSFloaterSetupWizard::Option* FSFloaterSetupWizard::Question::getCurrent() const
{
    for (const Option& option : mOptions)
    {
        if (option.isCurrent())
        {
            return &option;
        }
    }
    return nullptr;
}

bool FSFloaterSetupWizard::Question::hasPictures() const
{
    for (const Option& option : mOptions)
    {
        if (!option.mImage.empty())
        {
            return true;
        }
    }
    return false;
}

bool FSFloaterSetupWizard::Question::needsRestart() const
{
    return mRestart || (mRestartOnceLoggedIn && is_logged_in());
}

///////////////////////////////////////////////////////////////////////////////
// Setup

FSFloaterSetupWizard::FSFloaterSetupWizard(const LLSD& key)
:   LLFloater(key)
{
}

bool FSFloaterSetupWizard::postBuild()
{
    if (!loadContent())
    {
        return false;
    }

    LLPanel* list = getChild<LLPanel>("playstyles");
    list->reshape(list->getRect().getWidth(), 0);
    for (const Entry& playstyle : mPlaystyles)
    {
        LLPanel* row = add_row(list, "panel_fs_setup_wizard_playstyle.xml");
        if (!row)
        {
            return false;
        }

        LLCheckBoxCtrl* check = row->getChild<LLCheckBoxCtrl>("check");
        check->setLabel(playstyle.mLabel);
        row->getChild<LLTextBox>("description")->setText(playstyle.mDescription);
        mPlaystyleChecks.push_back(check);
    }
    getChild<LLScrollContainer>("playstyles_scroll")->goToTop();

    getChild<LLButton>("quick_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStart(false); });
    getChild<LLButton>("full_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onStart(true); });
    getChild<LLButton>("later_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { closeFloater(); });
    getChild<LLButton>("ignore_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onIgnore(); });
    getChild<LLButton>("back_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onBack(); });
    getChild<LLButton>("next_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { onNext(); });
    getChild<LLButton>("undo_btn")->setCommitCallback([this](LLUICtrl*, const LLSD&) { undoChanges(); });
    getChild<LLButton>("restart_btn")->setCommitCallback([](LLUICtrl*, const LLSD&) { LLAppViewer::instance()->requestQuit(); });

    LLTextBox* legend = getChild<LLTextBox>("restart_legend");
    legend->setText(LLStringUtil::null);
    append_restart_mark(legend);
    legend->appendText(" " + getString("restart_legend"), false);

    pickSavedPlaystyles();

    return true;
}

// static
void FSFloaterSetupWizard::openIfNeeded()
{
    static bool opened = false;
    if (opened)
    {
        return;
    }

    const bool first_run = gSavedSettings.getBOOL("FirstLoginThisInstall");
    S32 seen = gSavedSettings.getS32("FSSetupWizardSeenVersion");
    const bool full = seen == ASK_AGAIN || (first_run && seen == 0);

    // The full wizard is best done before logging in, as the language and skin need a restart.
    // New questions can wait until everything is loaded, and some need an account.
    if (!full && !is_logged_in())
    {
        return;
    }

    FSFloaterSetupWizard* wizard = LLFloaterReg::getTypedInstance<FSFloaterSetupWizard>("fs_setup_wizard");
    if (!wizard)
    {
        return;
    }

    seen = llmax(seen, FIRST_CONTENT_VERSION);
    if (!full && seen >= wizard->mContentVersion)
    {
        return;
    }

    // Asks again at the next start, unless it is finished or ignored
    gSavedSettings.setS32("FSSetupWizardSeenVersion", full ? ASK_AGAIN : seen);

    LLSD key;
    key["auto"] = true;
    if (!full)
    {
        key["seen"] = seen;
        wizard->mSeenVersion = seen;
        wizard->readPlaystyles();
        if (wizard->countNews() == 0)
        {
            gSavedSettings.setS32("FSSetupWizardSeenVersion", wizard->mContentVersion);
            return;
        }
    }
    opened = true;
    LL_INFOS("SetupWizard") << "Opening for " << (full ? "the first run" : "new questions") << LL_ENDL;
    LLFloaterReg::showInstance("fs_setup_wizard", key);
}

void FSFloaterSetupWizard::pickSavedPlaystyles()
{
    const name_set_t names = split_names(gSavedSettings.getString("FSSetupWizardPlaystyles"));
    for (size_t i = 0; i < mPlaystyles.size(); ++i)
    {
        mPlaystyleChecks[i]->set(names.count(mPlaystyles[i].mName) > 0);
    }
}

void FSFloaterSetupWizard::readPlaystyles()
{
    mPickedStyles.clear();
    for (size_t i = 0; i < mPlaystyles.size(); ++i)
    {
        if (mPlaystyleChecks[i]->get())
        {
            mPickedStyles.insert(mPlaystyles[i].mName);
        }
    }
}

S32 FSFloaterSetupWizard::countNews() const
{
    S32 count = 0;
    for (const Question& question : mQuestions)
    {
        if (isAvailable(question))
        {
            ++count;
        }
    }
    return count;
}

void FSFloaterSetupWizard::onOpen(const LLSD& key)
{
    LLFloater::onOpen(key);

    mSeenVersion = key["seen"].asInteger();
    mOpenedByItself = key["auto"].asBoolean();

    // Always start on the first page: settings, or the login state, may have changed. Earlier answers are kept.
    buildSteps();
    showStep(0);
}

bool FSFloaterSetupWizard::loadContent()
{
    LLXMLNodePtr root;
    if (!LLUICtrlFactory::getLayeredXMLNode("fs_setup_wizard.xml", root) || root.isNull())
    {
        LL_WARNS("SetupWizard") << "Could not read fs_setup_wizard.xml" << LL_ENDL;
        return false;
    }

    for (LLXMLNodePtr section = root->getFirstChild(); section.notNull(); section = section->getNextSibling())
    {
        for (LLXMLNodePtr node = section->getFirstChild(); node.notNull(); node = node->getNextSibling())
        {
            if (node->hasName("playstyle"))
            {
                read_entry(node, mPlaystyles.emplace_back());
            }
            else if (node->hasName("page"))
            {
                read_entry(node, mPages.emplace_back());
            }
            else if (node->hasName("shortcut"))
            {
                Shortcut& shortcut = mShortcuts.emplace_back();
                read_entry(node, shortcut);
                shortcut.mFloater = get_string(node, "floater");
                shortcut.mTab = get_string(node, "tab");
                shortcut.mNeedsLogin = get_bool(node, "login");
                shortcut.mStyles = get_names(node, "styles");
                shortcut.mSince = get_since(node);
                mContentVersion = llmax(mContentVersion, shortcut.mSince);
            }
            else if (node->hasName("question"))
            {
                Question question;
                read_entry(node, question);
                question.mPage = get_string(node, "page");
                question.mEssential = get_bool(node, "essential");
                question.mRestart = get_bool(node, "restart");
                question.mRestartOnceLoggedIn = get_string(node, "restart") == "login";
                question.mStyles = get_names(node, "styles");
                question.mSince = get_since(node);

                bool valid = true;
                for (LLXMLNodePtr option_node = node->getFirstChild(); option_node.notNull(); option_node = option_node->getNextSibling())
                {
                    if (!option_node->hasName("option"))
                    {
                        continue;
                    }

                    Option& option = question.mOptions.emplace_back();
                    read_entry(option_node, option);
                    option.mSuggestedFor = get_names(option_node, "suggested_for");
                    option.mImage = get_string(option_node, "image");
                    option.mSkipsPage = get_bool(option_node, "skips_page");

                    for (LLXMLNodePtr set_node = option_node->getFirstChild(); set_node.notNull(); set_node = set_node->getNextSibling())
                    {
                        if (!set_node->hasName("set"))
                        {
                            continue;
                        }

                        Setting& setting = option.mSettings.emplace_back();
                        setting.mName = get_string(set_node, "name");
                        setting.mValue = get_string(set_node, "value");
                        setting.mPerAccount = get_bool(set_node, "account");
                        setting.mCompare = get_string(set_node, "compare") != "false";

                        // The per account settings are only declared once logged in
                        if (!setting.mPerAccount && !setting.getControl())
                        {
                            LL_WARNS("SetupWizard") << "Question " << question.mName << " uses unknown setting " << setting.mName << LL_ENDL;
                            valid = false;
                        }
                    }
                }

                if (valid)
                {
                    mQuestions.push_back(question);
                    mContentVersion = llmax(mContentVersion, question.mSince);
                }
            }
        }
    }

    return !mPlaystyles.empty() && !mQuestions.empty();
}

///////////////////////////////////////////////////////////////////////////////
// What to ask and suggest

bool FSFloaterSetupWizard::isAvailable(const Question& question) const
{
    if (question.mSince <= mSeenVersion || isSkipped(question))
    {
        return false;
    }

    // Someone who updated may never have picked any playstyles. Then all the new questions are shown.
    const bool any_style = question.mStyles.empty() || (mSeenVersion > 0 && mPickedStyles.empty());
    if (!any_style && !overlaps(question.mStyles, mPickedStyles))
    {
        return false;
    }

    for (const Option& option : question.mOptions)
    {
        for (const Setting& setting : option.mSettings)
        {
            if (setting.mPerAccount && (!is_logged_in() || !setting.getControl()))
            {
                return false;
            }
        }
    }
    return true;
}

bool FSFloaterSetupWizard::isSkipped(const Question& question) const
{
    for (const Question& other : mQuestions)
    {
        if (&other == &question || other.mPage != question.mPage)
        {
            continue;
        }

        const Option* answer = getAnswer(other);
        for (const Option& option : other.mOptions)
        {
            if (option.mSkipsPage && (answer ? answer == &option : option.isCurrent()))
            {
                return true;
            }
        }
    }
    return false;
}

bool FSFloaterSetupWizard::isAsked(const Question& question) const
{
    return question.mEssential
        || mSeenVersion > 0
        || mFull
        || getSuggestion(question).mConflict;
}

FSFloaterSetupWizard::Suggestion FSFloaterSetupWizard::getSuggestion(const Question& question) const
{
    Suggestion suggestion;
    for (const Option& option : question.mOptions)
    {
        if (!overlaps(option.mSuggestedFor, mPickedStyles))
        {
            continue;
        }

        if (suggestion.mOption)
        {
            suggestion.mOption = nullptr;
            suggestion.mStyles.clear();
            suggestion.mConflict = true;
            break;
        }

        suggestion.mOption = &option;
        for (const Entry& playstyle : mPlaystyles)
        {
            if (mPickedStyles.count(playstyle.mName) && option.mSuggestedFor.count(playstyle.mName))
            {
                suggestion.mStyles += (suggestion.mStyles.empty() ? "" : ", ") + playstyle.mLabel;
            }
        }
    }
    return suggestion;
}

const FSFloaterSetupWizard::Option* FSFloaterSetupWizard::getAnswer(const Question& question) const
{
    auto it = mAnswers.find(question.mName);
    return it != mAnswers.end() ? question.findOption(it->second) : getSuggestion(question).mOption;
}

std::string FSFloaterSetupWizard::getCurrentLabel(const Question& question) const
{
    if (const Option* current = question.getCurrent())
    {
        return current->mLabel;
    }

    const std::vector<Setting>& settings = question.mOptions.front().mSettings;
    if (settings.size() == 1 && settings.front().getControl())
    {
        LLControlVariable* control = settings.front().getControl();
        if (control->isType(TYPE_F32))
        {
            return llformat("%g", control->getValue().asReal());
        }
        if (!control->isType(TYPE_BOOLEAN))
        {
            return control->getValue().asString();
        }
    }
    return getString("other_value");
}

///////////////////////////////////////////////////////////////////////////////
// Pages

void FSFloaterSetupWizard::buildSteps()
{
    readPlaystyles();

    mSteps.clear();
    if (mSeenVersion > 0)
    {
        mSteps.push_back({ EStep::NEWS, getString("title_news"), {} });
    }
    else
    {
        mSteps.push_back({ EStep::WELCOME, getString("title_welcome"), {} });
    }

    for (const Entry& page : mPages)
    {
        std::vector<const Question*> questions;
        for (const Question& question : mQuestions)
        {
            if (question.mPage == page.mName && isAvailable(question) && isAsked(question))
            {
                questions.push_back(&question);
            }
        }

        // As many on each page as fit
        S32 space = 0;
        for (const Question* question : questions)
        {
            LLPanel* panel = layoutQuestion(*question);
            if (!panel)
            {
                continue;
            }

            const S32 height = panel->getRect().getHeight();
            if (question == questions.front() || height > space)
            {
                mSteps.push_back({ EStep::QUESTIONS, page.mLabel, {} });
                space = getChild<LLPanel>("panel_questions")->getRect().getHeight();
            }
            mSteps.back().mQuestions.push_back(question);
            space -= height;
        }
    }

    for (const Shortcut& shortcut : mShortcuts)
    {
        if (shortcut.mSince > mSeenVersion)
        {
            mSteps.push_back({ EStep::SHORTCUTS, getString("title_shortcuts"), {} });
            break;
        }
    }
    mSteps.push_back({ EStep::REVIEW, getString("title_review"), {} });
    mSteps.push_back({ EStep::DONE, getString("title_done"), {} });
}

void FSFloaterSetupWizard::showStep(size_t index)
{
    mStepIndex = llmin(index, mSteps.size() - 1);
    const Step& step = mSteps[mStepIndex];
    mCompared = nullptr;

    getChild<LLTextBox>("page_title")->setText(step.mTitle);

    LLStringUtil::format_map_t args;
    args["[STEP]"] = std::to_string(mStepIndex + 1);
    args["[TOTAL]"] = std::to_string(mSteps.size());
    // The number of pages depends on the playstyles, so it isn't known on the first page.
    getChild<LLTextBox>("progress")->setText(mStepIndex == 0 ? std::string() : getString("progress", args));

    getChild<LLPanel>("panel_welcome")->setVisible(step.mType == EStep::WELCOME);
    getChild<LLPanel>("panel_news")->setVisible(step.mType == EStep::NEWS);
    getChild<LLPanel>("panel_questions")->setVisible(step.mType == EStep::QUESTIONS);
    getChild<LLPanel>("panel_compare")->setVisible(false);
    getChild<LLPanel>("panel_shortcuts")->setVisible(step.mType == EStep::SHORTCUTS);
    getChild<LLPanel>("panel_review")->setVisible(step.mType == EStep::REVIEW);
    getChild<LLPanel>("panel_done")->setVisible(step.mType == EStep::DONE);

    getChild<LLButton>("back_btn")->setVisible(mStepIndex > 0 && step.mType != EStep::DONE);
    getChild<LLButton>("undo_btn")->setVisible(!mUndo.empty() && (mStepIndex == 0 || step.mType == EStep::DONE));

    std::string next = "next";
    if (step.mType == EStep::REVIEW)
    {
        next = "apply";
    }
    else if (step.mType == EStep::DONE)
    {
        next = "close";
    }
    getChild<LLButton>("next_btn")->setLabel(getString(next));
    getChild<LLButton>("next_btn")->setVisible(step.mType != EStep::WELCOME);
    getChild<LLButton>("later_btn")->setVisible(mStepIndex == 0 && mOpenedByItself);
    getChild<LLButton>("ignore_btn")->setVisible(mStepIndex == 0 && mOpenedByItself);

    bool any_restart = false;
    for (const Question* question : step.mQuestions)
    {
        any_restart |= question->needsRestart();
    }
    getChild<LLTextBox>("restart_legend")->setVisible(any_restart);

    switch (step.mType)
    {
        case EStep::NEWS:
            args["[COUNT]"] = std::to_string(countNews());
            getChild<LLTextBox>("news")->setText(getString("news", args));
            break;
        case EStep::QUESTIONS:
            showQuestions(step);
            break;
        case EStep::SHORTCUTS:
            showShortcuts();
            break;
        case EStep::REVIEW:
            showReview();
            break;
        default:
            break;
    }
}

void FSFloaterSetupWizard::showQuestions(const Step& step)
{
    for (const auto& [question, panel] : mQuestionPanels)
    {
        panel->setVisible(false);
    }

    S32 top = getChild<LLPanel>("panel_questions")->getRect().getHeight();
    for (const Question* question : step.mQuestions)
    {
        LLPanel* panel = mQuestionPanels[question];
        top -= panel->getRect().getHeight();
        panel->setOrigin(0, top);
        panel->setVisible(true);
        showPicture(*question);
    }
}

LLPanel* FSFloaterSetupWizard::layoutQuestion(const Question& question)
{
    LLPanel*& panel = mQuestionPanels[&question];
    if (!panel)
    {
        panel = LLUICtrlFactory::getInstance()->createFromFile<LLPanel>(
            "panel_fs_setup_wizard_question.xml", getChild<LLPanel>("panel_questions"), LLPanel::child_registry_t::instance());
        if (!panel)
        {
            mQuestionPanels.erase(&question);
            return nullptr;
        }
        panel->getChild<LLButton>("picture")->setCommitCallback([this, &question](LLUICtrl*, const LLSD&) { showComparison(question); });
        panel->getChild<LLTextBox>("compare")->setClickedCallback([this, &question](void*) { showComparison(question); });
    }
    panel->setVisible(false);

    const bool pictures = question.hasPictures();
    LLView* picture = panel->getChild<LLView>("picture");
    LLTextBox* compare = panel->getChild<LLTextBox>("compare");
    LLTextBox* label = panel->getChild<LLTextBox>("label");
    LLTextBox* description = panel->getChild<LLTextBox>("description");
    LLTextBox* suggestion_text = panel->getChild<LLTextBox>("suggestion");
    picture->setVisible(pictures);
    compare->setVisible(pictures);

    const S32 panel_top = panel->getRect().getHeight();
    const S32 left = label->getRect().mLeft;
    const S32 width = (pictures ? picture->getRect().mLeft : picture->getRect().mRight) - left;
    S32 top = description->getRect().mTop;

    label->reshape(width, label->getRect().getHeight());
    setQuestionLabel(label, question);

    description->setVisible(!question.mDescription.empty());
    if (!question.mDescription.empty())
    {
        description->reshape(width, description->getRect().getHeight());
        description->setText(question.mDescription);
        const S32 description_height = description->getTextPixelHeight();
        description->reshape(width, description_height); // moves the text too, setRect() doesn't
        description->setOrigin(left, top - description_height);
        top -= description_height + 4;
    }
    top -= addAnswers(panel, question, top, width);

    const Suggestion suggestion = getSuggestion(question);
    std::string note;
    if (suggestion.mConflict)
    {
        note = getString("suggestion_conflict");
    }
    else if (suggestion.mOption)
    {
        LLStringUtil::format_map_t args;
        args["[PLAYSTYLES]"] = suggestion.mStyles;
        note = getString("suggestion", args);
    }
    suggestion_text->setText(note);
    suggestion_text->setVisible(!note.empty());
    if (!note.empty())
    {
        const S32 height = suggestion_text->getRect().getHeight();
        suggestion_text->setRect(LLRect(left, top, left + width, top - height));
        top -= height;
    }

    if (pictures)
    {
        top = llmin(top, compare->getRect().mBottom);
    }
    panel->reshape(panel->getRect().getWidth(), panel_top - top + QUESTION_SPACING);
    return panel;
}

// Returns the height of the radio buttons
S32 FSFloaterSetupWizard::addAnswers(LLPanel* panel, const Question& question, S32 top, S32 width)
{
    if (LLView* old = panel->findChild<LLView>("answers"))
    {
        panel->removeChild(old);
        delete old;
    }

    const Option* current = question.getCurrent();
    const std::string current_label = getCurrentLabel(question);
    const std::string current_prefix = getString("current") + " ";
    std::vector<std::pair<std::string, std::string>> answers; // name and label
    if (!current)
    {
        // None of the pre-defined answers, but it can be kept as one to show the current custom option
        answers.emplace_back(std::string(), current_prefix + current_label);
    }
    for (const Option& option : question.mOptions)
    {
        answers.emplace_back(option.mName, (&option == current ? current_prefix : "") + option.mLabel);
    }

    S32 column_width = 0;
    for (const auto& [name, label] : answers)
    {
        column_width = llmax(column_width, LLFontGL::getFontSansSerif()->getWidth(label) + ANSWER_PADDING);
    }

    const S32 count = (S32)answers.size();
    const S32 columns = llclamp((count + ANSWERS_PER_COLUMN - 1) / ANSWERS_PER_COLUMN, 1, llmax(1, width / column_width));
    const S32 rows = (count + columns - 1) / columns;
    const S32 height = rows * ANSWER_HEIGHT;

    LLRadioGroup::Params params;
    params.name("answers");
    const S32 left = panel->getChild<LLView>("label")->getRect().mLeft;
    params.rect(LLRect(left, top, left + width, top - height));
    params.follows.flags(FOLLOWS_LEFT | FOLLOWS_TOP);
    for (S32 i = 0; i < count; ++i)
    {
        const S32 item_left = i / rows * column_width;
        const S32 item_top = height - i % rows * ANSWER_HEIGHT;
        LLRadioGroup::ItemParams item;
        item.name("answer_" + std::to_string(i));
        item.value(LLSD(answers[i].first));
        item.label(answers[i].second);
        item.font(LLFontGL::getFontSansSerif());
        item.rect(LLRect(item_left, item_top, item_left + column_width, item_top - ANSWER_HEIGHT));
        params.items.add(item);
    }

    LLRadioGroup* group = LLUICtrlFactory::create<LLRadioGroup>(params, panel);
    const Option* answer = getAnswer(question);
    if (!answer)
    {
        answer = current;
    }
    group->setSelectedByValue(LLSD(answer ? answer->mName : std::string()), true);

    // Without a matching pre-defined value, the current value is the first one in the list
    const size_t current_index = current ? current - question.mOptions.data() : 0;
    LLView* current_item = group->getChild<LLView>("answer_" + std::to_string(current_index));
    for (LLView* child : *current_item->getChildList())
    {
        if (LLTextBox* text = dynamic_cast<LLTextBox*>(child))
        {
            setAnswerLabel(text, current_label, true);
            text->reshapeToFitText();
        }
    }
    group->setCommitCallback([this, &question](LLUICtrl* ctrl, const LLSD&) { onAnswer(question, ctrl->getValue().asString()); });
    return height;
}

void FSFloaterSetupWizard::setQuestionLabel(LLTextBox* text, const Question& question)
{
    text->setText(question.mLabel);
    if (question.needsRestart())
    {
        text->appendText(" ", false);
        append_restart_mark(text);
    }
}

void FSFloaterSetupWizard::setAnswerLabel(LLTextBox* text, const std::string& label, bool current)
{
    text->setText(LLStringUtil::null);
    if (current)
    {
        text->appendText(getString("current") + " ", false, LLStyle::Params().font(LLFontGL::getFontSansSerifSmallBold()));
    }
    text->appendText(label, false);
}

void FSFloaterSetupWizard::showPicture(const Question& question)
{
    if (!question.hasPictures())
    {
        return;
    }

    const Option* shown = getAnswer(question);
    if (!shown)
    {
        const Option* current = question.getCurrent();
        shown = current ? current : &question.mOptions.front();
    }
    mQuestionPanels[&question]->getChild<LLButton>("picture")->setImages(shown->mImage, shown->mImage);
}

void FSFloaterSetupWizard::showComparison(const Question& question)
{
    mCompared = &question;
    const Option* answer = getAnswer(*mCompared);

    setQuestionLabel(getChild<LLTextBox>("compare_question"), *mCompared);
    getChild<LLTextBox>("restart_legend")->setVisible(mCompared->needsRestart());
    addComparedPictures(mCompared->mOptions.size());
    for (size_t i = 0; i < mComparedPictures.size(); ++i)
    {
        LLPanel* panel = mComparedPictures[i];
        panel->setVisible(i < mCompared->mOptions.size());
        if (i >= mCompared->mOptions.size())
        {
            continue;
        }

        const Option& option = mCompared->mOptions[i];
        panel->getChild<LLButton>("picture")->setImages(option.mImage, option.mImage);
        LLTextBox* label = panel->getChild<LLTextBox>("label");
        label->setColor(LLUIColorTable::instance().getColor(&option == answer ? "EmphasisColor" : "LabelTextColor"));
        setAnswerLabel(label, option.mLabel, option.isCurrent());
    }

    getChild<LLPanel>("panel_questions")->setVisible(false);
    getChild<LLPanel>("panel_compare")->setVisible(true);
    getChild<LLScrollContainer>("compare_scroll")->goToTop();
    getChild<LLButton>("next_btn")->setVisible(false);
}

void FSFloaterSetupWizard::addComparedPictures(size_t count)
{
    LLPanel* container = getChild<LLPanel>("compare_pictures");
    while (mComparedPictures.size() < count)
    {
        const size_t index = mComparedPictures.size();
        LLPanel* panel = LLUICtrlFactory::getInstance()->createFromFile<LLPanel>(
            "panel_fs_setup_wizard_picture.xml", container, LLPanel::child_registry_t::instance());
        if (!panel)
        {
            return;
        }
        panel->getChild<LLButton>("picture")->setCommitCallback([this, index](LLUICtrl*, const LLSD&) { onComparisonPicked(index); });
        mComparedPictures.push_back(panel);
    }

    // Add scrollbar if needed
    const S32 width = mComparedPictures.front()->getRect().getWidth();
    const S32 height = mComparedPictures.front()->getRect().getHeight();
    const S32 rows = ((S32)count + COMPARED_PER_ROW - 1) / COMPARED_PER_ROW;
    container->reshape(container->getRect().getWidth(), rows * height);
    for (S32 i = 0; i < (S32)mComparedPictures.size(); ++i)
    {
        mComparedPictures[i]->setOrigin(i % COMPARED_PER_ROW * width, (rows - 1 - i / COMPARED_PER_ROW) * height);
    }
}

void FSFloaterSetupWizard::showShortcuts()
{
    std::vector<const Shortcut*> shown;
    for (const Shortcut& shortcut : mShortcuts)
    {
        if (shortcut.mSince > mSeenVersion)
        {
            shown.push_back(&shortcut);
        }
    }

    // Everyone and picked playstyles first, otherwise by xml order
    std::stable_partition(shown.begin(), shown.end(), [this](const Shortcut* shortcut)
    {
        return shortcut->mStyles.empty() || overlaps(shortcut->mStyles, mPickedStyles);
    });

    LLPanel* container = getChild<LLPanel>("shortcuts");
    container->deleteAllChildren();
    container->reshape(container->getRect().getWidth(), 0);
    for (const Shortcut* shortcut : shown)
    {
        LLPanel* panel = add_row(container, "panel_fs_setup_wizard_shortcut.xml");
        if (!panel)
        {
            return;
        }

        panel->getChild<LLTextBox>("label")->setText(shortcut->mLabel);
        panel->getChild<LLTextBox>("description")->setText(shortcut->mDescription);
        LLButton* open = panel->getChild<LLButton>("open");
        open->setEnabled(!shortcut->mNeedsLogin || is_logged_in());
        open->setCommitCallback([this, shortcut](LLUICtrl*, const LLSD&) { onShortcut(*shortcut); });
    }
    getChild<LLScrollContainer>("shortcuts_scroll")->goToTop();
}

void FSFloaterSetupWizard::showReview()
{
    LLScrollListCtrl* list = getChild<LLScrollListCtrl>("changes");
    list->deleteAllItems();
    bool restart = false;

    // Suggestions for questions that weren't asked are listed too, that way no viewer defaults can be changed without the user's knowledge
    for (const Question& question : mQuestions)
    {
        const Option* answer = isAvailable(question) ? getAnswer(question) : nullptr;
        if (!answer || answer->isCurrent())
        {
            continue;
        }

        LLSD row;
        row["value"] = question.mName;
        row["columns"][0]["column"] = "apply";
        row["columns"][0]["type"] = "checkbox";
        row["columns"][0]["value"] = true;
        row["columns"][1]["column"] = "restart";
        row["columns"][1]["value"] = question.needsRestart() ? "*" : "";
        row["columns"][2]["column"] = "question";
        row["columns"][2]["value"] = question.mLabel;
        row["columns"][2]["tool_tip"] = question.mLabel;
        row["columns"][3]["column"] = "now";
        row["columns"][3]["value"] = getCurrentLabel(question);
        row["columns"][3]["tool_tip"] = getCurrentLabel(question);
        row["columns"][4]["column"] = "new";
        row["columns"][4]["value"] = answer->mLabel;
        row["columns"][4]["tool_tip"] = answer->mLabel;
        restart |= question.needsRestart();
        if (LLScrollListItem* item = list->addElement(row))
        {
            item->getColumn(1)->setColor(get_restart_color());
        }
    }
    list->setCommentText(getString("no_changes"));
    getChild<LLTextBox>("restart_legend")->setVisible(restart);
}

///////////////////////////////////////////////////////////////////////////////
// User input

void FSFloaterSetupWizard::onStart(bool full)
{
    mFull = full;
    buildSteps();

    std::string names;
    for (const std::string& name : mPickedStyles)
    {
        names += (names.empty() ? "" : " ") + name;
    }
    gSavedSettings.setString("FSSetupWizardPlaystyles", names);
    showStep(1);
}

void FSFloaterSetupWizard::onIgnore()
{
    gSavedSettings.setS32("FSSetupWizardSeenVersion", NEVER_ASK);
    closeFloater();
}

void FSFloaterSetupWizard::onNext()
{
    switch (mSteps[mStepIndex].mType)
    {
        case EStep::REVIEW:
            applyChanges();
            // Never goes back, so an earlier "don't ask again" is kept
            gSavedSettings.setS32("FSSetupWizardSeenVersion", llmax(gSavedSettings.getS32("FSSetupWizardSeenVersion"), mContentVersion));
            break;
        case EStep::DONE:
            closeFloater();
            return;
        default:
            break;
    }
    showStep(mStepIndex + 1);
}

void FSFloaterSetupWizard::onBack()
{
    if (mCompared)
    {
        showStep(mStepIndex);
    }
    else if (mStepIndex > 0)
    {
        showStep(mStepIndex - 1);
    }
}

void FSFloaterSetupWizard::onAnswer(const Question& question, const std::string& answer)
{
    mAnswers[question.mName] = answer;
    showPicture(question);
    for (const Option& option : question.mOptions)
    {
        mRefresh |= option.mSkipsPage;
    }
}

void FSFloaterSetupWizard::draw()
{
    if (mRefresh)
    {
        mRefresh = false;
        buildSteps();
        showStep(mStepIndex);
    }
    LLFloater::draw();
}

void FSFloaterSetupWizard::onComparisonPicked(size_t index)
{
    if (mCompared && index < mCompared->mOptions.size())
    {
        mAnswers[mCompared->mName] = mCompared->mOptions[index].mName;
        buildSteps();
        showStep(mStepIndex);
    }
}

void FSFloaterSetupWizard::onShortcut(const Shortcut& shortcut)
{
    LLFloater* floater = LLFloaterReg::showInstance(shortcut.mFloater, LLSD(), true);
    if (LLFloaterPreference* preferences = dynamic_cast<LLFloaterPreference*>(floater); preferences && !shortcut.mTab.empty())
    {
        preferences->selectPanel(LLSD(shortcut.mTab));
    }
}

///////////////////////////////////////////////////////////////////////////////
// Changing settings

void FSFloaterSetupWizard::applyChanges()
{
    std::vector<OldValue> undo;
    name_set_t changed;
    bool restart = false;
    S32 count = 0;

    for (LLScrollListItem* item : getChild<LLScrollListCtrl>("changes")->getAllData())
    {
        if (!item->getColumn(0)->getValue().asBoolean())
        {
            continue;
        }

        const std::string name = item->getValue().asString();
        const Question* question = nullptr;
        for (const Question& entry : mQuestions)
        {
            if (entry.mName == name)
            {
                question = &entry;
                break;
            }
        }

        const Option* answer = question ? getAnswer(*question) : nullptr;
        if (!answer)
        {
            continue;
        }

        for (const Setting& setting : answer->mSettings)
        {
            LLControlVariable* control = setting.getControl();
            if (control && !setting.isCurrent())
            {
                LL_INFOS("SetupWizard") << "Changing " << setting.mName << " from " << control->getValue() << " to " << setting.mValue << LL_ENDL;
                undo.push_back({ control, control->getValue() });
                control->setValue(setting.getTypedValue());
                changed.insert(setting.mName);
            }
        }
        restart |= question->needsRestart();
        ++count;
    }

    if (count > 0)
    {
        mUndo = undo;
        settingsChanged(changed);
    }

    LLStringUtil::format_map_t args;
    args["[COUNT]"] = std::to_string(count);
    getChild<LLTextBox>("result")->setText(getString(count > 0 ? "result_changed" : "result_unchanged", args));
    showRestart(restart);
}

void FSFloaterSetupWizard::showRestart(bool show)
{
    for (const char* name : { "restart_question", "restart_hint", "restart_btn" })
    {
        getChild<LLView>(name)->setVisible(show);
    }
}

void FSFloaterSetupWizard::undoChanges()
{
    name_set_t changed;
    for (auto it = mUndo.rbegin(); it != mUndo.rend(); ++it)
    {
        LL_INFOS("SetupWizard") << "Changing " << it->mControl->getName() << " back to " << it->mValue << LL_ENDL;
        it->mControl->setValue(it->mValue);
        changed.insert(it->mControl->getName());
    }
    mUndo.clear();
    settingsChanged(changed);

    getChild<LLTextBox>("result")->setText(getString("result_undone"));
    showRestart(false);
    getChild<LLButton>("undo_btn")->setVisible(false);
}

// This function propagates any state changes / side effects that may be needed once settings are changed.
// This basically regroups what needs to be "hardcoded" due to how these settings are normally used/read.
void FSFloaterSetupWizard::settingsChanged(const name_set_t& changed)
{
    // The avatar sliders in Preferences have their own settings that follow the real ones
    if (changed.contains("RenderAvatarMaxNonImpostors") || changed.contains("RenderAvatarMaxComplexity"))
    {
        LLAvatarComplexityControls::setIndirectControls();
    }

    // The names above avatars only follow their settings by themselves once Preferences was opened
    if (changed.contains("UseDisplayNames") || changed.contains("NameTagShowUsernames"))
    {
        LLAvatarNameCache::getInstance()->setUseDisplayNames(gSavedSettings.getBOOL("UseDisplayNames"));
        LLAvatarNameCache::getInstance()->setUseUsernames(gSavedSettings.getBOOL("NameTagShowUsernames"));
        LLVOAvatar::invalidateNameTags();
    }

    // The region applies the default permissions, so it has to know when they are changed
    if (contains_part(changed, "NextOwner") && is_logged_in())
    {
        LLFloaterPermsDefault::updateCap();
    }

    // Preferences remembers the values it was opened with: without this, its Cancel and OK would bring the old ones back.
    if (LLFloaterPreference* preferences = LLFloaterReg::findTypedInstance<LLFloaterPreference>("preferences"))
    {
        preferences->saveSettings();
        if (LLPanelPreferenceSkins* skins = preferences->findChild<LLPanelPreferenceSkins>("skins"))
        {
            skins->cancel();
        }
    }
}
