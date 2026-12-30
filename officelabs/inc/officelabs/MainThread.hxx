/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * The browser and macOS views belong to the main thread, but a program can load
 * or close a document and quit the office from any thread (project#485).
 */

#ifndef INCLUDED_OFFICELABS_MAINTHREAD_HXX
#define INCLUDED_OFFICELABS_MAINTHREAD_HXX

#include <vcl/svapp.hxx>
#include <vcl/threadex.hxx>

#include <functional>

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

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_MAINTHREAD_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
