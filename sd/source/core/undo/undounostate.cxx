/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <undo/undounostate.hxx>

#include <com/sun/star/animations/XAnimateColor.hpp>
#include <com/sun/star/animations/XAnimateMotion.hpp>
#include <com/sun/star/animations/XAnimateTransform.hpp>
#include <com/sun/star/animations/XAnimationNode.hpp>
#include <com/sun/star/animations/XAudio.hpp>
#include <com/sun/star/animations/XCommand.hpp>
#include <com/sun/star/animations/XIterateContainer.hpp>
#include <com/sun/star/animations/XTransitionFilter.hpp>
#include <com/sun/star/beans/NamedValue.hpp>

#include <animations/animationnodehelper.hxx>
#include <CustomAnimationCloner.hxx>
#include <CustomAnimationEffect.hxx>
#include <anminfo.hxx>
#include <drawdoc.hxx>
#include <app.hrc>
#include <sdpage.hxx>
#include <sdresid.hxx>
#include <sdundo.hxx>
#include <stlsheet.hxx>
#include <strings.hrc>
#include <undo/undomanager.hxx>
#include <svl/hint.hxx>
#include <svl/itemset.hxx>
#include <svl/undo.hxx>
#include <sfx2/dispatch.hxx>
#include <sfx2/viewfrm.hxx>

#include <algorithm>
#include <optional>
#include <vector>

using namespace css;
using namespace css::animations;
using css::uno::Reference;
using css::uno::UNO_QUERY;

namespace sd
{
/** Has the friendship of SdPage that the setters are no substitute for: some change the objects too.

    A new member of SdPage that can be changed over UNO has to be added to State, getState, setState
    and isSame. Otherwise Undo does not bring it back, or a change of it alone leaves no step. */
class UndoUnoPage final : public SdUndoAction, public svx::UnoUndoState
{
public:
    UndoUnoPage(SdDrawDocument& rDocument, SdPage& rPage)
        : SdUndoAction(rDocument)
        , mxPage(&rPage)
        , mpUndo(getState(rPage))
    {
        SetComment(SdResId(STR_UNDO_SLIDE_PARAMS));
    }

    virtual void Undo() override
    {
        mpRedo = getState(*mxPage);
        setState(*mxPage, *mpUndo);
    }

    virtual void Redo() override
    {
        if (mpRedo)
            setState(*mxPage, *mpRedo);
    }

    virtual bool isCurrent() const override { return isSame(*mpUndo, *getState(*mxPage)); }

private:
    struct State
    {
        OUString maName;
        AutoLayout meAutoLayout;
        Size maSize;
        sal_Int32 maBorders[4];
        Orientation meOrientation;
        PresChange mePresChange;
        double mfTime;
        bool mbExcluded;
        bool mbSoundOn;
        bool mbLoopSound;
        bool mbStopSound;
        OUString maSoundFile;
        sal_Int16 mnTransitionType;
        sal_Int16 mnTransitionSubtype;
        bool mbTransitionDirection;
        sal_Int32 mnTransitionFadeColor;
        double mfTransitionDuration;
        OUString maFileName;
        OUString maBookmarkName;
        HeaderFooterSettings maHeaderFooter;
        OUString maLayoutName;
        rtl::Reference<SdrPage> mxMaster;
        SdrLayerIDSet maVisibleLayers;
        bool mbBackgroundFullSize;
        SfxItemSet maItems;
        std::shared_ptr<model::Theme> mpTheme;
        std::optional<SfxItemSet> moAttributes;
    };

