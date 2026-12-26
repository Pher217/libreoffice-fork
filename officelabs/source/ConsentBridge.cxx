/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/ConsentBridge.hxx>
#include <officelabs/AgentHttp.hxx>
#include <officelabs/AgentIdentity.hxx>
#include <officelabs/ConsentFront.hxx>
#include <officelabs/ConsentPolicy.hxx>

#include <boost/property_tree/json_parser.hpp>
#include <boost/property_tree/ptree.hpp>

#include <rtl/strbuf.hxx>
#include <sal/log.hxx>
#include <tools/link.hxx>
#include <vcl/event.hxx>
#include <vcl/svapp.hxx>
#include <vcl/timer.hxx>
#include <vcl/vclenum.hxx>
#include <vcl/weld/MessageDialog.hxx>
#include <vcl/weld/weld.hxx>

#include <atomic>
#include <chrono>
#include <memory>
#include <sstream>
#include <thread>

namespace officelabs {

namespace {

void VclDispatchCb(void* pData, void*)
{
    auto* pFn = static_cast<std::function<void()>*>(pData);
    (*pFn)();
    delete pFn;
}

void postToVclThread(std::function<void()> fn)
{
    auto* pData = new std::function<void()>(std::move(fn));
    Application::PostUserEvent(LINK_NONMEMBER(pData, VclDispatchCb));
}

const long HTTP_TIMEOUT_SECONDS = 10;

/// One approval at a time, from the request to the answer.
std::atomic<bool> g_bApprovalRunning(false);

sal_uInt64 nowMs()
{
    return std::chrono::duration_cast<std::chrono::milliseconds>(
               std::chrono::steady_clock::now().time_since_epoch())
        .count();
}

boost::property_tree::ptree parseJson(const std::string& rBody)
{
    boost::property_tree::ptree aTree;
    try
    {
        std::istringstream aStream(rBody);
        boost::property_tree::read_json(aStream, aTree);
    }
    catch (const std::exception& e)
    {
        SAL_WARN("officelabs.cef", "consent response is not JSON: " << e.what());
    }
    return aTree;
}

/// Escape a string for embedding in the one JSON body we send.
OString jsonEscape(const OString& rValue)
{
    OStringBuffer aOut(rValue.getLength() + 8);
    for (sal_Int32 i = 0; i < rValue.getLength(); ++i)
    {
        const char c = rValue[i];
        switch (c)
        {
            case '"':  aOut.append("\\\""); break;
            case '\\': aOut.append("\\\\"); break;
            case '\n': aOut.append("\\n"); break;
            case '\r': aOut.append("\\r"); break;
            case '\t': aOut.append("\\t"); break;
            default:
                if (static_cast<unsigned char>(c) < 0x20)
                    aOut.append("\\u00").append(OString::number(c, 16));
                else
                    aOut.append(c);
        }
    }
    return aOut.makeStringAndClear();
}

ConsentQuestion readQuestion(const boost::property_tree::ptree& rChallenge)
{
    // What the user reads must bound what the grant authorises.
    //
    // macro_id is validated against a stored macro, and the digest the grant is
    // keyed on is resolved by the agent, so the macro named here is the macro
    // that runs. macro_name and document_title are filled in by the agent, from
    // the stored macro and from the document in front; they are empty when the
    // page asked for the challenge itself. A capability the run needs but the
    // grant does not carry makes the agent refuse the run, so the list can say
    // too much but never too little.
    //
    // document_identity is deliberately NOT shown. In a challenge the page asked
    // for, the agent copies it verbatim from the request, so printing it would
    // put attacker-chosen text on the line a user reads to decide whether to
    // trust this.
    ConsentQuestion aQuestion;
    aQuestion.sMacroName = rChallenge.get<std::string>("macro_name", "");
    aQuestion.sMacroId = rChallenge.get<std::string>("macro_id", "");
    aQuestion.sDocumentTitle = rChallenge.get<std::string>("document_title", "");
    if (const auto aNode = rChallenge.get_child_optional("capabilities"))
    {
        for (const auto& rItem : *aNode)
            aQuestion.aPowers.push_back(rItem.second.data());
    }
    return aQuestion;
}

/// The dialog result, plus everything the follow-up HTTP needs.
struct PendingConsent
{
    OString sChallengeId;
    OString sPayload;
    OString sSessionToken;
    OString sInstallProof;
    std::vector<unsigned char> aSecret;
    OUString sPrompt;
    std::function<void(ConsentOutcome)> fnDone;
};

void finishOnWorker(std::shared_ptr<PendingConsent> pPending, bool bApproved)
{
    // Network work must not run on the VCL main thread: it holds SolarMutex,
    // and a stalled request there blocks every concurrent bridge UNO call.
    std::thread([pPending, bApproved]() {
        ConsentOutcome aOutcome;

        if (!bApproved)
        {
            httpRequest("POST", "/consent/" + pPending->sChallengeId + "/deny", "{}",
                        HTTP_TIMEOUT_SECONDS, pPending->sSessionToken, pPending->sInstallProof);
            aOutcome.sError = "declined";
            pPending->fnDone(aOutcome);
            return;
        }

        const OString sSignature
            = hmacSha256Hex(pPending->aSecret,
                            std::string_view(pPending->sPayload.getStr(),
                                             pPending->sPayload.getLength()));
        const OString sBody = "{\"signature\":\"" + jsonEscape(sSignature) + "\"}";
        const AgentResponse aApprove
            = httpRequest("POST", "/consent/" + pPending->sChallengeId + "/approve", sBody,
                          HTTP_TIMEOUT_SECONDS, pPending->sSessionToken, OString());

        if (aApprove.nStatus != 200)
        {
            SAL_WARN("officelabs.cef", "consent approve rejected: " << aApprove.nStatus);
            aOutcome.sError = "agent refused the approval";
            pPending->fnDone(aOutcome);
            return;
        }

        const auto aTree = parseJson(aApprove.aBody);
        const std::string aGrant = aTree.get<std::string>("consent_id", "");
        if (aGrant.empty())
        {
            aOutcome.sError = "agent returned no grant";
            pPending->fnDone(aOutcome);
            return;
        }

        aOutcome.bGranted = true;
        aOutcome.sConsentId = OString(aGrant.c_str());
        pPending->fnDone(aOutcome);
    }).detach();
}

/// The approval window, from the request to the answer.
///
/// Lives on the VCL main thread and holds itself until there is an answer.
/// Every way out ends in finish(), and only ConsentGuard::allow() makes it a yes.
class ConsentWindow final : public std::enable_shared_from_this<ConsentWindow>
{
public:
    explicit ConsentWindow(std::shared_ptr<PendingConsent> pPending)
        : m_pPending(std::move(pPending))
        , m_aGuard(nowMs())
        , m_aTimer("officelabs consent window")
    {
        m_aTimer.SetTimeout(kConsentLookIntervalMs);
        m_aTimer.SetInvokeHandler(LINK(this, ConsentWindow, LookHdl));
    }

