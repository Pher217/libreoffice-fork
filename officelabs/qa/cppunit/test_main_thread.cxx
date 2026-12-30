/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <test/bootstrapfixture.hxx>
#include <cppunit/TestAssert.h>
#include <cppunit/extensions/HelperMacros.h>

#include <officelabs/MainThread.hxx>

#include <atomic>
#include <chrono>
#include <thread>

namespace
{
class MainThreadTest : public test::BootstrapFixture
{
public:
    // GIVEN two programs on threads of their own, one of them yielding all the time WHEN the other
    // one asks for a call on the main thread THEN the call runs there. On macOS the yielding
    // thread gets hold of the call first.
    void testCallRunsOnTheMainThreadWhoeverDispatchesIt()
    {
        std::atomic<bool> bCalled(false);
        std::atomic<bool> bOnMainThread(false);
        std::atomic<int> nRunning(2);

        std::thread aCaller([&] {
            officelabs::runOnMainThread([&] {
                bOnMainThread = Application::IsMainThread();
                bCalled = true;
            });
            --nRunning;
        });
        std::thread aYielding([&] {
            // Not before the call is posted: with nothing to dispatch, yielding waits for the main
            // thread.
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            while (!bCalled)
            {
                SolarMutexGuard aGuard;
                Application::Reschedule(true);
            }
            --nRunning;
        });

        {
            SolarMutexReleaser aReleaser;
            std::this_thread::sleep_for(std::chrono::milliseconds(500));
        }
        const auto aDeadline = std::chrono::steady_clock::now() + std::chrono::seconds(30);
        while (nRunning > 0)
        {
            CPPUNIT_ASSERT_MESSAGE("the call did not return",
                                   std::chrono::steady_clock::now() < aDeadline);
            SolarMutexGuard aGuard;
            Application::Reschedule(true);
        }
        aCaller.join();
        aYielding.join();

        CPPUNIT_ASSERT(bOnMainThread);
    }

    CPPUNIT_TEST_SUITE(MainThreadTest);
    CPPUNIT_TEST(testCallRunsOnTheMainThreadWhoeverDispatchesIt);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(MainThreadTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
