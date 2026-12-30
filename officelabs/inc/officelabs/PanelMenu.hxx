/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * The right-click menu of the sidebar: the commands for text, and nothing that
 * belongs to a browser. The page source, printing and reloading make no sense
 * here, and on Windows, where the sidebar has the menu of Chrome, a web search
 * would open a window the office knows nothing about (#165).
 */

#ifndef INCLUDED_OFFICELABS_PANELMENU_HXX
#define INCLUDED_OFFICELABS_PANELMENU_HXX

#include <include/cef_command_ids.h>
#include <include/internal/cef_types.h>

#include <cstddef>

namespace officelabs {

/// Whether the menu may offer it. The first names are those of CEF (macOS), the others those of
/// Chrome (Windows).
inline bool isPanelMenuCommand(int nCommand)
{
    switch (nCommand)
    {
        case MENU_ID_UNDO:
        case MENU_ID_REDO:
        case MENU_ID_CUT:
        case MENU_ID_COPY:
        case MENU_ID_PASTE:
        case MENU_ID_PASTE_MATCH_STYLE:
        case MENU_ID_SELECT_ALL:
        case IDC_CONTENT_CONTEXT_UNDO:
        case IDC_CONTENT_CONTEXT_REDO:
        case IDC_CONTENT_CONTEXT_CUT:
        case IDC_CONTENT_CONTEXT_COPY:
        case IDC_CONTENT_CONTEXT_PASTE:
        case IDC_CONTENT_CONTEXT_PASTE_AND_MATCH_STYLE:
        case IDC_CONTENT_CONTEXT_SELECTALL:
            return true;
        default:
            return false;
    }
}

/// Takes everything else out of the menu, and the lines that then stand at an end or next to each
/// other. An empty menu is not shown. Model is CefMenuModel.
template <class Model> void keepPanelMenuCommands(Model& rModel)
{
    bool bLineWanted = false; // from the end: only above an entry
    for (std::size_t i = rModel.GetCount(); i-- > 0;)
    {
        const bool bLine = rModel.GetTypeAt(i) == MENUITEMTYPE_SEPARATOR;
        if (bLine ? bLineWanted : isPanelMenuCommand(rModel.GetCommandIdAt(i)))
            bLineWanted = !bLine;
        else
            rModel.RemoveAt(i);
    }
    if (rModel.GetCount() > 0 && rModel.GetTypeAt(0) == MENUITEMTYPE_SEPARATOR)
        rModel.RemoveAt(0);
}

} // namespace officelabs

#endif // INCLUDED_OFFICELABS_PANELMENU_HXX

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
