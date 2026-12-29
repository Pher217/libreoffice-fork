/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <types.hxx>

class ScDocShell;
class ScDocument;
class ScTabViewShell;

/** Undo for what Calc itself does not record when it is changed over UNO, see svx::UnoUndoRecorder.

    Turning it on creates the drawing layer, which holds the recorder. The other functions are to
    be called before the change and do nothing while nothing is recorded.
*/
namespace sc::unoundo
{
void setRecording(ScDocShell& rDocShell, bool bRecord);
bool isRecording(const ScDocShell& rDocShell);
/// Something about the conditional formats of the sheet.
void condFormatsChange(ScDocShell& rDocShell, SCTAB nTab);
/** What the other sheets have that points to this one, which is to be deleted: their conditional
    formats, validity rules, names and formulas. The formulas go to the undo document of the
    deletion, which has all sheets already. */
void sheetGoes(ScDocShell& rDocShell, SCTAB nTab, ScDocument& rUndoDoc);
/// The frozen or split panes of the sheet in front.
void splitChanges(ScTabViewShell& rViewShell);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