    void start()
    {
        m_pSelf = shared_from_this();
        m_aTimer.Start();
        look();
    }

private:
    std::shared_ptr<PendingConsent> m_pPending;
    ConsentGuard m_aGuard;
    AutoTimer m_aTimer;
    std::shared_ptr<weld::MessageDialog> m_xDialog;
    // Hold these as long as the dialog: a welded button takes its handler with it.
    std::unique_ptr<weld::Button> m_xAllow;
    std::unique_ptr<weld::Button> m_xRefuse;
    std::shared_ptr<ConsentWindow> m_pSelf;
    sal_IntPtr m_nAttention = 0;
    bool m_bWasInFront = false;

    DECL_LINK(LookHdl, Timer*, void);
    DECL_LINK(AllowHdl, weld::Button&, void);
    DECL_LINK(ShortcutHdl, weld::Widget&, bool);
    DECL_LINK(KeyPressHdl, const KeyEvent&, bool);
    DECL_LINK(KeyReleaseHdl, const KeyEvent&, bool);

    bool isInFront() const
    {
        return m_xDialog && consentWindowInFront(m_xDialog->get_system_data());
    }

    void look()
    {
        // The document under the window was closed, and VCL took the window with
        // it. It does not call back in that case.
        if (m_xDialog && !m_xDialog->get_visible())
        {
            finish();
            return;
        }

        const bool bInFront = isInFront();
        switch (m_aGuard.look(nowMs(), consentAppInFront(), bInFront))
        {
            case ConsentStep::AskForAttention:
                m_nAttention = consentAskForAttention();
                return;
            case ConsentStep::ShowWindow:
                show();
                return;
            case ConsentStep::Refuse:
                SAL_INFO("officelabs.cef", "consent window timed out; denying");
                if (m_xDialog)
                    m_xDialog->response(RET_NO);
                finish();
                return;
            case ConsentStep::None:
                break;
        }
        if (!m_xAllow)
            return;

        if (m_aGuard.canAllow() != m_xAllow->get_sensitive())
            m_xAllow->set_sensitive(m_aGuard.canAllow());
        // Start on "Don't run" each time the user comes back. Only while in
        // front: VCL raises a window to give it the focus.
        if (bInFront && !m_bWasInFront)
            m_xRefuse->grab_focus();
        m_bWasInFront = bInFront;
    }

