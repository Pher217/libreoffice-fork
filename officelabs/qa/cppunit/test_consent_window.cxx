/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

/*
 * The macro approval window as a whole: the real ConsentBridge.cxx on headless
 * VCL, with real buttons and clicks. Only the agent and the question "who is in
 * front" are fakes, so ConsentBridge.cxx is included here instead of linked, and
 * nothing touches the network or the install secret.
 *
 * Not covered: Tab, letter shortcuts and Enter with the focus on "Allow". They
 * need a real focus and the application key listeners, which headless VCL and
 * PostKeyEvent() leave out. test_consent_policy.cxx has the rule for them.
 */

#include <test/bootstrapfixture.hxx>
#include <cppunit/TestAssert.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/plugin/TestPlugIn.h>

#include <officelabs/AgentHttp.hxx>
#include <officelabs/AgentIdentity.hxx>
#include <officelabs/ConsentBridge.hxx>
#include <officelabs/ConsentFront.hxx>

#include <vcl/event.hxx>
#include <vcl/svapp.hxx>
#include <vcl/toolkit/button.hxx>
#include <vcl/toolkit/dialog.hxx>
#include <vcl/vclevent.hxx>

#include <algorithm>
#include <atomic>
#include <chrono>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace
{
std::atomic<bool> g_bAppInFront;
std::atomic<bool> g_bWindowInFront;
std::atomic<int> g_nAttention;
std::mutex g_aMutex;
std::vector<OString> g_aRequests;
std::vector<officelabs::ConsentOutcome> g_aOutcomes;
/// The macro, the powers and the challenge in the text to be signed.
std::string g_aSignedMacro, g_aSignedPowers, g_aSignedId;
const char ID[] = "challenge-1-abcdefghijk";
}

namespace officelabs
{
std::vector<unsigned char> readInstallSecret() { return { 1 }; }
OString readSessionToken() { return "token"_ostr; }
OString hmacSha256Hex(const std::vector<unsigned char>&, std::string_view) { return "f00"_ostr; }

AgentResponse httpRequest(const OString& rMethod, const OString& rPath, const OString&, long,
                          const OString&, const OString&, const std::vector<AgentHttpHeader>&)
{
    std::scoped_lock aGuard(g_aMutex);
    g_aRequests.push_back(rMethod + " " + rPath);
    if (rMethod == "GET")
        return { 200, "{\"payload\":\"ol-consent-v1\\n" + g_aSignedId + "\\n" + g_aSignedMacro
                          + "\\n0123abcd\\n" + g_aSignedPowers + "\\n\\ndoc\\n\\n1767000000\","
                          + R"("macro_id":"macro-1","macro_name":"Monthly\nreport",)"
                            R"("document_title":"Budget.ods",)"
                            R"("capabilities":["accept_all","review"]})" };
    return { 200, R"({"consent_id":"grant-1"})" };
}

bool consentAppInFront() { return g_bAppInFront; }
bool consentWindowInFront(const SystemEnvData&) { return g_bWindowInFront; }
sal_IntPtr consentAskForAttention() { return ++g_nAttention; }
void consentStopAskingForAttention(sal_IntPtr) {}
}

#include "../../source/ConsentPolicy.cxx"
#include "../../source/ConsentBridge.cxx"

namespace
{
const char APPROVE[] = "POST /consent/challenge-1-abcdefghijk/approve";
const char DENY[] = "POST /consent/challenge-1-abcdefghijk/deny";

class ConsentWindowTest : public test::BootstrapFixture
{
    DialogCancelMode m_eOldMode = DialogCancelMode::Off;

public:
    void setUp() override
    {
        test::BootstrapFixture::setUp();
        m_eOldMode = Application::GetDialogCancelMode();
        Application::SetDialogCancelMode(DialogCancelMode::Off);
        g_bAppInFront = true;
        g_bWindowInFront = true;
        g_nAttention = 0;
        g_aRequests.clear();
        g_aOutcomes.clear();
        g_aSignedId = ID;
        g_aSignedMacro = "macro-1";
        g_aSignedPowers = "accept_all,review";
    }

