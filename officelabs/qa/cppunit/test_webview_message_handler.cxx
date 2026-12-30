/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <cppunit/TestAssert.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <officelabs/ExternalUrlRateLimiter.hxx>
#include <officelabs/WebViewMessageHandler.hxx>
#include <rtl/ustrbuf.hxx>

using officelabs::buildActiveThemeJson;
using officelabs::ExternalUrlRateLimiter;
using officelabs::isOpenableExternalUrl;

namespace
{
class WebViewMessageHandlerTest : public CppUnit::TestFixture
{
public:
    // GIVEN a plain theme name WHEN the getActiveTheme response is built
    // THEN it comes back as {"theme":"<name>"}.
    void testPlainThemeName()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(R"({"theme":"midnight-blue"})"),
                              buildActiveThemeJson("midnight-blue"));
    }

    // GIVEN a theme name containing a double quote WHEN the response is built
    // THEN the quote is escaped so the payload stays valid JSON.
    void testEscapesDoubleQuote()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(R"({"theme":"a\"b"})"), buildActiveThemeJson("a\"b"));
    }

    // GIVEN a theme name containing a backslash WHEN the response is built
    // THEN the backslash is escaped.
    void testEscapesBackslash()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(R"({"theme":"a\\b"})"), buildActiveThemeJson("a\\b"));
    }

    // GIVEN an empty theme name WHEN the response is built THEN the theme
    // field is an empty string, not omitted.
    void testEmptyThemeName()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(R"({"theme":""})"), buildActiveThemeJson(""));
    }

    // GIVEN a plain https URL WHEN checked THEN it is openable.
    void testOpenableUrlAcceptsHttps()
    {
        CPPUNIT_ASSERT(isOpenableExternalUrl(u"https://officelabs.lindest.eu/device/confirm"_ustr));
    }

    // GIVEN the support address the About tab shows (project#466)
    // WHEN checked THEN it is openable.
    void testOpenableUrlAcceptsSupportMail()
    {
        CPPUNIT_ASSERT(isOpenableExternalUrl(u"mailto:support@officelabs.tech"_ustr));
    }

    // GIVEN the support address with an added body WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsMailWithParameters()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"mailto:support@officelabs.tech?body=x"_ustr));
    }

    // GIVEN any other mail address WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsOtherMail()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"mailto:someone@example.com"_ustr));
    }

    // GIVEN an https URL with a query string WHEN checked THEN it is
    // openable -- the device-confirm link carries a user_code parameter.
    void testOpenableUrlAcceptsQueryString()
    {
        CPPUNIT_ASSERT(
            isOpenableExternalUrl(u"https://officelabs.lindest.eu/device?user_code=ABCD-1234"_ustr));
    }

    // GIVEN the device-confirm link the backend returns on dev and on prod
    // WHEN checked THEN both are openable (the Start Center sign-in entry opens
    // whatever verification_uri_complete the agent returns, project#418).
    void testOpenableUrlAcceptsDevAndProdConfirmLinks()
    {
        CPPUNIT_ASSERT(isOpenableExternalUrl(
            u"https://dev.officelabs.tech/device/confirm?user_code=ABCD-EFGH"_ustr));
        CPPUNIT_ASSERT(isOpenableExternalUrl(
            u"https://officelabs.tech/device/confirm?user_code=ABCD-EFGH"_ustr));
    }

    // GIVEN a plain http URL WHEN checked THEN it is rejected -- only https
    // is trusted to open externally.
    void testOpenableUrlRejectsHttp()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"http://officelabs.lindest.eu/device/confirm"_ustr));
    }

    // GIVEN a file:// URL WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsFileScheme()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"file:///etc/passwd"_ustr));
    }

    // GIVEN a javascript: URL WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsJavascriptScheme()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"javascript:alert(1)"_ustr));
    }

    // GIVEN a data: URL WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsDataScheme()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"data:text/html,<script>alert(1)</script>"_ustr));
    }

    // GIVEN an https URL with an embedded double quote WHEN checked THEN it
    // is rejected -- no well-formed URL needs one.
    void testOpenableUrlRejectsEmbeddedQuote()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https://example.com/\"onload=alert(1)"_ustr));
    }

    // The next three lists are the same on the page: cefBridge.test.ts (core#246).
    // GIVEN an https URL with & and ; WHEN checked THEN it is openable.
    void testOpenableUrlAcceptsAmpersandAndSemicolon()
    {
        for (const OUString& rUrl :
             { u"https://example.com/search?q=swiss+law&hl=de&page=2"_ustr,
               u"https://example.com/list;jsessionid=1A2B?sort=name;order=asc"_ustr,
               u"https://example.com/a?b=1&amp;c=2#d&e;f"_ustr })
            CPPUNIT_ASSERT_MESSAGE(rUrl.toUtf8().getStr(), isOpenableExternalUrl(rUrl));
    }

    // GIVEN one of the other metacharacters after & and ; WHEN checked THEN
    // the URL is rejected.
    void testOpenableUrlRejectsOtherMetacharacters()
    {
        for (const sal_Unicode c : { '`', '|', '$', '<', '>', '"', '\'', '\\' })
        {
            const OUString sUrl = u"https://example.com/?a=1&b=2;c="_ustr + OUStringChar(c);
            CPPUNIT_ASSERT_MESSAGE(sUrl.toUtf8().getStr(), !isOpenableExternalUrl(sUrl));
        }
    }

    // GIVEN whitespace or a control character after & and ; WHEN checked THEN
    // the URL is rejected.
    void testOpenableUrlRejectsWhitespaceAndControlCharacters()
    {
        for (const sal_Unicode c : { 0x20, 0x09, 0x0a, 0x0d, 0x00, 0x1f, 0x7f })
        {
            const OUString sUrl
                = u"https://example.com/?a=1&b=2;c="_ustr + OUStringChar(c) + u"d"_ustr;
            CPPUNIT_ASSERT_MESSAGE(OString::number(c).getStr(), !isOpenableExternalUrl(sUrl));
        }
    }

    // GIVEN an https URL with an embedded backtick WHEN checked THEN it is
    // rejected.
    void testOpenableUrlRejectsEmbeddedBacktick()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https://example.com/`whoami`"_ustr));
    }

    // GIVEN an https URL with a control character embedded WHEN checked
    // THEN it is rejected.
    void testOpenableUrlRejectsControlCharacter()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https://example.com/\npath"_ustr));
    }

    // GIVEN an empty string WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsEmpty()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u""_ustr));
    }

    // GIVEN an https URL exactly at the 2048-character length cap WHEN
    // checked THEN it is accepted -- the cap is inclusive.
    void testOpenableUrlAcceptsAtLengthCap()
    {
        OUStringBuffer aBuf(u"https://example.com/"_ustr);
        while (aBuf.getLength() < 2048)
            aBuf.append('a');
        const OUString sUrl = aBuf.makeStringAndClear();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2048), sUrl.getLength());
        CPPUNIT_ASSERT(isOpenableExternalUrl(sUrl));
    }

    // GIVEN an https URL one character past the 2048-character length cap
    // WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsOverLengthCap()
    {
        OUStringBuffer aBuf(u"https://example.com/"_ustr);
        while (aBuf.getLength() < 2049)
            aBuf.append('a');
        const OUString sUrl = aBuf.makeStringAndClear();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2049), sUrl.getLength());
        CPPUNIT_ASSERT(!isOpenableExternalUrl(sUrl));
    }

    // GIVEN an uppercase scheme WHEN checked THEN it is rejected -- the
    // validator's startsWith("https://") is case-sensitive, and the TS
    // mirror is too. (Real URL schemes are case-insensitive; refusing is the
    // safe direction and the sidebar only sends lowercase.)
    void testOpenableUrlRejectsUppercaseScheme()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"HTTPS://example.com/"_ustr));
    }

    // GIVEN a URL with a leading space WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsLeadingSpace()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u" https://example.com/"_ustr));
    }

    // GIVEN a URL with a trailing space WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsTrailingSpace()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https://example.com/ "_ustr));
    }

    // GIVEN a URL with an embedded tab WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsEmbeddedTab()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https://example.com/\tpath"_ustr));
    }

    // GIVEN "https:" without the "//" WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsSchemeWithoutSlashes()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https:example.com"_ustr));
    }

    // GIVEN "https:" followed by backslashes WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsBackslashAuthority()
    {
        CPPUNIT_ASSERT(!isOpenableExternalUrl(u"https:\\\\example.com"_ustr));
    }

    // GIVEN a URL with an embedded NUL WHEN checked THEN it is rejected.
    void testOpenableUrlRejectsEmbeddedNul()
    {
        OUStringBuffer aBuf(u"https://example.com/a"_ustr);
        aBuf.append(sal_Unicode(0));
        aBuf.append(u"b"_ustr);
        const OUString sUrl = aBuf.makeStringAndClear();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(23), sUrl.getLength());
        CPPUNIT_ASSERT(!isOpenableExternalUrl(sUrl));
    }

    // GIVEN a limiter of 3 per 10 s WHEN 3 opens arrive inside the window
    // THEN all 3 are allowed.
    void testRateLimiterAllowsUpToMax()
    {
        ExternalUrlRateLimiter aLimiter(3, 10000);
        CPPUNIT_ASSERT(aLimiter.tryAcquire(0));
        CPPUNIT_ASSERT(aLimiter.tryAcquire(1000));
        CPPUNIT_ASSERT(aLimiter.tryAcquire(2000));
    }

    // GIVEN 3 opens already inside the window WHEN a 4th arrives THEN it is
    // rejected.
    void testRateLimiterRejectsOverMax()
    {
        ExternalUrlRateLimiter aLimiter(3, 10000);
        aLimiter.tryAcquire(0);
        aLimiter.tryAcquire(1000);
        aLimiter.tryAcquire(2000);
        CPPUNIT_ASSERT(!aLimiter.tryAcquire(3000));
    }

    // GIVEN the limit was hit WHEN the oldest open leaves the window THEN
    // one open is allowed again, and the next is rejected.
    void testRateLimiterAllowsAgainAfterWindow()
    {
        ExternalUrlRateLimiter aLimiter(3, 10000);
        aLimiter.tryAcquire(0);
        aLimiter.tryAcquire(1000);
        aLimiter.tryAcquire(2000);
        CPPUNIT_ASSERT(!aLimiter.tryAcquire(9999));
        CPPUNIT_ASSERT(aLimiter.tryAcquire(10000));
        CPPUNIT_ASSERT(!aLimiter.tryAcquire(10001));
    }

    // GIVEN rejected attempts WHEN the original window elapses THEN they did
    // not extend the lockout -- rejections are not recorded.
    void testRateLimiterRejectionsDoNotExtendLockout()
    {
        ExternalUrlRateLimiter aLimiter(3, 10000);
        aLimiter.tryAcquire(0);
        aLimiter.tryAcquire(0);
        aLimiter.tryAcquire(0);
        for (sal_uInt64 t = 1000; t < 10000; t += 1000)
            aLimiter.tryAcquire(t);
        CPPUNIT_ASSERT(aLimiter.tryAcquire(10000));
    }

    CPPUNIT_TEST_SUITE(WebViewMessageHandlerTest);
    CPPUNIT_TEST(testPlainThemeName);
    CPPUNIT_TEST(testEscapesDoubleQuote);
    CPPUNIT_TEST(testEscapesBackslash);
    CPPUNIT_TEST(testEmptyThemeName);
    CPPUNIT_TEST(testOpenableUrlAcceptsHttps);
    CPPUNIT_TEST(testOpenableUrlAcceptsSupportMail);
    CPPUNIT_TEST(testOpenableUrlRejectsMailWithParameters);
    CPPUNIT_TEST(testOpenableUrlRejectsOtherMail);
    CPPUNIT_TEST(testOpenableUrlAcceptsQueryString);
    CPPUNIT_TEST(testOpenableUrlAcceptsDevAndProdConfirmLinks);
    CPPUNIT_TEST(testOpenableUrlRejectsHttp);
    CPPUNIT_TEST(testOpenableUrlRejectsFileScheme);
    CPPUNIT_TEST(testOpenableUrlRejectsJavascriptScheme);
    CPPUNIT_TEST(testOpenableUrlRejectsDataScheme);
    CPPUNIT_TEST(testOpenableUrlRejectsEmbeddedQuote);
    CPPUNIT_TEST(testOpenableUrlAcceptsAmpersandAndSemicolon);
    CPPUNIT_TEST(testOpenableUrlRejectsOtherMetacharacters);
    CPPUNIT_TEST(testOpenableUrlRejectsWhitespaceAndControlCharacters);
    CPPUNIT_TEST(testOpenableUrlRejectsEmbeddedBacktick);
    CPPUNIT_TEST(testOpenableUrlRejectsControlCharacter);
    CPPUNIT_TEST(testOpenableUrlRejectsEmpty);
    CPPUNIT_TEST(testOpenableUrlAcceptsAtLengthCap);
    CPPUNIT_TEST(testOpenableUrlRejectsOverLengthCap);
    CPPUNIT_TEST(testOpenableUrlRejectsUppercaseScheme);
    CPPUNIT_TEST(testOpenableUrlRejectsLeadingSpace);
    CPPUNIT_TEST(testOpenableUrlRejectsTrailingSpace);
    CPPUNIT_TEST(testOpenableUrlRejectsEmbeddedTab);
    CPPUNIT_TEST(testOpenableUrlRejectsSchemeWithoutSlashes);
    CPPUNIT_TEST(testOpenableUrlRejectsBackslashAuthority);
    CPPUNIT_TEST(testOpenableUrlRejectsEmbeddedNul);
    CPPUNIT_TEST(testRateLimiterAllowsUpToMax);
    CPPUNIT_TEST(testRateLimiterRejectsOverMax);
    CPPUNIT_TEST(testRateLimiterAllowsAgainAfterWindow);
    CPPUNIT_TEST(testRateLimiterRejectionsDoNotExtendLockout);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(WebViewMessageHandlerTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
