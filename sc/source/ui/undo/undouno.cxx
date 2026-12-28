/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <undouno.hxx>

#include <attrib.hxx>
#include <colorscale.hxx>
#include <conditio.hxx>
#include <dociter.hxx>
#include <docsh.hxx>
#include <document.hxx>
#include <drwlayer.hxx>
#include <patattr.hxx>
#include <scitems.hxx>
#include <svl/undo.hxx>
#include <svx/unoundo.hxx>
#include <tabvwsh.hxx>
#include <tokenarray.hxx>
#include <undoblk.hxx>
#include <undodraw.hxx>
#include <validat.hxx>
#include <viewdata.hxx>

#include <algorithm>
#include <memory>
#include <set>
#include <utility>
#include <vector>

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

// ScFormatEntry::IsEqual only serves to join formats of old files: icons and dates never are equal
// to others, and of colour scales and data bars it passes over some properties.

bool isSame(const ScColorScaleEntry& rOne, const ScColorScaleEntry& rOther)
{
    if (rOne.GetType() != rOther.GetType() || rOne.GetMode() != rOther.GetMode()
        || rOne.GetColor() != rOther.GetColor())
        return false;
    if (rOne.GetType() != COLORSCALE_FORMULA)
        return rOne.GetValue() == rOther.GetValue();
    const ScTokenArray* pOne = rOne.GetFormula();
    const ScTokenArray* pOther = rOther.GetFormula();
    return pOne && pOther ? pOne->EqualTokens(pOther) : pOne == pOther;
}

template <class Iterator>
bool isSame(Iterator aOne, const Iterator& rOneEnd, Iterator aOther, const Iterator& rOtherEnd)
{
    return std::equal(aOne, rOneEnd, aOther, rOtherEnd, [](const auto& rLeft, const auto& rRight) {
        return isSame(*rLeft, *rRight);
    });
}

bool isSame(const ScDataBarFormatData& rOne, const ScDataBarFormatData& rOther)
{
    return rOne.maPositiveColor == rOther.maPositiveColor
           && rOne.mxNegativeColor == rOther.mxNegativeColor
           && rOne.maAxisColor == rOther.maAxisColor && rOne.mbGradient == rOther.mbGradient
           && rOne.mbNeg == rOther.mbNeg && rOne.meAxisPosition == rOther.meAxisPosition
           && rOne.mnMinLength == rOther.mnMinLength && rOne.mnMaxLength == rOther.mnMaxLength
           && rOne.mbOnlyBar == rOther.mbOnlyBar
           && isSame(*rOne.mpUpperLimit, *rOther.mpUpperLimit)
           && isSame(*rOne.mpLowerLimit, *rOther.mpLowerLimit);
}

bool isSame(const ScIconSetFormatData& rOne, const ScIconSetFormatData& rOther)
{
    return rOne.eIconSetType == rOther.eIconSetType && rOne.mbShowValue == rOther.mbShowValue
           && rOne.mbReverse == rOther.mbReverse && rOne.mbCustom == rOther.mbCustom
           && rOne.maCustomVector == rOther.maCustomVector
           && isSame(rOne.m_Entries.begin(), rOne.m_Entries.end(), rOther.m_Entries.begin(),
                     rOther.m_Entries.end());
}

bool isSame(const ScFormatEntry& rOne, const ScFormatEntry& rOther)
{
    if (rOne.GetType() != rOther.GetType())
        return false;
    switch (rOne.GetType())
    {
        case ScFormatEntry::Type::Colorscale:
        {
            const auto& rScale = static_cast<const ScColorScaleFormat&>(rOne);
            const auto& rOtherScale = static_cast<const ScColorScaleFormat&>(rOther);
            return isSame(rScale.begin(), rScale.end(), rOtherScale.begin(), rOtherScale.end());
        }
        case ScFormatEntry::Type::Databar:
            return isSame(*static_cast<const ScDataBarFormat&>(rOne).GetDataBarData(),
                          *static_cast<const ScDataBarFormat&>(rOther).GetDataBarData());
        case ScFormatEntry::Type::Iconset:
            return isSame(*static_cast<const ScIconSetFormat&>(rOne).GetIconSetData(),
                          *static_cast<const ScIconSetFormat&>(rOther).GetIconSetData());
        case ScFormatEntry::Type::Date:
        {
            const auto& rDate = static_cast<const ScCondDateFormatEntry&>(rOne);
            const auto& rOtherDate = static_cast<const ScCondDateFormatEntry&>(rOther);
            return rDate.GetDateType() == rOtherDate.GetDateType()
                   && rDate.GetStyleName() == rOtherDate.GetStyleName();
        }
        default:
            return rOne.IsEqual(rOther, false);
    }
}

