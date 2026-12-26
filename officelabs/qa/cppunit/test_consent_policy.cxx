/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <sal/types.h>
#include <cppunit/TestAssert.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/plugin/TestPlugIn.h>

#include <officelabs/ConsentPolicy.hxx>
#include <vcl/keycodes.hxx>

#include <string>

using officelabs::consentCleanName;
using officelabs::ConsentGuard;
using officelabs::consentIdIsValid;
using officelabs::consentKeyMayPass;
using officelabs::consentPayloadMatches;
using officelabs::consentPrompt;
using officelabs::ConsentQuestion;
using officelabs::ConsentStep;

namespace
{
const sal_uInt64 OPENED = 10000;

/// A guard whose window was shown at OPENED, with the user in OfficeLabs.
ConsentGuard openGuard()
{
    ConsentGuard aGuard(OPENED);
    aGuard.look(OPENED, true, false);
    return aGuard;
}

/// Look every 100 ms, as the window does, from nFrom up to and including nTo.
void lookFromTo(ConsentGuard& rGuard, sal_uInt64 nFrom, sal_uInt64 nTo, bool bWindowInFront)
{
    for (sal_uInt64 n = nFrom; n <= nTo; n += officelabs::kConsentLookIntervalMs)
        rGuard.look(n, bWindowInFront, bWindowInFront);
}

OUString promptFor(const std::string& rPower)
{
    ConsentQuestion aQuestion;
    aQuestion.sMacroName = "Monthly report";
    aQuestion.sMacroId = "macro-09285305";
    aQuestion.sDocumentTitle = "Budget.ods";
    aQuestion.aPowers.push_back(rPower);
    return consentPrompt(aQuestion);
}

const char ID[] = "Zk3-_vRk0b1c2d3e4f5g6h7i8j9k0l1m";

ConsentQuestion shownQuestion()
{
    ConsentQuestion aQuestion;
    aQuestion.sMacroId = "macro-09285305";
    aQuestion.aPowers = { "accept_all", "review" };
    return aQuestion;
}

/// What the agent signs, with three lines to vary.
std::string payload(const std::string& rId, const std::string& rMacro, const std::string& rPowers)
{
    return "ol-consent-v1\n" + rId + "\n" + rMacro + "\n0123abcd\n" + rPowers
           + "\n\nfile:///Budget.ods\n\n1767000000";
}

/// Someone types, one key every 200 ms, without looking. The focus starts on
/// "Don't run", Tab changes the button, Space presses it. The window also moves
/// the focus back when a key is refused; left out here, so that the time alone
/// has to stop the press.
bool typingApproves(ConsentGuard& rGuard, const std::string& rKeys, sal_uInt64 nStart)
{
    bool bAllowHasFocus = false;
    sal_uInt64 n = nStart;
    for (const char c : rKeys)
    {
        lookFromTo(rGuard, n, n + 100, true);
        n += 200;
        const sal_uInt16 nKey = c == '\t' ? KEY_TAB : c == ' ' ? KEY_SPACE : KEY_A;
        if (!rGuard.key(nKey, bAllowHasFocus))
            continue;
        if (nKey == KEY_TAB)
            bAllowHasFocus = !bAllowHasFocus && rGuard.canAllow();
        else if (nKey == KEY_SPACE)
            return bAllowHasFocus && rGuard.allow(n, true);
    }
    return false;
}

bool contains(const OUString& rText, std::u16string_view aPart) { return rText.indexOf(aPart) >= 0; }

class ConsentPolicyTest : public CppUnit::TestFixture
{
public:
    // GIVEN a window in front for 1.4 s WHEN Allow is pressed THEN it does not count.
    void testAllowRefusedBeforeDelay()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1400, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 1499, true));
    }

    // GIVEN a press that came too early WHEN the window closes THEN the answer is no.
    void testEarlyPressIsNotRemembered()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1400, true);
        aGuard.allow(OPENED + 1400, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.close());
    }

    // GIVEN a window in front for 1.5 s WHEN Allow is pressed THEN it counts.
    void testAllowAcceptedAfterDelay()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1500, true);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.allow(OPENED + 1500, true));
    }

    // GIVEN an accepted press WHEN the window closes THEN the answer is yes.
    void testAcceptedPressIsTheAnswer()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1500, true);
        aGuard.allow(OPENED + 1500, true);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.close());
    }

    // GIVEN a window in front for 1.4 s THEN the button is off.
    void testButtonOffBeforeDelay()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1400, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.canAllow());
    }

    // GIVEN a window in front for 1.5 s THEN the button is on.
    void testButtonOnAfterDelay()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 1500, true);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.canAllow());
    }

    // GIVEN a window that is open for 5 s but came to the front only 1 s ago
    // WHEN Allow is pressed THEN it does not count: time behind is no reading time.
    void testDelayCountsFromFrontNotFromOpen()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 4000, false);
        lookFromTo(aGuard, OPENED + 4100, OPENED + 5000, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 5100, true));
    }

    // GIVEN a window that was ready WHEN it loses the focus THEN the button is off.
    void testButtonOffWhenFocusIsLost()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.look(OPENED + 2100, false, false);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.canAllow());
    }

    // GIVEN a window that was ready, lost the focus and got it back 1.4 s ago
    // WHEN Allow is pressed THEN it does not count: the time starts again.
    void testDelayRestartsAfterFocusLoss()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.look(OPENED + 2100, false, false);
        lookFromTo(aGuard, OPENED + 2200, OPENED + 3600, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 3600, true));
    }

    // GIVEN a window that got the focus back 1.5 s ago WHEN Allow is pressed
    // THEN it counts.
    void testAllowAcceptedAfterSecondDelay()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.look(OPENED + 2100, false, false);
        lookFromTo(aGuard, OPENED + 2200, OPENED + 3700, true);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.allow(OPENED + 3700, true));
    }

    // GIVEN a window that was ready at the last look WHEN Allow is pressed while
    // another app is already in front THEN it does not count.
    void testAllowRefusedWhenNotInFrontAtPress()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 2050, false));
    }

    // GIVEN a window shown just before the event loop got stuck for 2 s WHEN a
    // click queued meanwhile arrives THEN it does not count.
    void testStuckEventLoopIsNotReadingTime()
    {
        ConsentGuard aGuard = openGuard();
        aGuard.look(OPENED + 100, true, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 2100, true));
    }

    // GIVEN a ready window WHEN it is closed without an answer THEN the answer is no.
    void testClosedWindowMeansNo()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.close());
    }

    // GIVEN a window that was closed WHEN a late press arrives THEN it does not count.
    void testPressAfterCloseDoesNotCount()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.close();
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 2000, true));
    }

    // GIVEN a window open for 45 s WHEN it looks again THEN it refuses by itself.
    void testOpenWindowRefusesAfterTimeout()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 44900, true);
        CPPUNIT_ASSERT(ConsentStep::Refuse == aGuard.look(OPENED + 45000, true, true));
    }

    // GIVEN a window that timed out WHEN it closes THEN the answer is no.
    void testTimedOutWindowMeansNo()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 45000, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.close());
    }

    // GIVEN a ready window at its last moment WHEN Allow is pressed after the
    // timeout but before the next look THEN it does not count.
    void testPressAfterTimeoutDoesNotCount()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 44900, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 45000, true));
    }

    // GIVEN another app in front WHEN a macro asks THEN no window is shown, only
    // attention is asked for.
    void testOtherAppInFrontAsksForAttention()
    {
        ConsentGuard aGuard(OPENED);
        CPPUNIT_ASSERT(ConsentStep::AskForAttention == aGuard.look(OPENED, false, false));
    }

    // GIVEN attention was asked for WHEN the user stays away THEN it is not asked again.
    void testAttentionIsAskedOnce()
    {
        ConsentGuard aGuard(OPENED);
        aGuard.look(OPENED, false, false);
        CPPUNIT_ASSERT(ConsentStep::None == aGuard.look(OPENED + 100, false, false));
    }

    // GIVEN a waiting request WHEN the user comes back to OfficeLabs THEN the
    // window is shown.
    void testWindowIsShownWhenUserReturns()
    {
        ConsentGuard aGuard(OPENED);
        lookFromTo(aGuard, OPENED, OPENED + 5000, false);
        CPPUNIT_ASSERT(ConsentStep::ShowWindow == aGuard.look(OPENED + 5100, true, false));
    }

    // GIVEN the user is already in OfficeLabs WHEN a macro asks THEN the window
    // is shown at once.
    void testWindowIsShownAtOnceInFront()
    {
        ConsentGuard aGuard(OPENED);
        CPPUNIT_ASSERT(ConsentStep::ShowWindow == aGuard.look(OPENED, true, false));
    }

    // GIVEN a request nobody came back for WHEN 30 s are over THEN it is refused.
    void testWaitingRequestRefusesAfterTimeout()
    {
        ConsentGuard aGuard(OPENED);
        lookFromTo(aGuard, OPENED, OPENED + 29900, false);
        CPPUNIT_ASSERT(ConsentStep::Refuse == aGuard.look(OPENED + 30000, false, false));
    }

    // GIVEN a request that has no window yet WHEN Allow is claimed THEN it does not count.
    void testNoAllowWithoutWindow()
    {
        ConsentGuard aGuard(OPENED);
        lookFromTo(aGuard, OPENED, OPENED + 2000, false);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 2000, true));
    }

    // GIVEN a ready window WHEN a letter is typed THEN the button is off.
    void testTypingTurnsAllowOff()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.key(KEY_A, false);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.canAllow());
    }

    // GIVEN a ready window in which a letter was typed WHEN Allow is pressed
    // 1.4 s later THEN it does not count: the time starts again.
    void testDelayRestartsAfterTyping()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.key(KEY_A, false);
        lookFromTo(aGuard, OPENED + 2100, OPENED + 3500, true);
        CPPUNIT_ASSERT_EQUAL(false, aGuard.allow(OPENED + 3500, true));
    }

    // GIVEN a window in which nobody has typed for 1.5 s WHEN Allow is pressed
    // THEN it counts.
    void testAllowAcceptedWhenTypingStopped()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.key(KEY_A, false);
        lookFromTo(aGuard, OPENED + 2100, OPENED + 3600, true);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.allow(OPENED + 3600, true));
    }

    // GIVEN a ready window WHEN Tab is pressed THEN the button stays on.
    void testTabKeepsAllowOn()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        aGuard.key(KEY_TAB, false);
        CPPUNIT_ASSERT_EQUAL(true, aGuard.canAllow());
    }

    // GIVEN someone who fills in a form without looking WHEN the window opens in
    // the middle of it THEN the typing does not approve.
    void testFormTypingDoesNotApprove()
    {
        ConsentGuard aGuard = openGuard();
        CPPUNIT_ASSERT_EQUAL(false, typingApproves(aGuard, "12\t34\tsm\tnew york", OPENED));
    }

    // GIVEN the same person who paused for 2 s before the last field WHEN the
    // typing goes on THEN it does not approve.
    void testFormTypingAfterAPauseDoesNotApprove()
    {
        ConsentGuard aGuard = openGuard();
        lookFromTo(aGuard, OPENED, OPENED + 2000, true);
        CPPUNIT_ASSERT_EQUAL(false, typingApproves(aGuard, "\tnew york", OPENED + 2100));
    }

    // GIVEN the focus on Allow WHEN Enter is pressed THEN the key is stopped.
    void testEnterDoesNotPressAllow()
    {
        CPPUNIT_ASSERT_EQUAL(false, consentKeyMayPass(KEY_RETURN, true));
    }

    // GIVEN the focus on "Don't run" WHEN Enter is pressed THEN it goes through.
    void testEnterPressesRefuse()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentKeyMayPass(KEY_RETURN, false));
    }

    // GIVEN the focus on Allow WHEN any letter or digit is pressed THEN it is stopped.
    void testLettersAndDigitsAreStoppedOnAllow()
    {
        for (sal_uInt16 n = KEY_0; n <= KEY_Z; ++n)
            CPPUNIT_ASSERT_EQUAL(false, consentKeyMayPass(n, true));
    }

    // GIVEN the focus on "Don't run" WHEN any letter or digit is pressed THEN it
    // is stopped: on Windows a plain letter would press the button that has it.
    void testLettersAndDigitsAreStoppedOnRefuse()
    {
        for (sal_uInt16 n = KEY_0; n <= KEY_Z; ++n)
            CPPUNIT_ASSERT_EQUAL(false, consentKeyMayPass(n, false));
    }

    // GIVEN a user without a mouse WHEN Tab is pressed THEN it reaches the window.
    void testTabReachesTheWindow()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentKeyMayPass(KEY_TAB, false));
    }

    // GIVEN the focus on Allow WHEN Space is pressed THEN it reaches the button.
    void testSpaceReachesAllow()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentKeyMayPass(KEY_SPACE, true));
    }

    // GIVEN an open window WHEN Escape is pressed THEN it reaches the window.
    void testEscapeReachesTheWindow()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentKeyMayPass(KEY_ESCAPE, false));
    }

    // GIVEN an id as the agent makes them WHEN it is checked THEN it is accepted.
    void testAgentIdIsValid() { CPPUNIT_ASSERT_EQUAL(true, consentIdIsValid(ID)); }

    // GIVEN 20 characters WHEN the id is checked THEN it is accepted.
    void testShortestIdIsValid()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentIdIsValid(std::string(20, 'a')));
    }

    // GIVEN 19 characters WHEN the id is checked THEN it is refused.
    void testTooShortIdIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false, consentIdIsValid(std::string(19, 'a')));
    }

    // GIVEN 64 characters WHEN the id is checked THEN it is accepted.
    void testLongestIdIsValid()
    {
        CPPUNIT_ASSERT_EQUAL(true, consentIdIsValid(std::string(64, 'a')));
    }

    // GIVEN 65 characters WHEN the id is checked THEN it is refused.
    void testTooLongIdIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false, consentIdIsValid(std::string(65, 'a')));
    }

    // GIVEN an id with a character that means something in a URL or a header
    // WHEN it is checked THEN it is refused.
    void testIdWithOtherCharactersIsRefused()
    {
        for (const char c : std::string("/.?#%&=:@ \r\n\0\x80", 14))
            CPPUNIT_ASSERT_EQUAL(false, consentIdIsValid(std::string(20, 'a') + c));
    }

    // GIVEN a signed text that names what is shown WHEN compared THEN it matches.
    void testSignedTextMatches()
    {
        CPPUNIT_ASSERT_EQUAL(true,
                             consentPayloadMatches(payload(ID, "macro-09285305", "accept_all,review"),
                                                   ID, shownQuestion()));
    }

    // GIVEN a signed text for another challenge WHEN compared THEN it differs.
    void testSignedTextForAnotherChallenge()
    {
        CPPUNIT_ASSERT_EQUAL(
            false, consentPayloadMatches(payload("other", "macro-09285305", "accept_all,review"), ID,
                                         shownQuestion()));
    }

    // GIVEN a signed text for another macro WHEN compared THEN it differs.
    void testSignedTextForAnotherMacro()
    {
        CPPUNIT_ASSERT_EQUAL(false,
                             consentPayloadMatches(payload(ID, "macro-1", "accept_all,review"), ID,
                                                   shownQuestion()));
    }

    // GIVEN a signed text with one power more than shown WHEN compared THEN it differs.
    void testSignedTextWithMorePowers()
    {
        CPPUNIT_ASSERT_EQUAL(
            false,
            consentPayloadMatches(payload(ID, "macro-09285305", "accept_all,raw_uno,review"), ID,
                                  shownQuestion()));
    }

    // GIVEN a signed text with one power less than shown WHEN compared THEN it differs.
    void testSignedTextWithFewerPowers()
    {
        CPPUNIT_ASSERT_EQUAL(false, consentPayloadMatches(payload(ID, "macro-09285305", "review"),
                                                          ID, shownQuestion()));
    }

    // GIVEN two powers that are shown as one word WHEN compared THEN it differs.
    void testPowersShownAsOneWord()
    {
        ConsentQuestion aQuestion = shownQuestion();
        aQuestion.aPowers = { "accept_all,review" };
        CPPUNIT_ASSERT_EQUAL(
            false, consentPayloadMatches(payload(ID, "macro-09285305", "accept_all,review"), ID,
                                         aQuestion));
    }

    // GIVEN no powers at all WHEN compared THEN it differs: nothing to approve.
    void testSignedTextWithoutPowers()
    {
        ConsentQuestion aQuestion = shownQuestion();
        aQuestion.aPowers.clear();
        CPPUNIT_ASSERT_EQUAL(
            false, consentPayloadMatches(payload(ID, "macro-09285305", ""), ID, aQuestion));
    }

    // GIVEN a signed text with a line more WHEN compared THEN it differs.
    void testSignedTextWithAnExtraLine()
    {
        CPPUNIT_ASSERT_EQUAL(
            false,
            consentPayloadMatches(payload(ID, "macro-09285305", "accept_all,review") + "\nx", ID,
                                  shownQuestion()));
    }

    // GIVEN a named macro WHEN the text is made THEN it shows the name.
    void testPromptShowsMacroName()
    {
        CPPUNIT_ASSERT(contains(promptFor("review"), u"Macro: \u201CMonthly report\u201D\n"));
    }

    // GIVEN a named macro WHEN the text is made THEN the macro id is not in it.
    void testPromptHidesMacroId()
    {
        CPPUNIT_ASSERT(!contains(promptFor("review"), u"macro-09285305"));
    }

    // GIVEN a macro without a name WHEN the text is made THEN it says so and
    // falls back to the id.
    void testPromptFallsBackToMacroId()
    {
        ConsentQuestion aQuestion;
        aQuestion.sMacroId = "macro-09285305";
        CPPUNIT_ASSERT(contains(consentPrompt(aQuestion),
                                u"Macro: without a name, number \u201Cmacro-09285305\u201D\n"));
    }

    // GIVEN a document with a title WHEN the text is made THEN it shows the title.
    void testPromptShowsDocumentTitle()
    {
        CPPUNIT_ASSERT(contains(promptFor("review"), u"Document: \u201CBudget.ods\u201D\n"));
    }

    // GIVEN no document title WHEN the text is made THEN it says so.
    void testPromptSaysWhenDocumentIsNotStated()
    {
        CPPUNIT_ASSERT(contains(consentPrompt(ConsentQuestion()), u"Document: not stated\n"));
    }

    // GIVEN a name of invisible characters only WHEN the text is made THEN the
    // window says that there is no name.
    void testPromptSaysWhenNameIsInvisible()
    {
        ConsentQuestion aQuestion;
        aQuestion.sMacroName = "\xE2\x80\x8B\xE2\x80\xAE";
        CPPUNIT_ASSERT(contains(consentPrompt(aQuestion), u"Macro: without a name"));
    }

    // GIVEN review WHEN the text is made THEN the power is in plain words.
    void testPromptExplainsReview()
    {
        CPPUNIT_ASSERT(contains(promptFor("review"), u"\u2022 run its text as it is saved now\n"));
    }

    // GIVEN accept_all WHEN the text is made THEN the power is in plain words.
    void testPromptExplainsAcceptAll()
    {
        CPPUNIT_ASSERT(contains(promptFor("accept_all"), u"\u2022 change this document\n"));
    }

    // GIVEN raw_uno WHEN the text is made THEN it says other documents can be reached.
    void testPromptExplainsRawUno()
    {
        CPPUNIT_ASSERT(contains(promptFor("raw_uno"),
                                u"\u2022 send direct UNO commands, which can reach other documents\n"));
    }

    // GIVEN a power this window does not know WHEN the text is made THEN it says so.
    void testPromptAdmitsUnknownPower()
    {
        CPPUNIT_ASSERT(contains(promptFor("telepathy"),
                                u"do something this window cannot explain: \u201Ctelepathy\u201D\n"));
    }

    // GIVEN any macro WHEN the text is made THEN it says what an approved macro
    // can do (ADR-037).
    void testPromptSaysWhatApprovalMeans()
    {
        CPPUNIT_ASSERT(contains(promptFor("review"),
                                u"can do anything you can do on this computer"));
    }

    // GIVEN any macro WHEN the text is made THEN it says the answer is for one run.
    void testPromptSaysOneRun()
    {
        CPPUNIT_ASSERT(contains(promptFor("review"), u"for this one run"));
    }

    // GIVEN a name with line breaks that imitates our text WHEN it is cleaned
    // THEN it stays on one line.
    void testNameStaysOnOneLine()
    {
        CPPUNIT_ASSERT_EQUAL(u"Report Document: safe.ods"_ustr,
                             consentCleanName("Report\r\n\n\tDocument:\xE2\x80\xA8safe.ods"));
    }

    // GIVEN a name with control characters WHEN it is cleaned THEN they are gone.
    void testNameLosesControlCharacters()
    {
        CPPUNIT_ASSERT_EQUAL(u"a b c"_ustr, consentCleanName("a\x07\x1B" "b\x7F" "c\x01"));
    }

    // GIVEN a name that turns the reading direction around WHEN it is cleaned
    // THEN the characters that do so are gone.
    void testNameLosesDirectionCharacters()
    {
        CPPUNIT_ASSERT_EQUAL(u"Reportsdo.exe"_ustr,
                             consentCleanName("Report\xE2\x80\xAE\xE2\x81\xA6sdo.exe"));
    }

    // GIVEN a name of invisible characters only WHEN it is cleaned THEN it is
    // empty, so the window says that there is no name.
    void testInvisibleNameIsEmpty()
    {
        CPPUNIT_ASSERT_EQUAL(OUString(), consentCleanName(" \xE2\x80\x8B\xEF\xBB\xBF\xC2\xA0 "));
    }

    // GIVEN a name with quotes WHEN it is cleaned THEN it cannot end our quotes.
    void testNameCannotCloseTheQuotes()
    {
        CPPUNIT_ASSERT_EQUAL(u"a' b' c"_ustr, consentCleanName("a\" b\xE2\x80\x9D c"));
    }

    // GIVEN a name of 200 characters WHEN it is cleaned THEN 48 and a mark remain.
    void testLongNameIsCut()
    {
        const OUString sExpected
            = OUString::createFromAscii(std::string(48, 'x').c_str()) + u"\u2026";
        CPPUNIT_ASSERT_EQUAL(sExpected, consentCleanName(std::string(200, 'x')));
    }

    // GIVEN a name of exactly 48 characters WHEN it is cleaned THEN it is not cut.
    void testNameAtTheLimitIsKept()
    {
        CPPUNIT_ASSERT_EQUAL(OUString::createFromAscii(std::string(48, 'x').c_str()),
                             consentCleanName(std::string(48, 'x')));
    }

    // GIVEN a letter with 48 accents on it WHEN it is cleaned THEN two remain, so
    // that they do not reach the lines above.
    void testPileOfAccentsIsCut()
    {
        std::string aName("a");
        for (int i = 0; i < 48; ++i)
            aName += "\xCC\x81";
        CPPUNIT_ASSERT_EQUAL(u"a\u0301\u0301"_ustr, consentCleanName(aName));
    }

    // GIVEN accents without a letter WHEN they are cleaned THEN they are gone:
    // they would sit on our quote or on a space.
    void testAccentsWithoutALetterAreGone()
    {
        CPPUNIT_ASSERT_EQUAL(u"a b"_ustr, consentCleanName("\xCC\x81" "a \xCC\x81" "b"));
    }

    // GIVEN Vietnamese as macOS writes it in file names WHEN it is cleaned THEN
    // it is unchanged.
    void testTwoAccentsOnALetterAreKept()
    {
        CPPUNIT_ASSERT_EQUAL(u"Vie\u0323\u0302t"_ustr,
                             consentCleanName("Vie\xCC\xA3\xCC\x82t"));
    }

    // GIVEN a name with accents and an emoji WHEN it is cleaned THEN it is unchanged.
    void testNormalNameIsKept()
    {
        CPPUNIT_ASSERT_EQUAL(u"D\u00E9penses \U0001F4CA M\u00E4rz"_ustr,
                             consentCleanName("D\xC3\xA9penses \xF0\x9F\x93\x8A M\xC3\xA4rz"));
    }

    CPPUNIT_TEST_SUITE(ConsentPolicyTest);
    CPPUNIT_TEST(testAllowRefusedBeforeDelay);
    CPPUNIT_TEST(testEarlyPressIsNotRemembered);
    CPPUNIT_TEST(testAllowAcceptedAfterDelay);
    CPPUNIT_TEST(testAcceptedPressIsTheAnswer);
    CPPUNIT_TEST(testButtonOffBeforeDelay);
    CPPUNIT_TEST(testButtonOnAfterDelay);
    CPPUNIT_TEST(testDelayCountsFromFrontNotFromOpen);
    CPPUNIT_TEST(testButtonOffWhenFocusIsLost);
    CPPUNIT_TEST(testDelayRestartsAfterFocusLoss);
    CPPUNIT_TEST(testAllowAcceptedAfterSecondDelay);
    CPPUNIT_TEST(testAllowRefusedWhenNotInFrontAtPress);
    CPPUNIT_TEST(testStuckEventLoopIsNotReadingTime);
    CPPUNIT_TEST(testClosedWindowMeansNo);
    CPPUNIT_TEST(testPressAfterCloseDoesNotCount);
    CPPUNIT_TEST(testOpenWindowRefusesAfterTimeout);
    CPPUNIT_TEST(testTimedOutWindowMeansNo);
    CPPUNIT_TEST(testPressAfterTimeoutDoesNotCount);
    CPPUNIT_TEST(testOtherAppInFrontAsksForAttention);
    CPPUNIT_TEST(testAttentionIsAskedOnce);
    CPPUNIT_TEST(testWindowIsShownWhenUserReturns);
    CPPUNIT_TEST(testWindowIsShownAtOnceInFront);
    CPPUNIT_TEST(testWaitingRequestRefusesAfterTimeout);
    CPPUNIT_TEST(testNoAllowWithoutWindow);
    CPPUNIT_TEST(testTypingTurnsAllowOff);
    CPPUNIT_TEST(testDelayRestartsAfterTyping);
    CPPUNIT_TEST(testAllowAcceptedWhenTypingStopped);
    CPPUNIT_TEST(testTabKeepsAllowOn);
    CPPUNIT_TEST(testFormTypingDoesNotApprove);
    CPPUNIT_TEST(testFormTypingAfterAPauseDoesNotApprove);
    CPPUNIT_TEST(testEnterDoesNotPressAllow);
    CPPUNIT_TEST(testEnterPressesRefuse);
    CPPUNIT_TEST(testLettersAndDigitsAreStoppedOnAllow);
    CPPUNIT_TEST(testLettersAndDigitsAreStoppedOnRefuse);
    CPPUNIT_TEST(testTabReachesTheWindow);
    CPPUNIT_TEST(testSpaceReachesAllow);
    CPPUNIT_TEST(testEscapeReachesTheWindow);
    CPPUNIT_TEST(testAgentIdIsValid);
    CPPUNIT_TEST(testShortestIdIsValid);
    CPPUNIT_TEST(testTooShortIdIsRefused);
    CPPUNIT_TEST(testLongestIdIsValid);
    CPPUNIT_TEST(testTooLongIdIsRefused);
    CPPUNIT_TEST(testIdWithOtherCharactersIsRefused);
    CPPUNIT_TEST(testSignedTextMatches);
    CPPUNIT_TEST(testSignedTextForAnotherChallenge);
    CPPUNIT_TEST(testSignedTextForAnotherMacro);
    CPPUNIT_TEST(testSignedTextWithMorePowers);
    CPPUNIT_TEST(testSignedTextWithFewerPowers);
    CPPUNIT_TEST(testPowersShownAsOneWord);
    CPPUNIT_TEST(testSignedTextWithoutPowers);
    CPPUNIT_TEST(testSignedTextWithAnExtraLine);
    CPPUNIT_TEST(testPromptShowsMacroName);
    CPPUNIT_TEST(testPromptHidesMacroId);
    CPPUNIT_TEST(testPromptFallsBackToMacroId);
    CPPUNIT_TEST(testPromptShowsDocumentTitle);
    CPPUNIT_TEST(testPromptSaysWhenDocumentIsNotStated);
    CPPUNIT_TEST(testPromptSaysWhenNameIsInvisible);
    CPPUNIT_TEST(testPromptExplainsReview);
    CPPUNIT_TEST(testPromptExplainsAcceptAll);
    CPPUNIT_TEST(testPromptExplainsRawUno);
    CPPUNIT_TEST(testPromptAdmitsUnknownPower);
    CPPUNIT_TEST(testPromptSaysWhatApprovalMeans);
    CPPUNIT_TEST(testPromptSaysOneRun);
    CPPUNIT_TEST(testNameStaysOnOneLine);
    CPPUNIT_TEST(testNameLosesControlCharacters);
    CPPUNIT_TEST(testNameLosesDirectionCharacters);
    CPPUNIT_TEST(testInvisibleNameIsEmpty);
    CPPUNIT_TEST(testNameCannotCloseTheQuotes);
    CPPUNIT_TEST(testLongNameIsCut);
    CPPUNIT_TEST(testNameAtTheLimitIsKept);
    CPPUNIT_TEST(testPileOfAccentsIsCut);
    CPPUNIT_TEST(testAccentsWithoutALetterAreGone);
    CPPUNIT_TEST(testTwoAccentsOnALetterAreKept);
    CPPUNIT_TEST(testNormalNameIsKept);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(ConsentPolicyTest);
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
