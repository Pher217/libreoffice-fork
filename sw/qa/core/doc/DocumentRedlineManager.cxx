/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <swmodeltestbase.hxx>

#include <com/sun/star/frame/XModel.hpp>
#include <com/sun/star/text/TextContentAnchorType.hpp>
#include <com/sun/star/text/XTextDocument.hpp>
#include <com/sun/star/text/XTextFrame.hpp>
#include <com/sun/star/text/XTextSectionsSupplier.hpp>
#include <com/sun/star/text/XTextTable.hpp>
#include <com/sun/star/text/XTextTablesSupplier.hpp>
#include <com/sun/star/text/XTextViewCursorSupplier.hpp>

#include <editeng/adjustitem.hxx>
#include <editeng/formatbreakitem.hxx>
#include <editeng/wghtitem.hxx>
#include <comphelper/scopeguard.hxx>
#include <comphelper/propertyvalue.hxx>
#include <svl/itemiter.hxx>

#include <IDocumentContentOperations.hxx>
#include <IDocumentRedlineAccess.hxx>
#include <IDocumentUndoRedo.hxx>
#include <docsh.hxx>
#include <redline.hxx>
#include <view.hxx>
#include <wrtsh.hxx>
#include <viewopt.hxx>
#include <paratr.hxx>
#include <hintids.hxx>
#include <swmodule.hxx>
#include <strings.hrc>
#include <fchrfmt.hxx>
#include <ndtxt.hxx>
#include <itabenum.hxx>
#include <swmodule.hxx>

namespace
{
/// Covers sw/source/core/doc/DocumentRedlineManager.cxx fixes.
class Test : public SwModelTestBase
{
public:
    Test()
        : SwModelTestBase(u"/sw/qa/core/doc/data/"_ustr)
    {
    }
};

CPPUNIT_TEST_FIXTURE(Test, testRedlineIns)
{
    // Given a document with an insert redline:
    createSwDoc("ins.docx");

    // When selecting BBB (a subset of the insert) and marking that as bold:
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 3, /*bBasicCall=*/false);
    pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/true, 3, /*bBasicCall=*/false);
    SwView& rView = pWrtShell->GetView();
    {
        SvxWeightItem aWeightItem(WEIGHT_BOLD, RES_CHRATR_WEIGHT);
        SfxItemSetFixed<RES_CHRATR_BEGIN, RES_CHRATR_END> aSet(rView.GetPool());
        aSet.Put(aWeightItem);
        pWrtShell->SetAttrSet(aSet);
    }

    // Then make sure BBB is covered by an insert-then-format redline:
    SwDoc* pDoc = getSwDocShell()->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    {
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: 1
        // - Actual  : 3
        // i.e. no redline was created for the format change.
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[0]->GetType());
        const SwRedlineData& rRedlineData1 = rRedlines[1]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData1.GetType());
        CPPUNIT_ASSERT(rRedlineData1.Next());
        const SwRedlineData& rInnerRedlineData = *rRedlineData1.Next();
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rInnerRedlineData.GetType());
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[2]->GetType());
    }

    // And when undoing:
    pWrtShell->Undo();

    // Then make sure we again have a single insert that covers all text:
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 2
    // i.e. the insert redline of BBB was lost on undo.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[0]->GetType());
    CPPUNIT_ASSERT_EQUAL(u"AAABBBCCC"_ustr, rRedlines[0]->GetText());

    // And when redoing:
    pWrtShell->Redo();

    // Then make sure we get <ins>AAA<format>BBB</format>CCC</ins>:
    {
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[0]->GetType());
        const SwRedlineData& rRedlineData1 = rRedlines[1]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData1.GetType());
        // Without the accompanying fix in place, this test would have failed, the "format" redline
        // has no underlying "insert" redline.
        CPPUNIT_ASSERT(rRedlineData1.Next());
        const SwRedlineData& rInnerRedlineData = *rRedlineData1.Next();
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rInnerRedlineData.GetType());
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[2]->GetType());
    }
}

CPPUNIT_TEST_FIXTURE(Test, testInsThenFormatSelf)
{
    // Given a document with <ins>A<format>B</format>C</ins> redlines, created by Alice:
    createSwDoc("ins-then-format-self.docx");
    SwModule* pModule = SwModule::get();
    pModule->SetRedlineAuthor("Alice");
    comphelper::ScopeGuard g(
        [pModule] { pModule->SetRedlineAuthor(SwResId(STR_REDLINE_UNKNOWN_AUTHOR)); });
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->SttEndDoc(/*bStt=*/false);
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());
    pWrtShell->DelLeft();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(2), rRedlines.size());

    // When deleting B:
    pWrtShell->DelLeft();

    // Then make sure that B is removed from the document (since this is a self-insert):
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 2
    // i.e. a delete was created instead of removing the insert.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
}

CPPUNIT_TEST_FIXTURE(Test, testFormatRedlineRecordOldCharStyle)
{
    // Given a document with one char style applied + redline record on:
    createSwDoc();
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->Insert(u"x"_ustr);
    pWrtShell->SelAll();
    uno::Sequence<beans::PropertyValue> aPropertyValues = {
        comphelper::makePropertyValue(u"Style"_ustr, uno::Any(u"Emphasis"_ustr)),
        comphelper::makePropertyValue(u"FamilyName"_ustr, uno::Any(u"CharacterStyles"_ustr)),
    };
    dispatchCommand(mxComponent, u".uno:StyleApply"_ustr, aPropertyValues);
    pDocShell->SetChangeRecording(true);

    // When changing to a second char style:
    aPropertyValues = {
        comphelper::makePropertyValue(u"Style"_ustr, uno::Any(u"Strong Emphasis"_ustr)),
        comphelper::makePropertyValue(u"FamilyName"_ustr, uno::Any(u"CharacterStyles"_ustr)),
    };
    dispatchCommand(mxComponent, u".uno:StyleApply"_ustr, aPropertyValues);

    // Then make sure the redline refers to the old char style and just to that:
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    const SwRangeRedline& rRedline = *rRedlines[0];
    CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedline.GetType());
    auto pExtraData = dynamic_cast<const SwRedlineExtraData_FormatColl*>(rRedline.GetExtraData());
    CPPUNIT_ASSERT(pExtraData);
    std::shared_ptr<SfxItemSet> pRedlineSet = pExtraData->GetItemSet();
    CPPUNIT_ASSERT(pRedlineSet);
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 5
    // i.e. more than just the char style change was recorded, which was unexpected.
    CPPUNIT_ASSERT_EQUAL(static_cast<sal_uInt16>(1), pRedlineSet->Count());
    const SwFormatCharFormat& rOldCharFormat = pRedlineSet->Get(RES_TXTATR_CHARFMT);
    CPPUNIT_ASSERT_EQUAL(u"Emphasis"_ustr, rOldCharFormat.GetCharFormat()->GetName().toString());
}

