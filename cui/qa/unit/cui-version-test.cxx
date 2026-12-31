/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <sal/config.h>

#include <cppunit/TestAssert.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>
#include <cppunit/plugin/TestPlugIn.h>

#include <productversion.hxx>
#include <unotools/brandtext.hxx>

namespace
{
class VersionTest : public CppUnit::TestFixture
{
};

/// GIVEN the file of a release build, WHEN it is read, THEN its version comes back.
CPPUNIT_TEST_FIXTURE(VersionTest, testVersionOfARelease)
{
    CPPUNIT_ASSERT_EQUAL(
        u"1.0.0"_ustr,
        productVersionFromStamp(
            R"({"repo":"officelabs-core","sha":"3d68","dirty":false,"product_version":"1.0.0"})"_ostr));
}

/// GIVEN a version with a pre-release part, WHEN it is read, THEN all of it comes back.
CPPUNIT_TEST_FIXTURE(VersionTest, testVersionOfAPreRelease)
{
    CPPUNIT_ASSERT_EQUAL(u"1.1.0-rc.1"_ustr,
                         productVersionFromStamp(R"({"product_version":"1.1.0-rc.1"})"_ostr));
}

/// GIVEN a build without a version, WHEN its file is read, THEN there is none.
CPPUNIT_TEST_FIXTURE(VersionTest, testBuildWithoutVersion)
{
    CPPUNIT_ASSERT_EQUAL(u""_ustr, productVersionFromStamp(R"({"sha":"3d68","dirty":true})"_ostr));
}

/// GIVEN a version of null, WHEN it is read, THEN there is none.
CPPUNIT_TEST_FIXTURE(VersionTest, testVersionNull)
{
    CPPUNIT_ASSERT_EQUAL(u""_ustr, productVersionFromStamp(R"({"product_version":null})"_ostr));
}

/// GIVEN no file, WHEN its text is read, THEN there is no version.
CPPUNIT_TEST_FIXTURE(VersionTest, testNoFile)
{
    CPPUNIT_ASSERT_EQUAL(u""_ustr, productVersionFromStamp(""_ostr));
}

/// GIVEN a file that is cut off, WHEN it is read, THEN there is no version.
CPPUNIT_TEST_FIXTURE(VersionTest, testCutOffFile)
{
    CPPUNIT_ASSERT_EQUAL(u""_ustr, productVersionFromStamp(R"({"product_version":"1.0)"_ostr));
}

/// GIVEN words instead of a version, WHEN they are read, THEN there is no version.
CPPUNIT_TEST_FIXTURE(VersionTest, testNotAVersion)
{
    CPPUNIT_ASSERT_EQUAL(u""_ustr,
                         productVersionFromStamp(R"({"product_version":"1.0.0 <b>new</b>"})"_ostr));
}

/// GIVEN a title with name and version, WHEN it is prepared, THEN the version is gone.
CPPUNIT_TEST_FIXTURE(VersionTest, testTitleWithoutVersion)
{
    CPPUNIT_ASSERT_EQUAL(u"%PRODUCTNAME Document Recovery"_ustr,
                         utl::withoutVersion(u"%PRODUCTNAME %PRODUCTVERSION Document Recovery"_ustr));
}

/// GIVEN a web address with the version, WHEN it is prepared, THEN it keeps the version.
CPPUNIT_TEST_FIXTURE(VersionTest, testAddressKeepsVersion)
{
    CPPUNIT_ASSERT_EQUAL(u"https://example.org/%PRODUCTVERSION/x"_ustr,
                         utl::withoutVersion(u"https://example.org/%PRODUCTVERSION/x"_ustr));
}

/// GIVEN the text of "soffice --version", WHEN it is prepared, THEN it keeps the whole number.
CPPUNIT_TEST_FIXTURE(VersionTest, testCommandLineKeepsVersion)
{
    CPPUNIT_ASSERT_EQUAL(
        u"%PRODUCTNAME %PRODUCTVERSION%PRODUCTEXTENSION %BUILDID"_ustr,
        utl::withoutVersion(u"%PRODUCTNAME %PRODUCTVERSION%PRODUCTEXTENSION %BUILDID"_ustr));
}
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
