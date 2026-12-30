/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <cppunit/TestFixture.h>
#include <cppunit/TestAssert.h>
#include <cppunit/extensions/HelperMacros.h>

#include <officelabs/PanelMenu.hxx>

#include <set>
#include <string>
#include <vector>

namespace
{
constexpr int LINE = -100; // stands for a separator

/// The part of CefMenuModel the filter uses.
struct Menu
{
    std::vector<int> aEntries;

    std::size_t GetCount() const { return aEntries.size(); }
    int GetCommandIdAt(std::size_t i) const { return aEntries[i]; }
    cef_menu_item_type_t GetTypeAt(std::size_t i) const
    {
        return aEntries[i] == LINE ? MENUITEMTYPE_SEPARATOR : MENUITEMTYPE_COMMAND;
    }
    bool RemoveAt(std::size_t i)
    {
        aEntries.erase(aEntries.begin() + i);
        return true;
    }
};

std::string filtered(std::vector<int> aEntries)
{
    Menu aMenu{ std::move(aEntries) };
    officelabs::keepPanelMenuCommands(aMenu);
    std::string aLeft;
    for (const int n : aMenu.aEntries)
        aLeft += (aLeft.empty() ? "" : " ") + (n == LINE ? std::string("-") : std::to_string(n));
    return aLeft;
}

class PanelMenuTest : public CppUnit::TestFixture
{
public:
    // GIVEN each number a command can have, those of CEF, of Chrome and of submenus, WHEN it is
    // looked up THEN only the seven commands for text are allowed, under both of their names.
    void testOnlyTheCommandsForTextAreAllowed()
    {
        const std::set<int> aExpected{ MENU_ID_UNDO,
                                       MENU_ID_REDO,
                                       MENU_ID_CUT,
                                       MENU_ID_COPY,
                                       MENU_ID_PASTE,
                                       MENU_ID_PASTE_MATCH_STYLE,
                                       MENU_ID_SELECT_ALL,
                                       IDC_CONTENT_CONTEXT_UNDO,
                                       IDC_CONTENT_CONTEXT_REDO,
                                       IDC_CONTENT_CONTEXT_CUT,
                                       IDC_CONTENT_CONTEXT_COPY,
                                       IDC_CONTENT_CONTEXT_PASTE,
                                       IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE,
                                       IDC_CONTENT_CONTEXT_SELECTALL };
        for (int n = -1; n <= 0xffff; ++n)
            CPPUNIT_ASSERT_EQUAL_MESSAGE(std::to_string(n), aExpected.count(n) == 1,
                                         officelabs::isPanelMenuCommand(n));
    }

    // GIVEN the menu of an empty place in the sidebar on macOS WHEN it is filtered THEN nothing is
    // left of it.
    void testNoMenuOnAnEmptyPlace()
    {
        CPPUNIT_ASSERT_EQUAL(std::string(), filtered({ MENU_ID_BACK, MENU_ID_FORWARD, LINE,
                                                       MENU_ID_PRINT, MENU_ID_VIEW_SOURCE }));
    }

    // GIVEN the menu of the input on macOS WHEN it is filtered THEN it stays as it is.
    void testMenuOfTheInputStays()
    {
        CPPUNIT_ASSERT_EQUAL(
            std::string("110 111 - 112 113 114 115 - 117"),
            filtered({ MENU_ID_UNDO, MENU_ID_REDO, LINE, MENU_ID_CUT, MENU_ID_COPY, MENU_ID_PASTE,
                       MENU_ID_PASTE_MATCH_STYLE, LINE, MENU_ID_SELECT_ALL }));
    }

    // GIVEN a menu as Chrome has it for selected text WHEN it is filtered THEN only Copy is left,
    // without a line above or below.
    void testSelectedTextInChromeStyle()
    {
        CPPUNIT_ASSERT_EQUAL(
            std::to_string(IDC_CONTENT_CONTEXT_COPY),
            filtered({ LINE, IDC_BACK, IDC_RELOAD, LINE, IDC_CONTENT_CONTEXT_COPY,
                       IDC_CONTENT_CONTEXT_SEARCHWEBFOR, IDC_PRINT, LINE, LINE,
                       IDC_CONTENT_CONTEXT_INSPECTELEMENT, LINE }));
    }

    // GIVEN lines that lose the entries between them WHEN the menu is filtered THEN one line is
    // left there.
    void testLinesDoNotDouble()
    {
        CPPUNIT_ASSERT_EQUAL(std::string("110 - 113"),
                             filtered({ MENU_ID_UNDO, LINE, MENU_ID_RELOAD, LINE, MENU_ID_PRINT,
                                        LINE, MENU_ID_COPY }));
    }

    CPPUNIT_TEST_SUITE(PanelMenuTest);
    CPPUNIT_TEST(testOnlyTheCommandsForTextAreAllowed);
    CPPUNIT_TEST(testNoMenuOnAnEmptyPlace);
    CPPUNIT_TEST(testMenuOfTheInputStays);
    CPPUNIT_TEST(testSelectedTextInChromeStyle);
    CPPUNIT_TEST(testLinesDoNotDouble);
    CPPUNIT_TEST_SUITE_END();
};

CPPUNIT_TEST_SUITE_REGISTRATION(PanelMenuTest);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