    static std::unique_ptr<State> getState(SdPage& rPage)
    {
        const bool bMaster = rPage.TRG_HasMasterPage();
        std::unique_ptr<State> pState(new State{
            rPage.GetRealName(),
            rPage.meAutoLayout,
            rPage.GetSize(),
            { rPage.GetLeftBorder(), rPage.GetUpperBorder(), rPage.GetRightBorder(),
              rPage.GetLowerBorder() },
            rPage.GetOrientation(),
            rPage.mePresChange,
            rPage.mfTime,
            rPage.mbExcluded,
            rPage.mbSoundOn,
            rPage.mbLoopSound,
            rPage.mbStopSound,
            rPage.maSoundFile,
            rPage.mnTransitionType,
            rPage.mnTransitionSubtype,
            rPage.mbTransitionDirection,
            rPage.mnTransitionFadeColor,
            rPage.mfTransitionDuration,
            rPage.maFileName,
            rPage.maBookmarkName,
            rPage.maHeaderFooterSettings,
            rPage.maLayoutName,
            bMaster ? &rPage.TRG_GetMasterPage() : nullptr,
            bMaster ? rPage.TRG_GetMasterPageVisibleLayers() : SdrLayerIDSet(),
            rPage.IsBackgroundFullSize(),
            rPage.getSdrPageProperties().GetItemSet(),
            rPage.getSdrPageProperties().getTheme(),
            rPage.mpItems ? std::optional(*rPage.mpItems) : std::nullopt });
        return pState;
    }

    static void setState(SdPage& rPage, const State& rState)
    {
        const bool bNewName = rPage.GetRealName() != rState.maName;
        if (bNewName)
            rPage.SetName(rState.maName);
        // The objects have actions of their own.
        rPage.meAutoLayout = rState.meAutoLayout;
        rPage.SetSize(rState.maSize);
        rPage.SetBorder(rState.maBorders[0], rState.maBorders[1], rState.maBorders[2],
                        rState.maBorders[3]);
        rPage.SetOrientation(rState.meOrientation);
        rPage.mePresChange = rState.mePresChange;
        rPage.mfTime = rState.mfTime;
        rPage.mbExcluded = rState.mbExcluded;
        rPage.mbSoundOn = rState.mbSoundOn;
        rPage.mbLoopSound = rState.mbLoopSound;
        rPage.mbStopSound = rState.mbStopSound;
        rPage.maSoundFile = rState.maSoundFile;
        rPage.mnTransitionType = rState.mnTransitionType;
        rPage.mnTransitionSubtype = rState.mnTransitionSubtype;
        rPage.mbTransitionDirection = rState.mbTransitionDirection;
        rPage.mnTransitionFadeColor = rState.mnTransitionFadeColor;
        rPage.mfTransitionDuration = rState.mfTransitionDuration;
        if (rPage.maFileName != rState.maFileName || rPage.maBookmarkName != rState.maBookmarkName)
        {
            rPage.DisconnectLink();
            rPage.maFileName = rState.maFileName;
            rPage.maBookmarkName = rState.maBookmarkName;
            rPage.ConnectLink();
        }

        SdrPage* pMaster = rPage.TRG_HasMasterPage() ? &rPage.TRG_GetMasterPage() : nullptr;
        if (pMaster != rState.mxMaster.get())
        {
            rPage.TRG_ClearMasterPage();
            if (rState.mxMaster)
                rPage.TRG_SetMasterPage(*rState.mxMaster);
        }
        if (rState.mxMaster && rPage.TRG_GetMasterPageVisibleLayers() != rState.maVisibleLayers)
            rPage.TRG_SetMasterPageVisibleLayers(rState.maVisibleLayers);
        rPage.maLayoutName = rState.maLayoutName;
        if (!(rPage.maHeaderFooterSettings == rState.maHeaderFooter))
            rPage.setHeaderFooterSettings(rState.maHeaderFooter);

        rPage.SetBackgroundFullSize(rState.mbBackgroundFullSize);
        SdrPageProperties& rProperties = rPage.getSdrPageProperties();
        if (rProperties.GetItemSet() != rState.maItems)
        {
            rProperties.ClearItem();
            rProperties.PutItemSet(rState.maItems);
        }
        if (rProperties.getTheme() != rState.mpTheme)
            rProperties.setTheme(rState.mpTheme);
        rPage.mpItems = rState.moAttributes ? std::make_unique<SfxItemSet>(*rState.moAttributes) : nullptr;

        rPage.ActionChanged();
        if (bNewName)
        {
            // Shows the names of the pages anew, like ModifyPageUndoAction.
            if (SfxViewFrame* pFrame = SfxViewFrame::Current())
                pFrame->GetDispatcher()->Execute(SID_SWITCHPAGE,
                                                 SfxCallMode::ASYNCHRON | SfxCallMode::RECORD);
        }
    }

