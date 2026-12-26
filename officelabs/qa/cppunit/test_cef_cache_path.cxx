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

#include <officelabs/CefCachePath.hxx>

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

using officelabs::cefLogFilePath;
using officelabs::cefRootCachePath;
using officelabs::hasUserInstallationOverride;

namespace
{
const std::string DEFAULT_ROOT = "/Users/u/Library/Application Support/OfficeLabs/cef_data";

class CefCachePathTest : public CppUnit::TestFixture
{
public:
    // GIVEN no arguments and no environment variable WHEN checked
    // THEN the profile is the default one.
    void testNoOverride()
    {
        CPPUNIT_ASSERT(!hasUserInstallationOverride({ "--writer", "--nologo" }, nullptr));
    }

    // GIVEN an -env:UserInstallation= argument WHEN checked THEN it is an override.
    void testArgOverride()
    {
        CPPUNIT_ASSERT(hasUserInstallationOverride(
            { "--writer", "-env:UserInstallation=file:///Users/u/.officelabs/lo_fork_profile" },
            nullptr));
    }

    // GIVEN an -env:UserInstallation= argument with no value WHEN checked
    // THEN it is not an override.
    void testEmptyArgIsNotOverride()
    {
        CPPUNIT_ASSERT(!hasUserInstallationOverride({ "-env:UserInstallation=" }, nullptr));
    }

    // GIVEN a different -env: variable WHEN checked THEN it is not an override.
    void testOtherEnvArgIsNotOverride()
    {
        CPPUNIT_ASSERT(!hasUserInstallationOverride({ "-env:URE_BOOTSTRAP=file:///x" }, nullptr));
    }

    // GIVEN a UserInstallation environment variable WHEN checked THEN it is an override.
    void testEnvOverride()
    {
        CPPUNIT_ASSERT(hasUserInstallationOverride({}, "file:///tmp/profile"));
    }

    // GIVEN an empty UserInstallation environment variable WHEN checked
    // THEN it is not an override.
    void testEmptyEnvIsNotOverride() { CPPUNIT_ASSERT(!hasUserInstallationOverride({}, "")); }

    // GIVEN the default profile WHEN the cache path is computed
    // THEN the per-user default is kept, so existing localStorage survives.
    void testDefaultProfileKeepsDefaultRoot()
    {
        CPPUNIT_ASSERT_EQUAL(DEFAULT_ROOT, cefRootCachePath(DEFAULT_ROOT, "", '/'));
    }

    // GIVEN an explicit profile WHEN the cache path is computed
    // THEN the cache lives inside that profile.
    void testExplicitProfileGetsOwnRoot()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("/Users/u/.officelabs/lo_fork_profile/officelabs/cef_data"),
                             cefRootCachePath(DEFAULT_ROOT, "/Users/u/.officelabs/lo_fork_profile",
                                              '/'));
    }

    // GIVEN a profile path with a trailing separator WHEN the cache path is
    // computed THEN no doubled separator appears.
    void testTrailingSeparator()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("/p/officelabs/cef_data"),
                             cefRootCachePath(DEFAULT_ROOT, "/p/", '/'));
    }

    // GIVEN a Windows profile path WHEN the cache path is computed
    // THEN it is joined with backslashes.
    void testWindowsSeparator()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("C:\\p\\officelabs\\cef_data"),
                             cefRootCachePath("C:\\d", "C:\\p", '\\'));
    }

    // GIVEN no default root and the default profile WHEN the cache path is
    // computed THEN it is empty (the caller leaves CEF at its default).
    void testNoDefaultRootStaysEmpty()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(), cefRootCachePath("", "", '/'));
    }

    // GIVEN a macOS home WHEN the log path is computed
    // THEN it is in the user's log folder, not in /tmp.
    void testMacLogIsPerUser()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("/Users/u/Library/Logs/OfficeLabs/cef.log"),
                             cefLogFilePath("/Users/u", '/'));
    }

    // GIVEN %LOCALAPPDATA% WHEN the log path is computed
    // THEN it is in OfficeLabs\\logs, which the agent empties.
    void testWindowsLogIsPerUser()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("C:\\Users\\u\\AppData\\Local\\OfficeLabs\\logs\\cef.log"),
                             cefLogFilePath("C:\\Users\\u\\AppData\\Local", '\\'));
    }

    // GIVEN no base folder WHEN the log path is computed THEN it is empty
    // (the caller turns logging off).
    void testNoBaseHasNoLog() { CPPUNIT_ASSERT_EQUAL(std::string(), cefLogFilePath("", '/')); }

    CPPUNIT_TEST_SUITE(CefCachePathTest);
    CPPUNIT_TEST(testNoOverride);
    CPPUNIT_TEST(testArgOverride);
    CPPUNIT_TEST(testEmptyArgIsNotOverride);
    CPPUNIT_TEST(testOtherEnvArgIsNotOverride);
    CPPUNIT_TEST(testEnvOverride);
    CPPUNIT_TEST(testEmptyEnvIsNotOverride);
    CPPUNIT_TEST(testDefaultProfileKeepsDefaultRoot);
    CPPUNIT_TEST(testExplicitProfileGetsOwnRoot);
    CPPUNIT_TEST(testTrailingSeparator);
    CPPUNIT_TEST(testWindowsSeparator);
    CPPUNIT_TEST(testNoDefaultRootStaysEmpty);
    CPPUNIT_TEST(testMacLogIsPerUser);
    CPPUNIT_TEST(testWindowsLogIsPerUser);
    CPPUNIT_TEST(testNoBaseHasNoLog);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(CefCachePathTest);

