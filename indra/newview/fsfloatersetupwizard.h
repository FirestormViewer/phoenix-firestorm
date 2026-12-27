/**
 * @file fsfloatersetupwizard.h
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

#ifndef FS_FLOATERSETUPWIZARD_H
#define FS_FLOATERSETUPWIZARD_H

#include "llfloater.h"

#include <map>
#include <set>

class LLCheckBoxCtrl;
class LLControlVariable;
class LLTextBox;

class FSFloaterSetupWizard final : public LLFloater
{
    friend class LLFloaterReg;

public:
    bool postBuild() override;
    void draw() override;
    void onOpen(const LLSD& key) override;

    // Called at the login screen and again once logged in for the account-specific settings. 
    // TODO: Do we want to only open it after a login instead..?
    static void openIfNeeded();

private:
    explicit FSFloaterSetupWizard(const LLSD& key);
    ~FSFloaterSetupWizard() override = default;

    typedef std::set<std::string> name_set_t;

    struct Entry
    {
        std::string mName;
        std::string mLabel;
        std::string mDescription;
    };

    struct Setting
    {
        std::string mName;
        std::string mValue;
        bool        mPerAccount{ false };
        bool        mCompare{ true }; // If it shows what the setting is already set to

        LLControlVariable* getControl() const;
        LLSD               getTypedValue() const;
        bool               isCurrent() const;
    };

    struct Option : public Entry
    {
        std::vector<Setting> mSettings;
        name_set_t           mSuggestedFor;
        std::string          mImage; // empty = no pic
        bool                 mSkipsPage{ false }; // if the rest of the page's questions should be skipped when false.

        bool isCurrent() const;
    };

    struct Question : public Entry
    {
        std::string         mPage;
        bool                mEssential{ false };
        bool                mRestart{ false };
        bool                mRestartOnceLoggedIn{ false };
        S32                 mSince{ 1 };
        name_set_t          mStyles;
        std::vector<Option> mOptions;

        const Option* findOption(const std::string& name) const;
        const Option* getCurrent() const; // null when it is none of the answers
        bool          hasPictures() const;
        bool          needsRestart() const;
    };

    struct Shortcut : public Entry
    {
        std::string mFloater;
        std::string mTab;
        bool        mNeedsLogin{ false };
        S32         mSince{ 1 };
        name_set_t  mStyles;
    };

    struct Suggestion
    {
        const Option* mOption{ nullptr }; // null when there is none, or when the picked playstyles are mixed
        std::string   mStyles;            // labels of the playstyles behind it
        bool          mConflict{ false };
    };

    enum class EStep
    {
        WELCOME,
        NEWS,
        QUESTIONS,
        SHORTCUTS,
        REVIEW,
        DONE
    };

    struct Step
    {
        EStep                        mType{ EStep::WELCOME };
        std::string                  mTitle;
        std::vector<const Question*> mQuestions;
    };

    struct OldValue
    {
        LLControlVariable* mControl;
        LLSD               mValue;
    };

    bool loadContent();
    void pickSavedPlaystyles();
    void readPlaystyles();
    S32  countNews() const;

    bool          isAsked(const Question& question) const;     // Whether its on the route the user picked
    bool          isAvailable(const Question& question) const;
    bool          isSkipped(const Question& question) const;   // If skipped by the answer to another question on its page
    Suggestion    getSuggestion(const Question& question) const;
    const Option* getAnswer(const Question& question) const;   // null to leave it as it is
    std::string   getCurrentLabel(const Question& question) const;

    void buildSteps();
    void showStep(size_t index);
    void showQuestions(const Step& step);
    LLPanel* layoutQuestion(const Question& question);
    S32  addAnswers(LLPanel* panel, const Question& question, S32 top, S32 width);
    void showShortcuts();
    void showReview();
    void showPicture(const Question& question);
    void showComparison(const Question& question);
    void addComparedPictures(size_t count);

    void onStart(bool full);
    void onIgnore();
    void onNext();
    void onBack();
    void onAnswer(const Question& question, const std::string& answer);
    void onShortcut(const Shortcut& shortcut);
    void onComparisonPicked(size_t index);

    void setQuestionLabel(LLTextBox* text, const Question& question);
    void setAnswerLabel(LLTextBox* text, const std::string& label, bool current);
    void showRestart(bool show);

    void applyChanges();
    void undoChanges();
    void settingsChanged(const name_set_t& changed);

    std::vector<Entry>    mPlaystyles;
    std::vector<Entry>    mPages;
    std::vector<Question> mQuestions;
    std::vector<Shortcut> mShortcuts;

    name_set_t                         mPickedStyles;
    std::map<std::string, std::string> mAnswers;

    std::vector<Step>            mSteps;
    size_t                       mStepIndex{ 0 };
    bool                         mFull{ false };       // everything was asked
    bool                         mOpenedByItself{ false };
    bool                         mRefresh{ false };    // an answer changed which questions are asked
    S32                          mSeenVersion{ 0 };    // when only the new questions are asked
    S32                          mContentVersion{ 1 }; // the newest question or shortcut
    std::map<const Question*, LLPanel*> mQuestionPanels;
    std::vector<LLCheckBoxCtrl*> mPlaystyleChecks;     // one for each playstyle
    std::vector<LLPanel*>        mComparedPictures;
    const Question*              mCompared{ nullptr };
    std::vector<OldValue>        mUndo;
};

#endif // FS_FLOATERSETUPWIZARD_H
