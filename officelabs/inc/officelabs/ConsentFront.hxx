/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * What the operating system says about who is in front, for the macro approval
 * window. VCL's own focus flags are not used: they follow the real focus with a
 * delay and do not know whether a window can be seen.
 *
 * ConsentFrontMac.mm and ConsentFrontWin.cxx implement it. Call it on the VCL
 * main thread.
 */

#ifndef INCLUDED_OFFICELABS_CONSENTFRONT_HXX
#define INCLUDED_OFFICELABS_CONSENTFRONT_HXX

#include <sal/types.h>
#include <vcl/sysdata.hxx>

namespace officelabs {

/// Is OfficeLabs, with any of its windows, the app the user is working in?
bool consentAppInFront();

/// Does this window get the keys, and can it be seen?
bool consentWindowInFront(const SystemEnvData& rWindow);

/// Bounce the Dock icon or flash the taskbar button until the user comes back.
/// Raises no window. Returns what consentStopAskingForAttention() needs.
sal_IntPtr consentAskForAttention();
void consentStopAskingForAttention(sal_IntPtr nRequest);

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_CONSENTFRONT_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
