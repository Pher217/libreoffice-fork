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
#include <functional>
#include <memory>
#include <thread>

namespace
{
class MainThreadTest : public test::BootstrapFixture
{
    /// Two programs on threads of their own: one asks for something, the other one yields until
    /// that is done. On macOS the yielding thread gets hold of the call first.
    static void askWhileAnotherThreadYields(const std::function<void()>& rAsk,
                                            const std::atomic<bool>& rDone)
    {
        std::atomic<int> nRunning(2);

        std::thread aCaller([&] {
            rAsk();
            --nRunning;
        });
        std::thread aYielding([&] {
            // Not before the call is posted: with nothing to dispatch, yielding waits for the main
            // thread.
            std::this_thread::sleep_for(std::chrono::milliseconds(200));
            while (!rDone)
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
    }

public:
    // GIVEN another thread that yields all the time WHEN a thread asks for a call on the main
    // thread and waits THEN the call runs there.
    void testCallRunsOnTheMainThreadWhoeverDispatchesIt()
    {
        std::atomic<bool> bCalled(false);
        std::atomic<bool> bOnMainThread(false);

        askWhileAnotherThreadYields(
            [&] {
                officelabs::runOnMainThread([&] {
                    bOnMainThread = Application::IsMainThread();
                    bCalled = true;
                });
            },
            bCalled);

        CPPUNIT_ASSERT(bOnMainThread);
    }

    // GIVEN another thread that yields all the time WHEN a thread posts a call THEN the call runs
    // on the main thread.
    void testPostedCallRunsOnTheMainThread()
    {
        std::atomic<bool> bCalled(false);
        std::atomic<bool> bOnMainThread(false);

        askWhileAnotherThreadYields(
            [&] {
                officelabs::postToVclThread([&] {
                    bOnMainThread = Application::IsMainThread();
                    bCalled = true;
                });
            },
            bCalled);

        CPPUNIT_ASSERT(bOnMainThread);
    }

    // GIVEN another thread that yields all the time WHEN a thread posts a call that owns something
    // THEN that is let go on the main thread. It can be a window.
    void testPostedCallLetsGoOnTheMainThread()
    {
        std::atomic<bool> bGone(false);
        std::atomic<bool> bOnMainThread(false);

        askWhileAnotherThreadYields(
            [&] {
                std::shared_ptr<void> pOwned(nullptr, [&](void*) {
                    bOnMainThread = Application::IsMainThread();
                    bGone = true;
                });
                officelabs::postToVclThread([pOwned = std::move(pOwned)] {});
            },
            bGone);

        CPPUNIT_ASSERT(bOnMainThread);
    }

    CPPUNIT_TEST_SUITE(MainThreadTest);
    CPPUNIT_TEST(testCallRunsOnTheMainThreadWhoeverDispatchesIt);
    CPPUNIT_TEST(testPostedCallRunsOnTheMainThread);
    CPPUNIT_TEST(testPostedCallLetsGoOnTheMainThread);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(MainThreadTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
