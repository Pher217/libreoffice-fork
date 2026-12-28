/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <undouno.hxx>

#include <conditio.hxx>
#include <docsh.hxx>
#include <document.hxx>
#include <drwlayer.hxx>
#include <svl/undo.hxx>
#include <svx/unoundo.hxx>
#include <tabvwsh.hxx>
#include <undoblk.hxx>
#include <undodraw.hxx>
#include <viewdata.hxx>

#include <algorithm>
#include <memory>

namespace
{
class Recorder final : public svx::UnoUndoRecorder
{
public:
    using UnoUndoRecorder::UnoUndoRecorder;

protected:
    virtual const svx::UnoUndoState* getState(const SfxUndoAction& rAction) const override
    {
        // Actions of the drawing layer are wrapped up.
        if (auto pDraw = dynamic_cast<const ScUndoDraw*>(&rAction))
            return pDraw->GetDrawUndo() ? UnoUndoRecorder::getState(*pDraw->GetDrawUndo())
                                        : nullptr;
        return UnoUndoRecorder::getState(rAction);
    }
};

svx::UnoUndoRecorder* getRecorder(ScDocShell& rDocShell)
{
    const ScDrawLayer* pDrawLayer = rDocShell.GetDocument().GetDrawLayer();
    return pDrawLayer ? svx::UnoUndoRecorder::get(*pDrawLayer) : nullptr;
}

class UndoCondFormats final : public ScUndoConditionalFormat, public svx::UnoUndoState
{
public:
    UndoCondFormats(ScDocShell& rDocShell, SCTAB nTab)
        : ScUndoConditionalFormat(rDocShell, nTab)
    {
    }

    virtual void Undo() override
    {
        setRedoData();
        ScUndoConditionalFormat::Undo();
    }

    virtual bool isCurrent() const override
    {
        const ScConditionalFormatList* pThen = mpUndoDoc->GetCondFormList(mnTab);
        const ScConditionalFormatList* pNow = rDocShell.GetDocument().GetCondFormList(mnTab);
        if (!pThen || !pNow)
            return pThen == pNow;
        return std::equal(pThen->begin(), pThen->end(), pNow->begin(), pNow->end(),
                          [](const auto& rThen, const auto& rNow) {
                              return rThen->GetKey() == rNow->GetKey()
                                     && rThen->GetRange() == rNow->GetRange()
                                     && rThen->EqualEntries(*rNow);
                          });
    }
};

/// The panes belong to one view of the document.
class UndoPanes final : public ScSimpleUndo, public svx::UnoUndoState
{
public:
    explicit UndoPanes(ScTabViewShell& rViewShell)
        : ScSimpleUndo(*rViewShell.GetViewData().GetDocShell())
        , mnView(rViewShell.GetViewShellId())
        , mnTab(rViewShell.GetViewData().GetTabNumber())
        , maUndo(rViewShell.GetViewData().GetPanes(mnTab))
        , maRedo(maUndo)
    {
    }

    virtual void Undo() override
    {
        if (ScTabViewShell* pViewShell = getView())
        {
            maRedo = pViewShell->GetViewData().GetPanes(mnTab);
            apply(*pViewShell, maUndo);
        }
    }

    virtual void Redo() override
    {
        if (ScTabViewShell* pViewShell = getView())
            apply(*pViewShell, maRedo);
    }

    virtual void Repeat(SfxRepeatTarget&) override {}
    virtual bool CanRepeat(SfxRepeatTarget&) const override { return false; }
    // Only seen from inside of an undo context, which has a title of its own.
    virtual OUString GetComment() const override { return OUString(); }

    virtual bool isCurrent() const override
    {
        ScTabViewShell* pViewShell = getView();
        return pViewShell && isSame(maUndo, pViewShell->GetViewData().GetPanes(mnTab));
    }

private:
    typedef ScViewData::Panes Panes;

