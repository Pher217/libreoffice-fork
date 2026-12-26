/* -*- Mode: ObjC++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/ConsentFront.hxx>

#import <AppKit/AppKit.h>

namespace officelabs {

bool consentAppInFront() { return [NSApp isActive]; }

bool consentWindowInFront(const SystemEnvData& rWindow)
{
    NSWindow* pWindow = [rWindow.mpNSView window];
    return pWindow && [NSApp isActive] && [pWindow isKeyWindow]
           && ([pWindow occlusionState] & NSWindowOcclusionStateVisible);
}

sal_IntPtr consentAskForAttention()
{
    return [NSApp requestUserAttention:NSCriticalRequest];
}

void consentStopAskingForAttention(sal_IntPtr nRequest)
{
    if (nRequest)
        [NSApp cancelUserAttentionRequest:nRequest];
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
