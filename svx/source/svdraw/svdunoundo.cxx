/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <svx/unoundo.hxx>

#include <basegfx/matrix/b2dhommatrix.hxx>
#include <basegfx/polygon/b2dpolypolygon.hxx>
#include <com/sun/star/beans/XPropertySet.hpp>
#include <com/sun/star/container/XIndexAccess.hpp>
#include <com/sun/star/drawing/XShape.hpp>
#include <com/sun/star/table/XTable.hpp>
#include <com/sun/star/uno/Any.hxx>
#include <comphelper/scopeguard.hxx>
#include <comphelper/servicehelper.hxx>
#include <editeng/outlobj.hxx>
#include <o3tl/safeint.hxx>
#include <sdr/properties/itemsettools.hxx>
#include <svx/strings.hrc>
#include <svl/itemiter.hxx>
#include <svl/itemset.hxx>
#include <svl/style.hxx>
#include <svl/undo.hxx>
#include <svx/obj3d.hxx>
#include <svx/sdr/properties/properties.hxx>
#include <svx/svddef.hxx>
#include <svx/svdgeodata.hxx>
#include <svx/svdglue.hxx>
#include <svx/svdmodel.hxx>
#include <svx/svdoashp.hxx>
#include <svx/svdocapt.hxx>
#include <svx/svdoedge.hxx>
#include <svx/svdogrp.hxx>
#include <svx/svdograf.hxx>
#include <svx/svdorect.hxx>
#include <svx/svdotable.hxx>
#include <svx/svdotext.hxx>
#include <svx/svdpage.hxx>
#include <svx/unoshape.hxx>
#include <vcl/GraphicObject.hxx>

#include <cell.hxx>
#include "../table/tableundo.hxx"

#include <algorithm>
#include <optional>

using namespace css;

namespace svx
{
namespace
{
/** A table does not notice a change that leaves its size and the widths of its columns alone, like
    larger letters, and grows only when it is laid out for another reason: this must not be Redo. */
void layoutAnew(sdr::table::SdrTableObj& rTable)
{
    const tools::Rectangle aRect = rTable.GetLogicRect();
    tools::Rectangle aOther = aRect;
    aOther.AdjustRight(1);
    rTable.SetSkipChangeLayout(true);
    rTable.NbcSetLogicRect(aOther);
    rTable.NbcSetLogicRect(aRect);
    rTable.SetSkipChangeLayout(false);
    rTable.BroadcastObjectChange();
}

/// Undo of a table cell that also tells the readers of its text.
class UndoUnoCell final : public sdr::table::CellUndo
{
public:
    UndoUnoCell(SdrObject& rTable, sdr::table::Cell& rCell)
        : CellUndo(&rTable, sdr::table::CellRef(&rCell))
        , mxTable(&rTable)
        , mxCell(&rCell)
    {
    }

    virtual void Undo() override
    {
        CellUndo::Undo();
        tell();
    }

    virtual void Redo() override
    {
        CellUndo::Redo();
        tell();
    }

private:
    void tell()
    {
        mxCell->RenewText();
        mxTable->BroadcastObjectChange();
    }

