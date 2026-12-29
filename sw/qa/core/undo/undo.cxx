/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include <swmodeltestbase.hxx>

#include <com/sun/star/document/XUndoManagerSupplier.hpp>
#include <com/sun/star/text/TextContentAnchorType.hpp>
#include <com/sun/star/text/XTextContent.hpp>

#include <comphelper/propertyvalue.hxx>
#include <comphelper/scopeguard.hxx>
#include <comphelper/sequenceashashmap.hxx>
#include <editeng/lrspitem.hxx>
#include <sfx2/linkmgr.hxx>

#include <unotxdoc.hxx>
#include <docsh.hxx>
#include <wrtsh.hxx>
#include <swdtflvr.hxx>
#include <frameformats.hxx>
#include <fmtcntnt.hxx>
#include <cntfrm.hxx>
#include <fmtpdsc.hxx>
#include <pagefrm.hxx>
#include <rootfrm.hxx>
#include <ndarr.hxx>
#include <ndtxt.hxx>
#include <itabenum.hxx>
#include <redline.hxx>
#include <fmtanchr.hxx>
#include <IDocumentLinksAdministration.hxx>
#include <IDocumentMarkAccess.hxx>
#include <names.hxx>
#include <IDocumentRedlineAccess.hxx>
#include <IDocumentUndoRedo.hxx>

