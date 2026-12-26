/* -*- Mode: ObjC; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <sal/types.h>
#include <cppunit/TestAssert.h>
#include <cppunit/TestFixture.h>
#include <cppunit/extensions/HelperMacros.h>

#include <osx/embeddedview.h>

namespace
{
// Views and menus only, no window: this also runs without a window server.
class EmbeddedViewTest : public CppUnit::TestFixture
{
    NSAutoreleasePool* mpPool = nil;
    NSView* mpContent = nil; // stands for the SalFrameView of a document window
    NSView* mpHost = nil; // the sidebar's host view
    NSView* mpBrowser = nil; // the browser's own view inside the host

    static NSMenuItem* addItem(NSMenu* pMenu)
    {
        return [pMenu addItemWithTitle:@"Copy" action:nil keyEquivalent:@""];
    }

public:
    void setUp() override
    {
        mpPool = [[NSAutoreleasePool alloc] init];
        mpContent = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
        mpHost = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
        mpBrowser = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
        [mpContent addSubview:mpHost];
        [mpHost addSubview:mpBrowser];
    }

    void tearDown() override { [mpPool release]; }

    // GIVEN the keyboard in the browser view of the sidebar
    // WHEN asked THEN the edit commands belong to the sidebar.
    void testBrowserViewIsEmbedded() { CPPUNIT_ASSERT(isEmbeddedKeyView(mpBrowser, mpContent)); }

    // GIVEN the keyboard in the document
    // WHEN asked THEN the edit commands stay with the document.
    void testDocumentIsNotEmbedded() { CPPUNIT_ASSERT(!isEmbeddedKeyView(mpContent, mpContent)); }

    // GIVEN a first responder that is no view: the window itself, when nothing
    // has the focus WHEN asked THEN the menu shortcuts stay with the document.
    void testNoFocusIsNotEmbedded()
    {
        NSResponder* pResponder = [[[NSResponder alloc] init] autorelease];
        CPPUNIT_ASSERT(!isEmbeddedKeyView(pResponder, mpContent));
    }

    // GIVEN a view of another window
    // WHEN asked THEN it is not embedded in this one.
    void testViewOfAnotherWindowIsNotEmbedded()
    {
        NSView* pOther = [[[NSView alloc] initWithFrame:NSZeroRect] autorelease];
        CPPUNIT_ASSERT(!isEmbeddedKeyView(pOther, mpContent));
    }

    // GIVEN no key window, as for an app in the background
    // WHEN asked THEN there is no embedded view.
    void testNoWindowIsNotEmbedded() { CPPUNIT_ASSERT(!hasEmbeddedKeyView(nil)); }

    // GIVEN the Edit menu WHEN Paste is chosen THEN the view gets paste:.
    void testPaste() { CPPUNIT_ASSERT(getEditAction(u".uno:Paste") == @selector(paste:)); }

    // GIVEN the Edit menu WHEN Copy is chosen THEN the view gets copy:.
    void testCopy() { CPPUNIT_ASSERT(getEditAction(u".uno:Copy") == @selector(copy:)); }

    // GIVEN the Edit menu WHEN Cut is chosen THEN the view gets cut:.
    void testCut() { CPPUNIT_ASSERT(getEditAction(u".uno:Cut") == @selector(cut:)); }

    // GIVEN Calc, where Select All is Shift-Cmd-Space
    // WHEN it is chosen THEN the view gets selectAll:, by command.
    void testSelectAll()
    {
        CPPUNIT_ASSERT(getEditAction(u".uno:SelectAll") == @selector(selectAll:));
    }

    // GIVEN the Edit menu WHEN Undo is chosen THEN the view gets undo:.
    void testUndo() { CPPUNIT_ASSERT(getEditAction(u".uno:Undo") == @selector(undo:)); }

    // GIVEN the Edit menu WHEN Redo is chosen THEN the view gets redo:.
    void testRedo() { CPPUNIT_ASSERT(getEditAction(u".uno:Redo") == @selector(redo:)); }

    // GIVEN a command that is not an edit command
    // WHEN it is chosen THEN the document handles it.
    void testOtherCommandStaysWithTheDocument()
    {
        CPPUNIT_ASSERT(getEditAction(u".uno:CloseDoc") == nullptr);
    }

    // GIVEN the Edit menu of the menu bar
    // WHEN asked for one of its items THEN it is an item of the menu bar.
    void testEditMenuIsInTheMenuBar()
    {
        NSMenu* pBar = [[[NSMenu alloc] initWithTitle:@"bar"] autorelease];
        NSMenu* pEdit = [[[NSMenu alloc] initWithTitle:@"Edit"] autorelease];
        [addItem(pBar) setSubmenu:pEdit];
        CPPUNIT_ASSERT(isItemOfMenu(addItem(pEdit), pBar));
    }

    // GIVEN the context menu of the document
    // WHEN asked for one of its items THEN it is not an item of the menu bar.
    void testContextMenuIsNotInTheMenuBar()
    {
        NSMenu* pBar = [[[NSMenu alloc] initWithTitle:@"bar"] autorelease];
        NSMenu* pContext = [[[NSMenu alloc] initWithTitle:@"context"] autorelease];
        CPPUNIT_ASSERT(!isItemOfMenu(addItem(pContext), pBar));
    }

    CPPUNIT_TEST_SUITE(EmbeddedViewTest);
    CPPUNIT_TEST(testBrowserViewIsEmbedded);
    CPPUNIT_TEST(testDocumentIsNotEmbedded);
    CPPUNIT_TEST(testNoFocusIsNotEmbedded);
    CPPUNIT_TEST(testViewOfAnotherWindowIsNotEmbedded);
    CPPUNIT_TEST(testNoWindowIsNotEmbedded);
    CPPUNIT_TEST(testPaste);
    CPPUNIT_TEST(testCopy);
    CPPUNIT_TEST(testCut);
    CPPUNIT_TEST(testSelectAll);
    CPPUNIT_TEST(testUndo);
    CPPUNIT_TEST(testRedo);
    CPPUNIT_TEST(testOtherCommandStaysWithTheDocument);
    CPPUNIT_TEST(testEditMenuIsInTheMenuBar);
    CPPUNIT_TEST(testContextMenuIsNotInTheMenuBar);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(EmbeddedViewTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