    void tearDown() override
    {
        for (const VclPtr<Dialog>& pDialog : findDialogs())
            pDialog->EndDialog(RET_NO);
        waitUntil([] { return outcomes() > 0; }, 3000);
        pump(50);
        Application::SetDialogCancelMode(m_eOldMode);
        test::BootstrapFixture::tearDown();
    }

    static size_t outcomes()
    {
        std::scoped_lock aGuard(g_aMutex);
        return g_aOutcomes.size();
    }

    static sal_Int32 sent(const char* pRequest)
    {
        std::scoped_lock aGuard(g_aMutex);
        return std::count(g_aRequests.begin(), g_aRequests.end(), OString(pRequest));
    }

    template <typename Condition> static bool waitUntil(Condition aCondition, int nMilliseconds)
    {
        const auto aEnd
            = std::chrono::steady_clock::now() + std::chrono::milliseconds(nMilliseconds);
        while (!aCondition())
        {
            if (std::chrono::steady_clock::now() >= aEnd)
                return false;
            Application::Reschedule(true);
            SolarMutexReleaser aReleaser;
            std::this_thread::sleep_for(std::chrono::milliseconds(5));
        }
        return true;
    }

    static void pump(int nMilliseconds)
    {
        waitUntil([] { return false; }, nMilliseconds);
    }

    static std::vector<VclPtr<Dialog>> findDialogs()
    {
        std::vector<VclPtr<Dialog>> aDialogs;
        for (tools::Long i = 0; i < Application::GetTopWindowCount(); ++i)
        {
            Dialog* pDialog = dynamic_cast<Dialog*>(Application::GetTopWindow(i));
            if (pDialog && pDialog->IsVisible())
                aDialogs.push_back(pDialog);
        }
        return aDialogs;
    }

    static VclPtr<Dialog> findDialog()
    {
        const std::vector<VclPtr<Dialog>> aDialogs = findDialogs();
        return aDialogs.empty() ? nullptr : aDialogs.front();
    }

    static void request(const char* pId = ID)
    {
        officelabs::requestConsentAsync(pId, [](officelabs::ConsentOutcome aOutcome) {
            std::scoped_lock aGuard(g_aMutex);
            g_aOutcomes.push_back(aOutcome);
        });
    }

    static VclPtr<Dialog> openWindow()
    {
        request();
        waitUntil([] { return findDialog().get() != nullptr; }, 3000);
        VclPtr<Dialog> pDialog = findDialog();
        CPPUNIT_ASSERT_MESSAGE("no approval window", pDialog);
        return pDialog;
    }

    static VclPtr<PushButton> button(const VclPtr<Dialog>& pDialog, int nResponse)
    {
        VclPtr<PushButton> pButton
            = dynamic_cast<PushButton*>(pDialog->get_widget_for_response(nResponse));
        CPPUNIT_ASSERT_MESSAGE("no such button", pButton);
        return pButton;
    }

    static OUString textOf(const vcl::Window* pWindow)
    {
        OUString sText = pWindow->GetText();
        for (sal_uInt16 i = 0; i < pWindow->GetChildCount(); ++i)
            sText += u"\n" + textOf(pWindow->GetChild(i));
        return sText;
    }

    static void click(const VclPtr<PushButton>& pButton)
    {
        const Size aSize = pButton->GetSizePixel();
        const MouseEvent aEvent(Point(aSize.Width() / 2, aSize.Height() / 2), 1,
                                MouseEventModifiers::SIMPLECLICK, MOUSE_LEFT);
        Application::PostMouseEvent(VclEventId::WindowMouseButtonDown, pButton, &aEvent);
        Application::PostMouseEvent(VclEventId::WindowMouseButtonUp, pButton, &aEvent);
        pump(100);
    }

    static void key(const VclPtr<Dialog>& pDialog, sal_uInt16 nCode, sal_Unicode cCharacter = 0)
    {
        for (VclEventId nEvent : { VclEventId::WindowKeyInput, VclEventId::WindowKeyUp })
        {
            KeyEvent aEvent(cCharacter, vcl::KeyCode(nCode));
            Application::PostKeyEvent(nEvent, pDialog, &aEvent);
            pump(30);
            if (pDialog->isDisposed())
                return; // Escape closes on key down
        }
    }