/// Covers sw/source/core/undo/ fixes.
class SwCoreUndoTest : public SwModelTestBase
{
public:
    SwCoreUndoTest()
        : SwModelTestBase(u"/sw/qa/core/undo/data/"_ustr)
    {
    }
};

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testTextboxCutSave)
{
    // Load the document and select all.
    createSwDoc("textbox-cut-save.docx");
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    pWrtShell->SelAll();

    // Cut.
    rtl::Reference<SwTransferable> pTransfer = new SwTransferable(*pWrtShell);
    pTransfer->Cut();

    // Undo.
    pWrtShell->Undo();

    // Save.
    uno::Reference<frame::XStorable> xStorable(mxComponent, uno::UNO_QUERY);
    comphelper::SequenceAsHashMap aMediaDescriptor;
    aMediaDescriptor[u"FilterName"_ustr] <<= u"Office Open XML Text"_ustr;

    // Without the accompanying fix in place, this test would have failed with:
    // void sax_fastparser::FastSaxSerializer::endDocument(): Assertion `mbMarkStackEmpty && maMarkStack.empty()' failed.
    // i.e. failed to save because we tried to write not-well-formed XML.
    xStorable->storeToURL(maTempFile.GetURL(), aMediaDescriptor.getAsConstPropertyValueList());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testTextboxCutUndo)
{
    createSwDoc("textbox-cut-undo.docx");
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    SwDoc* pDoc = pDocShell->GetDoc();

    selectShape(1);
    rtl::Reference<SwTransferable> pTransfer = new SwTransferable(*pWrtShell);
    pTransfer->Cut();
    auto& rSpzFrameFormats = *pDoc->GetSpzFrameFormats();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(0), rSpzFrameFormats.size());

    pWrtShell->Undo();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(2), rSpzFrameFormats.size());

    const SwNodeIndex* pIndex1 = rSpzFrameFormats[0]->GetContent().GetContentIdx();
    const SwNodeIndex* pIndex2 = rSpzFrameFormats[1]->GetContent().GetContentIdx();
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 5
    // - Actual  : 8
    // i.e. the draw frame format had a wrong node index in its content.
    CPPUNIT_ASSERT_EQUAL(pIndex1->GetIndex(), pIndex2->GetIndex());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testTableCopyRedline)
{
    // Given a document with two table cells and redlining enabled:
    createSwDoc("table-copy-redline.odt");
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();

    // When doing select-all, copy, paste and undo:
    pWrtShell->SelAll();
    rtl::Reference<SwTransferable> pTransfer = new SwTransferable(*pWrtShell);
    pTransfer->Copy();
    TransferableDataHelper aHelper(pTransfer);
    SwTransferable::Paste(*pWrtShell, aHelper);

    // Without the accompanying fix in place, this test would have crashed.
    pWrtShell->Undo();
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testImagePropsCreateUndoAndModifyDoc)
{
    createSwDoc("image-as-character.odt");
    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();
    SwXTextDocument* pTextDoc = getSwTextDoc();
    css::uno::Reference<css::beans::XPropertySet> xImage(
        pTextDoc->getGraphicObjects()->getByName(u"Image1"_ustr), css::uno::UNO_QUERY_THROW);

    CPPUNIT_ASSERT(pTextDoc->isSetModifiedEnabled());
    CPPUNIT_ASSERT(!pTextDoc->isModified());
    CPPUNIT_ASSERT(!pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));

    // Check that modifications of the geometry mark document dirty, and create an undo

    xImage->setPropertyValue(u"RelativeWidth"_ustr, css::uno::Any(sal_Int16(80)));

    // Without the fix, this would fail
    CPPUNIT_ASSERT(pTextDoc->isModified());
    CPPUNIT_ASSERT(pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));

    pWrtShell->Undo();
    CPPUNIT_ASSERT(!pTextDoc->isModified());
    CPPUNIT_ASSERT(!pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));

    // Check that modifications of anchor mark document dirty, and create an undo

    xImage->setPropertyValue(u"AnchorType"_ustr,
                             css::uno::Any(css::text::TextContentAnchorType_AT_PARAGRAPH));

    CPPUNIT_ASSERT(pTextDoc->isModified());
    CPPUNIT_ASSERT(pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));

    pWrtShell->Undo();
    CPPUNIT_ASSERT(!pTextDoc->isModified());
    CPPUNIT_ASSERT(!pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));

    // Check that setting the same values do not make it dirty and do not add undo

    xImage->setPropertyValue(u"RelativeWidth"_ustr,
                             xImage->getPropertyValue(u"RelativeWidth"_ustr));
    xImage->setPropertyValue(u"AnchorType"_ustr, xImage->getPropertyValue(u"AnchorType"_ustr));

    CPPUNIT_ASSERT(!pTextDoc->isModified());
    CPPUNIT_ASSERT(!pWrtShell->GetLastUndoInfo(nullptr, nullptr, nullptr));
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testAnchorTypeChangePosition)
{
    // Given a document with a textbox (draw + fly format pair) + an inner image:
    createSwDoc("anchor-type-change-position.docx");
    selectShape(1);
    SwDoc* pDoc = getSwDoc();
    const auto& rFormats = *pDoc->GetSpzFrameFormats();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(3), rFormats.size());
    Point aOldPos;
    {
        const SwFormatHoriOrient& rHoriOrient = rFormats[0]->GetHoriOrient();
        const SwFormatVertOrient& rVertOrient = rFormats[0]->GetVertOrient();
        aOldPos = Point(rHoriOrient.GetPos(), rVertOrient.GetPos());
    }

    // When changing the anchor type + undo:
    dispatchCommand(mxComponent, u".uno:SetAnchorToChar"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // Then make sure the old position is also restored:
    const SwFormatHoriOrient& rHoriOrient = rFormats[0]->GetHoriOrient();
    const SwFormatVertOrient& rVertOrient = rFormats[0]->GetVertOrient();
    Point aNewPos(rHoriOrient.GetPos(), rVertOrient.GetPos());
    // Without the accompanying fix in place, this test would have failed with:
    // - Expected: 789,213
    // - Actual  : 1578,3425
    // i.e. there was a big, unexpected increase in the vertical position after undo.
    CPPUNIT_ASSERT_EQUAL(aOldPos, aNewPos);
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPageDescThatFollowsItself)
{
    createSwDoc();

    SwDoc* pDoc = getSwDoc();

    // Create a custom page desc that has its follow page desc set to itself
    // (that happens by default). This means that, if the current page uses this
    // page desc, then the next page will as well.
    SwPageDesc* pOldPageDesc = pDoc->MakePageDesc(UIName("customPageDesc"), nullptr, true);
    CPPUNIT_ASSERT(pOldPageDesc);
    CPPUNIT_ASSERT_EQUAL(pOldPageDesc, pOldPageDesc->GetFollow());

    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});

    // Without the fix, the follow page desc no longer matches, and the next page
    // would not use the correct page desc.
    SwPageDesc* pNewPageDesc = pDoc->FindPageDesc(UIName("customPageDesc"));
    CPPUNIT_ASSERT(pNewPageDesc);
    CPPUNIT_ASSERT_EQUAL(pNewPageDesc, pNewPageDesc->GetFollow());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testTdf148703CopyFooterAcrossDocuments)
{
    // A document containing some text to overwrite and no custom page styles.
    createSwDoc("tdf148703-dest.odt");

    // A document containing a custom page style, two paragraphs, and a footer.
    uno::Reference<css::lang::XComponent> xSrcComponent
        = loadFromDesktop(createFileURL(u"tdf148703-src.odt"), OUString(), {});

    dispatchCommand(xSrcComponent, u".uno:SelectAll"_ustr, {});
    dispatchCommand(xSrcComponent, u".uno:Copy"_ustr, {});

    dispatchCommand(mxComponent, u".uno:SelectAll"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // Without the fix, the Undo command crashes with:
    // SwUndoDelete::UndoImpl(sw::UndoRedoContext&): Assertion `pStartNode' failed.
    // That happens because the footer nodes remained in the SwNodes
    // after undo and messed up the index where the SwUndoDelete re-inserts
    // the deleted content.

    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // Clear the redo stack by doing any other operation, to test the whether
    // the destructor works.
    uno::Reference<text::XTextDocument> xTextDocument(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XText> xText = xTextDocument->getText();
    uno::Reference<text::XTextCursor> xCursor = xText->createTextCursor();
    xText->insertString(xCursor, u"test"_ustr, /*bAbsorb=*/false);
}

static const SwPageDesc* lcl_getLastPagePageDesc(SwDoc& rDoc)
{
    SwRootFrame* pRootFrame = rDoc.GetAllLayouts()[0];
    const SwPageFrame* pPageFrameIter = pRootFrame->GetLastPage();
    const SwContentFrame* pContentFrame = pPageFrameIter->FindFirstBodyContent();
    const SwFormatPageDesc& rFormatPageDesc = pContentFrame->GetPageDescItem();
    const sw::BroadcastingModify* pMod = rFormatPageDesc.GetDefinedIn();

    if (auto pContentNode = dynamic_cast<const SwContentNode*>(pMod))
        return pContentNode->GetAttr(RES_PAGEDESC).GetPageDesc();

    return nullptr;
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPageDescDelete)
{
    createSwDoc();

    SwDoc* pDoc = getSwDoc();

    // Create two custom page descs such that a page using customPageDesc1 would be followed
    // by a page containing customPageDesc2, and then set the second page of the document
    // to use customPageDesc2. (the first page just uses the default page desc)

    SwPageDesc* pOldPageDesc2 = pDoc->MakePageDesc(UIName("customPageDesc2"), nullptr, true);
    SwPageDesc* pPageDesc1 = pDoc->MakePageDesc(UIName("customPageDesc1"), nullptr, true);
    pPageDesc1->SetFollow(pOldPageDesc2);

    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();

    UIName aName2("customPageDesc2");
    pWrtShell->InsertPageBreak(&aName2);

    CPPUNIT_ASSERT_EQUAL(lcl_getLastPagePageDesc(*pDoc),
                         const_cast<const SwPageDesc*>(pOldPageDesc2));

    pDoc->DelPageDesc(UIName("customPageDesc2"));

    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    SwPageDesc* pNewPageDesc2 = pDoc->FindPageDesc(UIName("customPageDesc2"));

    // After deleting customPageDesc2 and undoing that delete, customPageDesc1 should still
    // have customPageDesc2 as its follow.

    CPPUNIT_ASSERT(pNewPageDesc2);
    CPPUNIT_ASSERT_EQUAL(pNewPageDesc2, pPageDesc1->GetFollow());

    // Deleting customPageDesc2 removed it from the second page of the document. Undoing that
    // delete should have re-added it to the second page.

    CPPUNIT_ASSERT_EQUAL(lcl_getLastPagePageDesc(*pDoc),
                         const_cast<const SwPageDesc*>(pNewPageDesc2));

    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPageDescCreate)
{
    createSwDoc();

    SwDoc* pDoc = getSwDoc();

    // Create two custom page descs such that a page using customPageDesc1 would be followed
    // by a page containing customPageDesc2, and then set the second page of the document
    // to use customPageDesc2. (the first page just uses the default page desc)

    SwPageDesc* pOldPageDesc2 = pDoc->MakePageDesc(UIName("customPageDesc2"), nullptr, true);
    SwPageDesc* pOldPageDesc1 = pDoc->MakePageDesc(UIName("customPageDesc1"), nullptr, true);
    pOldPageDesc1->SetFollow(pOldPageDesc2);

    SwDocShell* pDocShell = getSwDocShell();
    SwWrtShell* pWrtShell = pDocShell->GetWrtShell();

    UIName aName2("customPageDesc2");
    pWrtShell->InsertPageBreak(&aName2);

    CPPUNIT_ASSERT_EQUAL(lcl_getLastPagePageDesc(*pDoc),
                         const_cast<const SwPageDesc*>(pOldPageDesc2));

    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {}); // undo insert page break
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {}); // undo create customPageDesc1
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {}); // undo create customPageDesc2
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});

    SwPageDesc* pNewPageDesc1 = pDoc->FindPageDesc(UIName("customPageDesc1"));
    SwPageDesc* pNewPageDesc2 = pDoc->FindPageDesc(UIName("customPageDesc2"));

    // After undoing past the creation of both custom page descs, and then redoing to the present,
    // both page descs should exist and customPageDesc2 should still follow customPageDesc1.

    CPPUNIT_ASSERT(pNewPageDesc1);
    CPPUNIT_ASSERT(pNewPageDesc2);
    CPPUNIT_ASSERT_EQUAL(pNewPageDesc2, pNewPageDesc1->GetFollow());

    // Undoing the creation of customPageDesc2 removed it from the second page of the document. Redoing
    // should have re-added it to the second page.

    CPPUNIT_ASSERT_EQUAL(lcl_getLastPagePageDesc(*pDoc),
                         const_cast<const SwPageDesc*>(pNewPageDesc2));
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testFooterInsideUndoContext)
{
    // GIVEN a document, where a footer was switched on inside an open undo context:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"First"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"Second"_ustr);
    SwNodes& rNodes = getSwDoc()->GetNodes();
    const SwNodeOffset nNodes = rNodes.Count();
    uno::Reference<document::XUndoManagerSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<document::XUndoManager> xUndoManager = xSupplier->getUndoManager();
    xUndoManager->enterUndoContext(u"step"_ustr);
    pWrtShell->DelLeft();
    dispatchCommand(
        mxComponent,
        u".uno:InsertPageFooter?PageStyle:string=Default%20Page%20Style&On:bool=true"_ustr, {});
    xUndoManager->leaveUndoContext();
    uno::Reference<beans::XPropertySet> xPageStyle(
        getStyles(u"PageStyles"_ustr)->getByName(u"Standard"_ustr), uno::UNO_QUERY);
    CPPUNIT_ASSERT(getProperty<bool>(xPageStyle, u"FooterIsOn"_ustr));
    CPPUNIT_ASSERT(nNodes < rNodes.Count());

    // WHEN the step is undone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // THEN the footer is gone, together with its nodes:
    CPPUNIT_ASSERT(!getProperty<bool>(xPageStyle, u"FooterIsOn"_ustr));
    // Without the accompanying fix in place, the nodes of the footer stayed in the document, and
    // the undo of the deletion before crashed, because its node index was wrong.
    CPPUNIT_ASSERT_EQUAL(nNodes, rNodes.Count());
    CPPUNIT_ASSERT_EQUAL(u"Second"_ustr, getParagraph(2)->getString());

    // AND the older actions can be undone as well:
    while (xUndoManager->isUndoPossible())
        xUndoManager->undo();
    CPPUNIT_ASSERT_EQUAL(1, getParagraphs());
    CPPUNIT_ASSERT_EQUAL(u""_ustr, getParagraph(1)->getString());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testHeaderAndFooterInsideUndoContext)
{
    // GIVEN a document, where a footer and a header were switched on inside an open undo context:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"First"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"Second"_ustr);
    SwNodes& rNodes = getSwDoc()->GetNodes();
    const SwNodeOffset nNodes = rNodes.Count();
    uno::Reference<document::XUndoManagerSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<document::XUndoManager> xUndoManager = xSupplier->getUndoManager();
    xUndoManager->enterUndoContext(u"step"_ustr);
    pWrtShell->DelLeft();
    dispatchCommand(
        mxComponent,
        u".uno:InsertPageFooter?PageStyle:string=Default%20Page%20Style&On:bool=true"_ustr, {});
    dispatchCommand(
        mxComponent,
        u".uno:InsertPageHeader?PageStyle:string=Default%20Page%20Style&On:bool=true"_ustr, {});
    xUndoManager->leaveUndoContext();

    // WHEN the step is undone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // THEN both are gone, together with their nodes:
    uno::Reference<beans::XPropertySet> xPageStyle(
        getStyles(u"PageStyles"_ustr)->getByName(u"Standard"_ustr), uno::UNO_QUERY);
    CPPUNIT_ASSERT(!getProperty<bool>(xPageStyle, u"HeaderIsOn"_ustr));
    CPPUNIT_ASSERT(!getProperty<bool>(xPageStyle, u"FooterIsOn"_ustr));
    CPPUNIT_ASSERT_EQUAL(nNodes, rNodes.Count());
    CPPUNIT_ASSERT_EQUAL(u"Second"_ustr, getParagraph(2)->getString());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPageStyleChangesInsideUndoContext)
{
    // GIVEN a document with a header, and an undo context with a change of the page margin before
    // and after a footer was switched on:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"Body"_ustr);
    dispatchCommand(
        mxComponent,
        u".uno:InsertPageHeader?PageStyle:string=Default%20Page%20Style&On:bool=true"_ustr, {});
    pWrtShell->Insert(u"Header"_ustr);
    pWrtShell->SttEndDoc(/*bStt=*/true);
    SwNodes& rNodes = getSwDoc()->GetNodes();
    const SwNodeOffset nNodes = rNodes.Count();
    uno::Reference<beans::XPropertySet> xPageStyle(
        getStyles(u"PageStyles"_ustr)->getByName(u"Standard"_ustr), uno::UNO_QUERY);
    const sal_Int32 nMargin = getProperty<sal_Int32>(xPageStyle, u"LeftMargin"_ustr);
    auto aSetLeftMargin = [pWrtShell](tools::Long nTwips) {
        SwPageDesc aDesc(pWrtShell->GetPageDesc(0));
        SvxLRSpaceItem aSpace(RES_LR_SPACE);
        aSpace.SetLeft(SvxIndentValue::twips(nTwips));
        aDesc.GetMaster().SetFormatAttr(aSpace);
        pWrtShell->ChgPageDesc(0, aDesc);
    };
    uno::Reference<document::XUndoManagerSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<document::XUndoManager> xUndoManager = xSupplier->getUndoManager();
    xUndoManager->enterUndoContext(u"step"_ustr);
    pWrtShell->EndPara();
    pWrtShell->DelLeft();
    aSetLeftMargin(1000);
    dispatchCommand(
        mxComponent,
        u".uno:InsertPageFooter?PageStyle:string=Default%20Page%20Style&On:bool=true"_ustr, {});
    aSetLeftMargin(2000);
    xUndoManager->leaveUndoContext();

    // WHEN the step is undone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});

    // THEN the footer is gone, together with its nodes, and the header is still there:
    CPPUNIT_ASSERT(!getProperty<bool>(xPageStyle, u"FooterIsOn"_ustr));
    CPPUNIT_ASSERT_EQUAL(nNodes, rNodes.Count());
    CPPUNIT_ASSERT_EQUAL(nMargin, getProperty<sal_Int32>(xPageStyle, u"LeftMargin"_ustr));
    CPPUNIT_ASSERT(getProperty<bool>(xPageStyle, u"HeaderIsOn"_ustr));
    CPPUNIT_ASSERT_EQUAL(
        u"Header"_ustr,
        getProperty<uno::Reference<text::XText>>(xPageStyle, u"HeaderText"_ustr)->getString());
    CPPUNIT_ASSERT_EQUAL(u"Body"_ustr, getParagraph(1)->getString());

    // AND the older actions can be undone as well:
    while (xUndoManager->isUndoPossible())
        xUndoManager->undo();
    CPPUNIT_ASSERT(!getProperty<bool>(xPageStyle, u"HeaderIsOn"_ustr));
    CPPUNIT_ASSERT_EQUAL(u""_ustr, getParagraph(1)->getString());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testRedoPasteAfterCopyOfOtherText)
{
    // GIVEN a document that ends with an empty paragraph, which is copied, pasted at the end, and
    // the paste is undone:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"First"_ustr);
    pWrtShell->SplitNode();
    dispatchCommand(mxComponent, u".uno:SelectAll"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
    dispatchCommand(mxComponent, u".uno:GoToEndOfDoc"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(3, getParagraphs());
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(2, getParagraphs());

    // WHEN something else is copied, and the paste is redone:
    dispatchCommand(mxComponent, u".uno:GoToStartOfDoc"_ustr, {});
    dispatchCommand(mxComponent, u".uno:WordRightSel"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
    // Without the accompanying fix in place, this test would have crashed here: Redo restored the
    // end of the bookmark of the first copy, which had been deleted by the second one.
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});

    // THEN the pasted text is there again:
    CPPUNIT_ASSERT_EQUAL(3, getParagraphs());
    CPPUNIT_ASSERT_EQUAL(u"First"_ustr, getParagraph(1)->getString());
    CPPUNIT_ASSERT_EQUAL(u"First"_ustr, getParagraph(2)->getString());
    CPPUNIT_ASSERT_EQUAL(u""_ustr, getParagraph(3)->getString());
}

/// Pastes a table that is copied from the same document.
class PasteTableTest : public SwCoreUndoTest
{
protected:
    SwWrtShell* m_pWrtShell = nullptr;

    /// Copies a table and the text behind it, and leaves only the lines, with the cursor at the
    /// given place of the second one.
    void copyTable(const OUString& rBehind, const std::vector<OUString>& rLines, sal_Int32 nPos)
    {
        createSwDoc();
        m_pWrtShell = getSwDocShell()->GetWrtShell();
        SwInsertTableOptions aOptions(SwInsertTableFlags::NONE, 0);
        m_pWrtShell->InsertTable(aOptions, /*nRows=*/1, /*nCols=*/2);
        m_pWrtShell->SttEndDoc(/*bStt=*/true);
        m_pWrtShell->Insert(u"cell"_ustr);
        m_pWrtShell->SttEndDoc(/*bStt=*/false);
        m_pWrtShell->Insert(rBehind);
        m_pWrtShell->SelAll();
        dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
        m_pWrtShell->DelRight();
        CPPUNIT_ASSERT_EQUAL(u"/"_ustr, getText());
        for (size_t i = 0; i < rLines.size(); ++i)
        {
            if (i)
                m_pWrtShell->SplitNode();
            m_pWrtShell->Insert(rLines[i]);
        }
        const SwNodes& rNodes = getSwDoc()->GetNodes();
        const SwNodeOffset nLine = rNodes.GetEndOfContent().StartOfSectionIndex()
                                   + (rLines.size() > 1 ? SwNodeOffset(2) : SwNodeOffset(1));
        m_pWrtShell->GetCursor()->GetPoint()->Assign(*rNodes[nLine]->GetContentNode(), nPos);
        // not the actions before it
        m_pWrtShell->GetDoc()->GetIDocumentUndoRedo().DelAllUndoObj();
    }

    /// The lines of the body, and [the cells] of its tables.
    OUString getText()
    {
        OUStringBuffer aRet;
        const SwNodes& rNodes = getSwDoc()->GetNodes();
        for (SwNodeOffset n = rNodes.GetEndOfContent().StartOfSectionIndex() + 1;
             n < rNodes.GetEndOfContent().GetIndex(); ++n)
        {
            const SwNode* pNode = rNodes[n];
            if (pNode->IsTableNode())
                aRet.append("[");
            else if (pNode->IsEndNode() && pNode->StartOfSectionNode()->IsTableNode())
                aRet.append("]");
            else if (pNode->IsTextNode())
                aRet.append(pNode->GetTextNode()->GetText()
                            + (pNode->FindTableNode() ? u"|" : u"/"));
        }
        return aRet.makeStringAndClear();
    }

    /// Pastes, and checks the text after it, after Undo and after Redo, twice.
    void pasteUndoRedo(const OUString& rBefore, const OUString& rPasted)
    {
        CPPUNIT_ASSERT_EQUAL(rBefore, getText());
        dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});
        CPPUNIT_ASSERT_EQUAL(rPasted, getText());
        for (int i = 0; i < 2; ++i)
        {
            dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
            CPPUNIT_ASSERT_EQUAL(rBefore, getText());
            dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
            CPPUNIT_ASSERT_EQUAL(rPasted, getText());
        }
    }
};

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoPasteTableAtDocEnd)
{
    // GIVEN a copied table, and the cursor at the end of the only line:
    copyTable(u""_ustr, { u"After"_ustr }, 5);

    // WHEN it is pasted, undone and redone,
    // THEN the line keeps its text. Without the accompanying fix in place, this test would have
    // failed with
    // - Expected: After/
    // - Actual  : /
    // i.e. Undo of the paste deleted the text of the line, too.
    pasteUndoRedo(u"After/"_ustr, u"After/[cell||]/"_ustr);
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoPasteTableBetweenParagraphs)
{
    // GIVEN a copied table, and the cursor at the end of a line that is followed by another one:
    copyTable(u""_ustr, { u"First"_ustr, u"Middle"_ustr, u"Last line"_ustr }, 6);

    // WHEN it is pasted, undone and redone,
    // THEN both lines keep their text. Without the accompanying fix in place, this test would have
    // failed with
    // - Expected: First/Middle/Last line/
    // - Actual  : First/ine/
    pasteUndoRedo(u"First/Middle/Last line/"_ustr, u"First/Middle/[cell||]Last line/"_ustr);

    // and after Undo the cursor is back at the end of the line, where the table was pasted:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    m_pWrtShell->Insert(u"!"_ustr);
    CPPUNIT_ASSERT_EQUAL(u"First/Middle!/Last line/"_ustr, getText());
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoPasteTableAndTextAtEndOfParagraph)
{
    // GIVEN a copied table with text behind it, and the cursor at the end of a line that is
    // followed by another one:
    copyTable(u"behind"_ustr, { u"First"_ustr, u"Middle"_ustr, u"Last line"_ustr }, 6);

    // WHEN it is pasted, undone and redone,
    // THEN the text is in a line of its own. Without the accompanying fix in place, this test would
    // have failed with
    // - Expected: First/Middle/[cell||]behind/Last line/
    // - Actual  : First/Middle/[cell||]Last lbehindine/
    pasteUndoRedo(u"First/Middle/Last line/"_ustr, u"First/Middle/[cell||]behind/Last line/"_ustr);
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoPasteTableAndTextAtStartOfParagraph)
{
    // GIVEN a copied table with text behind it, and the cursor at the start of a heading:
    copyTable(u"behind"_ustr, { u"First"_ustr, u"Middle"_ustr, u"Last line"_ustr }, 0);
    uno::Reference<beans::XPropertySet> xHeading(getParagraph(2), uno::UNO_QUERY);
    xHeading->setPropertyValue(u"ParaStyleName"_ustr, uno::Any(u"Heading 1"_ustr));

    // WHEN it is pasted, undone and redone,
    // THEN nothing of the pasted text is left after Undo. Without the accompanying fix in place,
    // this test would have failed with
    // - Expected: First/Middle/Last line/
    // - Actual  : First/behindMiddle/Last line/
    pasteUndoRedo(u"First/Middle/Last line/"_ustr, u"First/[cell||]behindMiddle/Last line/"_ustr);

    // and the paragraph in front of the table keeps its style: it became a heading, too.
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(u"Standard"_ustr,
                         getProperty<OUString>(getParagraph(1), u"ParaStyleName"_ustr));
    CPPUNIT_ASSERT_EQUAL(u"Heading 1"_ustr,
                         getProperty<OUString>(getParagraph(2), u"ParaStyleName"_ustr));
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoAllRedoAllPasteTable)
{
    // GIVEN a copied table, and a line that was typed before the table is pasted behind it:
    copyTable(u""_ustr, { u""_ustr }, 0);
    m_pWrtShell->Insert(u"After"_ustr);
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(u"After/[cell||]/"_ustr, getText());

    // WHEN everything is undone, and redone:
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(u"/"_ustr, getText());
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});

    // THEN the document is the same as before. Without the accompanying fix in place, this test
    // would have failed: the placeholder of a failed Undo, "!!br0ken!!", was in the text.
    CPPUNIT_ASSERT_EQUAL(u"After/[cell||]/"_ustr, getText());
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testUndoPasteTableTracked)
{
    // GIVEN a copied table, the cursor at the end of a line, and changes are recorded:
    copyTable(u""_ustr, { u"First"_ustr, u"Middle"_ustr, u"Last line"_ustr }, 6);
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});

    // WHEN it is pasted, undone and redone:
    pasteUndoRedo(u"First/Middle/Last line/"_ustr, u"First/Middle/[cell||]Last line/"_ustr);

    // THEN there is one change, that starts at the table and not at the line in front of it:
    const SwRedlineTable& rTable = getSwDoc()->getIDocumentRedlineAccess().GetRedlineTable();
    CPPUNIT_ASSERT_EQUAL(static_cast<SwRedlineTable::size_type>(1), rTable.size());
    CPPUNIT_ASSERT(rTable[0]->Start()->GetNode().IsTableNode());
}

