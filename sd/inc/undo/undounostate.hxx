/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <svx/unoundo.hxx>

class SdDrawDocument;
class SdPage;
class SdStyleSheet;

/** Undo for what is changed over UNO in Impress and Draw, see svx::UnoUndoRecorder.

    Each function is to be called before the change. None does anything while nothing is recorded.
*/
namespace sd::unoundo
{
/// A property of the page itself, not of the objects on it.
void pageChanges(SdPage& rPage);
/// The layout, which also moves the objects of the page.
void layoutChanges(SdPage& rPage);
/// A property that all pages and master pages of one kind share, like their size.
void allPagesChange(SdDrawDocument& rDocument, const SdPage& rPage);
/// The effects of the page.
void animationChanges(SdPage& rPage);
void styleChanges(SdStyleSheet& rStyle);
/// To be called after the page was put into the document.
void pageInserted(SdPage& rPage);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