CPPUNIT_TEST_FIXTURE(Test, testDelThenFormatDirect)
{
    // Given a document with a delete redline, part of it has a format redline on top:
    createSwDoc("del-then-format.docx");

    // When "directly" accepting the delete-then-format redline:
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->AcceptRedline(1, /*bDirect=*/true);

    // Then make sure that the format gets accepted, and the delete redline is kept:
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    {
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: 1
        // - Actual  : 0
        // i.e. when ignoring the "direct" parameter, the delete redline was accepted instead of the
        // format one.
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());

        // After first char inside the redline: bold.
        pWrtShell->SttEndDoc(/*bStt=*/true);
        pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 4, /*bBasicCall=*/false);
        SfxItemSetFixed<RES_CHRATR_WEIGHT, RES_CHRATR_WEIGHT> aSet(pDoc->GetAttrPool());
        pWrtShell->GetCurAttr(aSet);
        const SvxWeightItem& rWeightItem = aSet.Get(RES_CHRATR_WEIGHT);
        CPPUNIT_ASSERT_EQUAL(WEIGHT_BOLD, rWeightItem.GetValue());
    }

    // And given an undo, so we can redo:
    pWrtShell->Undo();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());

    // When doing the same again via redo:
    pWrtShell->Redo();

    // Then make sure we again have a single large delete:
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 2
    // i.e. instead of a large delete redline, we have 2 small ones for AAA and CCC only.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());

    // And given a reset state:
    pWrtShell->Undo();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());

    // When "directly" rejecting the delete-then-format redline:
    pWrtShell->RejectRedline(1, /*bDirect=*/true);

    // Then make sure that the format gets rejected and the delete redline is kept:
    {
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: 1 (delete)
        // - Actual  : 2 (format)
        // i.e. the delete redline was rejected and format remained, not the other way around.
        CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());

        // After first char inside the redline: not bold anymore.
        pWrtShell->SttEndDoc(/*bStt=*/true);
        pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 4, /*bBasicCall=*/false);
        SfxItemSetFixed<RES_CHRATR_WEIGHT, RES_CHRATR_WEIGHT> aSet(pDoc->GetAttrPool());
        pWrtShell->GetCurAttr(aSet);
        const SvxWeightItem& rWeightItem = aSet.Get(RES_CHRATR_WEIGHT);
        CPPUNIT_ASSERT_EQUAL(WEIGHT_NORMAL, rWeightItem.GetValue());
    }

    // And given an undo:
    pWrtShell->Undo();

    // When redoing:
    pWrtShell->Redo();

    // Then make sure that we only get a single big delete redline:
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 3
    // i.e. we got <del>AAA</del><format>BBB</format><del>CCC</del> instead of one big delete
    // redline.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
}

CPPUNIT_TEST_FIXTURE(Test, testInsThenFormatDirect)
{
    // Given a document with an insert redline, part of it has a format redline on top:
    createSwDoc("ins-then-format.docx");

    // When "directly" accepting the insert-then-format redline:
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->AcceptRedline(1, /*bDirect=*/true);

    // Then make sure that the format gets accepted, and the insert redline is kept:
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    {
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: 1
        // - Actual  : 3
        // i.e. the accept didn't do anything in direct mode.
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());

        // After first char inside the redline: bold.
        pWrtShell->SttEndDoc(/*bStt=*/true);
        pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 4, /*bBasicCall=*/false);
        SfxItemSetFixed<RES_CHRATR_WEIGHT, RES_CHRATR_WEIGHT> aSet(pDoc->GetAttrPool());
        pWrtShell->GetCurAttr(aSet);
        const SvxWeightItem& rWeightItem = aSet.Get(RES_CHRATR_WEIGHT);
        CPPUNIT_ASSERT_EQUAL(WEIGHT_BOLD, rWeightItem.GetValue());
    }

    // And given an undo, so we can redo:
    pWrtShell->Undo();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());

    // When doing the same again via redo:
    pWrtShell->Redo();

    // Then make sure we again have a single large insert:
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 3
    // i.e. redo was broken, the middle part was a format redline instead of an insert redline.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());

    // And given a reset state:
    pWrtShell->Undo();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());

    // When "directly" rejecting the insert-then-format redline:
    pWrtShell->RejectRedline(1, /*bDirect=*/true);

    // Then make sure that the format gets rejected and the insert redline is kept:
    {
        SwTextNode* pTextNode = pWrtShell->GetCursor()->GetPointNode().GetTextNode();
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: AAABBBCCC
        // - Actual  : AAACCC
        // i.e. the insert was rejected, not the format.
        CPPUNIT_ASSERT_EQUAL(u"AAABBBCCC"_ustr, pTextNode->GetText());
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());

        // After first char inside the redline: not bold anymore.
        pWrtShell->SttEndDoc(/*bStt=*/true);
        pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 4, /*bBasicCall=*/false);
        SfxItemSetFixed<RES_CHRATR_WEIGHT, RES_CHRATR_WEIGHT> aSet(pDoc->GetAttrPool());
        pWrtShell->GetCurAttr(aSet);
        const SvxWeightItem& rWeightItem = aSet.Get(RES_CHRATR_WEIGHT);
        CPPUNIT_ASSERT_EQUAL(WEIGHT_NORMAL, rWeightItem.GetValue());
    }

    // And given an undo:
    pWrtShell->Undo();

    // When redoing:
    pWrtShell->Redo();

    // Then make sure that we only get a single big insert redline:
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 1
    // - Actual  : 2
    // i.e. we got <ins>AAA</ins>BBB<ins>CCC</ins> instead of one big insert.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
}

CPPUNIT_TEST_FIXTURE(Test, testDelThenFormatOwn)
{
    // Given a document with an overlapping delete and format redline:
    // When importing that document:
    createSwDoc("del-then-format-own.docx");

    // Then make sure that the overlap part is not lost, instead it's represented with an
    // SwRangeRedline with 2 SwRedlineData members:
    SwDocShell* pDocShell = getSwDocShell();
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 3
    // - Actual  : 2
    // i.e. the document had a format and a delete redline, but part of the format was lost.
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());
    {
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());
    }
    {
        // Overlap: both format and delete is tracked, so reject removes all boldness from the
        // document.
        const SwRedlineData& rRedlineData = rRedlines[1]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData.GetType());
        CPPUNIT_ASSERT(rRedlineData.Next());
        const SwRedlineData& rRedlineData2 = rRedlines[1]->GetRedlineData(1);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlineData2.GetType());
        CPPUNIT_ASSERT(!rRedlineData2.Next());
    }
    {
        const SwRedlineData& rRedlineData = rRedlines[2]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());
    }
}

CPPUNIT_TEST_FIXTURE(Test, testFormatThenDel)
{
    // Given an "AAA <format>BBB CCC DDD</format> EEE" document:
    createSwDoc("fmt.docx");
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->SttEndDoc(/*bStt=*/true);
    // Skip "AAA BBB ".
    pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/false, 8, /*bBasicCall=*/false);
    // Select "CCC".
    pWrtShell->Right(SwCursorSkipMode::Chars, /*bSelect=*/true, 3, /*bBasicCall=*/false);

    // When deleting CCC:
    pWrtShell->DelLeft();

    // Then make sure the resulting new "delete" redline still tracks formatting:
    SwDoc* pDoc = pDocShell->GetDoc();
    IDocumentRedlineAccess& rIDRA = pDoc->getIDocumentRedlineAccess();
    SwRedlineTable& rRedlines = rIDRA.GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rRedlines.size());
    {
        const SwRedlineData& rRedlineData = rRedlines[0]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());
    }
    {
        const SwRedlineData& rRedlineData = rRedlines[1]->GetRedlineData(0);
        // Without the accompanying fix in place, this test would have failed with:
        // - Expected: 2 (Format)
        // - Actual  : 1 (Delete)
        // i.e. the middle redline was just "delete", not "format-on-delete", so formatting remained
        // in the document after reject-all.
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData.GetType());
        CPPUNIT_ASSERT(rRedlineData.Next());
        const SwRedlineData& rRedlineData2 = rRedlines[1]->GetRedlineData(1);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlineData2.GetType());
        CPPUNIT_ASSERT(!rRedlineData2.Next());
    }
    {
        const SwRedlineData& rRedlineData = rRedlines[2]->GetRedlineData(0);
        CPPUNIT_ASSERT_EQUAL(RedlineType::Format, rRedlineData.GetType());
        CPPUNIT_ASSERT(!rRedlineData.Next());
    }
}

