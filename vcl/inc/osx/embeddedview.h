/* -*- Mode: ObjC; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#ifndef INCLUDED_VCL_INC_OSX_EMBEDDEDVIEW_H
#define INCLUDED_VCL_INC_OSX_EMBEDDEDVIEW_H

#include <premac.h>
#import <Cocoa/Cocoa.h>
#include <postmac.h>

#include <string_view>

// The OfficeLabs CEF sidebar is a foreign NSView inside a document window
// (officelabs/source/WebViewPanelHostMac.mm). While it has the keyboard, the
// edit commands belong to it and not to the document.

/** Whether pFirstResponder is a foreign view below pContentView, which is the
    SalFrameView of a document window. The window itself is its own first
    responder when nothing has the focus; that is not an embedded view. */
inline bool isEmbeddedKeyView(NSResponder* pFirstResponder, NSView* pContentView)
{
    return pContentView && pFirstResponder != pContentView
           && [pFirstResponder isKindOfClass:[NSView class]]
           && [static_cast<NSView*>(pFirstResponder) isDescendantOf:pContentView];
}

inline bool hasEmbeddedKeyView(NSWindow* pWindow)
{
    return isEmbeddedKeyView([pWindow firstResponder], [pWindow contentView]);
}

/** Whether pItem is in pTopMenu or one of its submenus. The document's context
    menu has the same edit commands as the menu bar, and a right-click does not
    move the keyboard focus out of the sidebar, but there they mean the document. */
inline bool isItemOfMenu(NSMenuItem* pItem, NSMenu* pTopMenu)
{
    NSMenu* pMenu = [pItem menu];
    while (pMenu && pMenu != pTopMenu)
        pMenu = [pMenu supermenu];
    return pMenu != nil;
}

/** The AppKit action for an edit command, nullptr for every other command.
    By command and not by shortcut: Calc's Select All is not Cmd-A, and the
    shortcuts can be changed. */
inline SEL getEditAction(std::u16string_view rCommand)
{
    if (rCommand == u".uno:Paste")
        return @selector(paste:);
    if (rCommand == u".uno:Copy")
        return @selector(copy:);
    if (rCommand == u".uno:Cut")
        return @selector(cut:);
    if (rCommand == u".uno:SelectAll")
        return @selector(selectAll:);
    if (rCommand == u".uno:Undo")
        return @selector(undo:);
    if (rCommand == u".uno:Redo")
        return @selector(redo:);
    return nullptr;
}

#endif // INCLUDED_VCL_INC_OSX_EMBEDDEDVIEW_H

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