CPPUNIT_TEST_FIXTURE(PasteTableTest, testRedoPasteTableKeepsAnchor)
{
    // GIVEN a copied table, the cursor at the start of a line, and a frame that is anchored to a
    // character of that line:
    copyTable(u""_ustr, { u"First"_ustr, u"Middle"_ustr }, 0);
    uno::Reference<lang::XMultiServiceFactory> xFactory(mxComponent, uno::UNO_QUERY);
    uno::Reference<text::XTextContent> xFrame(
        xFactory->createInstance(u"com.sun.star.text.TextFrame"_ustr), uno::UNO_QUERY);
    uno::Reference<beans::XPropertySet> xFrameProps(xFrame, uno::UNO_QUERY);
    xFrameProps->setPropertyValue(u"AnchorType"_ustr,
                                  uno::Any(text::TextContentAnchorType_AT_CHARACTER));
    uno::Reference<text::XTextRange> xLine = getParagraph(2);
    uno::Reference<text::XTextCursor> xCursor
        = xLine->getText()->createTextCursorByRange(xLine->getStart());
    xCursor->goRight(3, /*bExpand=*/false);
    xCursor->getText()->insertTextContent(xCursor, xFrame, /*bAbsorb=*/false);

    // WHEN it is pasted, undone and redone:
    pasteUndoRedo(u"First/Middle/"_ustr, u"First/[cell||]Middle/"_ustr);

    // THEN the frame is still anchored to its character. Without the accompanying fix in place, this
    // test would have failed: Redo moved the anchor to the end of the line in front of the table.
    const sw::SpzFrameFormats& rFormats = *getSwDoc()->GetSpzFrameFormats();
    CPPUNIT_ASSERT_EQUAL(static_cast<size_t>(1), rFormats.size());
    const SwPosition* pAnchor = rFormats[0]->GetAnchor().GetContentAnchor();
    CPPUNIT_ASSERT_EQUAL(u"Middle"_ustr, pAnchor->GetNode().GetTextNode()->GetText());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(3), pAnchor->GetContentIndex());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testRedoAllAfterCopyOfTable)
{
    // GIVEN a table between two lines, where the text from the first cell to behind the table is
    // copied. That sets a bookmark for a DDE link.
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"Before"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"After"_ustr);
    pWrtShell->Up(/*bSelect=*/false);
    dispatchCommand(mxComponent, u".uno:TrackChanges"_ustr, {});
    SwInsertTableOptions aOptions(SwInsertTableFlags::NONE, 0);
    pWrtShell->InsertTable(aOptions, /*nRows=*/2, /*nCols=*/2);
    for (int i = 0; i < 4; ++i)
    {
        if (i)
            dispatchCommand(mxComponent, u".uno:JumpToNextCell"_ustr, {});
        pWrtShell->Insert(u"cell"_ustr);
    }
    pWrtShell->SttEndDoc(/*bStt=*/true);
    dispatchCommand(mxComponent, u".uno:NextTrackedChange"_ustr, {});
    CPPUNIT_ASSERT(pWrtShell->GetCursor()->HasMark());
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
    CPPUNIT_ASSERT(
        !getSwDoc()->getIDocumentLinksAdministration().GetLinkManager().GetServers().empty());

    // WHEN everything is undone, and redone:
    uno::Reference<document::XUndoManagerSupplier> xSupplier(mxComponent, uno::UNO_QUERY);
    uno::Reference<document::XUndoManager> xUndoManager = xSupplier->getUndoManager();
    while (xUndoManager->isUndoPossible())
        dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(u""_ustr, getParagraph(1)->getString());
    // Without the accompanying fix in place, this test would have failed here, and could have crashed
    // in Redo: the DDE link was still there, and used the bookmark, which was deleted.
    CPPUNIT_ASSERT(
        getSwDoc()->getIDocumentLinksAdministration().GetLinkManager().GetServers().empty());
    while (xUndoManager->isRedoPossible())
        dispatchCommand(mxComponent, u".uno:Redo"_ustr, {});

    // THEN the text is back:
    CPPUNIT_ASSERT_EQUAL(u"Before"_ustr, getParagraph(1)->getString());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPasteSectionWithTableIntoFootnote)
{
    // GIVEN copied text with a section in the middle, which has a table and a line behind it:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"front"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"behind"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->Insert(u"end"_ustr);
    const SwNodes& rNodes = getSwDoc()->GetNodes();
    const SwNodeOffset nFirst = rNodes.GetEndOfContent().StartOfSectionIndex() + 1;
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->Down(/*bSelect=*/false);
    pWrtShell->EndPara(/*bSelect=*/true);
    dispatchCommand(mxComponent, u".uno:InsertSection"_ustr,
                    { comphelper::makePropertyValue(u"RegionName"_ustr, u"Mine"_ustr) });
    CPPUNIT_ASSERT(rNodes[nFirst + 1]->IsSectionNode());
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->Down(/*bSelect=*/false);
    pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/2,
                           /*nCols=*/2);
    CPPUNIT_ASSERT(rNodes[nFirst + 2]->IsTableNode());
    rNodes[nFirst + 4]->GetTextNode()->InsertText(
        u"cell"_ustr, SwContentIndex(rNodes[nFirst + 4]->GetTextNode(), 0));
    // with a bookmark in the last line
    pWrtShell->SttEndDoc(/*bStt=*/false);
    SwPaM aEnd(*pWrtShell->GetCursor()->GetPoint());
    aEnd.SetMark();
    aEnd.GetMark()->SetContent(1);
    IDocumentMarkAccess& rMarks = *getSwDoc()->getIDocumentMarkAccess();
    rMarks.makeMark(aEnd, SwMarkName(u"mark"_ustr), IDocumentMarkAccess::MarkType::BOOKMARK,
                    sw::mark::InsertMode::New);
    pWrtShell->SttEndDoc(/*bStt=*/true);
    dispatchCommand(mxComponent, u".uno:EndOfDocumentSel"_ustr, {});
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});

    // WHEN it is pasted into a footnote:
    pWrtShell->SttEndDoc(/*bStt=*/false);
    pWrtShell->InsertFootnote(OUString());
    pWrtShell->Insert(u"note"_ustr);
    const SwNodeOffset nNodes = rNodes.Count();
    // Without the accompanying fix in place, this test would have crashed here: a footnote cannot
    // have a table, so only its text is copied, but then the nodes behind the section were copied,
    // too, up to the end of the nodes array.
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});

    // THEN the text of the table is there, and Undo removes it again:
    OUString aText;
    for (SwNodeOffset n(0); n < rNodes.GetEndOfInserts().GetIndex(); ++n)
    {
        CPPUNIT_ASSERT(!rNodes[n]->IsTableNode());
        if (rNodes[n]->IsTextNode())
            aText += rNodes[n]->GetTextNode()->GetText() + "/";
    }
    CPPUNIT_ASSERT_EQUAL(u"notefront/cell////behind/end/"_ustr, aText);
    // and the bookmark is in the last line of the footnote:
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), rMarks.getBookmarksCount());
    const sw::mark::MarkBase* pCopy = *rMarks.getBookmarksBegin();
    CPPUNIT_ASSERT_EQUAL(u"end"_ustr, pCopy->GetMarkPos().GetNode().GetTextNode()->GetText());
    CPPUNIT_ASSERT(pCopy->GetMarkPos().GetNode() < rNodes.GetEndOfInserts());
    dispatchCommand(mxComponent, u".uno:Undo"_ustr, {});
    CPPUNIT_ASSERT_EQUAL(nNodes, rNodes.Count());
}

