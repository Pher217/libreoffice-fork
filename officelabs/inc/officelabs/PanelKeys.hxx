/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * Which keys pressed in the sidebar are for the office, and when it may take
 * them. A key pressed in the document never comes here.
 */

#ifndef INCLUDED_OFFICELABS_PANELKEYS_HXX
#define INCLUDED_OFFICELABS_PANELKEYS_HXX

namespace officelabs {

// CEF normalizes CefKeyEvent::windows_key_code to the Windows VK_* numbering
// on EVERY platform (a CEF convention, not a Windows-only artifact -- see
// include/internal/cef_types.h). These two are defined locally, as plain
// portable integers, so that cross-platform files do not need <windows.h>
// just to name them.
inline constexpr int kVkF5 = 0x74;      // VK_F5
inline constexpr int kVkEscape = 0x1B;  // VK_ESCAPE

/// F5 and Shift+F5 start the slideshow; the browser would reload the page.
inline constexpr bool isForOfficeBeforePage(int nKey) { return nKey == kVkF5; }

/// Escape ends a slideshow, but the page comes first: it refuses a permission
/// with it, and closes its menus and dialogs.
inline constexpr bool isForOfficeAfterPage(int nKey) { return nKey == kVkEscape; }

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_PANELKEYS_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