    static bool isSame(const State& rOne, const State& rOther)
    {
        return rOne.maName == rOther.maName && rOne.meAutoLayout == rOther.meAutoLayout
               && rOne.maSize == rOther.maSize
               && std::equal(std::begin(rOne.maBorders), std::end(rOne.maBorders),
                             std::begin(rOther.maBorders))
               && rOne.meOrientation == rOther.meOrientation
               && rOne.mePresChange == rOther.mePresChange && rOne.mfTime == rOther.mfTime
               && rOne.mbExcluded == rOther.mbExcluded && rOne.mbSoundOn == rOther.mbSoundOn
               && rOne.mbLoopSound == rOther.mbLoopSound && rOne.mbStopSound == rOther.mbStopSound
               && rOne.maSoundFile == rOther.maSoundFile
               && rOne.mnTransitionType == rOther.mnTransitionType
               && rOne.mnTransitionSubtype == rOther.mnTransitionSubtype
               && rOne.mbTransitionDirection == rOther.mbTransitionDirection
               && rOne.mnTransitionFadeColor == rOther.mnTransitionFadeColor
               && rOne.mfTransitionDuration == rOther.mfTransitionDuration
               && rOne.maFileName == rOther.maFileName
               && rOne.maBookmarkName == rOther.maBookmarkName
               && rOne.maHeaderFooter == rOther.maHeaderFooter
               && rOne.maLayoutName == rOther.maLayoutName && rOne.mxMaster == rOther.mxMaster
               && !(rOne.maVisibleLayers != rOther.maVisibleLayers)
               && rOne.mbBackgroundFullSize == rOther.mbBackgroundFullSize
               && rOne.maItems == rOther.maItems && rOne.mpTheme == rOther.mpTheme
               && rOne.moAttributes == rOther.moAttributes;
    }