namespace fs = std::filesystem;
typedef std::vector<std::string> Names;

/// Each test gets a new folder with a browser profile in it, and one beside it that
/// stands for something of the user's.
class ClearBrowserCacheTest : public CppUnit::TestFixture
{
public:
    void setUp() override
    {
        const auto nNow = std::chrono::steady_clock::now().time_since_epoch().count();
        m_aBase = fs::temp_directory_path() / ("officelabs-cache-test-" + std::to_string(nNow));
        write(m_aBase / "documents" / "Cache" / "letter.odt");
        write(profile() / "Cache" / "Cache_Data" / "0123_0");
        write(profile() / "Code Cache" / "js" / "index");
        write(profile() / "GPUCache" / "data_0");
        write(profile() / "Local Storage" / "leveldb" / "000003.log");
        write(root() / "Local State");
    }

    void tearDown() override
    {
        std::error_code aError;
        fs::permissions(profile(), fs::perms::owner_all, aError);
        fs::remove_all(m_aBase, aError);
    }

    // GIVEN a browser cache WHEN it is set aside
    // THEN its folder is out of the way at once and complete under the other name.
    void testCacheIsSetAside()
    {
        CPPUNIT_ASSERT(officelabs::setAsideBrowserCache(rootUtf8()));
        CPPUNIT_ASSERT(!fs::exists(profile() / "Cache"));
        CPPUNIT_ASSERT(fs::exists(profile() / "old_Cache_0" / "Cache_Data" / "0123_0"));
    }

    // GIVEN a cache that was set aside WHEN the removal runs
    // THEN everything else in the profile is still there, and only that.
    void testOnlyTheCacheIsRemoved()
    {
        officelabs::setAsideBrowserCache(rootUtf8());
        officelabs::removeSetAsideBrowserCaches(rootUtf8());
        CPPUNIT_ASSERT(files(root())
                       == (Names{ "Default/Code Cache/js/index", "Default/GPUCache/data_0",
                                  "Default/Local Storage/leveldb/000003.log", "Local State" }));
        CPPUNIT_ASSERT(names(profile()) == (Names{ "Code Cache", "GPUCache", "Local Storage" }));
    }

    // GIVEN a removal that was interrupted last time, and a new cache
    // WHEN both steps run THEN neither is left.
    void testAnInterruptedRemovalIsFinished()
    {
        write(profile() / "old_Cache_0" / "Cache_Data" / "0456_0");
        CPPUNIT_ASSERT(officelabs::setAsideBrowserCache(rootUtf8()));
        CPPUNIT_ASSERT(fs::exists(profile() / "old_Cache_1" / "Cache_Data" / "0123_0"));
        officelabs::removeSetAsideBrowserCaches(rootUtf8());
        CPPUNIT_ASSERT(names(profile()) == (Names{ "Code Cache", "GPUCache", "Local Storage" }));
    }

    // GIVEN a browser cache WHEN it is cleared
    // THEN the folder is gone when the call returns and the files soon after.
    void testClear()
    {
        officelabs::clearBrowserCache(rootUtf8());
        CPPUNIT_ASSERT(!fs::exists(profile() / "Cache"));
        for (int i = 0; i < 500 && fs::exists(profile() / "old_Cache_0"); ++i)
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        CPPUNIT_ASSERT(names(profile()) == (Names{ "Code Cache", "GPUCache", "Local Storage" }));
    }

    // GIVEN the first start, without a profile, and no known place for one
    // WHEN the cache is cleared THEN nothing happens and nothing is created.
    void testWithoutAProfile()
    {
        CPPUNIT_ASSERT(!officelabs::setAsideBrowserCache(""));
        officelabs::removeSetAsideBrowserCaches("");
        const std::string aNew = (m_aBase / "new").generic_string();
        CPPUNIT_ASSERT(!officelabs::setAsideBrowserCache(aNew));
        officelabs::removeSetAsideBrowserCaches(aNew);
        CPPUNIT_ASSERT(names(m_aBase) == (Names{ "cef_data", "documents" }));
    }