    void show()
    {
        stopAskingForAttention();

        m_xDialog.reset(Application::CreateMessageDialog(nullptr, VclMessageType::Question,
                                                         VclButtonsType::YesNo,
                                                         u"This macro needs your approval"_ustr));
        if (m_xDialog)
        {
            m_xAllow = m_xDialog->weld_button_for_response(RET_YES);
            m_xRefuse = m_xDialog->weld_button_for_response(RET_NO);
        }
        if (!m_xAllow || !m_xRefuse)
        {
            // Headless, no frame, or out of memory. Deny rather than crash: the
            // caller is waiting on a callback that must fire exactly once.
            SAL_WARN("officelabs.cef", "could not create the consent dialog; denying");
            finish();
            return;
        }

        m_xDialog->set_title(u"OfficeLabs \u2014 allow this macro to run?"_ustr);
        m_xDialog->set_secondary_text(m_pPending->sPrompt);
        m_xAllow->set_sensitive(false);
        m_xAllow->connect_clicked(LINK(this, ConsentWindow, AllowHdl));
        m_xAllow->connect_mnemonic_activate(LINK(this, ConsentWindow, ShortcutHdl));
        m_xDialog->connect_key_press(LINK(this, ConsentWindow, KeyPressHdl));
        m_xDialog->connect_key_release(LINK(this, ConsentWindow, KeyReleaseHdl));
        setLabels();

        if (!m_xDialog->runAsync(m_xDialog, [this](sal_Int32) { finish(); }))
        {
            SAL_WARN("officelabs.cef", "could not show the consent dialog; denying");
            finish();
            return;
        }
        // VCL gives every button a letter shortcut when it shows a window. The
        // letters do nothing here, so take their underlines away again.
        setLabels();
    }

    void setLabels()
    {
        m_xAllow->set_label(u"Allow this run"_ustr);
        m_xRefuse->set_label(u"Don\u2019t run"_ustr);
    }

    void stopAskingForAttention()
    {
        consentStopAskingForAttention(m_nAttention);
        m_nAttention = 0;
    }

