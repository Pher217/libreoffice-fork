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

#include <officelabs/InlineCompletionEligibility.hxx>

#include <rtl/strbuf.hxx>
#include <rtl/ustrbuf.hxx>
#include <rtl/ustring.hxx>

#include <string>

using officelabs::CursorContext;
using officelabs::authEpoch;
using officelabs::buildCompletionRequest;
using officelabs::bumpAuthEpoch;
using officelabs::isEligible;
using officelabs::MAX_WAIT_MS;
using officelabs::MIN_WAIT_MS;
using officelabs::nextWaitMs;
using officelabs::isInlineCompletionEnabledValue;
using officelabs::isSignInRequiredResponse;
using officelabs::parseFirstSuggestion;
using officelabs::sanitizeSuggestion;
using officelabs::stillValid;

namespace
{
class InlineCompletionEligibilityTest : public CppUnit::TestFixture
{
public:
    // GIVEN the cursor has an active selection WHEN eligibility is checked
    // THEN no completion is requested.
    void testIsEligible_selectionDisallowed()
    {
        const CursorContext aContext{ u"enough chars here"_ustr, OUString(), true, false };
        CPPUNIT_ASSERT(!isEligible(aContext));
    }

    // GIVEN the document is read-only WHEN eligibility is checked THEN no
    // completion is requested.
    void testIsEligible_readOnlyDisallowed()
    {
        const CursorContext aContext{ u"enough chars here"_ustr, OUString(), false, true };
        CPPUNIT_ASSERT(!isEligible(aContext));
    }

    // GIVEN non-whitespace text follows the cursor WHEN eligibility is checked
    // THEN no completion is requested.
    void testIsEligible_nonWhitespaceAfterDisallowed()
    {
        const CursorContext aContext{ u"enough chars here"_ustr, u"next word"_ustr, false, false };
        CPPUNIT_ASSERT(!isEligible(aContext));
    }

    // GIVEN only whitespace follows the cursor WHEN eligibility is checked
    // THEN a completion may be requested.
    void testIsEligible_whitespaceAfterAllowed()
    {
        const CursorContext aContext{ u"enough chars here"_ustr, u"   "_ustr, false, false };
        CPPUNIT_ASSERT(isEligible(aContext));
    }

    // GIVEN fewer than ten characters precede the cursor WHEN eligibility is
    // checked THEN no completion is requested.
    void testIsEligible_nineCharsBeforeDisallowed()
    {
        const CursorContext aContext{ u"123456789"_ustr, OUString(), false, false };
        CPPUNIT_ASSERT(!isEligible(aContext));
    }

    // GIVEN exactly ten characters precede the cursor WHEN eligibility is
    // checked THEN a completion may be requested.
    void testIsEligible_tenCharsBeforeAllowed()
    {
        const CursorContext aContext{ u"1234567890"_ustr, OUString(), false, false };
        CPPUNIT_ASSERT(isEligible(aContext));
    }

    // GIVEN the cursor context is unchanged since the request WHEN staleness is
    // checked THEN the suggestion is still valid.
    void testStillValid_unchanged()
    {
        const CursorContext aContext{ u"1234567890"_ustr, u"   "_ustr, false, false };
        CPPUNIT_ASSERT(stillValid(aContext, aContext));
    }

    // GIVEN the text before the cursor changed since the request WHEN staleness
    // is checked THEN the suggestion is no longer valid.
    void testStillValid_textBeforeChanged()
    {
        const CursorContext aRequested{ u"1234567890"_ustr, OUString(), false, false };
        const CursorContext aCurrent{ u"1234567890x"_ustr, OUString(), false, false };
        CPPUNIT_ASSERT(!stillValid(aRequested, aCurrent));
    }

    // GIVEN the text after the cursor changed since the request WHEN staleness
    // is checked THEN the suggestion is no longer valid.
    void testStillValid_textAfterChanged()
    {
        const CursorContext aRequested{ u"1234567890"_ustr, u"   "_ustr, false, false };
        const CursorContext aCurrent{ u"1234567890"_ustr, u"  x"_ustr, false, false };
        CPPUNIT_ASSERT(!stillValid(aRequested, aCurrent));
    }

    // GIVEN a multi-line suggestion WHEN it is sanitized THEN it is cut at the
    // first line break.
    void testSanitizeSuggestion_cutAtNewline()
    {
        CPPUNIT_ASSERT_EQUAL(u"jumps over"_ustr,
                             sanitizeSuggestion(u"jumps over\nthe lazy dog"_ustr));
    }