CPPUNIT_TEST_FIXTURE(Test, testRejectInsertedSectionAtDocEnd)
{
    // GIVEN a document that ends with a section, which was inserted while recording changes:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"First"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"Last"_ustr);
    SwDoc* pDoc = getSwDocShell()->GetDoc();
    const SwNodeOffset nNodes = pDoc->GetNodes().Count();
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextContent> xSection(
        xFactory->createInstance(u"com.sun.star.text.TextSection"_ustr), uno::UNO_QUERY);
    uno::Reference<text::XTextDocument> xTextDocument(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XText> xText = xTextDocument->getText();
    xText->insertTextContent(xText->createTextCursorByRange(xText->getEnd()), xSection,
                             /*bAbsorb=*/false);
    uno::Reference<text::XTextSectionsSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<container::XIndexAccess> xSections(xSupplier->getTextSections(), uno::UNO_QUERY);
    SwRedlineTable& rRedlines = pDoc->getIDocumentRedlineAccess().GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    CPPUNIT_ASSERT(rRedlines[0]->Start()->GetNode().IsSectionNode());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), xSections->getCount());
    // The cursor is inside the section:
    pWrtShell->SttEndDoc(/*bStt=*/false);

    // WHEN all changes are rejected:
    // Without the accompanying fix in place, this test would have crashed here.
    dispatchCommand(mxComponent, u".uno:RejectAllTrackedChanges"_ustr, {});

    // THEN the section is gone, and the text before it is unchanged:
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(0), rRedlines.size());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(nNodes, pDoc->GetNodes().Count());
    CPPUNIT_ASSERT_EQUAL(2, getParagraphs());
    CPPUNIT_ASSERT_EQUAL(u"First"_ustr, getParagraph(1)->getString());
    CPPUNIT_ASSERT_EQUAL(u"Last"_ustr, getParagraph(2)->getString());
    CPPUNIT_ASSERT(pWrtShell->GetCursor()->GetPointNode().IsContentNode());

    // AND that can be undone and redone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(nNodes, pDoc->GetNodes().Count());
}

CPPUNIT_TEST_FIXTURE(Test, testRejectInsertedSectionAtCellEnd)
{
    // GIVEN a table cell that ends with a section, which was inserted while recording changes:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/1,
                           /*nCols=*/1);
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->Insert(u"Cell"_ustr);
    SwDoc* pDoc = getSwDocShell()->GetDoc();
    const SwNodeOffset nNodes = pDoc->GetNodes().Count();
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextContent> xSection(
        xFactory->createInstance(u"com.sun.star.text.TextSection"_ustr), uno::UNO_QUERY);
    uno::Reference<frame::XModel> xModel(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextViewCursorSupplier> xController(xModel->getCurrentController(),
                                                              uno::UNO_QUERY);
    uno::Reference<text::XTextViewCursor> xCursor = xController->getViewCursor();
    uno::Reference<text::XText> xCell = xCursor->getText();
    xCell->insertTextContent(xCursor->getEnd(), xSection, /*bAbsorb=*/false);
    uno::Reference<text::XTextSectionsSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<container::XIndexAccess> xSections(xSupplier->getTextSections(), uno::UNO_QUERY);
    SwRedlineTable& rRedlines = pDoc->getIDocumentRedlineAccess().GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    CPPUNIT_ASSERT(rRedlines[0]->Start()->GetNode().IsSectionNode());
    CPPUNIT_ASSERT(rRedlines[0]->End()->GetNode().IsEndNode());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), xSections->getCount());

    // WHEN all changes are rejected, THEN the section is gone, and the cell is unchanged:
    dispatchCommand(mxComponent, u".uno:RejectAllTrackedChanges"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(nNodes, pDoc->GetNodes().Count());
    CPPUNIT_ASSERT_EQUAL(u"Cell"_ustr, xCell->getString());

    // WHEN that is undone, and the changes are rejected again without recording an undo action:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    {
        sw::UndoGuard const undoGuard(pDoc->GetIDocumentUndoRedo());
        dispatchCommand(mxComponent, u".uno:RejectAllTrackedChanges"_ustr, {});
    }

    // THEN the section is gone, and the cell still has its end node:
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xSections->getCount());
    CPPUNIT_ASSERT_EQUAL(nNodes, pDoc->GetNodes().Count());
    CPPUNIT_ASSERT_EQUAL(u"Cell"_ustr, xCell->getString());
}

/// Inserts a table while recording changes. The text behind it is a change of another author.
class TrackedTableTest : public Test
{
protected:
    SwWrtShell* m_pWrtShell = nullptr;
    SwRedlineTable* m_pRedlines = nullptr;
    uno::Reference<container::XIndexAccess> m_xTables;
    OUString m_aTextBefore;
    bool m_bInSection = false;

    /// Closes the document of the previous round.
    void closeDoc()
    {
        if (!mxComponent.is())
            return;
        m_xTables.clear();
        mxComponent->dispose();
        mxComponent.clear();
    }