    rtl::Reference<SdrObject> mxTable;
    sdr::table::CellRef mxCell;
};

/// How wide the columns and how high the rows of a table are, or 0 where that is up to the table.
std::vector<sal_Int32> getSizes(const uno::Reference<container::XIndexAccess>& xParts)
{
    std::vector<sal_Int32> aSizes;
    for (sal_Int32 i = 0; i < xParts->getCount(); ++i)
    {
        const uno::Reference<beans::XPropertySet> xPart(xParts->getByIndex(i), uno::UNO_QUERY);
        bool bOptimal = false;
        sal_Int32 nSize = 0;
        xPart->getPropertyValue(u"OptimalSize"_ustr) >>= bOptimal;
        xPart->getPropertyValue(u"Size"_ustr) >>= nSize;
        aSizes.push_back(bOptimal ? 0 : nSize);
    }
    return aSizes;
}

void setSizes(const uno::Reference<container::XIndexAccess>& xParts,
              const std::vector<sal_Int32>& rSizes)
{
    if (o3tl::make_unsigned(xParts->getCount()) != rSizes.size())
        return;
    for (size_t i = 0; i < rSizes.size(); ++i)
        uno::Reference<beans::XPropertySet>(xParts->getByIndex(i), uno::UNO_QUERY_THROW)
            ->setPropertyValue(u"Size"_ustr, uno::Any(rSizes[i]));
}
}

UnoUndoExtra::~UnoUndoExtra() = default;

UnoUndoState::~UnoUndoState() = default;

UnoUndoRecorder::UnoUndoRecorder(SdrModel& rModel, SfxUndoManager& rUndoManager)
    : mrModel(rModel)
    , mrUndoManager(rUndoManager)
    , maPosition(getPosition())
{
}

UnoUndoRecorder::~UnoUndoRecorder() = default;

void UnoUndoRecorder::set(SdrModel& rModel, bool bRecord,
                          const std::function<std::unique_ptr<UnoUndoRecorder>()>& rCreate)
{
    UnoUndoRecorder* pRecorder = rModel.GetUnoUndoRecorder();
    if (pRecorder)
    {
        pRecorder->finish();
        pRecorder->mbOn = bRecord;
        // At the end of a step inside of another one, the outer one still needs what is known.
        if (!bRecord && pRecorder->mrUndoManager.GetListActionDepth() <= 1)
            rModel.SetUnoUndoRecorder(nullptr);
    }
    else if (bRecord)
        rModel.SetUnoUndoRecorder(rCreate());
}

bool UnoUndoRecorder::isOn(const SdrModel& rModel)
{
    const UnoUndoRecorder* pRecorder = rModel.GetUnoUndoRecorder();
    return pRecorder && pRecorder->mbOn;
}

UnoUndoRecorder* UnoUndoRecorder::get(const SdrModel& rModel)
{
    UnoUndoRecorder* pRecorder = rModel.GetUnoUndoRecorder();
    if (!pRecorder || !pRecorder->mbOn)
        return nullptr;
    const SfxUndoManager& rManager = pRecorder->mrUndoManager;
    const bool bRecord = rModel.IsUndoEnabled() && rManager.IsUndoEnabled() && !rManager.IsDoing()
                         && rManager.IsInListAction();
    return bRecord ? pRecorder : nullptr;
}

std::pair<size_t, size_t> UnoUndoRecorder::getPosition() const
{
    return { mrUndoManager.GetListActionDepth(), mrUndoManager.GetUndoActionCount() };
}

void UnoUndoRecorder::once(const void* pOf, const std::function<void()>& rAdd)
{
    if (getPosition() != maPosition)
        maSaved.clear();
    else if (std::find(maSaved.begin(), maSaved.end(), pOf) != maSaved.end())
        return;
    rAdd();
    maSaved.push_back(pOf);
    maPosition = getPosition();
}

void UnoUndoRecorder::objectChanges(SdrObject& rObject)
{
    if (!rObject.IsInserted())
        return;
    once(&rObject, [this, &rObject] {
        if (DynCastE3dObject(&rObject))
        {
            SdrUndoFactory& rFactory = mrModel.GetSdrUndoFactory();
            mrModel.AddUndo(rFactory.CreateUndoAttrObject(rObject, true, true));
            mrModel.AddUndo(rFactory.CreateUndoGeoObject(rObject));
            return;
        }
        if (auto pTable = dynamic_cast<sdr::table::SdrTableObj*>(&rObject))
        {
            mrModel.AddUndo(std::make_unique<sdr::table::TableStyleUndo>(*pTable));
            maDerived.push_back(&rObject);
        }
        mrModel.AddUndo(std::make_unique<SdrUndoUnoObject>(rObject));
    });
}

void UnoUndoRecorder::tableChanges(SdrObject& rTable)
{
    // Its state from before the call is enough: the actions of LibreOffice lead back to it.
    if (std::find(maDerived.begin(), maDerived.end(), &rTable) == maDerived.end())
        objectChanges(rTable);
}

void UnoUndoRecorder::textChanges(SdrObject& rObject, SdrText& rText)
{
    auto pCell = dynamic_cast<sdr::table::Cell*>(&rText);
    if (!pCell)
        objectChanges(rObject);
    else if (rObject.IsInserted())
    {
        tableChanges(rObject);
        once(pCell, [this, &rObject, pCell] {
            mrModel.AddUndo(std::make_unique<UndoUnoCell>(rObject, *pCell));
        });
    }
}

void UnoUndoRecorder::objectInserted(SdrObject& rObject)
{
    mrModel.AddUndo(mrModel.GetSdrUndoFactory().CreateUndoNewObject(rObject));
    // What becomes of a new object goes and comes back with it.
    maSaved.assign(1, &rObject);
    maPosition = getPosition();
    maDerived.push_back(&rObject);
}

void UnoUndoRecorder::objectRemoved(SdrObject& rObject)
{
    mrModel.AddUndo(mrModel.GetSdrUndoFactory().CreateUndoRemoveObject(rObject));
}

const UnoUndoState* UnoUndoRecorder::getState(const SfxUndoAction& rAction) const
{
    return dynamic_cast<const UnoUndoState*>(&rAction);
}

void UnoUndoRecorder::finish()
{
    maSaved.clear();
    while (mrUndoManager.IsInListAction() && mrUndoManager.GetUndoActionCount())
    {
        const SfxUndoAction* pTop = mrUndoManager.GetUndoAction();
        const UnoUndoState* pState = pTop ? getState(*pTop) : nullptr;
        if (!pState || !pState->isCurrent())
            break;
        mrUndoManager.RemoveLastUndoAction();
    }
    // An open step counts already.
    const size_t nStep = mrUndoManager.GetUndoActionCount(SfxUndoManager::TopLevel);
    if (nStep != mnStep)
        maDerivedBefore.clear();
    mnStep = nStep;
    maDerivedBefore.insert(maDerivedBefore.end(), maDerived.begin(), maDerived.end());
    maDerived.clear();
    // The last action of the step is the last one to be redone.
    if (mrUndoManager.IsInListAction() && mrUndoManager.GetUndoActionCount())
    {
        std::sort(maDerivedBefore.begin(), maDerivedBefore.end());
        maDerivedBefore.erase(std::unique(maDerivedBefore.begin(), maDerivedBefore.end()),
                              maDerivedBefore.end());
        for (const rtl::Reference<SdrObject>& rObject : maDerivedBefore)
        {
            // Its slide may have been deleted, which has an action of its own.
            const SdrPage* pPage = rObject->getSdrPageFromSdrObject();
            if (!rObject->IsInserted() || !pPage || !pPage->IsInserted())
                continue;
            if (auto pTable = dynamic_cast<sdr::table::SdrTableObj*>(rObject.get()))
                layoutAnew(*pTable);
            mrModel.AddUndo(std::make_unique<SdrUndoUnoObject>(*rObject));
        }
    }
}

struct SdrUndoUnoObject::State
{
    std::vector<std::pair<rtl::Reference<SdrObject>, std::unique_ptr<State>>> maChildren;
    std::optional<SfxItemSet> moItems;
    rtl::Reference<SfxStyleSheet> mxStyle;
    std::vector<std::optional<OutlinerParaObject>> maTexts;
    std::optional<GraphicObject> moGraphic;
    OUString maPrompt;
    OUString maHyperlink;
    uno::Any maGrabBag;
    bool mbEmpty = false;
    bool mbMirrored = false;
    SdrObjUserCall* mpUserCall = nullptr;
    std::unique_ptr<UnoUndoExtra> mpExtra;
    std::vector<sal_Int32> maColumns;
    std::vector<sal_Int32> maRows;