    // GIVEN a suggestion that starts with a carriage-return/line-feed pair
    // WHEN it is sanitized THEN the result collapses to empty.
    void testSanitizeSuggestion_leadingCrLfBecomesEmpty()
    {
        CPPUNIT_ASSERT_EQUAL(OUString(), sanitizeSuggestion(u"\r\nx"_ustr));
    }

    // GIVEN a whitespace-only suggestion WHEN it is sanitized THEN it is
    // collapsed to empty.
    void testSanitizeSuggestion_whitespaceOnlyBecomesEmpty()
    {
        CPPUNIT_ASSERT_EQUAL(OUString(), sanitizeSuggestion(u"   "_ustr));
    }

    // GIVEN a suggestion whose only content is a leading space WHEN it is
    // sanitized THEN the leading space is preserved.
    void testSanitizeSuggestion_keepsLeadingSpace()
    {
        CPPUNIT_ASSERT_EQUAL(u" leading"_ustr, sanitizeSuggestion(u" leading"_ustr));
    }

    // GIVEN text_before containing characters that must be escaped in JSON
    // WHEN the completion request body is built THEN the result is exactly the
    // expected JSON with the quote, backslash and newline escaped and the UTF-8
    // byte sequence passed through unescaped.
    void testBuildCompletionRequest_escapesSpecialCharacters()
    {
        OUStringBuffer aBefore;
        aBefore.append('"');
        aBefore.append('\\');
        aBefore.append('\n');
        aBefore.append(u'\u00E9');
        const CursorContext aContext{ aBefore.makeStringAndClear(), OUString(), false, false };

        OStringBuffer aExpected;
        aExpected.append("{\"text_before\":\"");
        aExpected.append("\\\"");     // escaped double quote
        aExpected.append("\\\\");     // escaped backslash
        aExpected.append("\\n");      // escaped newline
        aExpected.append("\xC3\xA9");  // UTF-8 for U+00E9
        aExpected.append("\",\"text_after\":\"\",\"mode\":\"inline\",\"max_suggestions\":1}");

        CPPUNIT_ASSERT_EQUAL(aExpected.makeStringAndClear(), buildCompletionRequest(aContext));
    }

    // GIVEN more than 2000 characters before the cursor WHEN the completion
    // request body is built THEN only the last 2000 characters are kept.
    void testBuildCompletionRequest_capsTextBefore()
    {
        OUStringBuffer aBefore;
        for (int i = 0; i < 500; ++i)
            aBefore.append('a');
        for (int i = 0; i < 2000; ++i)
            aBefore.append('b');
        const CursorContext aContext{ aBefore.makeStringAndClear(), OUString(), false, false };

        // The JSON keys themselves contain 'a', so pin the whole text_before value.
        const std::string sExpected = "{\"text_before\":\"" + std::string(2000, 'b') + "\",";
        CPPUNIT_ASSERT(buildCompletionRequest(aContext).startsWith(
            std::string_view(sExpected.data(), sExpected.size())));
    }

    // GIVEN a control character without a JSON short escape WHEN the completion
    // request body is built THEN it is emitted as backslash-u followed by four
    // hex digits (char code 1 -> \u0001).
    void testBuildCompletionRequest_escapesControlCharacters()
    {
        const CursorContext aContext{ OUStringChar(sal_Unicode(1)), OUString(), false, false };
        const OString aBody = buildCompletionRequest(aContext);
        CPPUNIT_ASSERT(aBody.indexOf("\\u0001") != -1);
    }

    // GIVEN text_before whose 2000-unit cut falls on a low surrogate WHEN the
    // request body is built THEN that stray surrogate is dropped and the body
    // starts with the following full characters.
    void testBuildCompletionRequest_dropsStrayLowSurrogate()
    {
        OUStringBuffer aBefore;
        aBefore.append('a');
        // U+1F600 expressed as its UTF-16 surrogate pair.
        aBefore.append(u'\xD83D');
        aBefore.append(u'\xDE00');
        for (int i = 0; i < 1999; ++i)
            aBefore.append('b');
        const OUString sBefore = aBefore.makeStringAndClear();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2002), sBefore.getLength());