    /// With bInSection, the tracked change is a section that starts with the table.
    void insertTrackedTable(const OUString& rTextBefore, bool bInSection = false)
    {
        closeDoc();
        createSwDoc();
        SwModule* pModule = SwModule::get();
        comphelper::ScopeGuard g(
            [pModule] { pModule->SetRedlineAuthor(SwResId(STR_REDLINE_UNKNOWN_AUTHOR)); });
        m_pWrtShell = getSwDocShell()->GetWrtShell();
        m_pRedlines = &getSwDocShell()->GetDoc()->getIDocumentRedlineAccess().GetRedlineTable();
        m_aTextBefore = rTextBefore;
        if (!m_aTextBefore.isEmpty())
        {
            m_pWrtShell->Insert(m_aTextBefore);
            m_pWrtShell->SplitNode();
        }
        dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
        pModule->SetRedlineAuthor(u"Alice"_ustr);
        m_bInSection = bInSection;
        if (m_bInSection)
        {
            uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
            uno::Reference<text::XTextContent> xSection(
                xFactory->createInstance(u"com.sun.star.text.TextSection"_ustr), uno::UNO_QUERY);
            uno::Reference<text::XTextDocument> xTextDocument(mxComponent, uno::UNO_QUERY);
            uno::Reference<text::XText> xText = xTextDocument->getText();
            xText->insertTextContent(xText->getEnd(), xSection, /*bAbsorb=*/false);
            // to the paragraph in the section
            const SwNodes& rNodes = getSwDoc()->GetNodes();
            SwNodeOffset nNode = rNodes.GetEndOfContent().StartOfSectionIndex() + 1;
            while (!rNodes[nNode]->IsTextNode() || !rNodes[nNode]->FindSectionNode())
                ++nNode;
            m_pWrtShell->GetCursor()->GetPoint()->Assign(nNode);
        }
        m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/2,
                                 /*nCols=*/2);
        uno::Reference<text::XTextTablesSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
        m_xTables.set(xSupplier->getTextTables(), uno::UNO_QUERY);
        getFirstCell()->setString(u"A1"_ustr);
        m_pWrtShell->SttEndDoc(/*bStt=*/false);
        pModule->SetRedlineAuthor(u"Bob"_ustr);
        m_pWrtShell->Insert(u"After"_ustr);
        checkInserted();
    }

    uno::Reference<text::XTextRange> getFirstCell()
    {
        uno::Reference<text::XTextTable> xTable(m_xTables->getByIndex(0), uno::UNO_QUERY);
        return uno::Reference<text::XTextRange>(xTable->getCellByName(u"A1"_ustr), uno::UNO_QUERY);
    }

    /// Goes to the next change: from the document start, from its end, or from the second cell.
    void selectTable(int nFrom)
    {
        m_pWrtShell->GetCursor()->DeleteMark();
        if (nFrom < 2)
            m_pWrtShell->SttEndDoc(/*bStt=*/nFrom == 0);
        else
        {
            const SwNode& rTableNode = (*m_pRedlines)[0]->Start()->GetNode();
            m_pWrtShell->GetCursor()->GetPoint()->Assign(rTableNode, SwNodeOffset(5));
        }
        dispatchCommand(mxComponent, u".uno:NextTrackedChange"_ustr, {});
    }

    /// Selects the first change without the command.
    void selectFromFirstCell()
    {
        SwPaM* pCursor = m_pWrtShell->GetCursor();
        pCursor->DeleteMark();
        pCursor->GetPoint()->Assign((*m_pRedlines)[0]->Start()->GetNode(), SwNodeOffset(2));
        pCursor->SetMark();
        *pCursor->GetPoint() = *(*m_pRedlines)[0]->End();
    }

    void checkInserted()
    {
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
        CPPUNIT_ASSERT_EQUAL(u"A1"_ustr, getFirstCell()->getString());
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(2), m_pRedlines->size());
        const SwNode& rStartNode = (*m_pRedlines)[0]->Start()->GetNode();
        CPPUNIT_ASSERT(m_bInSection ? rStartNode.IsSectionNode() : rStartNode.IsTableNode());
        CPPUNIT_ASSERT_EQUAL(u"Alice"_ustr, (*m_pRedlines)[0]->GetAuthorString());
        CPPUNIT_ASSERT_EQUAL(u"Bob"_ustr, (*m_pRedlines)[1]->GetAuthorString());
    }

    void checkRemoved()
    {
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), m_xTables->getCount());
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), m_pRedlines->size());
        CPPUNIT_ASSERT_EQUAL(u"Bob"_ustr, (*m_pRedlines)[0]->GetAuthorString());
        const int nLast = m_aTextBefore.isEmpty() ? 1 : 2;
        CPPUNIT_ASSERT_EQUAL(nLast, getParagraphs());
        if (nLast == 2)
            CPPUNIT_ASSERT_EQUAL(m_aTextBefore, getParagraph(1)->getString());
        CPPUNIT_ASSERT_EQUAL(u"After"_ustr, getParagraph(nLast)->getString());
    }

    void undoAndRedo()
    {
        for (int i = 0; i < 2; ++i)
        {
            dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
            checkInserted();
            dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
            checkRemoved();
        }
        dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
        checkInserted();
    }
};

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testSelectInsertedTable)
{
    // GIVEN a tracked table insertion with text in front, and a change of another author behind it:
    insertTrackedTable(u"Before"_ustr);

    for (int nFrom = 0; nFrom < 3; ++nFrom)
    {
        // WHEN going to the next change:
        selectTable(nFrom);

        // THEN only that change is selected.
        // Without the accompanying fix in place, this test would have failed: one end of the
        // selection was in the table, the other one where the cursor had been before.
        const SwPaM* pCursor = m_pWrtShell->GetCursor();
        const SwNode& rTableNode = (*m_pRedlines)[0]->Start()->GetNode();
        CPPUNIT_ASSERT_EQUAL(rTableNode.GetIndex() + SwNodeOffset(2),
                             pCursor->Start()->GetNodeIndex());
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), pCursor->Start()->GetContentIndex());
        CPPUNIT_ASSERT(*(*m_pRedlines)[0]->End() == *pCursor->End());
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextRejectInsertedTable)
{
    // GIVEN a tracked table insertion with text in front, and a change of another author behind it:
    insertTrackedTable(u"Before"_ustr);

    for (int nFrom = 0; nFrom < 3; ++nFrom)
    {
        // WHEN going to the next change, and rejecting it:
        selectTable(nFrom);
        dispatchCommand(mxComponent, u".uno:RejectTrackedChange"_ustr, {});

        // THEN the table is gone, the other change is not, and that can be undone and redone.
        // Without the accompanying fix in place, this test would have failed: from the start of the
        // document, the table was still there.
        checkRemoved();
        undoAndRedo();
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testRejectSelectedInsertedTableAtDocStart)
{
    // GIVEN a document that starts with a tracked table insertion:
    insertTrackedTable(OUString());

    // WHEN it is selected from the first cell to the end of the change, and rejected:
    selectFromFirstCell();
    dispatchCommand(mxComponent, u".uno:RejectTrackedChange"_ustr, {});

    // THEN the table is gone, the other change is not, and that can be undone and redone.
    // Without the accompanying fix in place, this test would have crashed in Undo: the start node
    // of the table was not part of the deleted range, and the table was not restored.
    checkRemoved();
    undoAndRedo();
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextRejectInsertedTableAtDocStart)
{
    // GIVEN a document that starts with a tracked table insertion:
    insertTrackedTable(OUString());

    for (int nFrom = 1; nFrom < 3; ++nFrom)
    {
        // WHEN going to the next change, and rejecting it:
        selectTable(nFrom);
        // Without the accompanying fix in place, this test would have failed: the end of the
        // selection was where the cursor had been before.
        CPPUNIT_ASSERT(m_pWrtShell->GetCursor()->Start()->GetNode().FindTableNode());
        CPPUNIT_ASSERT(*(*m_pRedlines)[0]->End() == *m_pWrtShell->GetCursor()->End());
        dispatchCommand(mxComponent, u".uno:RejectTrackedChange"_ustr, {});

        // THEN the table is gone, the other change is not, and that can be undone and redone:
        checkRemoved();
        undoAndRedo();
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextAcceptInsertedTableAtDocStart)
{
    // GIVEN a document that starts with a tracked table insertion:
    insertTrackedTable(OUString());

    // WHEN the change is selected and accepted:
    selectTable(1);
    dispatchCommand(mxComponent, u".uno:AcceptTrackedChange"_ustr, {});

    // THEN the table is still there, and only the other change is left:
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), m_pRedlines->size());
    CPPUNIT_ASSERT_EQUAL(u"Bob"_ustr, (*m_pRedlines)[0]->GetAuthorString());

    // AND that can be undone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    checkInserted();
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextDeleteInsertedTableAtDocStart)
{
    // GIVEN a selected tracked table insertion at the start, and changes are not recorded anymore:
    insertTrackedTable(OUString());
    selectTable(1);
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});

    // WHEN the selection is deleted:
    dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});

    // THEN the table is gone, the other change is not, and that can be undone and redone.
    // Without the accompanying fix in place, this test would have failed: the text behind the table
    // was deleted, too.
    checkRemoved();
    undoAndRedo();
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testCopySelectedInsertedTableAtDocStart)
{
    // GIVEN a tracked table insertion, selected from its first cell to the end of the change:
    insertTrackedTable(OUString());
    selectFromFirstCell();

    // WHEN it is copied, and pasted at the end of the document:
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
    m_pWrtShell->GetCursor()->DeleteMark();
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    // Without the accompanying fix in place, this test would have crashed here: the cells were
    // copied without the start node of the table.
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});

    // THEN the table is there twice, and that can be undone and redone:
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextInsertedSectionWithTable)
{
    // GIVEN a document that starts with a tracked section insertion, which starts with a table:
    insertTrackedTable(OUString(), /*bInSection=*/true);

    for (const OUString& rCommand : { u".uno:RejectTrackedChange"_ustr, u".uno:Delete"_ustr })
    {
        // WHEN the change is selected, and rejected or deleted without recording that:
        selectTable(1);
        const bool bDelete = rCommand == ".uno:Delete";
        if (bDelete)
            dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
        dispatchCommand(mxComponent, rCommand, {});

        // THEN the section is gone with the table, and that can be undone and redone.
        // Without the accompanying fix in place, this test would have crashed.
        checkRemoved();
        undoAndRedo();
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextInsertedTableInProtectedSection)
{
    // GIVEN a tracked table insertion at the start of a section, which was protected afterwards:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"Before"_ustr);
    m_pWrtShell->SplitNode();
    uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextContent> xSection(
        xFactory->createInstance(u"com.sun.star.text.TextSection"_ustr), uno::UNO_QUERY);
    uno::Reference<text::XTextDocument> xTextDocument(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XText> xText = xTextDocument->getText();
    xText->insertTextContent(xText->getEnd(), xSection, /*bAbsorb=*/false);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->Down(/*bSelect=*/false);
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/2,
                             /*nCols=*/2);
    uno::Reference<beans::XPropertySet> xSectionProps(xSection, uno::UNO_QUERY);
    xSectionProps->setPropertyValue(u"IsProtected"_ustr, uno::Any(true));
    m_pWrtShell->SttEndDoc(/*bStt=*/false);

    // WHEN going to the next change:
    dispatchCommand(mxComponent, u".uno:NextTrackedChange"_ustr, {});

    // THEN the content of the protected section is not selected:
    CPPUNIT_ASSERT(!m_pWrtShell->HasSelection());
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testPrevInsertedTable)
{
    // GIVEN a tracked table insertion, or a tracked section that starts with a table, both behind
    // a line of text that is not a part of the change:
    for (bool bInSection : { false, true })
    {
        for (const OUString& rCommand : { u".uno:RejectTrackedChange"_ustr, u".uno:Delete"_ustr })
        {
            insertTrackedTable(u"Before"_ustr, bInSection);
            // WHEN it is selected with Previous Track Change, from the change behind it:
            m_pWrtShell->SttEndDoc(/*bStt=*/false);
            dispatchCommand(mxComponent, u".uno:PreviousTrackedChange"_ustr, {});
            dispatchCommand(mxComponent, u".uno:PreviousTrackedChange"_ustr, {});

            // THEN the paragraph break in front of it is not selected.
            // Without the accompanying fix in place, this test would have failed: the selection
            // started at the end of that line.
            SwPaM* pCursor = m_pWrtShell->GetCursor();
            CPPUNIT_ASSERT(pCursor->HasMark());
            CPPUNIT_ASSERT(pCursor->Start()->GetNode().FindTableNode());

            // and rejecting or deleting it takes exactly the change:
            if (rCommand == ".uno:Delete")
                dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
            dispatchCommand(mxComponent, rCommand, {});
            checkRemoved();
            undoAndRedo();
        }
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testPrevDeleteInsertedTableTracked)
{
    // GIVEN a line of text, and the tracked insertion of a table below it by another author:
    insertTrackedTable(u"Before"_ustr);
    const SwNodeOffset nTable = (*m_pRedlines)[0]->Start()->GetNodeIndex();
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    dispatchCommand(mxComponent, u".uno:PreviousTrackedChange"_ustr, {});
    dispatchCommand(mxComponent, u".uno:PreviousTrackedChange"_ustr, {});

    // WHEN it is deleted, and that is recorded:
    dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});

    // THEN nothing in front of the table is recorded as deleted.
    // Without the accompanying fix in place, this test would have failed: the paragraph break in
    // front of the table was deleted, too.
    CPPUNIT_ASSERT(!m_pRedlines->empty());
    CPPUNIT_ASSERT_GREATEREQUAL(nTable, (*m_pRedlines)[0]->Start()->GetNodeIndex());
    CPPUNIT_ASSERT_EQUAL(u"Before"_ustr, getParagraph(1)->getString());
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testSaveAfterTrackedDeleteOfTable)
{
    // GIVEN a tracked table insertion, which is deleted by another author, and that is recorded. The
    // paragraph behind the table is empty.
    createSwDoc();
    SwModule* pModule = SwModule::get();
    comphelper::ScopeGuard g(
        [pModule] { pModule->SetRedlineAuthor(SwResId(STR_REDLINE_UNKNOWN_AUTHOR)); });
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"Before"_ustr);
    m_pWrtShell->SplitNode();
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    pModule->SetRedlineAuthor(u"Alice"_ustr);
    m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/2,
                             /*nCols=*/2);
    const SwNodeOffset nNodes = getSwDoc()->GetNodes().Count();
    pModule->SetRedlineAuthor(u"Bob"_ustr);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    dispatchCommand(mxComponent, u".uno:NextTrackedChange"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});
    const SwRedlineTable& rRedlines = getSwDoc()->getIDocumentRedlineAccess().GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    CPPUNIT_ASSERT_EQUAL(RedlineType::Delete, rRedlines[0]->GetType());
    CPPUNIT_ASSERT(rRedlines[0]->Start()->GetNode().IsTableNode());

    // WHEN the document is saved:
    save(TestFilter::ODT);

    // THEN it does not change, and the delete can be undone.
    // Without the accompanying fix in place, this test would have failed: there was one more
    // paragraph after saving, so Undo changed the wrong ones.
    CPPUNIT_ASSERT_EQUAL(nNodes, getSwDoc()->GetNodes().Count());
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(nNodes, getSwDoc()->GetNodes().Count());
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
    CPPUNIT_ASSERT_EQUAL(RedlineType::Insert, rRedlines[0]->GetType());
    CPPUNIT_ASSERT_EQUAL(u"Before"_ustr, getParagraph(1)->getString());
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testNextInsertedTableInCell)
{
    for (const OUString& rCommand :
         { u".uno:NextTrackedChange"_ustr, u".uno:PreviousTrackedChange"_ustr })
    {
        // GIVEN a tracked table insertion at the start of a cell of a table that is not tracked:
        closeDoc();
        createSwDoc();
        m_pWrtShell = getSwDocShell()->GetWrtShell();
        SwInsertTableOptions aOptions(SwInsertTableFlags::NONE, 0);
        m_pWrtShell->Insert(u"Before"_ustr);
        m_pWrtShell->SplitNode();
        m_pWrtShell->InsertTable(aOptions, /*nRows=*/2, /*nCols=*/2);
        m_pWrtShell->SttEndDoc(/*bStt=*/true);
        m_pWrtShell->Down(/*bSelect=*/false);
        dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
        m_pWrtShell->InsertTable(aOptions, /*nRows=*/2, /*nCols=*/2);
        dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
        uno::Reference<text::XTextTablesSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
        m_xTables.set(xSupplier->getTextTables(), uno::UNO_QUERY);
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
        const SwNodeOffset nNodes = getSwDoc()->GetNodes().Count();

        // WHEN going to the change, THEN nothing outside of it is selected.
        m_pWrtShell->SttEndDoc(/*bStt=*/true);
        dispatchCommand(mxComponent, rCommand, {});
        CPPUNIT_ASSERT(!m_pWrtShell->HasSelection());
        const SwRedlineTable& rRedlines = getSwDoc()->getIDocumentRedlineAccess().GetRedlineTable();
        CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        CPPUNIT_ASSERT(rRedlines[0]->Start()->GetNode()
                       < m_pWrtShell->GetCursor()->GetPoint()->GetNode());
        CPPUNIT_ASSERT(m_pWrtShell->GetCursor()->GetPoint()->GetNode()
                       < rRedlines[0]->End()->GetNode());

        // Without the accompanying fix in place, this test would have crashed here: the selection
        // was from the start of the document to the first cell.
        dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());

        // and the change can be rejected, undone and redone:
        for (int i = 0; i < 2; ++i)
        {
            dispatchCommand(mxComponent, i ? u".uno:Redo"_ustr : u".uno:RejectTrackedChange"_ustr,
                            {});
            CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
            CPPUNIT_ASSERT_EQUAL(u"Before"_ustr, getParagraph(1)->getString());
            dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
            CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
            CPPUNIT_ASSERT_EQUAL(nNodes, getSwDoc()->GetNodes().Count());
            CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rRedlines.size());
        }
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testDeleteAcrossCells)
{
    // GIVEN a range from a line of text into the first cell of the table behind it:
    insertTrackedTable(u"Before"_ustr);
    SwPaM aPam(*(*m_pRedlines)[0]->Start());
    aPam.GetPoint()->Adjust(SwNodeOffset(2));
    CPPUNIT_ASSERT(aPam.GetPoint()->GetNode().IsTextNode());
    aPam.SetMark();
    aPam.GetMark()->Assign(
        *(*m_pRedlines)[0]->Start()->GetNode().GetNodes()[(*m_pRedlines)[0]->Start()->GetNodeIndex()
                                                          - 1]);

    // WHEN it should be deleted, THEN that is refused.
    // Without the accompanying fix in place, this test would have failed: the start node of the
    // table was deleted, and Writer crashed later.
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    const SwNodeOffset nNodes = getSwDoc()->GetNodes().Count();
    getSwDoc()->getIDocumentContentOperations().DeleteRange(aPam);
    CPPUNIT_ASSERT_EQUAL(nNodes, getSwDoc()->GetNodes().Count());
    checkInserted();
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testUndoRejectInTableSelection)
{
    for (const OUString& rCommand :
         { u".uno:RejectTrackedChange"_ustr, u".uno:AcceptTrackedChange"_ustr })
    {
        // GIVEN a tracked table insertion, of which all cells are selected:
        insertTrackedTable(u"Before"_ustr);
        m_pWrtShell->SttEndDoc(/*bStt=*/true);
        m_pWrtShell->Down(/*bSelect=*/false);
        dispatchCommand(mxComponent, u".uno:SelectTable"_ustr, {});
        CPPUNIT_ASSERT(m_pWrtShell->IsTableMode());

        // WHEN the changes in the cells are rejected or accepted, and that is undone:
        dispatchCommand(mxComponent, rCommand, {});
        dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

        // THEN the insertion is one change again.
        // Without the accompanying fix in place, this test would have failed: there was one for
        // every cell, and what is between them.
        checkInserted();

        // and rejecting all changes removes the table. It stayed, with some of its cells.
        dispatchCommand(mxComponent, u".uno:RejectAllTrackedChanges"_ustr, {});
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), m_xTables->getCount());
    }
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testUndoRejectInsertedTableInFrontOfOther)
{
    // GIVEN the tracked insertion of a table, and directly behind it the one of another author:
    createSwDoc();
    SwModule* pModule = SwModule::get();
    comphelper::ScopeGuard g(
        [pModule] { pModule->SetRedlineAuthor(SwResId(STR_REDLINE_UNKNOWN_AUTHOR)); });
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"Before"_ustr);
    m_pWrtShell->SplitNode();
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    SwInsertTableOptions aOptions(SwInsertTableFlags::NONE, 0);
    uno::Reference<text::XTextTablesSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    m_xTables.set(xSupplier->getTextTables(), uno::UNO_QUERY);
    for (const OUString& rAuthor : { u"Alice"_ustr, u"Bob"_ustr })
    {
        pModule->SetRedlineAuthor(rAuthor);
        m_pWrtShell->SttEndDoc(/*bStt=*/false);
        m_pWrtShell->InsertTable(aOptions, /*nRows=*/1, /*nCols=*/2);
        // the second table is inserted behind the first one, so its cells are the last ones
        const SwTableNode* pTableNode = nullptr;
        const SwNodes& rNodes = getSwDoc()->GetNodes();
        for (SwNodeOffset n(0); n < rNodes.Count(); ++n)
        {
            if (rNodes[n]->IsTableNode())
                pTableNode = rNodes[n]->GetTableNode();
        }
        CPPUNIT_ASSERT(pTableNode);
        for (SwNodeOffset n = pTableNode->EndOfSectionIndex(); n > pTableNode->GetIndex(); --n)
        {
            if (!rNodes[n]->IsTextNode())
                continue;
            m_pWrtShell->GetCursor()->GetPoint()->Assign(n);
            m_pWrtShell->Insert(rAuthor);
        }
    }
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
    m_pRedlines = &getSwDoc()->getIDocumentRedlineAccess().GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(2), m_pRedlines->size());
    const SwNodeOffset nEnd = (*m_pRedlines)[0]->End()->GetNodeIndex();

    // WHEN the first one is selected and rejected, and that is undone:
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    dispatchCommand(mxComponent, u".uno:NextTrackedChange"_ustr, {});
    CPPUNIT_ASSERT(m_pWrtShell->IsTableMode());
    dispatchCommand(mxComponent, u".uno:RejectTrackedChange"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // THEN both are there again, with one change each.
    // Without the accompanying fix in place, this test would have failed: the change of Alice was
    // split.
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), m_xTables->getCount());
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(2), m_pRedlines->size());
    CPPUNIT_ASSERT_EQUAL(u"Alice"_ustr, (*m_pRedlines)[0]->GetAuthorString());
    CPPUNIT_ASSERT_EQUAL(nEnd, (*m_pRedlines)[0]->End()->GetNodeIndex());
    CPPUNIT_ASSERT_EQUAL(u"Bob"_ustr, (*m_pRedlines)[1]->GetAuthorString());
}