    rtl::Reference<SdPage> mxPage;
    std::unique_ptr<State> mpUndo;
    std::unique_ptr<State> mpRedo;
};

namespace
{
/// Whether both nodes are of one kind and agree in what that kind adds to a node.
template <class Interface, class Compare>
bool isSameAs(const Reference<XAnimationNode>& rOne, const Reference<XAnimationNode>& rOther,
              const Compare& rCompare)
{
    const Reference<Interface> xOne(rOne, UNO_QUERY);
    const Reference<Interface> xOther(rOther, UNO_QUERY);
    return xOne.is() == xOther.is() && (!xOne.is() || rCompare(*xOne, *xOther));
}

typedef std::vector<Reference<XAnimationNode>> Nodes;

/// The user data may tell of another node; that is the same one if it has the same place.
bool isSameUserData(const uno::Sequence<beans::NamedValue>& rOne, const Nodes& rOneNodes,
                    const uno::Sequence<beans::NamedValue>& rOther, const Nodes& rOtherNodes)
{
    const auto getPlace = [](const Nodes& rNodes, const Reference<XAnimationNode>& rNode) {
        return std::find(rNodes.begin(), rNodes.end(), rNode) - rNodes.begin();
    };
    return std::equal(
        rOne.begin(), rOne.end(), rOther.begin(), rOther.end(),
        [&](const beans::NamedValue& rLeft, const beans::NamedValue& rRight) {
            const Reference<XAnimationNode> xLeft(rLeft.Value, UNO_QUERY);
            const Reference<XAnimationNode> xRight(rRight.Value, UNO_QUERY);
            return rLeft.Name == rRight.Name
                   && (xLeft.is() && xRight.is()
                           ? getPlace(rOneNodes, xLeft) == getPlace(rOtherNodes, xRight)
                           : rLeft.Value == rRight.Value);
        });
}

/// Without the nodes inside of them.
bool isSameNode(const Reference<XAnimationNode>& rOne, const Nodes& rOneNodes,
                const Reference<XAnimationNode>& rOther, const Nodes& rOtherNodes)
{
    XAnimationNode& a = *rOne;
    XAnimationNode& b = *rOther;
    if (a.getType() != b.getType() || a.getBegin() != b.getBegin()
        || a.getDuration() != b.getDuration() || a.getEnd() != b.getEnd()
        || a.getEndSync() != b.getEndSync() || a.getRepeatCount() != b.getRepeatCount()
        || a.getRepeatDuration() != b.getRepeatDuration() || a.getFill() != b.getFill()
        || a.getFillDefault() != b.getFillDefault() || a.getRestart() != b.getRestart()
        || a.getRestartDefault() != b.getRestartDefault()
        || a.getAcceleration() != b.getAcceleration() || a.getDecelerate() != b.getDecelerate()
        || a.getAutoReverse() != b.getAutoReverse()
        || !isSameUserData(a.getUserData(), rOneNodes, b.getUserData(), rOtherNodes))
        return false;
    if (!isSameAs<XAnimate>(rOne, rOther, [](XAnimate& c, XAnimate& d) {
            return c.getTarget() == d.getTarget() && c.getSubItem() == d.getSubItem()
                   && c.getAttributeName() == d.getAttributeName()
                   && c.getValues() == d.getValues() && c.getKeyTimes() == d.getKeyTimes()
                   && c.getValueType() == d.getValueType() && c.getCalcMode() == d.getCalcMode()
                   && c.getAccumulate() == d.getAccumulate() && c.getAdditive() == d.getAdditive()
                   && c.getFrom() == d.getFrom() && c.getTo() == d.getTo()
                   && c.getBy() == d.getBy() && c.getTimeFilter() == d.getTimeFilter()
                   && c.getFormula() == d.getFormula();
        }))
        return false;
    return isSameAs<XAnimateColor>(rOne, rOther,
                                   [](XAnimateColor& c, XAnimateColor& d) {
                                       return c.getColorInterpolation() == d.getColorInterpolation()
                                              && c.getDirection() == d.getDirection();
                                   })
           && isSameAs<XAnimateMotion>(rOne, rOther,
                                       [](XAnimateMotion& c, XAnimateMotion& d) {
                                           return c.getPath() == d.getPath()
                                                  && c.getOrigin() == d.getOrigin();
                                       })
           && isSameAs<XAnimateTransform>(rOne, rOther,
                                          [](XAnimateTransform& c, XAnimateTransform& d) {
                                              return c.getTransformType() == d.getTransformType();
                                          })
           && isSameAs<XTransitionFilter>(rOne, rOther,
                                          [](XTransitionFilter& c, XTransitionFilter& d) {
                                              return c.getTransition() == d.getTransition()
                                                     && c.getSubtype() == d.getSubtype()
                                                     && c.getMode() == d.getMode()
                                                     && c.getDirection() == d.getDirection()
                                                     && c.getFadeColor() == d.getFadeColor();
                                          })
           && isSameAs<XAudio>(rOne, rOther,
                               [](XAudio& c, XAudio& d) {
                                   return c.getSource() == d.getSource()
                                          && c.getVolume() == d.getVolume()
                                          && c.getHideDuringShow() == d.getHideDuringShow()
                                          && c.getNarration() == d.getNarration();
                               })
           && isSameAs<XCommand>(rOne, rOther,
                                 [](XCommand& c, XCommand& d) {
                                     return c.getTarget() == d.getTarget()
                                            && c.getCommand() == d.getCommand()
                                            && c.getParameter() == d.getParameter();
                                 })
           && isSameAs<XIterateContainer>(rOne, rOther, [](XIterateContainer& c,
                                                           XIterateContainer& d) {
                 return c.getTarget() == d.getTarget() && c.getSubItem() == d.getSubItem()
                        && c.getIterateType() == d.getIterateType()
                        && c.getIterateInterval() == d.getIterateInterval();
             });
}

bool isSameTree(const Reference<XAnimationNode>& rOne, const Reference<XAnimationNode>& rOther)
{
    if (!rOne.is() || !rOther.is())
        return rOne.is() == rOther.is();
    Nodes aOne;
    Nodes aOther;
    anim::create_deep_vector(rOne, aOne);
    anim::create_deep_vector(rOther, aOther);
    // Nodes in one order, of the same types and with as many inside, are the same tree.
    const auto countInside = [](const Reference<XAnimationNode>& rNode) {
        Nodes aInside;
        anim::create_deep_vector(rNode, aInside);
        return aInside.size();
    };
    return std::equal(aOne.begin(), aOne.end(), aOther.begin(), aOther.end(),
                      [&](const Reference<XAnimationNode>& rLeft,
                          const Reference<XAnimationNode>& rRight) {
                          return countInside(rLeft) == countInside(rRight)
                                 && isSameNode(rLeft, aOne, rRight, aOther);
                      });
}

class UndoUnoAnimation final : public SdUndoAction, public svx::UnoUndoState
{
public:
    UndoUnoAnimation(SdDrawDocument& rDocument, SdPage& rPage)
        : SdUndoAction(rDocument)
        , mxPage(&rPage)
        , mxUndo(getTree(rPage))
    {
        SetComment(SdResId(STR_UNDO_ANIMATION));
    }