        const CursorContext aContext{ sBefore, OUString(), false, false };
        const std::string sExpected = "{\"text_before\":\"" + std::string(1999, 'b') + "\",";
        const OString aBody = buildCompletionRequest(aContext);
        CPPUNIT_ASSERT(aBody.startsWith(std::string_view(sExpected.data(), sExpected.size())));
    }

    // GIVEN a well-formed response with one suggestion WHEN the first
    // suggestion is parsed THEN its text is returned.
    void testParseFirstSuggestion_returnsText()
    {
        CPPUNIT_ASSERT_EQUAL(
            u"jumps"_ustr,
            parseFirstSuggestion("{\"suggestions\":[{\"text\":\"jumps\",\"confidence\":1.0,\"type\":\"word\"}]}"));
    }

    // GIVEN a well-formed response with an empty suggestions array WHEN the
    // first suggestion is parsed THEN an empty string is returned.
    void testParseFirstSuggestion_emptySuggestions()
    {
        CPPUNIT_ASSERT_EQUAL(OUString(), parseFirstSuggestion("{\"suggestions\":[]}"));
    }

    // GIVEN a response that is not valid JSON WHEN the first suggestion is
    // parsed THEN an empty string is returned.
    void testParseFirstSuggestion_invalidJson()
    {
        CPPUNIT_ASSERT_EQUAL(OUString(), parseFirstSuggestion("not json"));
    }

    // GIVEN the agent's signed-out 401 body WHEN checked THEN it is a
    // sign-in-required response.
    void testIsSignInRequiredResponse_signedOut401()
    {
        CPPUNIT_ASSERT(isSignInRequiredResponse(
            401, R"({"detail":{"type":"error","code":"sign_in_required","message":"Sign in"}})"));
    }

    // GIVEN a 401 whose detail.code is something else WHEN checked THEN it is
    // not a sign-in-required response.
    void testIsSignInRequiredResponse_otherCode401()
    {
        CPPUNIT_ASSERT(!isSignInRequiredResponse(
            401, R"({"detail":{"type":"error","code":"session_invalid"}})"));
    }

    // GIVEN a 401 whose detail is a plain string WHEN checked THEN it is not a
    // sign-in-required response.
    void testIsSignInRequiredResponse_stringDetail401()
    {
        CPPUNIT_ASSERT(!isSignInRequiredResponse(401, R"({"detail":"Unauthorized"})"));
    }

    // GIVEN a 401 with a body that is not JSON WHEN checked THEN it is not a
    // sign-in-required response.
    void testIsSignInRequiredResponse_malformed401()
    {
        CPPUNIT_ASSERT(!isSignInRequiredResponse(401, "not json"));
    }

    // GIVEN a sign_in_required body on a non-401 status WHEN checked THEN it is
    // not a sign-in-required response.
    void testIsSignInRequiredResponse_wrongStatus()
    {
        CPPUNIT_ASSERT(!isSignInRequiredResponse(
            500, R"({"detail":{"type":"error","code":"sign_in_required"}})"));
    }

    // GIVEN the current auth epoch WHEN it is bumped THEN the epoch differs.
    void testBumpAuthEpoch_changesEpoch()
    {
        const sal_uInt32 nBefore = authEpoch();
        bumpAuthEpoch();
        CPPUNIT_ASSERT(authEpoch() != nBefore);
    }

    // GIVEN the toggle file is missing WHEN the value is interpreted THEN the
    // default is ON.
    void testIsInlineCompletionEnabledValue_missing()
    {
        CPPUNIT_ASSERT(isInlineCompletionEnabledValue("", false));
    }

    // GIVEN the toggle file contains exactly "off" WHEN the value is interpreted
    // THEN the feature is OFF.
    void testIsInlineCompletionEnabledValue_off()
    {
        CPPUNIT_ASSERT(!isInlineCompletionEnabledValue("off", true));
    }

    // GIVEN the toggle file contains " OFF\n" WHEN the value is interpreted
    // THEN the feature is OFF (case-insensitive, trimmed).
    void testIsInlineCompletionEnabledValue_offTrimmedCase()
    {
        CPPUNIT_ASSERT(!isInlineCompletionEnabledValue(" OFF\n", true));
    }

    // GIVEN the toggle file contains exactly "on" WHEN the value is interpreted
    // THEN the feature is ON.
    void testIsInlineCompletionEnabledValue_on()
    {
        CPPUNIT_ASSERT(isInlineCompletionEnabledValue("on", true));
    }

    // GIVEN the toggle file contains unknown content WHEN the value is
    // interpreted THEN it defaults to ON.
    void testIsInlineCompletionEnabledValue_garbage()
    {
        CPPUNIT_ASSERT(isInlineCompletionEnabledValue("garbage", true));
    }

    // GIVEN the toggle file is empty and exists WHEN the value is interpreted
    // THEN it defaults to ON.
    void testIsInlineCompletionEnabledValue_emptyExisting()
    {
        CPPUNIT_ASSERT(isInlineCompletionEnabledValue("", true));
    }

    // GIVEN the shortest wait WHEN a suggestion took 80 ms THEN the wait stays.
    void testNextWaitMs_fastComputerKeepsShortestWait()
    {
        CPPUNIT_ASSERT_EQUAL(MIN_WAIT_MS, nextWaitMs(MIN_WAIT_MS, 80));
    }

    // GIVEN the shortest wait WHEN one suggestion took 2.5 s (the model was
    // being loaded) THEN the wait only goes halfway to the longest one.
    void testNextWaitMs_oneSlowAnswerCountsHalf()
    {
        CPPUNIT_ASSERT_EQUAL(sal_uInt64(275), nextWaitMs(MIN_WAIT_MS, 2500));
    }

    // GIVEN the shortest wait WHEN ten suggestions took 700 ms each THEN the
    // wait has reached the longest one, give or take rounding, and not more.
    void testNextWaitMs_slowComputerReachesLongestWait()
    {
        sal_uInt64 nWait = MIN_WAIT_MS;
        for (int i = 0; i < 10; ++i)
            nWait = nextWaitMs(nWait, 700);
        CPPUNIT_ASSERT_EQUAL(MAX_WAIT_MS - 1, nWait);
    }

    // GIVEN the longest wait WHEN eight suggestions took 100 ms each THEN the
    // wait is back at the shortest one.
    void testNextWaitMs_recoversWhenAnswersAreFastAgain()
    {
        sal_uInt64 nWait = MAX_WAIT_MS;
        for (int i = 0; i < 8; ++i)
            nWait = nextWaitMs(nWait, 100);
        CPPUNIT_ASSERT_EQUAL(MIN_WAIT_MS, nWait);
    }

    CPPUNIT_TEST_SUITE(InlineCompletionEligibilityTest);
    CPPUNIT_TEST(testNextWaitMs_fastComputerKeepsShortestWait);
    CPPUNIT_TEST(testNextWaitMs_oneSlowAnswerCountsHalf);
    CPPUNIT_TEST(testNextWaitMs_slowComputerReachesLongestWait);
    CPPUNIT_TEST(testNextWaitMs_recoversWhenAnswersAreFastAgain);
    CPPUNIT_TEST(testIsEligible_selectionDisallowed);
    CPPUNIT_TEST(testIsEligible_readOnlyDisallowed);
    CPPUNIT_TEST(testIsEligible_nonWhitespaceAfterDisallowed);
    CPPUNIT_TEST(testIsEligible_whitespaceAfterAllowed);
    CPPUNIT_TEST(testIsEligible_nineCharsBeforeDisallowed);
    CPPUNIT_TEST(testIsEligible_tenCharsBeforeAllowed);
    CPPUNIT_TEST(testStillValid_unchanged);
    CPPUNIT_TEST(testStillValid_textBeforeChanged);
    CPPUNIT_TEST(testStillValid_textAfterChanged);
    CPPUNIT_TEST(testSanitizeSuggestion_cutAtNewline);
    CPPUNIT_TEST(testSanitizeSuggestion_leadingCrLfBecomesEmpty);
    CPPUNIT_TEST(testSanitizeSuggestion_whitespaceOnlyBecomesEmpty);
    CPPUNIT_TEST(testSanitizeSuggestion_keepsLeadingSpace);
    CPPUNIT_TEST(testBuildCompletionRequest_escapesSpecialCharacters);
    CPPUNIT_TEST(testBuildCompletionRequest_capsTextBefore);
    CPPUNIT_TEST(testBuildCompletionRequest_escapesControlCharacters);
    CPPUNIT_TEST(testBuildCompletionRequest_dropsStrayLowSurrogate);
    CPPUNIT_TEST(testParseFirstSuggestion_returnsText);
    CPPUNIT_TEST(testParseFirstSuggestion_emptySuggestions);
    CPPUNIT_TEST(testParseFirstSuggestion_invalidJson);
    CPPUNIT_TEST(testIsSignInRequiredResponse_signedOut401);
    CPPUNIT_TEST(testIsSignInRequiredResponse_otherCode401);
    CPPUNIT_TEST(testIsSignInRequiredResponse_stringDetail401);
    CPPUNIT_TEST(testIsSignInRequiredResponse_malformed401);
    CPPUNIT_TEST(testIsSignInRequiredResponse_wrongStatus);
    CPPUNIT_TEST(testBumpAuthEpoch_changesEpoch);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_missing);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_off);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_offTrimmedCase);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_on);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_garbage);
    CPPUNIT_TEST(testIsInlineCompletionEnabledValue_emptyExisting);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(InlineCompletionEligibilityTest);
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