CPPUNIT_TEST_FIXTURE(SwCoreUndoTest, testPasteSectionBehindFirstLine)
{
    // GIVEN a copied section that starts with a table, and a document with one line, and an empty
    // paragraph behind it:
    createSwDoc();
    SwWrtShell* pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"section"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->EndPara(/*bSelect=*/true);
    dispatchCommand(mxComponent, u".uno:InsertSection"_ustr,
                    { comphelper::makePropertyValue(u"RegionName"_ustr, u"Mine"_ustr) });
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->InsertTable(SwInsertTableOptions(SwInsertTableFlags::NONE, 0), /*nRows=*/1,
                           /*nCols=*/1);
    for (int i = 0; i < 3; ++i)
        pWrtShell->SelAll();
    dispatchCommand(mxComponent, u".uno:Copy"_ustr, {});
    uno::Reference<lang::XComponent> xSource = mxComponent;
    comphelper::ScopeGuard g([&xSource] { xSource->dispose(); });
    mxComponent.clear();
    createSwDoc();
    pWrtShell = getSwDocShell()->GetWrtShell();
    pWrtShell->Insert(u"line"_ustr);
    pWrtShell->SplitNode();
    pWrtShell->SttEndDoc(/*bStt=*/true);
    pWrtShell->EndPara();

    // WHEN the section is pasted at the end of the line:
    dispatchCommand(mxComponent, u".uno:Paste"_ustr, {});

    // THEN the empty paragraph is still there.
    // Without the accompanying fix in place, this test would have failed: it was deleted, and the
    // document ended with the section.
    const SwNodes& rNodes = getSwDoc()->GetNodes();
    const SwNodeOffset nLast = rNodes.GetEndOfContent().GetIndex() - 1;
    CPPUNIT_ASSERT(rNodes[rNodes.GetEndOfContent().StartOfSectionIndex() + 2]->IsSectionNode());
    CPPUNIT_ASSERT(rNodes[nLast]->IsTextNode());
    CPPUNIT_ASSERT(!rNodes[nLast]->FindSectionNode());
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab: */