CPPUNIT_TEST_FIXTURE(TrackedTableTest, testDeleteFromFirstCellToBehindTable)
{
    // GIVEN a table without any tracked change, and a selection from its first cell to behind it:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"Before"_ustr);
    m_pWrtShell->SplitNode();
    m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/2,
                             /*nCols=*/2);
    uno::Reference<text::XTextTablesSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    m_xTables.set(xSupplier->getTextTables(), uno::UNO_QUERY);
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    SwPaM* pCursor = m_pWrtShell->GetCursor();
    pCursor->SetMark();
    pCursor->GetMark()->Assign(pCursor->GetPoint()->GetNode(), SwNodeOffset(-12));
    CPPUNIT_ASSERT(pCursor->GetMark()->GetNode().FindTableNode());

    // WHEN it is deleted, THEN the table is gone, and Undo gets it back:
    dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), m_xTables->getCount());
    // Without the accompanying fix in place, this test would have crashed here.
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), m_xTables->getCount());
}

/// Saving hides the tracked deletions for a moment, and must not change the document.
class SaveTrackedDeleteTest : public Test
{
public:
    void tearDown() override
    {
        SwModule::get()->SetRedlineAuthor(SwResId(STR_REDLINE_UNKNOWN_AUTHOR));
        Test::tearDown();
    }

protected:
    SwWrtShell* m_pWrtShell = nullptr;

