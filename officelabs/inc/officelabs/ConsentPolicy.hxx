/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * The rules of the macro approval window: when it is shown, when "Allow" works,
 * which keys reach it, what it says, and which challenge it accepts.
 *
 * Kept apart from ConsentBridge.cxx, which owns the window and the network, so
 * the rules can be tested without either. The clock and the state of the screen
 * are passed in, never read here.
 *
 * The main rule: an approval counts only from someone who had the time to read.
 * The window opens only while OfficeLabs is the app in use, and "Allow" works
 * only after the window has been in front, visible and without typing for a
 * moment.
 */

#ifndef INCLUDED_OFFICELABS_CONSENTPOLICY_HXX
#define INCLUDED_OFFICELABS_CONSENTPOLICY_HXX

#include <officelabs/officelabsdllapi.h>
#include <rtl/ustring.hxx>
#include <sal/types.h>

#include <string>
#include <string_view>
#include <vector>

namespace officelabs {

/// How long the window must be in front, without a break and without typing,
/// before "Allow" works.
constexpr sal_uInt64 kConsentArmMs = 1500;
/// How often the window looks at the screen.
constexpr sal_uInt64 kConsentLookIntervalMs = 100;
/// Two looks further apart than this say nothing about the time between them:
/// the event loop was stuck, and a click made meanwhile is still queued.
constexpr sal_uInt64 kConsentMaxLookGapMs = 500;
/// How long to wait for the user to come back to OfficeLabs before refusing.
constexpr sal_uInt64 kConsentWaitMs = 30000;
/// How long the window stays open before it refuses by itself.
constexpr sal_uInt64 kConsentOpenMs = 45000;
/// The agent forgets the challenge after 90 s (macro_consent.py).
static_assert(kConsentWaitMs + kConsentOpenMs < 90000);

/// What the caller has to do after a look at the screen.
enum class ConsentStep
{
    None,
    AskForAttention, ///< another app is in front: Dock bounce or taskbar flash
    ShowWindow,      ///< the user is in OfficeLabs
    Refuse           ///< nobody answered in time
};

/// One approval, from the request to the answer. The answer is no unless
/// allow() returned true.
class ConsentGuard
{
public:
    explicit ConsentGuard(sal_uInt64 nNowMs)
        : m_nPhaseStartMs(nNowMs)
    {
    }

    /// Call every kConsentLookIntervalMs. |nNowMs| must be monotonic.
    ConsentStep look(sal_uInt64 nNowMs, bool bAppInFront, bool bWindowInFront)
    {
        switch (m_ePhase)
        {
            case Phase::Waiting:
                if (nNowMs - m_nPhaseStartMs >= kConsentWaitMs)
                    break;
                if (bAppInFront)
                {
                    m_ePhase = Phase::Open;
                    m_nPhaseStartMs = nNowMs;
                    return ConsentStep::ShowWindow;
                }
                if (m_bAskedForAttention)
                    return ConsentStep::None;
                m_bAskedForAttention = true;
                return ConsentStep::AskForAttention;
            case Phase::Open:
                if (nNowMs - m_nPhaseStartMs >= kConsentOpenMs)
                    break;
                watch(nNowMs, bWindowInFront);
                return ConsentStep::None;
            case Phase::Done:
                return ConsentStep::None;
        }
        m_ePhase = Phase::Done;
        return ConsentStep::Refuse;
    }

    /// Whether "Allow" may be clickable, as of the last look.
    bool canAllow() const
    {
        return m_ePhase == Phase::Open && m_bInFront
               && m_nLastLookMs - m_nFrontSinceMs >= kConsentArmMs;
    }

    /// "Allow" was pressed. Looks again first, because the button can still be
    /// enabled from a moment ago. False means the press does not count.
    bool allow(sal_uInt64 nNowMs, bool bWindowInFront)
    {
        if (m_ePhase != Phase::Open || nNowMs - m_nPhaseStartMs >= kConsentOpenMs)
            return false;
        watch(nNowMs, bWindowInFront);
        if (!canAllow())
            return false;
        m_ePhase = Phase::Done;
        m_bAllowed = true;
        return true;
    }

    /// A key was pressed. False means: keep it from the window and move the focus
    /// back to "Don't run". Whoever types is not reading, so the time starts again.
    bool key(sal_uInt16 nKeyCode, bool bAllowHasFocus);

    /// The window is gone, for whatever reason. Returns the answer.
    bool close()
    {
        m_ePhase = Phase::Done;
        return m_bAllowed;
    }

private:
    enum class Phase
    {
        Waiting,
        Open,
        Done
    };

    void watch(sal_uInt64 nNowMs, bool bInFront)
    {
        if (!m_bInFront || nNowMs - m_nLastLookMs > kConsentMaxLookGapMs)
            m_nFrontSinceMs = nNowMs;
        m_bInFront = bInFront;
        m_nLastLookMs = nNowMs;
    }

    Phase m_ePhase = Phase::Waiting;
    sal_uInt64 m_nPhaseStartMs;
    sal_uInt64 m_nFrontSinceMs = 0;
    sal_uInt64 m_nLastLookMs = 0;
    bool m_bInFront = false;
    bool m_bAskedForAttention = false;
    bool m_bAllowed = false;
};

/// Whether a key may reach the window. Letters never do, with or without a
/// modifier, so no button has a letter shortcut. Enter does not press "Allow",
/// even with the focus on it: the keyboard way is Tab, then Space.
/// @param nKeyCode  a KEY_* code without modifiers (vcl/keycodes.hxx)
OFFICELABS_DLLPUBLIC bool consentKeyMayPass(sal_uInt16 nKeyCode, bool bAllowHasFocus);

inline bool ConsentGuard::key(sal_uInt16 nKeyCode, bool bAllowHasFocus)
{
    if (consentKeyMayPass(nKeyCode, bAllowHasFocus))
        return true;
    m_bInFront = false; // the next look starts the time
    return false;
}

/// What the agent says about the run. All of it is text from outside: a macro
/// name comes from an imported file, a title from a document.
struct ConsentQuestion
{
    std::string sMacroName;
    std::string sMacroId; ///< shown only when the agent gave no name
    std::string sDocumentTitle;
    std::vector<std::string> aPowers;
};

/// Whether this can be a challenge id of the agent. It goes into a URL path and
/// comes from the page.
OFFICELABS_DLLPUBLIC bool consentIdIsValid(std::string_view aId);

/// Whether the text we would sign names the same challenge, macro and powers as
/// the window shows. The agent sends both, so a difference is a fault or a trick.
OFFICELABS_DLLPUBLIC bool consentPayloadMatches(std::string_view aPayload,
                                                std::string_view aChallengeId,
                                                const ConsentQuestion& rShown);

/// A name on one short line: no control characters, line breaks, invisible or
/// direction-changing characters, no pile of accents that reaches other lines,
/// and no quotes that could end ours early.
OFFICELABS_DLLPUBLIC OUString consentCleanName(std::string_view aUtf8);

/// The text under the heading of the window.
OFFICELABS_DLLPUBLIC OUString consentPrompt(const ConsentQuestion& rQuestion);

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_CONSENTPOLICY_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
