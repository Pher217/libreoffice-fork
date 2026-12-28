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

class UndoSplit final : public ScSimpleUndo, public svx::UnoUndoState
{
public:
    explicit UndoSplit(ScTabViewShell& rViewShell)
        : ScSimpleUndo(*rViewShell.GetViewData().GetDocShell())
        , mnTab(rViewShell.GetViewData().GetTabNumber())
        , maUndo(rViewShell.GetViewData())
        , maRedo(maUndo)
    {
    }

    virtual void Undo() override
    {
        onSheet([this](ScTabViewShell& rViewShell) {
            maRedo = State(rViewShell.GetViewData());
            maUndo.apply(rViewShell);
        });
    }

    virtual void Redo() override
    {
        onSheet([this](ScTabViewShell& rViewShell) { maRedo.apply(rViewShell); });
    }

    virtual void Repeat(SfxRepeatTarget&) override {}
    virtual bool CanRepeat(SfxRepeatTarget&) const override { return false; }
    // Only seen from inside of an undo context, which has a title of its own.
    virtual OUString GetComment() const override { return OUString(); }

    virtual bool isCurrent() const override
    {
        bool bCurrent = false;
        onSheet([this, &bCurrent](ScTabViewShell& rViewShell) {
            bCurrent = maUndo == State(rViewShell.GetViewData());
        });
        return bCurrent;
    }

private:
    struct State
    {
        ScSplitMode meModeX;
        ScSplitMode meModeY;
        tools::Long mnSplitX;
        tools::Long mnSplitY;
        SCCOL mnFixX;
        SCROW mnFixY;
        SCCOL mnLeft;
        SCCOL mnRight;
        SCROW mnTop;
        SCROW mnBottom;

        explicit State(const ScViewData& rData)
            : meModeX(rData.GetHSplitMode())
            , meModeY(rData.GetVSplitMode())
            , mnSplitX(rData.GetHSplitPos())
            , mnSplitY(rData.GetVSplitPos())
            , mnFixX(rData.GetFixPosX())
            , mnFixY(rData.GetFixPosY())
            , mnLeft(rData.GetPosX(SC_SPLIT_LEFT))
            , mnRight(rData.GetPosX(SC_SPLIT_RIGHT))
            , mnTop(rData.GetPosY(SC_SPLIT_TOP))
            , mnBottom(rData.GetPosY(SC_SPLIT_BOTTOM))
        {
        }

        /// Whether the panes are the same; how far they are scrolled is up to the user.
        bool operator==(const State& rOther) const
        {
            const auto isSame = [](ScSplitMode eOne, ScSplitMode eOther, bool bPixels, bool bCells) {
                return eOne == eOther
                       && (eOne == SC_SPLIT_NONE || (eOne == SC_SPLIT_FIX ? bCells : bPixels));
            };
            return isSame(meModeX, rOther.meModeX, mnSplitX == rOther.mnSplitX,
                          mnFixX == rOther.mnFixX)
                   && isSame(meModeY, rOther.meModeY, mnSplitY == rOther.mnSplitY,
                             mnFixY == rOther.mnFixY);
        }

        void apply(ScTabViewShell& rViewShell) const
        {
            ScViewData& rData = rViewShell.GetViewData();
            rViewShell.RemoveSplit();
            // Lets the view make the panes and choose the active one.
            rViewShell.SplitAtPixel(Point(meModeX != SC_SPLIT_NONE ? mnSplitX : 0,
                                          meModeY != SC_SPLIT_NONE ? mnSplitY : 0));
            rData.SetHSplitMode(meModeX);
            rData.SetVSplitMode(meModeY);
            rData.SetHSplitPos(mnSplitX);
            rData.SetVSplitPos(mnSplitY);
            rData.SetFixPosX(mnFixX);
            rData.SetFixPosY(mnFixY);
            rData.SetPosX(SC_SPLIT_LEFT, mnLeft);
            rData.SetPosX(SC_SPLIT_RIGHT, mnRight);
            rData.SetPosY(SC_SPLIT_TOP, mnTop);
            rData.SetPosY(SC_SPLIT_BOTTOM, mnBottom);
            rViewShell.SetNewVisArea();
            rViewShell.RepeatResize();
            rViewShell.PaintLeft();
            rViewShell.PaintTop();
            rViewShell.PaintGrid();
            rViewShell.InvalidateSplit();
            rData.GetDocShell()->SetDocumentModified();
        }
    };

    /// The panes belong to a view and can only be reached for the sheet in front of it.
    template <class Function> void onSheet(const Function& rFunction) const
    {
        ScTabViewShell* pViewShell = rDocShell.GetBestViewShell(false);
        if (!pViewShell || mnTab >= rDocShell.GetDocument().GetTableCount())
            return;
        const SCTAB nFront = pViewShell->GetViewData().GetTabNumber();
        if (nFront != mnTab)
            pViewShell->SetTabNo(mnTab);
        rFunction(*pViewShell);
        if (nFront != mnTab)
            pViewShell->SetTabNo(nFront);
    }

    SCTAB mnTab;
    State maUndo;
    State maRedo;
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
    if (svx::UnoUndoRecorder* pRecorder = pDrawLayer->GetUnoUndoRecorder())
        pRecorder->finish();
    pDrawLayer->SetUnoUndoRecorder(
        bRecord ? std::make_unique<Recorder>(*pDrawLayer, *rDocShell.GetUndoManager()) : nullptr);
}

bool isRecording(const ScDocShell& rDocShell)
{
    const ScDrawLayer* pDrawLayer = rDocShell.GetDocument().GetDrawLayer();
    return pDrawLayer && pDrawLayer->GetUnoUndoRecorder();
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
        rDocShell.GetUndoManager()->AddUndoAction(std::make_unique<UndoSplit>(rViewShell));
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