    // GIVEN a window that just opened WHEN Allow is clicked THEN the agent gets no approval.
    void testEarlyClickDoesNotApprove()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(300);
        click(button(pDialog, RET_YES));
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), sent(APPROVE));
    }

    // GIVEN a window in front for 2 s WHEN Allow is clicked THEN the agent gets one approval.
    void testClickAfterDelayApproves()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        click(button(pDialog, RET_YES));
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(APPROVE));
    }

    // GIVEN an approved run WHEN the agent has answered THEN the caller gets the grant, once.
    void testApprovalReachesTheCallerOnce()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        click(button(pDialog, RET_YES));
        waitUntil([] { return outcomes() > 0; }, 3000);
        pump(300);
        CPPUNIT_ASSERT_EQUAL(size_t(1), outcomes());
        CPPUNIT_ASSERT_EQUAL("grant-1"_ostr, g_aOutcomes[0].sConsentId);
    }

    // GIVEN a window that is behind another app WHEN Allow is clicked after 2 s
    // THEN the agent gets no approval.
    void testClickWhileBehindDoesNotApprove()
    {
        VclPtr<Dialog> pDialog = openWindow();
        g_bWindowInFront = false;
        pump(2000);
        click(button(pDialog, RET_YES));
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), sent(APPROVE));
    }

    // GIVEN a ready window that lost the focus and got it back WHEN Allow is
    // clicked 1 s later THEN the agent gets no approval.
    void testDelayStartsAgainAfterFocusLoss()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        g_bWindowInFront = false;
        pump(300);
        g_bWindowInFront = true;
        pump(1000);
        click(button(pDialog, RET_YES));
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), sent(APPROVE));
    }

    // GIVEN a window WHEN it is shown THEN Allow has no letter shortcut in its label.
    void testAllowHasNoShortcutInItsLabel()
    {
        VclPtr<Dialog> pDialog = openWindow();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(-1), button(pDialog, RET_YES)->GetText().indexOf('~'));
    }

    // GIVEN a ready window WHEN Enter is pressed at once THEN the run is refused.
    void testEnterRefuses()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        key(pDialog, KEY_RETURN);
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(DENY));
    }

    // GIVEN a ready window with the focus on Allow WHEN Space is pressed THEN the
    // agent gets the approval: the window can be answered without a mouse.
    void testSpaceOnAllowApproves()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        button(pDialog, RET_YES)->GrabFocus();
        key(pDialog, KEY_SPACE);
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(APPROVE));
    }

    // GIVEN a ready window WHEN Escape is pressed THEN the run is refused.
    void testEscapeRefuses()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        key(pDialog, KEY_ESCAPE);
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(DENY));
    }

    // GIVEN a ready window WHEN its close button is used THEN the run is refused.
    void testClosingRefuses()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(2000);
        pDialog->Close();
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(DENY));
    }

    // GIVEN another app in front WHEN a macro asks THEN no window appears.
    void testNoWindowOverAnotherApp()
    {
        g_bAppInFront = false;
        request();
        pump(1000);
        const bool bShown = findDialog().get() != nullptr;
        g_bAppInFront = true;
        waitUntil([] { return findDialog().get() != nullptr; }, 3000);
        CPPUNIT_ASSERT_EQUAL(false, bShown);
    }

    // GIVEN another app in front WHEN a macro asks THEN attention is asked for once.
    void testAsksForAttentionBehindAnotherApp()
    {
        g_bAppInFront = false;
        request();
        pump(1000);
        const int nAttention = g_nAttention;
        g_bAppInFront = true;
        waitUntil([] { return findDialog().get() != nullptr; }, 3000);
        CPPUNIT_ASSERT_EQUAL(1, nAttention);
    }

    // GIVEN a waiting request WHEN the user comes back to OfficeLabs THEN the window appears.
    void testWindowAppearsWhenTheUserReturns()
    {
        g_bAppInFront = false;
        request();
        pump(500);
        g_bAppInFront = true;
        CPPUNIT_ASSERT(waitUntil([] { return findDialog().get() != nullptr; }, 1000));
    }

    // GIVEN a challenge with names WHEN the window opens THEN it shows them, cleaned.
    void testWindowShowsTheCleanedNames()
    {
        VclPtr<Dialog> pDialog = openWindow();
        CPPUNIT_ASSERT(textOf(pDialog).indexOf(
                           u"Macro: \u201CMonthly report\u201D\nDocument: \u201CBudget.ods\u201D\n")
                       >= 0);
    }

    // GIVEN an open window WHEN a second approval is asked for THEN there is still
    // one window.
    void testSecondRequestOpensNoWindow()
    {
        openWindow();
        request();
        pump(1000);
        CPPUNIT_ASSERT_EQUAL(size_t(1), findDialogs().size());
    }

    // GIVEN an open window WHEN a second approval is asked for THEN the second one
    // is refused at once.
    void testSecondRequestIsRefused()
    {
        openWindow();
        request();
        CPPUNIT_ASSERT_EQUAL(size_t(1), outcomes());
        CPPUNIT_ASSERT_EQUAL("another approval is open"_ostr, g_aOutcomes[0].sError);
    }

    // GIVEN an answered window WHEN the next approval is asked for THEN a window opens.
    void testNextRequestAfterAnAnswer()
    {
        openWindow()->EndDialog(RET_NO);
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT(openWindow());
    }

    // GIVEN an id that is not one of the agent's WHEN an approval is asked for
    // THEN the agent is not even asked.
    void testMalformedIdSendsNothing()
    {
        request("../macros/macro-1/run?x=");
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(size_t(0), g_aRequests.size());
    }

    void assertNoWindow()
    {
        request();
        waitUntil([] { return outcomes() > 0 || findDialog(); }, 3000);
        CPPUNIT_ASSERT_EQUAL(size_t(0), findDialogs().size());
    }

    // GIVEN a text to sign that names another challenge WHEN an approval is asked
    // for THEN no window opens.
    void testSignedTextForAnotherChallenge()
    {
        g_aSignedId = "challenge-2-abcdefghijk";
        assertNoWindow();
    }

    // GIVEN a text to sign that names another macro WHEN an approval is asked for
    // THEN no window opens.
    void testSignedTextForAnotherMacro()
    {
        g_aSignedMacro = "macro-2";
        assertNoWindow();
    }

    // GIVEN a text to sign with a power that would not be shown WHEN an approval
    // is asked for THEN no window opens.
    void testSignedTextWithMorePowers()
    {
        g_aSignedPowers = "accept_all,raw_uno,review";
        assertNoWindow();
    }

    // GIVEN an open window WHEN its document is closed and takes the window with
    // it THEN the run is refused.
    void testClosedDocumentRefuses()
    {
        VclPtr<Dialog> pDialog = openWindow();
        pump(300);
        pDialog->disposeOnce();
        waitUntil([] { return outcomes() > 0; }, 3000);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), sent(DENY));
    }

    CPPUNIT_TEST_SUITE(ConsentWindowTest);
    CPPUNIT_TEST(testEarlyClickDoesNotApprove);
    CPPUNIT_TEST(testClickAfterDelayApproves);
    CPPUNIT_TEST(testApprovalReachesTheCallerOnce);
    CPPUNIT_TEST(testClickWhileBehindDoesNotApprove);
    CPPUNIT_TEST(testDelayStartsAgainAfterFocusLoss);
    CPPUNIT_TEST(testAllowHasNoShortcutInItsLabel);
    CPPUNIT_TEST(testEnterRefuses);
    CPPUNIT_TEST(testSpaceOnAllowApproves);
    CPPUNIT_TEST(testEscapeRefuses);
    CPPUNIT_TEST(testClosingRefuses);
    CPPUNIT_TEST(testNoWindowOverAnotherApp);
    CPPUNIT_TEST(testAsksForAttentionBehindAnotherApp);
    CPPUNIT_TEST(testWindowAppearsWhenTheUserReturns);
    CPPUNIT_TEST(testWindowShowsTheCleanedNames);
    CPPUNIT_TEST(testSecondRequestOpensNoWindow);
    CPPUNIT_TEST(testSecondRequestIsRefused);
    CPPUNIT_TEST(testNextRequestAfterAnAnswer);
    CPPUNIT_TEST(testMalformedIdSendsNothing);
    CPPUNIT_TEST(testSignedTextForAnotherChallenge);
    CPPUNIT_TEST(testSignedTextForAnotherMacro);
    CPPUNIT_TEST(testSignedTextWithMorePowers);
    CPPUNIT_TEST(testClosedDocumentRefuses);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(ConsentWindowTest);
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
