/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * The browser and macOS views belong to the main thread, but a program can load
 * or close a document and quit the office from any thread (project#485).
 */

#ifndef INCLUDED_OFFICELABS_MAINTHREAD_HXX
#define INCLUDED_OFFICELABS_MAINTHREAD_HXX

#include <tools/link.hxx>
#include <vcl/svapp.hxx>
#include <vcl/threadex.hxx>

#include <functional>
#include <memory>

namespace officelabs {

/// Runs the call on the main thread and waits for it, without the solar mutex
/// while it waits. Posting an event is not enough: on macOS any thread that
/// yields dispatches the posted events of all.
inline void runOnMainThread(const std::function<void()>& rCall)
{
    vcl::solarthread::syncExecute([&rCall]() {
        if (Application::IsMainThread())
            rCall();
        else
            runOnMainThread(rCall);
    });
}

inline void dispatchPostedCall(void* pData, void*)
{
    runOnMainThread([pData]() {
        const std::unique_ptr<std::function<void()>> pCall(
            static_cast<std::function<void()>*>(pData));
        (*pCall)();
    });
}

/// Runs the call later on the main thread, and lets go there of what it holds.
/// Of two calls the second one can be first, if another thread dispatches them.
inline void postToVclThread(std::function<void()> aCall)
{
    auto* pCall = new std::function<void()>(std::move(aCall));
    Application::PostUserEvent(LINK_NONMEMBER(pCall, dispatchPostedCall));
}

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_MAINTHREAD_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
