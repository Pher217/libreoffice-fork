/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

/*
 * On macOS and Linux SystemShellExecute hands the address to sh in a command
 * line (shell/source/unix/exec/shellexec.cxx). isOpenableExternalUrl() lets
 * & and ; through, so they must reach the browser as they are (core#246).
 * DESKTOP_LAUNCH puts a command that writes its argument to a file in the
 * place of the browser, the rest is the real thing. Windows has no sh in the
 * way: SysShExec.cxx calls ShellExecuteExW.
 */

#include <test/bootstrapfixture.hxx>
#include <cppunit/TestAssert.h>
#include <cppunit/extensions/HelperMacros.h>

#include <com/sun/star/system/SystemShellExecute.hpp>
#include <com/sun/star/system/SystemShellExecuteFlags.hpp>
#include <osl/file.hxx>
#include <osl/process.h>

namespace
{
class OpenExternalUrlTest : public test::BootstrapFixture
{
    /// What the browser would have been given.
    OString open(const OUString& rUrl)
    {
        OUString sFile;
        CPPUNIT_ASSERT_EQUAL(osl::FileBase::E_None,
                             osl::FileBase::createTempFile(nullptr, nullptr, &sFile));
        OUString sPath;
        osl::FileBase::getSystemPathFromFileURL(sFile, sPath);
        // Read once per process, so this program can have only one test of this kind.
        osl_setEnvironment(u"DESKTOP_LAUNCH"_ustr.pData,
                           OUString("printf %s > '" + sPath + "'").pData);

        css::system::SystemShellExecute::create(m_xContext)
            ->execute(rUrl, OUString(), css::system::SystemShellExecuteFlags::URIS_ONLY);

        osl::File aFile(sFile);
        CPPUNIT_ASSERT_EQUAL(osl::FileBase::E_None, aFile.open(osl_File_OpenFlag_Read));
        char aBuffer[4096];
        sal_uInt64 nRead = 0;
        aFile.read(aBuffer, sizeof(aBuffer), nRead);
        aFile.close();
        osl::File::remove(sFile);
        return OString(aBuffer, nRead);
    }

public:
    // GIVEN an address with every character an address can have WHEN it is opened THEN the shell
    // passes it on unchanged.
    void testAddressIsPassedOnUnchanged()
    {
        const OUString sUrl = u"https://example.com/a;b=1/c?q=x&hl=de;z=2&&y=%26%3B;;id&u=~me,(1)*!+:@[2]-_.#part&more;end;"_ustr;
        CPPUNIT_ASSERT_EQUAL(sUrl.toUtf8(), open(sUrl));
    }

    CPPUNIT_TEST_SUITE(OpenExternalUrlTest);
#if defined MACOSX || defined LINUX
    CPPUNIT_TEST(testAddressIsPassedOnUnchanged);
#endif
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(OpenExternalUrlTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