    /// Null if it has been closed since.
    ScTabViewShell* getView() const
    {
        if (mnTab >= rDocShell.GetDocument().GetTableCount())
            return nullptr;
        for (SfxViewShell* pViewShell = SfxViewShell::GetFirst(false); pViewShell;
             pViewShell = SfxViewShell::GetNext(*pViewShell, false))
        {
            if (pViewShell->GetViewShellId() == mnView)
                return dynamic_cast<ScTabViewShell*>(pViewShell);
        }
        return nullptr;
    }

    /// How far the panes are scrolled is up to the user.
    static bool isSame(const Panes& rOne, const Panes& rOther)
    {
        const auto isSameMode = [](ScSplitMode eOne, ScSplitMode eOther, bool bPixels, bool bCells) {
            return eOne == eOther
                   && (eOne == SC_SPLIT_NONE || (eOne == SC_SPLIT_FIX ? bCells : bPixels));
        };
        return isSameMode(rOne.meModeX, rOther.meModeX, rOne.mnSplitX == rOther.mnSplitX,
                          rOne.mnFixX == rOther.mnFixX)
               && isSameMode(rOne.meModeY, rOther.meModeY, rOne.mnSplitY == rOther.mnSplitY,
                             rOne.mnFixY == rOther.mnFixY);
    }

    void apply(ScTabViewShell& rViewShell, Panes aPanes) const
    {
        ScViewData& rData = rViewShell.GetViewData();
        const bool bInFront = rData.GetTabNumber() == mnTab;
        if (bInFront)
        {
            rViewShell.RemoveSplit();
            // Lets the view make the panes and choose the active one.
            rViewShell.SplitAtPixel(Point(aPanes.meModeX != SC_SPLIT_NONE ? aPanes.mnSplitX : 0,
                                          aPanes.meModeY != SC_SPLIT_NONE ? aPanes.mnSplitY : 0));
            aPanes.meActive = rData.GetActivePart();
        }
        rData.SetPanes(mnTab, aPanes);
        if (bInFront)
        {
            rViewShell.SetNewVisArea();
            rViewShell.RepeatResize();
            rViewShell.PaintLeft();
            rViewShell.PaintTop();
            rViewShell.PaintGrid();
            rViewShell.InvalidateSplit();
        }
        rDocShell.SetDocumentModified();
    }

    ViewShellId mnView;
    SCTAB mnTab;
    Panes maUndo;
    Panes maRedo;
};
}

namespace sc::unoundo
{
void setRecording(ScDocShell& rDocShell, bool bRecord)
{
    ScDrawLayer* pDrawLayer
        = bRecord ? rDocShell.MakeDrawLayer() : rDocShell.GetDocument().GetDrawLayer();
    if (!pDrawLayer)
        return;
    svx::UnoUndoRecorder::set(*pDrawLayer, bRecord, [&rDocShell, pDrawLayer] {
        return std::make_unique<Recorder>(*pDrawLayer, *rDocShell.GetUndoManager());
    });
}

bool isRecording(const ScDocShell& rDocShell)
{
    const ScDrawLayer* pDrawLayer = rDocShell.GetDocument().GetDrawLayer();
    return pDrawLayer && svx::UnoUndoRecorder::isOn(*pDrawLayer);
}

void condFormatsChange(ScDocShell& rDocShell, SCTAB nTab)
{
    if (svx::UnoUndoRecorder* pRecorder = getRecorder(rDocShell))
        // The key only has to tell the sheet; the list itself is replaced by some changes.
        pRecorder->once(rDocShell.GetDocument().GetCondFormList(nTab), [&rDocShell, nTab] {
            rDocShell.GetUndoManager()->AddUndoAction(
                std::make_unique<UndoCondFormats>(rDocShell, nTab));
        });
}

void splitChanges(ScTabViewShell& rViewShell)
{
    ScDocShell& rDocShell = *rViewShell.GetViewData().GetDocShell();
    if (getRecorder(rDocShell))
        rDocShell.GetUndoManager()->AddUndoAction(std::make_unique<UndoPanes>(rViewShell));
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