    virtual void Undo() override
    {
        mxRedo = getTree(*mxPage);
        mxPage->setAnimationNode(sd::Clone(mxUndo));
    }

    virtual void Redo() override
    {
        if (mxRedo.is())
            mxPage->setAnimationNode(sd::Clone(mxRedo));
    }

    virtual bool isCurrent() const override { return isSameTree(mxUndo, getTree(*mxPage)); }

private:
    static Reference<XAnimationNode> getTree(SdPage& rPage)
    {
        // The effects reach the tree with a delay, unless the sequence is asked for its root.
        rPage.getMainSequence()->getRootNode();
        return sd::Clone(rPage.getAnimationNode());
    }

    rtl::Reference<SdPage> mxPage;
    Reference<XAnimationNode> mxUndo;
    Reference<XAnimationNode> mxRedo;
};

class UndoUnoStyle final : public SdUndoAction, public svx::UnoUndoState
{
public:
    UndoUnoStyle(SdDrawDocument& rDocument, SdStyleSheet& rStyle)
        : SdUndoAction(rDocument)
        , mxStyle(&rStyle)
        , maUndo(rStyle.GetItemSet())
    {
        SetComment(SdResId(STR_UNDO_CHANGE_PRES_OBJECT).replaceFirst("$", rStyle.GetName()));
    }

    virtual void Undo() override
    {
        moRedo.emplace(mxStyle->GetItemSet());
        setItems(maUndo);
    }

    virtual void Redo() override
    {
        if (moRedo)
            setItems(*moRedo);
    }

    virtual bool isCurrent() const override { return mxStyle->GetItemSet() == maUndo; }

private:
    void setItems(const SfxItemSet& rItems)
    {
        mxStyle->GetItemSet().Set(rItems, false);
        SdStyleSheet* pReal = mxStyle->GetFamily() == SfxStyleFamily::Pseudo
                                  ? mxStyle->GetRealStyleSheet()
                                  : mxStyle.get();
        if (pReal)
            pReal->Broadcast(SfxHint(SfxHintId::DataChanged));
    }

    rtl::Reference<SdStyleSheet> mxStyle;
    SfxItemSet maUndo;
    std::optional<SfxItemSet> moRedo;
};

/// The action at a mouse click, with its target.
class ExtraInteraction final : public svx::UnoUndoExtra
{
public:
    explicit ExtraInteraction(SdrObject& rObject)
    {
        if (const SdAnimationInfo* pInfo = SdDrawDocument::GetAnimationInfo(&rObject))
            mpInfo.reset(new SdAnimationInfo(*pInfo, rObject));
    }

    virtual void restore(SdrObject& rObject) const override
    {
        SdAnimationInfo* pNow = SdDrawDocument::GetAnimationInfo(&rObject);
        if (isSame(pNow, mpInfo.get()))
            return;
        // Belongs to the list of placeholders of the page.
        const PresObjKind eKind = pNow ? pNow->mePresObjKind : PresObjKind::NONE;
        for (sal_uInt16 i = rObject.GetUserDataCount(); i-- > 0;)
        {
            if (rObject.GetUserData(i) == pNow)
                rObject.DeleteUserData(i);
        }
        if (mpInfo || eKind != PresObjKind::NONE)
        {
            std::unique_ptr<SdAnimationInfo> pInfo(mpInfo ? new SdAnimationInfo(*mpInfo, rObject)
                                                          : new SdAnimationInfo(rObject));
            pInfo->mePresObjKind = eKind;
            rObject.AppendUserData(std::move(pInfo));
        }
    }