    void finish()
    {
        if (!m_pSelf)
            return;
        m_aTimer.Stop();
        stopAskingForAttention();
        finishOnWorker(m_pPending, m_aGuard.close());
        // Let go later: VCL may be inside one of our handlers right now.
        postToVclThread([pSelf = std::move(m_pSelf)]() {});
    }
};

IMPL_LINK_NOARG(ConsentWindow, LookHdl, Timer*, void) { look(); }

IMPL_LINK_NOARG(ConsentWindow, AllowHdl, weld::Button&, void)
{
    if (m_aGuard.allow(nowMs(), isInFront()))
        m_xDialog->response(RET_YES);
}

/// True: the shortcut is dealt with, do not press the button.
IMPL_LINK_NOARG(ConsentWindow, ShortcutHdl, weld::Widget&, bool) { return true; }

/// True: the key is dealt with, do not pass it on.
IMPL_LINK(ConsentWindow, KeyPressHdl, const KeyEvent&, rEvent, bool)
{
    if (m_aGuard.key(rEvent.GetKeyCode().GetCode(), m_xAllow->has_focus()))
        return false;
    // As if the window had just come to the front: "Allow" off, focus on "Don't run".
    m_bWasInFront = false;
    look();
    return true;
}

IMPL_LINK(ConsentWindow, KeyReleaseHdl, const KeyEvent&, rEvent, bool)
{
    return !consentKeyMayPass(rEvent.GetKeyCode().GetCode(), m_xAllow->has_focus());
}

} // anonymous namespace

int consentDialogTimeoutSeconds() { return kConsentOpenMs / 1000; }

void requestConsentAsync(const OString& rChallengeId, std::function<void(ConsentOutcome)> fnDone)
{
    ConsentOutcome aRefused;
    if (!consentIdIsValid(rChallengeId))
    {
        aRefused.sError = "invalid challenge";
        fnDone(aRefused);
        return;
    }
    if (g_bApprovalRunning.exchange(true))
    {
        aRefused.sError = "another approval is open";
        fnDone(aRefused);
        return;
    }
    fnDone = [fnDone](ConsentOutcome aOutcome) {
        g_bApprovalRunning = false;
        fnDone(std::move(aOutcome));
    };

    // Fetch on a worker: this is called from the browser UI thread.
    std::thread([rChallengeId, fnDone]() {
        ConsentOutcome aOutcome;

        const std::vector<unsigned char> aSecret = readInstallSecret();
        const OString sSessionToken = readSessionToken();
        if (aSecret.empty() || sSessionToken.isEmpty())
        {
            aOutcome.sError = "agent identity unavailable";
            fnDone(aOutcome);
            return;
        }

        // Prove we are native before the agent will describe the challenge.
        // The page cannot produce this: it has never seen install.secret.
        const OString sProof = hmacSha256Hex(
            aSecret, std::string_view(rChallengeId.getStr(), rChallengeId.getLength()));

        const AgentResponse aGet = httpRequest("GET", "/consent/" + rChallengeId, OString(),
                                          HTTP_TIMEOUT_SECONDS, sSessionToken, sProof);
        if (aGet.nStatus != 200)
        {
            SAL_WARN("officelabs.cef", "consent fetch failed: " << aGet.nStatus);
            aOutcome.sError = "challenge unavailable";
            fnDone(aOutcome);
            return;
        }

        const auto aTree = parseJson(aGet.aBody);
        const std::string aPayload = aTree.get<std::string>("payload", "");
        if (aPayload.empty())
        {
            aOutcome.sError = "challenge carried no payload";
            fnDone(aOutcome);
            return;
        }

        // Describe what the AGENT says is being asked, never what the page said,
        // and sign only what the window shows.
        const ConsentQuestion aQuestion = readQuestion(aTree);
        if (!consentPayloadMatches(aPayload, rChallengeId, aQuestion))
        {
            SAL_WARN("officelabs.cef", "consent payload differs from the challenge");
            aOutcome.sError = "challenge does not match";
            fnDone(aOutcome);
            return;
        }

        auto pPending = std::make_shared<PendingConsent>();
        pPending->sChallengeId = rChallengeId;
        pPending->sPayload = OString(aPayload.c_str(), aPayload.size());
        pPending->sSessionToken = sSessionToken;
        pPending->sInstallProof = sProof;
        pPending->aSecret = aSecret;
        pPending->sPrompt = consentPrompt(aQuestion);
        pPending->fnDone = fnDone;

        // The dialog must be created and shown on the VCL main thread.
        postToVclThread([pPending]() { std::make_shared<ConsentWindow>(pPending)->start(); });
    }).detach();
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
