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

#include <officelabs/BrowserConnections.hxx>

#include <algorithm>
#include <string>

using namespace officelabs;

namespace
{
const sal_uInt16 PORT = 8766;

bool hasSwitch(const std::string& rName)
{
    const auto aSwitches = browserSwitches();
    return std::any_of(aSwitches.begin(), aSwitches.end(),
                       [&rName](const BrowserSwitch& r) { return r.sName == rName; });
}

class BrowserConnectionsTest : public CppUnit::TestFixture
{
public:
    // GIVEN the local service WHEN the page asks it THEN the request is allowed.
    void testLocalServiceIsAllowed()
    {
        CPPUNIT_ASSERT_EQUAL(true, isLocalBrowserRequest("http://127.0.0.1:8766/chat/stream", PORT));
    }

    // GIVEN the local service WHEN it is asked without a path THEN it is allowed.
    void testLocalServiceWithoutPathIsAllowed()
    {
        CPPUNIT_ASSERT_EQUAL(true, isLocalBrowserRequest("http://127.0.0.1:8766", PORT));
    }

    // GIVEN another port on this computer WHEN the page asks it THEN it is refused.
    void testOtherLocalPortIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false, isLocalBrowserRequest("http://127.0.0.1:11434/api/tags", PORT));
    }

    // GIVEN a port that starts with the same digits WHEN the page asks it THEN it is refused.
    void testLongerPortIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false, isLocalBrowserRequest("http://127.0.0.1:87660/", PORT));
    }

    // GIVEN our address as the user name of another host WHEN the page asks it
    // THEN it is refused.
    void testOurAddressAsUserNameIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false,
                             isLocalBrowserRequest("http://127.0.0.1:8766@example.com/", PORT));
    }

    // GIVEN our address as the start of another host WHEN the page asks it THEN it is refused.
    void testOurAddressAsStartOfAHostIsRefused()
    {
        CPPUNIT_ASSERT_EQUAL(false,
                             isLocalBrowserRequest("http://127.0.0.1.example.com:8766/", PORT));
    }

    // GIVEN any other address WHEN the page asks it THEN it is refused.
    void testOtherAddressesAreRefused()
    {
        for (const char* pUrl :
             { "https://example.com/", "http://localhost:8766/", "https://127.0.0.1:8766/",
               "ws://127.0.0.1:8766/", "file:///etc/hosts", "ftp://127.0.0.1:8766/", "about:blank",
               "chrome://settings/", "" })
            CPPUNIT_ASSERT_EQUAL_MESSAGE(pUrl, false, isLocalBrowserRequest(pUrl, PORT));
    }

    // GIVEN an image inside the page WHEN it is loaded THEN it is allowed: it needs no connection.
    void testDataAndBlobAreAllowed()
    {
        CPPUNIT_ASSERT_EQUAL(true, isLocalBrowserRequest("data:image/png;base64,AAAA", PORT));
        CPPUNIT_ASSERT_EQUAL(true, isLocalBrowserRequest("blob:null/1234", PORT));
    }

    // GIVEN the shipped application WHEN the name rules are made THEN only this
    // computer's address leads anywhere.
    void testNoHostNameLeadsAnywhere()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("MAP * ~NOTFOUND , EXCLUDE 127.0.0.1"),
                             hostResolverRules(""));
    }

    // GIVEN a development server WHEN the name rules are made THEN its host works too.
    void testDevelopmentServerIsExcluded()
    {
        CPPUNIT_ASSERT_EQUAL(
            std::string("MAP * ~NOTFOUND , EXCLUDE 127.0.0.1 , EXCLUDE localhost"),
            hostResolverRules("http://localhost:5173/index.html"));
    }

    // GIVEN the browser WHEN it starts THEN its background connections are off.
    void testBackgroundNetworkingIsOff()
    {
        CPPUNIT_ASSERT_EQUAL(true, hasSwitch("disable-background-networking"));
    }

    // GIVEN the browser WHEN it starts THEN it downloads no components.
    void testComponentUpdatesAreOff()
    {
        CPPUNIT_ASSERT_EQUAL(true, hasSwitch("disable-component-update"));
    }

    // GIVEN services that can only be sent elsewhere WHEN the browser starts THEN
    // their addresses are a port on this computer that the browser refuses.
    void testServicesWithoutASwitchLeadNowhere()
    {
        const auto aSwitches = browserSwitches();
        for (const char* pName :
             { "gaia-url", "gcm-checkin-url", "gcm-mcs-endpoint", "gcm-registration-url" })
            CPPUNIT_ASSERT_EQUAL_MESSAGE(
                pName, ptrdiff_t(1),
                std::count_if(aSwitches.begin(), aSwitches.end(), [pName](const BrowserSwitch& r) {
                    return r.sName == pName && r.sValue == "https://127.0.0.1:9/";
                }));
    }

    // GIVEN a computer with a proxy WHEN the browser starts THEN it does not use it.
    void testProxyIsNotUsed() { CPPUNIT_ASSERT_EQUAL(true, hasSwitch("no-proxy-server")); }

    // GIVEN features that CEF turns off WHEN ours are added THEN both are in the list.
    void testExistingFeatureListIsKept()
    {
        CPPUNIT_ASSERT_EQUAL(size_t(0), disabledBrowserFeatures("CefFeature").find("CefFeature,"));
    }

    // GIVEN no features from CEF WHEN ours are listed THEN there is no empty entry.
    void testFeatureListHasNoEmptyEntry()
    {
        const std::string sFeatures = disabledBrowserFeatures("");
        CPPUNIT_ASSERT(!sFeatures.empty() && sFeatures.front() != ',' && sFeatures.back() != ',');
    }

    // GIVEN a Mac WHEN the browser starts THEN it makes no temporary copy of the
    // application: the next start of the office could run from that copy.
    void testNoTemporaryCopyOfTheApplication()
    {
        CPPUNIT_ASSERT(("," + disabledBrowserFeatures("") + ",").find(",MacAppCodeSignClone,")
                       != std::string::npos);
    }

    // GIVEN a refused address WHEN it is logged THEN the path, the query and the
    // user name are not in the log.
    void testLogHasOnlyTheHost()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("https://example.com:444"),
                             hostForLog("https://user:pw@example.com:444/a/b?q=secret#x"));
    }

    // GIVEN a refused address without a host WHEN it is logged THEN only the scheme is.
    void testLogOfAnAddressWithoutHost()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("javascript"), hostForLog("javascript:alert('text')"));
    }

    // GIVEN a host with a line break WHEN it is logged THEN it stays on one line.
    void testLogStaysOnOneLine()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("http://a??b"), hostForLog("http://a\r\nb/"));
    }

    CPPUNIT_TEST_SUITE(BrowserConnectionsTest);
    CPPUNIT_TEST(testLocalServiceIsAllowed);
    CPPUNIT_TEST(testLocalServiceWithoutPathIsAllowed);
    CPPUNIT_TEST(testOtherLocalPortIsRefused);
    CPPUNIT_TEST(testLongerPortIsRefused);
    CPPUNIT_TEST(testOurAddressAsUserNameIsRefused);
    CPPUNIT_TEST(testOurAddressAsStartOfAHostIsRefused);
    CPPUNIT_TEST(testOtherAddressesAreRefused);
    CPPUNIT_TEST(testDataAndBlobAreAllowed);
    CPPUNIT_TEST(testNoHostNameLeadsAnywhere);
    CPPUNIT_TEST(testDevelopmentServerIsExcluded);
    CPPUNIT_TEST(testBackgroundNetworkingIsOff);
    CPPUNIT_TEST(testComponentUpdatesAreOff);
    CPPUNIT_TEST(testServicesWithoutASwitchLeadNowhere);
    CPPUNIT_TEST(testProxyIsNotUsed);
    CPPUNIT_TEST(testExistingFeatureListIsKept);
    CPPUNIT_TEST(testFeatureListHasNoEmptyEntry);
    CPPUNIT_TEST(testNoTemporaryCopyOfTheApplication);
    CPPUNIT_TEST(testLogHasOnlyTheHost);
    CPPUNIT_TEST(testLogOfAnAddressWithoutHost);
    CPPUNIT_TEST(testLogStaysOnOneLine);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(BrowserConnectionsTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