    virtual bool isEqual(const svx::UnoUndoExtra& rOther) const override
    {
        return isSame(mpInfo.get(), static_cast<const ExtraInteraction&>(rOther).mpInfo.get());
    }

private:
    static bool isSame(const SdAnimationInfo* pOne, const SdAnimationInfo* pOther)
    {
        if (!pOne || !pOther)
            return pOne == pOther;
        return pOne->mbActive == pOther->mbActive
               && pOne->mbIsMovie == pOther->mbIsMovie && pOne->maSoundFile == pOther->maSoundFile
               && pOne->mbSoundOn == pOther->mbSoundOn && pOne->mbPlayFull == pOther->mbPlayFull
               && pOne->meClickAction == pOther->meClickAction && pOne->mnVerb == pOther->mnVerb
               && pOne->meSecondEffect == pOther->meSecondEffect
               && pOne->meSecondSpeed == pOther->meSecondSpeed
               && pOne->maSecondSoundFile == pOther->maSecondSoundFile
               && pOne->mbSecondSoundOn == pOther->mbSecondSoundOn
               && pOne->mbSecondPlayFull == pOther->mbSecondPlayFull
               && pOne->GetBookmark() == pOther->GetBookmark();
    }

    std::unique_ptr<SdAnimationInfo> mpInfo;
};
}

namespace unoundo
{
void pageChanges(SdPage& rPage)
{
    auto& rDocument = static_cast<SdDrawDocument&>(rPage.getSdrModelFromSdrPage());
    if (auto pRecorder = svx::UnoUndoRecorder::get(rDocument))
        pRecorder->once(&rPage, [&rDocument, &rPage] {
            rDocument.GetUndoManager()->AddUndoAction(
                std::make_unique<UndoUnoPage>(rDocument, rPage));
        });
}

void layoutChanges(SdPage& rPage)
{
    pageChanges(rPage);
    if (auto pRecorder = svx::UnoUndoRecorder::get(rPage.getSdrModelFromSdrPage()))
    {
        // The actions that Impress adds itself do not bring back the columns of a table.
        for (const rtl::Reference<SdrObject>& rObject : rPage)
            pRecorder->objectChanges(*rObject);
    }
}

void allPagesChange(SdDrawDocument& rDocument, const SdPage& rPage)
{
    const PageKind eKind = rPage.GetPageKind();
    for (sal_uInt16 i = 0; i < rDocument.GetMasterSdPageCount(eKind); ++i)
        pageChanges(*rDocument.GetMasterSdPage(i, eKind));
    for (sal_uInt16 i = 0; i < rDocument.GetSdPageCount(eKind); ++i)
        pageChanges(*rDocument.GetSdPage(i, eKind));
}

void animationChanges(SdPage& rPage)
{
    auto& rDocument = static_cast<SdDrawDocument&>(rPage.getSdrModelFromSdrPage());
    if (rDocument.GetDocumentType() != DocumentType::Impress)
        return;
    if (auto pRecorder = svx::UnoUndoRecorder::get(rDocument))
        // The page itself stands for its properties.
        pRecorder->once(&rPage.GetPresentationShapeList(), [&rDocument, &rPage] {
            rDocument.GetUndoManager()->AddUndoAction(
                std::make_unique<UndoUnoAnimation>(rDocument, rPage));
        });
}

void styleChanges(SdStyleSheet& rStyle)
{
    auto pPool = dynamic_cast<SdStyleSheetPool*>(rStyle.GetPool());
    SdDrawDocument* pDocument = pPool ? pPool->GetDoc() : nullptr;
    if (!pDocument)
        return;
    if (auto pRecorder = svx::UnoUndoRecorder::get(*pDocument))
        pRecorder->once(&rStyle, [pDocument, &rStyle] {
            pDocument->GetUndoManager()->AddUndoAction(
                std::make_unique<UndoUnoStyle>(*pDocument, rStyle));
        });
}

void pageInserted(SdPage& rPage)
{
    SdrModel& rModel = rPage.getSdrModelFromSdrPage();
    if (svx::UnoUndoRecorder::get(rModel))
        rModel.AddUndo(rModel.GetSdrUndoFactory().CreateUndoNewPage(rPage));
}
}
}

std::unique_ptr<svx::UnoUndoExtra> SdDrawDocument::CreateUnoUndoExtra(SdrObject& rObject) const
{
    return std::make_unique<sd::ExtraInteraction>(rObject);
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