bool isSame(const ScConditionalFormat& rOne, const ScConditionalFormat& rOther)
{
    if (rOne.size() != rOther.size())
        return false;
    for (size_t i = 0; i < rOne.size(); ++i)
    {
        if (!isSame(*rOne.GetEntry(i), *rOther.GetEntry(i)))
            return false;
    }
    return true;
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
                                     && isSame(*rThen, *rNow);
                          });
    }
};

/** The validity rules in use, which are one list for all sheets. LibreOffice changes them when a
    sheet they point to goes, and does not bring them back. */
class UndoValidity final : public ScSimpleUndo, public svx::UnoUndoState
{
public:
    explicit UndoValidity(ScDocShell& rDocShell)
        : ScSimpleUndo(rDocShell)
    {
        ScDocument& rDoc = rDocShell.GetDocument();
        std::set<sal_uInt32> aKeys;
        for (SCTAB nTab = 0; nTab < rDoc.GetTableCount(); ++nTab)
        {
            ScAttrRectIterator aIter(rDoc, nTab, 0, 0, rDoc.MaxCol(), rDoc.MaxRow());
            SCCOL nCol1, nCol2;
            SCROW nRow1, nRow2;
            while (const ScPatternAttr* pPattern = aIter.GetNext(nCol1, nCol2, nRow1, nRow2))
                aKeys.insert(pPattern->GetItem(ATTR_VALIDDATA).GetValue());
        }
        aKeys.erase(0);
        for (sal_uInt32 nKey : aKeys)
        {
            if (const ScValidationData* pRule = rDoc.GetValidationEntry(nKey))
                maRules.emplace_back(nKey, pRule->Clone());
        }
    }

    virtual void Undo() override
    {
        for (const auto & [ nKey, pThen ] : maRules)
        {
            // The list offers no way to change a rule: the key is all that the cells know of it.
            auto pNow = const_cast<ScValidationData*>(
                rDocShell.GetDocument().GetValidationEntry(nKey));
            if (!pNow || pNow->EqualEntries(*pThen))
                continue;
            if (std::unique_ptr<ScTokenArray> pFormula = pThen->CreateFlatCopiedTokenArray(0))
                pNow->SetFormula1(*pFormula->Clone());
            if (std::unique_ptr<ScTokenArray> pFormula = pThen->CreateFlatCopiedTokenArray(1))
                pNow->SetFormula2(*pFormula->Clone());
        }
    }

    // What comes after it changes the rules again.
    virtual void Redo() override {}
    virtual void Repeat(SfxRepeatTarget&) override {}
    virtual bool CanRepeat(SfxRepeatTarget&) const override { return false; }
    virtual OUString GetComment() const override { return OUString(); }

    virtual bool isCurrent() const override
    {
        return std::all_of(maRules.begin(), maRules.end(), [this](const auto& rRule) {
            const ScValidationData* pNow
                = rDocShell.GetDocument().GetValidationEntry(rRule.first);
            return pNow && pNow->EqualEntries(*rRule.second);
        });
    }

private:
    std::vector<std::pair<sal_uInt32, std::unique_ptr<ScValidationData>>> maRules;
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

void sheetGoes(ScDocShell& rDocShell, SCTAB nTab)
{
    if (!getRecorder(rDocShell))
        return;
    const ScDocument& rDoc = rDocShell.GetDocument();
    for (SCTAB nOther = 0; nOther < rDoc.GetTableCount(); ++nOther)
    {
        const ScConditionalFormatList* pFormats = rDoc.GetCondFormList(nOther);
        if (nOther != nTab && pFormats && !pFormats->empty())
            condFormatsChange(rDocShell, nOther);
    }
    rDocShell.GetUndoManager()->AddUndoAction(std::make_unique<UndoValidity>(rDocShell));
}

void splitChanges(ScTabViewShell& rViewShell)
{
    ScDocShell& rDocShell = *rViewShell.GetViewData().GetDocShell();
    if (getRecorder(rDocShell))
        rDocShell.GetUndoManager()->AddUndoAction(std::make_unique<UndoPanes>(rViewShell));
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