    /// Records what follows as a change of rAuthor.
    void setAuthor(const OUString& rAuthor)
    {
        IDocumentRedlineAccess& rIDRA = getSwDoc()->getIDocumentRedlineAccess();
        rIDRA.SetRedlineFlags(rIDRA.GetRedlineFlags() | RedlineFlags::On);
        SwModule::get()->SetRedlineAuthor(rAuthor);
    }

    void stopRecording()
    {
        IDocumentRedlineAccess& rIDRA = getSwDoc()->getIDocumentRedlineAccess();
        rIDRA.SetRedlineFlags(rIDRA.GetRedlineFlags() & ~RedlineFlags::On);
    }

    /// The style and the direct formatting of a paragraph.
    static OUString getFormat(const SwTextNode& rNode, std::vector<OUString>& rLists)
    {
        OUStringBuffer aRet(rNode.GetTextColl()->GetName().toString());
        std::set<sal_uInt16> aWhichIds;
        if (rNode.HasSwAttrSet())
        {
            SfxItemIter aIter(*rNode.GetpSwAttrSet());
            for (const SfxPoolItem* pItem = aIter.GetCurItem(); pItem; pItem = aIter.NextItem())
                aWhichIds.insert(pItem->Which());
        }
        // these are not visible to the user
        for (sal_uInt16 nWhich : std::initializer_list<sal_uInt16>{
                 RES_CHRATR_RSID, RES_PARATR_RSID, RES_PARATR_LIST_AUTOFMT, RES_FRMATR_STYLE_NAME,
                 RES_FRMATR_CONDITIONAL_STYLE_NAME })
            aWhichIds.erase(nWhich);
        for (sal_uInt16 nWhich : aWhichIds)
            aRet.append("," + OUString::number(nWhich));
        const SwAttrSet& rSet = rNode.GetSwAttrSet();
        aRet.append(";adjust" + OUString::number(int(rSet.GetAdjust().GetAdjust())) + ";break"
                    + OUString::number(int(rSet.Get(RES_BREAK).GetBreak())) + ";outline"
                    + OUString::number(rNode.GetAttrOutlineLevel()));
        if (rNode.IsInList())
        {
            auto it = std::find(rLists.begin(), rLists.end(), rNode.GetListId());
            if (it == rLists.end())
                it = rLists.insert(it, rNode.GetListId());
            aRet.append(";list" + OUString::number(it - rLists.begin()) + "/"
                        + OUString::number(rNode.GetActualListLevel()));
        }
        return aRet.makeStringAndClear();
    }