    std::unique_ptr<SdrObjGeoData> mpGeo;
    // The geometry data cannot be compared, these can.
    basegfx::B2DHomMatrix maMatrix;
    basegfx::B2DPolyPolygon maPolygon;
    tools::Rectangle maSnapRect;
    tools::Rectangle maLogicRect;
    std::vector<Point> maPoints;
};

namespace
{
bool isEqual(const UnoUndoExtra* pOne, const UnoUndoExtra* pOther)
{
    return pOne && pOther ? pOne->isEqual(*pOther) : pOne == pOther;
}

/** Whether none of the objects that the attributes were taken from had this one. The parts of a 3D
    scene may have had different ones, which are not in the set, but known to be there. */
bool isWithout(const SfxItemSet& rItems, sal_uInt16 nWhich)
{
    const SfxItemState eState = rItems.GetItemState(nWhich, false);
    return eState == SfxItemState::DEFAULT || eState == SfxItemState::UNKNOWN;
}

/** Sets exactly these attributes, without what else follows from setting them: writing a text and
    the geometry of a custom shape have added some of their own. */
void setItemsDirect(SdrObject& rObject, const SfxItemSet& rItems)
{
    sdr::properties::BaseProperties& rProperties = rObject.GetProperties();
    const SfxItemSet aNow(rObject.GetMergedItemSet());
    for (SfxItemIter aIter(aNow); !aIter.IsAtEnd(); aIter.Next())
    {
        if (isWithout(rItems, aIter.GetCurWhich()))
            rProperties.ClearObjectItemDirect(aIter.GetCurWhich());
    }
    for (SfxItemIter aIter(rItems); !aIter.IsAtEnd(); aIter.Next())
    {
        const SfxPoolItem* pItem = nullptr;
        if (aIter.GetItemState(false, &pItem) != SfxItemState::SET)
            continue;
        const SfxPoolItem* pNow = nullptr;
        if (aNow.GetItemState(aIter.GetCurWhich(), false, &pNow) != SfxItemState::SET
            || *pNow != *pItem)
            rProperties.SetObjectItemDirect(*pItem);
    }
}

/** The glue points somebody has set. A custom shape adds its own to them when it is asked for any,
    they follow from its geometry. */
std::vector<SdrGluePoint> getGluePoints(const SdrObjGeoData& rGeo)
{
    std::vector<SdrGluePoint> aPoints;
    for (sal_uInt16 i = 0; rGeo.moGluePoints && i < rGeo.moGluePoints->GetCount(); ++i)
    {
        const SdrGluePoint& rPoint = (*rGeo.moGluePoints)[i];
        if (rPoint.IsUserDefined())
            aPoints.push_back(rPoint);
    }
    return aPoints;
}

bool hasSameGluePoints(const SdrObjGeoData& rOne, const SdrObjGeoData& rOther)
{
    const std::vector<SdrGluePoint> aOne = getGluePoints(rOne);
    const std::vector<SdrGluePoint> aOther = getGluePoints(rOther);
    return std::equal(aOne.begin(), aOne.end(), aOther.begin(), aOther.end(),
                      [](const SdrGluePoint& rLeft, const SdrGluePoint& rRight) {
                          return rLeft.GetId() == rRight.GetId()
                                 && rLeft.GetPos() == rRight.GetPos()
                                 && rLeft.IsPercent() == rRight.IsPercent()
                                 && rLeft.GetAlign() == rRight.GetAlign()
                                 && rLeft.GetEscDir() == rRight.GetEscDir();
                      });
}

/// Whether two connectors are at the same shapes, or neither is one.
bool hasSameConnections(const SdrObjGeoData& rOne, const SdrObjGeoData& rOther)
{
    const auto pOne = dynamic_cast<const SdrEdgeObjGeoData*>(&rOne);
    const auto pOther = dynamic_cast<const SdrEdgeObjGeoData*>(&rOther);
    if (!pOne || !pOther)
        return !pOne && !pOther;
    const auto isSame = [](const SdrObjConnection& rLeft, const SdrObjConnection& rRight) {
        return rLeft.GetSdrObject() == rRight.GetSdrObject()
               && rLeft.GetConnectorId() == rRight.GetConnectorId()
               && rLeft.IsBestConnection() == rRight.IsBestConnection()
               && rLeft.IsAutoVertex() == rRight.IsAutoVertex();
    };
    return isSame(pOne->m_aCon1, pOther->m_aCon1) && isSame(pOne->m_aCon2, pOther->m_aCon2);
}
}

std::unique_ptr<SdrUndoUnoObject::State> SdrUndoUnoObject::getState(SdrObject& rObject)
{
    auto pState = std::make_unique<State>();
    if (SdrObjList* pChildren = rObject.GetSubList())
    {
        for (const rtl::Reference<SdrObject>& pChild : *pChildren)
            pState->maChildren.emplace_back(pChild, getState(*pChild));
    }
    if (!dynamic_cast<const SdrObjGroup*>(&rObject))
    {
        pState->moItems.emplace(rObject.GetMergedItemSet());
        pState->mxStyle = rObject.GetStyleSheet();
    }
    // Of a table these are its cells: what is set for the table is written into all of them.
    if (SdrTextObj* pText = DynCastSdrTextObj(&rObject))
    {
        for (sal_Int32 i = 0; i < pText->getTextCount(); ++i)
        {
            const SdrText* pOne = pText->getText(i);
            const OutlinerParaObject* pContent = pOne ? pOne->GetOutlinerParaObject() : nullptr;
            pState->maTexts.push_back(pContent ? std::optional(*pContent) : std::nullopt);
        }
    }
    if (auto pGraphic = dynamic_cast<const SdrGrafObj*>(&rObject))
    {
        pState->moGraphic.emplace(pGraphic->GetGraphicObject());
        pState->mbMirrored = pGraphic->IsMirrored();
    }
    if (auto pTable = dynamic_cast<const sdr::table::SdrTableObj*>(&rObject))
    {
        pState->maColumns = getSizes(pTable->getTable()->getColumns());
        pState->maRows = getSizes(pTable->getTable()->getRows());
    }
    pState->maPrompt = rObject.GetCustomPromptText();
    pState->maHyperlink = rObject.getHyperlink();
    rObject.GetGrabBagItem(pState->maGrabBag);
    pState->mbEmpty = rObject.IsEmptyPresObj();
    pState->mpUserCall = rObject.GetUserCall();
    pState->mpExtra = rObject.getSdrModelFromSdrObject().CreateUnoUndoExtra(rObject);

    pState->mpGeo = rObject.GetGeoData();
    rObject.TRGetBaseGeometry(pState->maMatrix, pState->maPolygon);
    pState->maSnapRect = rObject.GetSnapRect();
    pState->maLogicRect = rObject.GetLogicRect();
    if (auto pCaption = dynamic_cast<const SdrCaptionObj*>(&rObject))
        pState->maPoints.push_back(pCaption->GetTailPos());
    else
    {
        for (sal_uInt32 i = 0; i < rObject.GetPointCount(); ++i)
            pState->maPoints.push_back(rObject.GetPoint(i));
    }
    return pState;
}

bool SdrUndoUnoObject::isSame(const State& rOne, const State& rOther)
{
    const SdrObjGeoData& rOneGeo = *rOne.mpGeo;
    const SdrObjGeoData& rOtherGeo = *rOther.mpGeo;
    return rOne.moItems == rOther.moItems && rOne.mxStyle == rOther.mxStyle
           && rOne.maTexts == rOther.maTexts && rOne.mbEmpty == rOther.mbEmpty
           && rOne.moGraphic == rOther.moGraphic && rOne.mbMirrored == rOther.mbMirrored
           && rOne.maPrompt == rOther.maPrompt && rOne.maHyperlink == rOther.maHyperlink
           && rOne.maGrabBag == rOther.maGrabBag && rOne.mpUserCall == rOther.mpUserCall
           && isEqual(rOne.mpExtra.get(), rOther.mpExtra.get())
           && rOne.maColumns == rOther.maColumns && rOne.maRows == rOther.maRows
           && rOne.maMatrix == rOther.maMatrix && rOne.maPolygon == rOther.maPolygon
           && rOne.maSnapRect == rOther.maSnapRect && rOne.maLogicRect == rOther.maLogicRect
           && rOne.maPoints == rOther.maPoints && rOneGeo.mnLayerID == rOtherGeo.mnLayerID
           && rOneGeo.bMovProt == rOtherGeo.bMovProt && rOneGeo.bSizProt == rOtherGeo.bSizProt
           && rOneGeo.bNoPrint == rOtherGeo.bNoPrint && rOneGeo.mbVisible == rOtherGeo.mbVisible
           && hasSameGluePoints(rOneGeo, rOtherGeo) && hasSameConnections(rOneGeo, rOtherGeo)
           && std::equal(rOne.maChildren.begin(), rOne.maChildren.end(), rOther.maChildren.begin(),
                         rOther.maChildren.end(), [](const auto& rLeft, const auto& rRight) {
                             return rLeft.first == rRight.first
                                    && isSame(*rLeft.second, *rRight.second);
                         });
}

void SdrUndoUnoObject::setState(SdrObject& rObject, const State& rState)
{
    // The page or sheet must not follow the steps on the way, but has to be told again afterwards,
    // also when something fails.
    rObject.SetUserCall(nullptr);
    comphelper::ScopeGuard aUserCall([&] { rObject.SetUserCall(rState.mpUserCall); });

    for (const auto & [ rChild, rChildState ] : rState.maChildren)
        setState(*rChild, *rChildState);

    auto pTable = dynamic_cast<sdr::table::SdrTableObj*>(&rObject);
    if (rState.moItems)
    {
        SfxStyleSheet* pStyle = rState.mxStyle.get();
        if (rObject.GetStyleSheet() != pStyle)
        {
            SfxStyleSheetBasePool* pPool = rObject.getSdrModelFromSdrObject().GetStyleSheetPool();
            if (!pStyle || (pPool && pPool->Find(pStyle->GetName(), pStyle->GetFamily())))
                rObject.SetStyleSheet(pStyle, true);
        }
        // A table would write them into all of its cells; it gets them below.
        if (!pTable && rObject.GetMergedItemSet() != *rState.moItems)
        {
            sdr::properties::ItemChangeBroadcaster aItemChange(rObject);
            // One by one: all at once would lose the direction of the text and with it the size,
            // see SdrUndoAttrObj::Undo.
            const SfxItemSet aNow(rObject.GetMergedItemSet());
            for (SfxItemIter aIter(aNow); !aIter.IsAtEnd(); aIter.Next())
            {
                if (isWithout(*rState.moItems, aIter.GetCurWhich()))
                    rObject.ClearMergedItem(aIter.GetCurWhich());
            }
            rObject.SetMergedItemSet(*rState.moItems);
            rObject.GetProperties().BroadcastItemChange(aItemChange);
        }
    }

    rObject.SetEmptyPresObj(rState.mbEmpty);
    rObject.SetCustomPromptText(rState.maPrompt);
    if (SdrTextObj* pText = DynCastSdrTextObj(&rObject))
    {
        for (size_t i = 0; i < rState.maTexts.size(); ++i)
        {
            SdrText* pOne = pText->getText(i);
            if (!pOne)
                continue;
            const OutlinerParaObject* pNow = pOne->GetOutlinerParaObject();
            const std::optional<OutlinerParaObject>& rThen = rState.maTexts[i];
            if (pNow && rThen ? *pNow == *rThen : !pNow && !rThen)
                continue;
            pText->NbcSetOutlinerParaObjectForText(rThen, pOne);
            if (auto pCell = dynamic_cast<sdr::table::Cell*>(pOne))
                pCell->RenewText();
        }
        // Not getUnoShape: that would make one.
        const uno::Reference<drawing::XShape> xShape(rObject.getWeakUnoShape());
        if (auto pUnoText
            = dynamic_cast<SvxShapeText*>(comphelper::getFromUnoTunnel<SvxShape>(xShape)))
            pUnoText->RenewText();
    }

    if (auto pGraphic = dynamic_cast<SdrGrafObj*>(&rObject))
    {
        if (!(pGraphic->GetGraphicObject() == *rState.moGraphic))
            pGraphic->SetGraphicObject(*rState.moGraphic);
        pGraphic->SetMirrored(rState.mbMirrored);
    }
    rObject.setHyperlink(rState.maHyperlink);
    uno::Any aGrabBag;
    rObject.GetGrabBagItem(aGrabBag);
    if (aGrabBag != rState.maGrabBag)
        rObject.SetGrabBagItem(rState.maGrabBag);

    {
        if (pTable)
        {
            pTable->uno_lock();
            pTable->SetSkipChangeLayout(true);
        }
        comphelper::ScopeGuard aLayout([pTable] {
            if (pTable)
            {
                pTable->uno_unlock();
                pTable->SetSkipChangeLayout(false);
            }
        });
        if (pTable)
        {
            setSizes(pTable->getTable()->getColumns(), rState.maColumns);
            setSizes(pTable->getTable()->getRows(), rState.maRows);
        }
        rObject.SetGeoData(*rState.mpGeo);
        if (rState.moItems)
            setItemsDirect(rObject, *rState.moItems);
    }
    if (dynamic_cast<SdrRectObj*>(&rObject) || dynamic_cast<SdrObjCustomShape*>(&rObject))
    {
        // It has followed its text, but the size is known.
        if (rObject.GetLogicRect() != rState.maLogicRect)
            rObject.NbcSetLogicRect(rState.maLogicRect, /*bAdaptTextMinSize*/ false);
    }
    if (rState.mpExtra)
        rState.mpExtra->restore(rObject);
    aUserCall.dismiss();
    rObject.SetUserCall(rState.mpUserCall);
    rObject.ActionChanged();
    rObject.BroadcastObjectChange();
}

SdrUndoUnoObject::SdrUndoUnoObject(SdrObject& rObject)
    : SdrUndoObj(rObject)
    , mpUndo(getState(rObject))
{
}

SdrUndoUnoObject::~SdrUndoUnoObject() = default;

void SdrUndoUnoObject::Undo()
{
    ImpShowPageOfThisObject();
    mpRedo = getState(*mxObj);
    setState(*mxObj, *mpUndo);
}

void SdrUndoUnoObject::Redo()
{
    if (mpRedo)
        setState(*mxObj, *mpRedo);
    ImpShowPageOfThisObject();
}

OUString SdrUndoUnoObject::GetComment() const { return ImpGetDescriptionStr(STR_EditSetAttributes); }

bool SdrUndoUnoObject::isCurrent() const
{
    return mxObj->IsInserted() && isSame(*mpUndo, *getState(*mxObj));
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