    // GIVEN a link in place of the cache, the profile or the root folder
    // WHEN both steps run THEN the link and what it points to are untouched.
    void testALinkIsNotFollowed()
    {
        const fs::path aDocuments = m_aBase / "documents";
        for (const fs::path& rPlace : { profile() / "Cache", profile(), root() })
        {
            fs::remove_all(rPlace);
            // As a root the target needs a profile, as a profile it needs a cache.
            const fs::path aTarget = rPlace == profile() / "Cache" ? aDocuments / "Cache" : aDocuments;
            if (rPlace == root())
                write(aDocuments / "Default" / "Cache" / "sheet.ods");
            if (!link(aTarget, rPlace))
                return;
            const Names aBefore = files(aDocuments);
            CPPUNIT_ASSERT(!officelabs::setAsideBrowserCache(rootUtf8()));
            officelabs::removeSetAsideBrowserCaches(rootUtf8());
            CPPUNIT_ASSERT(fs::is_symlink(rPlace));
            CPPUNIT_ASSERT(files(aDocuments) == aBefore);
            fs::remove(rPlace);
        }
    }

    // GIVEN a link inside the cache, and one named like a cache that was set aside
    // WHEN both steps run THEN the cache is gone and what they point to is untouched.
    void testALinkInTheCacheIsNotFollowed()
    {
        if (!link(m_aBase / "documents", profile() / "Cache" / "link")
            || !link(m_aBase / "documents", profile() / "old_Cache_7"))
            return;
        CPPUNIT_ASSERT(officelabs::setAsideBrowserCache(rootUtf8()));
        officelabs::removeSetAsideBrowserCaches(rootUtf8());
        CPPUNIT_ASSERT(names(profile())
                       == (Names{ "Code Cache", "GPUCache", "Local Storage", "old_Cache_7" }));
        CPPUNIT_ASSERT(files(m_aBase / "documents") == (Names{ "Cache/letter.odt" }));
    }

#ifndef _WIN32
    // GIVEN a profile that cannot be changed WHEN the cache is cleared
    // THEN it stays, and the caller goes on.
    void testAFailureIsIgnored()
    {
        fs::permissions(profile(), fs::perms::owner_read | fs::perms::owner_exec);
        CPPUNIT_ASSERT(!officelabs::setAsideBrowserCache(rootUtf8()));
        officelabs::removeSetAsideBrowserCaches(rootUtf8());
        CPPUNIT_ASSERT(fs::exists(profile() / "Cache" / "Cache_Data" / "0123_0"));
    }
#endif

    CPPUNIT_TEST_SUITE(ClearBrowserCacheTest);
    CPPUNIT_TEST(testCacheIsSetAside);
    CPPUNIT_TEST(testOnlyTheCacheIsRemoved);
    CPPUNIT_TEST(testAnInterruptedRemovalIsFinished);
    CPPUNIT_TEST(testClear);
    CPPUNIT_TEST(testWithoutAProfile);
    CPPUNIT_TEST(testALinkIsNotFollowed);
    CPPUNIT_TEST(testALinkInTheCacheIsNotFollowed);
#ifndef _WIN32
    CPPUNIT_TEST(testAFailureIsIgnored);
#endif
    CPPUNIT_TEST_SUITE_END();

private:
    fs::path root() const { return m_aBase / "cef_data"; }
    fs::path profile() const { return root() / "Default"; }
    std::string rootUtf8() const { return root().generic_string(); }

    static void write(const fs::path& rPath)
    {
        fs::create_directories(rPath.parent_path());
        std::ofstream(rPath) << "x";
    }

    /// False where this account may not create links, as on most Windows machines.
    static bool link(const fs::path& rTarget, const fs::path& rLink)
    {
        std::error_code aError;
        fs::create_directory_symlink(rTarget, rLink, aError);
        return !aError;
    }

    static Names names(const fs::path& rFolder)
    {
        Names aNames;
        for (const fs::directory_entry& rEntry : fs::directory_iterator(rFolder))
            aNames.push_back(rEntry.path().filename().string());
        std::sort(aNames.begin(), aNames.end());
        return aNames;
    }

    static Names files(const fs::path& rFolder)
    {
        Names aNames;
        for (const fs::directory_entry& rEntry : fs::recursive_directory_iterator(rFolder))
            if (rEntry.is_regular_file())
                aNames.push_back(rEntry.path().lexically_relative(rFolder).generic_string());
        std::sort(aNames.begin(), aNames.end());
        return aNames;
    }

    fs::path m_aBase;
};

CPPUNIT_TEST_SUITE_REGISTRATION(ClearBrowserCacheTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