    /// The text with footnotes, frames, tables and paragraph formats, and all tracked changes.
    OUString getContent()
    {
        const SwNodes& rNodes = getSwDoc()->GetNodes();
        const SwNodeOffset nBody = rNodes.GetEndOfContent().StartOfSectionIndex();
        OUStringBuffer aRet;
        std::vector<OUString> aLists;
        for (SwNodeOffset n(0); n < rNodes.GetEndOfContent().GetIndex(); ++n)
        {
            if (const SwTextNode* pTextNode = rNodes[n]->GetTextNode())
                aRet.append(pTextNode->GetText() + "(" + getFormat(*pTextNode, aLists) + ")");
            else if (rNodes[n]->IsTableNode() || rNodes[n]->IsSectionNode())
                aRet.append("[");
        }
        for (const SwRangeRedline* pRedline :
             getSwDoc()->getIDocumentRedlineAccess().GetRedlineTable())
        {
            aRet.append(" " + pRedline->GetAuthorString());
            for (const SwPosition* pPos : { pRedline->Start(), pRedline->End() })
                aRet.append(":" + OUString::number(sal_Int32(pPos->GetNodeIndex() - nBody)) + "/"
                            + OUString::number(pPos->GetContentIndex()));
        }
        return aRet.makeStringAndClear();
    }

    /// Deletes the selection as Bob.
    void deleteTracked()
    {
        setAuthor(u"Bob"_ustr);
        dispatchCommand(mxComponent, u".uno:Delete"_ustr, {});
        CPPUNIT_ASSERT(getContent().indexOf("Bob") != -1);
    }

    /// Saves in all formats, and compares.
    void checkSave()
    {
        const OUString aBefore = getContent();
        for (TestFilter eFilter : { TestFilter::DOCX, TestFilter::DOC, TestFilter::RTF,
                                    TestFilter::PDF_WRITER, TestFilter::ODT, TestFilter::ODT })
        {
            save(eFilter);
            CPPUNIT_ASSERT_EQUAL(aBefore, getContent());
        }
    }

    /// Deletes the selection as Bob, saves, and compares. Then the same with what is in the file.
    void deleteAndSave()
    {
        const OUString aInserted = getContent();
        deleteTracked();
        const OUString aDeleted = getContent();
        checkSave();
        dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
        CPPUNIT_ASSERT_EQUAL(aInserted, getContent());
        dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
        CPPUNIT_ASSERT_EQUAL(aDeleted, getContent());
        saveAndReload(TestFilter::ODT);
        CPPUNIT_ASSERT_EQUAL(aDeleted, getContent());
    }

    /// Selects from the position in the first paragraph to the one in the second.
    void selectText(sal_Int32 nFirst, sal_Int32 nSecond)
    {
        const SwNodes& rNodes = getSwDoc()->GetNodes();
        const SwNodeOffset nBody = rNodes.GetEndOfContent().StartOfSectionIndex();
        SwPaM* pCursor = m_pWrtShell->GetCursor();
        pCursor->DeleteMark();
        pCursor->SetMark();
        pCursor->GetMark()->Assign(nBody + 1);
        pCursor->GetMark()->SetContent(nFirst);
        pCursor->GetPoint()->Assign(nBody + 2);
        pCursor->GetPoint()->SetContent(nSecond);
    }

    /// Two paragraphs, and the cursor is in the second.
    void createTwoParagraphs(const OUString& rFirst, const OUString& rSecond)
    {
        createSwDoc();
        m_pWrtShell = getSwDocShell()->GetWrtShell();
        m_pWrtShell->Insert(rFirst);
        m_pWrtShell->SplitNode();
        m_pWrtShell->Insert(rSecond);
    }

