/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */

#include <officelabs/ConsentFront.hxx>

#include <prewin.h>
#include <windows.h>
#include <postwin.h>

namespace officelabs {

namespace {

bool isOurs(HWND hWnd)
{
    DWORD nProcessId = 0;
    GetWindowThreadProcessId(hWnd, &nProcessId);
    return nProcessId == GetCurrentProcessId();
}

/// Stops at our first window that has a taskbar button. EnumWindows goes from
/// front to back, so that is the one the user had last.
BOOL CALLBACK findTaskbarWindow(HWND hWnd, LPARAM pResult)
{
    if (!isOurs(hWnd) || !IsWindowVisible(hWnd) || GetWindow(hWnd, GW_OWNER)
        || (GetWindowLongPtrW(hWnd, GWL_EXSTYLE) & WS_EX_TOOLWINDOW))
        return TRUE;
    *reinterpret_cast<HWND*>(pResult) = hWnd;
    return FALSE;
}

void flash(HWND hWnd, DWORD nFlags)
{
    FLASHWINFO aInfo = { sizeof(FLASHWINFO), hWnd, nFlags, 0, 0 };
    FlashWindowEx(&aInfo);
}

} // anonymous namespace

bool consentAppInFront()
{
    const HWND hFront = GetForegroundWindow();
    return hFront && isOurs(hFront);
}

bool consentWindowInFront(const SystemEnvData& rWindow)
{
    return rWindow.hWnd && GetForegroundWindow() == GetAncestor(rWindow.hWnd, GA_ROOT)
           && IsWindowVisible(rWindow.hWnd) && !IsIconic(rWindow.hWnd);
}

sal_IntPtr consentAskForAttention()
{
    HWND hWnd = nullptr;
    EnumWindows(findTaskbarWindow, reinterpret_cast<LPARAM>(&hWnd));
    if (hWnd)
        flash(hWnd, FLASHW_TRAY | FLASHW_TIMERNOFG);
    return reinterpret_cast<sal_IntPtr>(hWnd);
}

void consentStopAskingForAttention(sal_IntPtr nRequest)
{
    if (nRequest)
        flash(reinterpret_cast<HWND>(nRequest), FLASHW_STOP);
}

} // namespace officelabs

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