    /// A line, and behind it a table of Alice with rBehind in the paragraph behind the table.
    void createTrackedTable(const OUString& rBehind)
    {
        createSwDoc();
        m_pWrtShell = getSwDocShell()->GetWrtShell();
        m_pWrtShell->Insert(u"Before"_ustr);
        m_pWrtShell->SplitNode();
        setAuthor(u"Alice"_ustr);
        m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0),
                                 /*nRows=*/1, /*nCols=*/1);
        m_pWrtShell->SttEndDoc(/*bStt=*/false);
        m_pWrtShell->Insert(rBehind);
    }
};

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testAllWithTrackedTable)
{
    // GIVEN a tracked table with text of the same author behind it:
    createTrackedTable(u"After"_ustr);

    // WHEN another author deletes the whole text, and the document is saved, THEN it does not
    // change, and the file has everything.
    // Without the accompanying fix in place, this test would have failed: "After" was gone from the
    // open document.
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testAllWithTrackedTableAtEnd)
{
    // GIVEN a tracked table with an empty paragraph behind it:
    createTrackedTable(u""_ustr);

    // WHEN another author deletes the whole text, and the document is saved, THEN it does not
    // change.
    // Without the accompanying fix in place, this test would have failed: the empty paragraph was
    // gone from the open document.
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testFromParagraphEndToTrackedTable)
{
    // GIVEN a tracked table, and a selection from the end of the line in front of it:
    createTrackedTable(u"After"_ustr);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->EndPara();
    dispatchCommand(mxComponent, u".uno:EndOfDocumentSel"_ustr, {});

    // WHEN another author deletes that, and the document is saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: "Before" was gone from
    // the open document and from the file, although it was not deleted.
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testParagraphInFrontOfHeading)
{
    // GIVEN a line in front of a heading, and a selection from its start to that of the heading:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"text"_ustr);
    m_pWrtShell->SplitNode();
    m_pWrtShell->Insert(u"title"_ustr);
    m_pWrtShell->SetTextFormatColl(
        m_pWrtShell->GetTextCollFromPool(SwPoolFormatId::COLL_HEADLINE1));
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->Down(/*bSelect=*/true);

    // WHEN that is deleted, and the document is saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: the line had become a
    // heading.
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testChangeInFootnote)
{
    // GIVEN a line with a footnote, where Alice inserted the text of the footnote:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"text"_ustr);
    m_pWrtShell->InsertFootnote(OUString());
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u"note"_ustr);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    CPPUNIT_ASSERT(getContent().indexOf("Alice") != -1);

    // WHEN another author deletes the line, and the document is saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: the text of the footnote
    // was not a tracked change anymore.
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testLineAndParagraphEndOfOtherAuthors)
{
    // GIVEN a line of Alice, whose paragraph end was inserted by Carol, and a table of Alice:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u"line"_ustr);
    setAuthor(u"Carol"_ustr);
    m_pWrtShell->SplitNode();
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/1,
                             /*nCols=*/1);
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    m_pWrtShell->Insert(u"After"_ustr);

    // WHEN another author deletes the whole text, and the document is saved, THEN it does not
    // change.
    // Without the accompanying fix in place, this test would have failed: "line" was put into the
    // paragraph behind the table.
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testLinesInFrontOfOwnTable)
{
    // GIVEN a line, a line of Alice, a table of Bob, and a line that is not tracked:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"first"_ustr);
    m_pWrtShell->SplitNode();
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u"second"_ustr);
    m_pWrtShell->SplitNode();
    setAuthor(u"Bob"_ustr);
    m_pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/1,
                             /*nCols=*/1);
    IDocumentRedlineAccess& rIDRA = getSwDoc()->getIDocumentRedlineAccess();
    rIDRA.SetRedlineFlags(rIDRA.GetRedlineFlags() & ~RedlineFlags::On);
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    m_pWrtShell->Insert(u"behind"_ustr);

    // WHEN Bob deletes the whole text, which really removes his own table, and the document is
    // saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: the two lines were
    // swapped, also in the file.
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testChangesInFootnotesAndTrackedTable)
{
    // GIVEN a tracked table, and a line with footnotes in front of it, where Alice inserted the
    // text of the footnotes:
    createTrackedTable(u"After"_ustr);
    for (int i = 0; i < 3; ++i)
    {
        m_pWrtShell->SttEndDoc(/*bStt=*/true);
        IDocumentRedlineAccess& rIDRA = getSwDoc()->getIDocumentRedlineAccess();
        rIDRA.SetRedlineFlags(rIDRA.GetRedlineFlags() & ~RedlineFlags::On);
        m_pWrtShell->InsertFootnote(OUString());
        setAuthor(u"Alice"_ustr);
        m_pWrtShell->Insert(u"note"_ustr);
    }

    // WHEN another author deletes the whole text, and the document is saved, THEN it does not
    // change.
    // Without the accompanying fix in place, this test would have failed: the table and the text
    // behind it were there twice.
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    m_pWrtShell->SelAll();
    deleteAndSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testLineOfOtherAuthorInFrontOfHeading)
{
    // GIVEN a line of Alice in front of another one. Bob deletes it with its paragraph end, and
    // makes the next one a heading:
    createTwoParagraphs(u""_ustr, u"title"_ustr);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u"line"_ustr);
    selectText(0, 0);
    deleteTracked();
    stopRecording();
    m_pWrtShell->GetCursor()->DeleteMark();
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    m_pWrtShell->SetTextFormatColl(
        m_pWrtShell->GetTextCollFromPool(SwPoolFormatId::COLL_HEADLINE1));

    // WHEN the document is saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: "line" was a heading.
    checkSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testPageBreakOfOtherAuthor)
{
    // GIVEN a line, and behind it a paragraph of Alice that starts on a new page:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    m_pWrtShell->Insert(u"first"_ustr);
    m_pWrtShell->SplitNode();
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u"second"_ustr);
    SvxFormatBreakItem aBreak(SvxBreak::PageBefore, RES_BREAK);
    m_pWrtShell->SetAttrItem(aBreak);
    m_pWrtShell->SplitNode();
    m_pWrtShell->Insert(u"third"_ustr);

    // WHEN another author deletes the whole text, and the document is saved, THEN it does not
    // change.
    // Without the accompanying fix in place, this test would have failed: the first line also
    // started on a new page.
    // Not compared with the file: the hidden copy of the first line, which is written into it, has
    // the page break, too. That has always been so.
    m_pWrtShell->SelAll();
    deleteTracked();
    checkSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testListItemWithTextOfOtherAuthor)
{
    // GIVEN a list item where Alice added a word, and a line behind it that is not in the list. Bob
    // deletes the item with its paragraph end:
    createTwoParagraphs(u"item"_ustr, u"line"_ustr);
    m_pWrtShell->SttEndDoc(/*bStt=*/true);
    dispatchCommand(mxComponent, u".uno:DefaultNumbering"_ustr, {});
    m_pWrtShell->EndPara();
    setAuthor(u"Alice"_ustr);
    m_pWrtShell->Insert(u" word"_ustr);
    selectText(0, 0);
    deleteTracked();
    stopRecording();
    m_pWrtShell->GetCursor()->DeleteMark();
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    m_pWrtShell->DelNumRules();
    CPPUNIT_ASSERT(getContent().indexOf(";list") != -1);

    // WHEN the document is saved, THEN it does not change.
    // Without the accompanying fix in place, this test would have failed: the item was not in the
    // list anymore.
    checkSave();
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testFormatWhileInMargin)
{
    // GIVEN a tracked deletion of a line, while deletions are shown in the margin:
    createTwoParagraphs(u"first"_ustr, u"second"_ustr);
    selectText(0, 0);
    deleteTracked();
    stopRecording();
    m_pWrtShell->GetCursor()->DeleteMark();
    dispatchCommand(mxComponent, u".uno:ShowChangesInMargin"_ustr, {});
    comphelper::ScopeGuard g([this] {
        if (m_pWrtShell->GetViewOptions()->IsShowChangesInMargin())
            dispatchCommand(mxComponent, u".uno:ShowChangesInMargin"_ustr, {});
    });

    // WHEN the user centers the paragraph that is left, the document is saved, and deletions are
    // shown in the text again:
    m_pWrtShell->SttEndDoc(/*bStt=*/false);
    dispatchCommand(mxComponent, u".uno:CenterPara"_ustr, {});
    save(TestFilter::ODT);
    dispatchCommand(mxComponent, u".uno:ShowChangesInMargin"_ustr, {});

    // THEN that is not replaced by the formatting from before. (It can still be at the wrong one of
    // both paragraphs.)
    const OUString aCentered(";adjust" + OUString::number(int(SvxAdjust::Center)));
    CPPUNIT_ASSERT(getContent().indexOf(aCentered) != -1);
}

CPPUNIT_TEST_FIXTURE(SaveTrackedDeleteTest, testHiddenChangeInFrameInHeader)
{
    // GIVEN a header with a line that Alice inserted, and that has a text frame. Bob deleted a word
    // in the frame:
    createSwDoc();
    m_pWrtShell = getSwDocShell()->GetWrtShell();
    uno::Reference<beans::XPropertySet> xPageStyle(
        getStyles(u"PageStyles"_ustr)->getByName(u"Standard"_ustr), uno::UNO_QUERY);
    xPageStyle->setPropertyValue(u"HeaderIsOn"_ustr, uno::Any(true));
    auto xHeader = getProperty<uno::Reference<text::XText>>(xPageStyle, u"HeaderText"_ustr);
    setAuthor(u"Alice"_ustr);
    xHeader->setString(u"header"_ustr);
    stopRecording();
    uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextFrame> xFrame(
        xFactory->createInstance(u"com.sun.star.text.TextFrame"_ustr), uno::UNO_QUERY);
    uno::Reference<beans::XPropertySet>(xFrame, uno::UNO_QUERY_THROW)
        ->setPropertyValue(u"AnchorType"_ustr,
                           uno::Any(text::TextContentAnchorType_AT_CHARACTER));
    uno::Reference<text::XTextCursor> xCursor = xHeader->createTextCursor();
    xCursor->gotoStart(false);
    xCursor->goRight(3, false);
    xHeader->insertTextContent(xCursor, xFrame, false);
    xFrame->getText()->setString(u"one two three"_ustr);
    setAuthor(u"Bob"_ustr);
    xCursor = xFrame->getText()->createTextCursor();
    xCursor->gotoStart(false);
    xCursor->goRight(4, false);
    xCursor->goRight(4, true);
    xCursor->setString(u""_ustr);
    const OUString aBefore = getContent();
    CPPUNIT_ASSERT(aBefore.indexOf("one two three") != -1);
    CPPUNIT_ASSERT(aBefore.indexOf("Bob") != -1);

    // WHEN first the deletions are hidden, then the insertions instead, then nothing:
    IDocumentRedlineAccess& rIDRA = getSwDoc()->getIDocumentRedlineAccess();
    const RedlineFlags eOther = rIDRA.GetRedlineFlags() & ~RedlineFlags::ShowMask;
    rIDRA.SetRedlineFlags(eOther | RedlineFlags::ShowInsert);
    rIDRA.SetRedlineFlags(eOther | RedlineFlags::ShowDelete);
    rIDRA.SetRedlineFlags(eOther | RedlineFlags::ShowInsert | RedlineFlags::ShowDelete);

    // THEN the document is as before.
    // Without the accompanying fix in place, this test would have failed: "two" was lost.
    CPPUNIT_ASSERT_EQUAL(aBefore, getContent());
}
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
