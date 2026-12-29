/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "helper/qahelper.hxx"

#include <attrib.hxx>
#include <colorscale.hxx>
#include <conditio.hxx>
#include <document.hxx>
#include <formulacell.hxx>
#include <patattr.hxx>
#include <scitems.hxx>

#include <com/sun/star/container/XIndexAccess.hpp>
#include <com/sun/star/container/XNamed.hpp>
#include <com/sun/star/document/XUndoManagerSupplier.hpp>
#include <com/sun/star/drawing/XDrawPageSupplier.hpp>
#include <com/sun/star/frame/XModel.hpp>
#include <com/sun/star/frame/XModel2.hpp>
#include <com/sun/star/frame/XStorable.hpp>
#include <com/sun/star/sheet/ConditionEntryType.hpp>
#include <com/sun/star/sheet/ColorScaleEntryType.hpp>
#include <com/sun/star/sheet/ConditionOperator.hpp>
#include <com/sun/star/sheet/DataBarEntryType.hpp>
#include <com/sun/star/sheet/IconSetFormatEntry.hpp>
#include <com/sun/star/sheet/ValidationType.hpp>
#include <com/sun/star/sheet/XActivationBroadcaster.hpp>
#include <com/sun/star/sheet/XArrayFormulaRange.hpp>
#include <com/sun/star/sheet/XCellRangeData.hpp>
#include <com/sun/star/sheet/XCellRangeFormula.hpp>
#include <com/sun/star/sheet/XColorScaleEntry.hpp>
#include <com/sun/star/sheet/XConditionalFormats.hpp>
#include <com/sun/star/sheet/XDataBarEntry.hpp>
#include <com/sun/star/sheet/XIconSetEntry.hpp>
#include <com/sun/star/sheet/XNamedRanges.hpp>
#include <com/sun/star/sheet/XSheetAnnotationsSupplier.hpp>
#include <com/sun/star/sheet/XSheetCellRangeContainer.hpp>
#include <com/sun/star/sheet/XSheetCondition.hpp>
#include <com/sun/star/sheet/XSheetConditionalEntries.hpp>
#include <com/sun/star/sheet/XSpreadsheetDocument.hpp>
#include <com/sun/star/sheet/XSpreadsheetView.hpp>
#include <com/sun/star/sheet/XViewFreezable.hpp>
#include <com/sun/star/sheet/XViewSplitable.hpp>
#include <com/sun/star/sheet/XViewPane.hpp>
#include <com/sun/star/table/XTableChartsSupplier.hpp>
#include <com/sun/star/text/XSimpleText.hpp>
#include <com/sun/star/text/XTextRange.hpp>
#include <com/sun/star/util/XCloseable.hpp>
#include <com/sun/star/util/XMergeable.hpp>
#include <com/sun/star/util/XProtectable.hpp>

#include <comphelper/propertyvalue.hxx>
#include <cppuhelper/implbase.hxx>
#include <rtl/ref.hxx>
#include <tools/stream.hxx>
#include <vcl/svapp.hxx>

#include <chrono>
#include <functional>
#include <future>
#include <utility>
#include <vector>

using namespace css;

namespace
{
/// Undo for changes over UNO, recorded with the document property RecordUnoUndo.
class ScUnoUndoTest : public ScModelTestBase
{
public:
    ScUnoUndoTest()
        : ScModelTestBase(u"sc/qa/unit/data"_ustr)
    {
    }

protected:
    uno::Reference<sheet::XSpreadsheet> sheet(sal_Int32 nSheet)
    {
        uno::Reference<container::XIndexAccess> xSheets(
            mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets(),
            uno::UNO_QUERY_THROW);
        return uno::Reference<sheet::XSpreadsheet>(xSheets->getByIndex(nSheet),
                                                   uno::UNO_QUERY_THROW);
    }
    uno::Reference<drawing::XDrawPage> page(sal_Int32 nSheet)
    {
        return sheet(nSheet).queryThrow<drawing::XDrawPageSupplier>()->getDrawPage();
    }
    uno::Reference<beans::XPropertySet> shape(sal_Int32 nShape)
    {
        return uno::Reference<beans::XPropertySet>(page(1)->getByIndex(nShape),
                                                   uno::UNO_QUERY_THROW);
    }
    uno::Reference<beans::XPropertySet> add(const OUString& rKind, awt::Point aPoint)
    {
        uno::Reference<drawing::XShape> xShape(
            mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
                "com.sun.star.drawing." + rKind),
            uno::UNO_QUERY_THROW);
        xShape->setPosition(aPoint);
        xShape->setSize({ 3000, 2000 });
        page(1)->add(xShape);
        return xShape.queryThrow<beans::XPropertySet>();
    }
    uno::Reference<document::XUndoManager> undoManager()
    {
        return mxComponent.queryThrow<document::XUndoManagerSupplier>()->getUndoManager();
    }
    uno::Reference<sheet::XSpreadsheetView> view()
    {
        return uno::Reference<sheet::XSpreadsheetView>(
            mxComponent.queryThrow<frame::XModel>()->getCurrentController(), uno::UNO_QUERY_THROW);
    }

    /// Two sheets with values, the first in front; the second has a shape, if asked for.
    void createWorkbook(bool bShape)
    {
        if (mxComponent.is())
            dispose();
        createScDoc();
        mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets()->insertNewByName(
            u"Data"_ustr, 1);
        for (sal_Int32 i = 0; i < 5; ++i)
            sheet(1)->getCellByPosition(0, i)->setValue(i);
        view()->setActiveSheet(sheet(0));
        if (bShape)
            add(u"RectangleShape"_ustr, { 6000, 500 });
        undoManager()->clear();
    }

    /// The whole document as a flat file without its dates; of its views only the split panes.
    OString saved()
    {
        const OUString aUrl = maTempFile.GetURL();
        mxComponent.queryThrow<frame::XStorable>()->storeToURL(
            aUrl, { comphelper::makePropertyValue(
                      u"FilterName"_ustr, u"OpenDocument Spreadsheet Flat XML"_ustr) });
        SvFileStream aStream(aUrl, StreamMode::READ);
        OStringBuffer aText;
        bool bSkip = false;
        for (OStringBuffer aLine; aStream.ReadLine(aLine);)
        {
            const std::string_view aView(aLine);
            const auto has = [&aView](std::string_view aPart) { return aView.find(aPart) != aView.npos; };
            if (has("<office:meta>") || has("<office:settings>"))
                bSkip = true;
            if (!bSkip || has("Split"))
                aText.append(aView).append('\n');
            if (has("</office:meta>") || has("</office:settings>"))
                bSkip = false;
        }
        return aText.makeStringAndClear();
    }

    static void assertSame(const std::string& rWhat, const OString& rExpected, const OString& rFound)
    {
        if (rExpected == rFound)
            return;
        sal_Int32 i = 0;
        while (i < rExpected.getLength() && i < rFound.getLength() && rExpected[i] == rFound[i])
            ++i;
        const auto around = [i](const OString& r) {
            const sal_Int32 nStart = std::max<sal_Int32>(0, i - 300);
            return std::string(r.copy(nStart, std::min<sal_Int32>(600, r.getLength() - nStart)));
        };
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat, around(rExpected), around(rFound));
    }

    void record(bool bRecord)
    {
        mxComponent.queryThrow<beans::XPropertySet>()->setPropertyValue(u"RecordUnoUndo"_ustr,
                                                                        uno::Any(bRecord));
    }

    void call(const std::function<void()>& rChange)
    {
        undoManager()->enterUndoContext(u"AI Edits"_ustr);
        record(true);
        rChange();
        record(false);
        undoManager()->leaveUndoContext();
    }

    /// The user edits before the call; then one Undo, Redo, Undo, and the user's own Undo.
    void check(const std::string& rWhat, bool bShape, const std::function<void()>& rChange)
    {
        createWorkbook(bShape);
        // The first time leaves a trace in the file that nobody sees: an empty list of forms, or
        // an empty style for cells that have had a conditional format.
        call(rChange);
        undoManager()->undo();
        undoManager()->clear();

        const OString aStart = saved();
        sheet(1)->getCellByPosition(3, 0)->setValue(42);
        const OString aBefore = saved();
        const uno::Sequence<OUString> aTitles = undoManager()->getAllUndoActionTitles();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), aTitles.getLength());

        call(rChange);
        const OString aAfter = saved();
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": has an effect", aBefore != aAfter);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat + ": one step", sal_Int32(2),
                                     undoManager()->getAllUndoActionTitles().getLength());

        undoManager()->undo();
        assertSame(rWhat + ": undo", aBefore, saved());
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": the user's steps",
                               aTitles == undoManager()->getAllUndoActionTitles());
        undoManager()->redo();
        assertSame(rWhat + ": redo", aAfter, saved());
        undoManager()->undo();
        assertSame(rWhat + ": second undo", aBefore, saved());
        undoManager()->undo();
        assertSame(rWhat + ": undo of the user's step", aStart, saved());
    }

    /// A conditional format of the cells A1:A5 on the second sheet, without rules yet.
    uno::Reference<sheet::XConditionalFormat> addFormat()
    {
        uno::Reference<beans::XPropertySet> xSheet(sheet(1), uno::UNO_QUERY_THROW);
        uno::Reference<sheet::XConditionalFormats> xFormats(
            xSheet->getPropertyValue(u"ConditionalFormats"_ustr), uno::UNO_QUERY_THROW);
        uno::Reference<sheet::XSheetCellRangeContainer> xRanges(
            mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
                u"com.sun.star.sheet.SheetCellRanges"_ustr),
            uno::UNO_QUERY_THROW);
        xRanges->addRangeAddress({ 1, 0, 0, 0, 4 }, false);
        xFormats->createByRange(xRanges.queryThrow<sheet::XSheetCellRanges>());
        return xFormats->getConditionalFormats()[0];
    }

    /// One of every kind: a condition, a colour scale, data bars, icons and a date. Over UNO some
    /// of them can only be made without entries.
    uno::Reference<sheet::XConditionalFormat> addEveryKind()
    {
        ScDocument& rDoc = *getScDoc();
        const ScRange aRange(0, 0, 1, 0, 4, 1);
        auto pFormat = std::make_unique<ScConditionalFormat>(0, rDoc);
        pFormat->SetRange(ScRangeList(aRange));
        pFormat->AddEntry(new ScCondFormatEntry(ScConditionMode::Equal, u"1"_ustr, u""_ustr, rDoc,
                                                aRange.aStart, u"Good"_ustr));
        auto pScale = new ScColorScaleFormat(rDoc);
        pScale->AddEntry(new ScColorScaleEntry(0, COL_RED));
        pScale->AddEntry(new ScColorScaleEntry(4, COL_GREEN));
        pFormat->AddEntry(pScale);
        auto pBars = new ScDataBarFormat(rDoc);
        pBars->SetDataBarData(new ScDataBarFormatData);
        pFormat->AddEntry(pBars);
        auto pIcons = new ScIconSetFormat(rDoc);
        auto pData = new ScIconSetFormatData(IconSet_3Arrows);
        for (double fValue : { 0, 2, 3 })
            pData->m_Entries.emplace_back(new ScColorScaleEntry(fValue, COL_RED));
        pIcons->SetIconSetData(pData);
        pFormat->AddEntry(pIcons);
        auto pDate = new ScCondDateFormatEntry(rDoc);
        pDate->SetDateType(condformat::TODAY);
        pDate->SetStyleName(u"Good"_ustr);
        pFormat->AddEntry(pDate);
        const sal_uInt32 nKey = rDoc.AddCondFormat(std::move(pFormat), 1);
        rDoc.AddCondFormatData(ScRangeList(aRange), 1, nKey);
        uno::Reference<beans::XPropertySet> xSheet(sheet(1), uno::UNO_QUERY_THROW);
        return uno::Reference<sheet::XConditionalFormats>(
                   xSheet->getPropertyValue(u"ConditionalFormats"_ustr), uno::UNO_QUERY_THROW)
            ->getConditionalFormats()[0];
    }

    void addDataBars()
    {
        auto xFormat = addFormat();
        xFormat->createEntry(sheet::ConditionEntryType::DATABAR, 0);
        uno::Reference<beans::XPropertySet> xBar(xFormat->getByIndex(0), uno::UNO_QUERY_THROW);
        xBar->setPropertyValue(u"Color"_ustr, uno::Any(sal_Int32(0x638EC6)));
        uno::Sequence<uno::Reference<sheet::XDataBarEntry>> aEnds;
        xBar->getPropertyValue(u"DataBarEntries"_ustr) >>= aEnds;
        CPPUNIT_ASSERT_EQUAL(sal_Int32(2), aEnds.getLength());
        aEnds[0]->setType(sheet::DataBarEntryType::DATABAR_AUTO);
        aEnds[1]->setType(sheet::DataBarEntryType::DATABAR_MAX);
    }
};

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testShapes)
{
    // Given a workbook and a step of the user, when a shape is changed over UNO, then one Undo
    // brings the workbook back, Redo does the change again, and the step of the user still works.
    check("first shape", false, [this] {
        auto xShape = add(u"EllipseShape"_ustr, { 100, 200 });
        xShape.queryThrow<text::XTextRange>()->setString(u"x"_ustr);
        xShape->setPropertyValue(u"FillColor"_ustr, uno::Any(sal_Int32(255)));
    });
    check("text and place", true, [this] {
        shape(0).queryThrow<text::XTextRange>()->setString(u"x"_ustr);
        shape(0).queryThrow<drawing::XShape>()->setPosition({ 100, 200 });
    });
    check("anchor", true, [this] {
        shape(0)->setPropertyValue(u"Anchor"_ustr, uno::Any(sheet(1)->getCellByPosition(1, 1)));
        shape(0)->setPropertyValue(u"ResizeWithCell"_ustr, uno::Any(true));
    });
    check("deleted", true,
          [this] { page(1)->remove(shape(0).queryThrow<drawing::XShape>()); });
    check("with cells", true, [this] {
        shape(0).queryThrow<drawing::XShape>()->setPosition({ 100, 2000 });
        sheet(1)->getCellByPosition(0, 0)->setFormula(u"x"_ustr);
        shape(0).queryThrow<drawing::XShape>()->setPosition({ 300, 4000 });
    });
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testComment)
{
    // The same for the comment of a cell, whose box is an object of the drawing layer.
    check("comment", false, [this] {
        sheet(1).queryThrow<sheet::XSheetAnnotationsSupplier>()->getAnnotations()->insertNew(
            { 1, 1, 1 }, u"x"_ustr);
    });
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testDataBars)
{
    // The same for data bars, which UNO fills in one by one.
    check("data bars", false, [this] { addDataBars(); });
    check("data bars again", false, [this] {
        addDataBars();
        uno::Reference<beans::XPropertySet> xSheet(sheet(1), uno::UNO_QUERY_THROW);
        uno::Reference<sheet::XConditionalFormats> xFormats(
            xSheet->getPropertyValue(u"ConditionalFormats"_ustr), uno::UNO_QUERY_THROW);
        uno::Reference<beans::XPropertySet> xFormat(xFormats->getConditionalFormats()[0],
                                                    uno::UNO_QUERY_THROW);
        xFormats->removeByID(xFormat->getPropertyValue(u"ID"_ustr).get<sal_Int32>());
        addDataBars();
    });
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFreeze)
{
    // The same for frozen panes, which belong to the view of a sheet.
    const auto freeze = [this](sal_Int32 nColumns, sal_Int32 nRows) {
        view()->setActiveSheet(sheet(1));
        view().queryThrow<sheet::XViewFreezable>()->freezeAtPosition(nColumns, nRows);
        view()->setActiveSheet(sheet(0));
    };
    check("freeze", false, [&freeze] { freeze(1, 2); });
    check("freeze and unfreeze and freeze", false, [&freeze] {
        freeze(1, 2);
        freeze(0, 0);
        freeze(0, 1);
    });

    createWorkbook(false);
    freeze(1, 2);
    const OString aFrozen = saved();
    call([&freeze] { freeze(0, 0); });
    CPPUNIT_ASSERT(aFrozen != saved());
    undoManager()->undo();
    assertSame("unfreeze: undo", aFrozen, saved());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testDeletedSheet)
{
    // Given formulas that point to another sheet, when that sheet is deleted over UNO and this is
    // undone, then the formulas point to it again.
    createWorkbook(false);
    const std::vector<OUString> aFormulas{ u"=$Data.A2+1"_ustr, u"=SUM($Data.A1:A5)"_ustr };
    for (size_t i = 0; i < aFormulas.size(); ++i)
        sheet(0)->getCellByPosition(i, 0)->setFormula(aFormulas[i]);
    undoManager()->clear();
    const auto formula = [this](sal_Int32 i) { return sheet(0)->getCellByPosition(i, 0)->getFormula(); };

    call([this] {
        mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets()->removeByName(
            u"Data"_ustr);
    });
    CPPUNIT_ASSERT(formula(0) != aFormulas[0]);

    undoManager()->undo();
    CPPUNIT_ASSERT_EQUAL(aFormulas[0], formula(0));
    CPPUNIT_ASSERT_EQUAL(aFormulas[1], formula(1));
    CPPUNIT_ASSERT_EQUAL(10.0, sheet(0)->getCellByPosition(1, 0)->getValue());
    undoManager()->redo();
    CPPUNIT_ASSERT(formula(0) != aFormulas[0]);
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testReferencesToDeletedSheet)
{
    // Given a conditional format, a validity rule, a name and a chart that point to another sheet,
    // when that sheet is deleted over UNO, then Undo brings all of them back and Redo works.
    createWorkbook(false);
    auto xCells = sheet(0)->getCellRangeByName(u"A1:A3"_ustr).queryThrow<beans::XPropertySet>();
    uno::Reference<sheet::XSheetConditionalEntries> xRules(
        xCells->getPropertyValue(u"ConditionalFormat"_ustr), uno::UNO_QUERY_THROW);
    xRules->addNew({ comphelper::makePropertyValue(u"Operator"_ustr,
                                                   sheet::ConditionOperator_FORMULA),
                     comphelper::makePropertyValue(u"Formula1"_ustr, u"$Data.$A$2>0"_ustr),
                     comphelper::makePropertyValue(u"StyleName"_ustr, u"Good"_ustr) });
    xCells->setPropertyValue(u"ConditionalFormat"_ustr, uno::Any(xRules));
    uno::Reference<beans::XPropertySet> xRule(xCells->getPropertyValue(u"Validation"_ustr),
                                              uno::UNO_QUERY_THROW);
    xRule->setPropertyValue(u"Type"_ustr, uno::Any(sheet::ValidationType_LIST));
    xRule.queryThrow<sheet::XSheetCondition>()->setFormula1(u"$Data.$A$1:$A$5"_ustr);
    xCells->setPropertyValue(u"Validation"_ustr, uno::Any(xRule));
    uno::Reference<sheet::XNamedRanges> xNames(
        mxComponent.queryThrow<beans::XPropertySet>()->getPropertyValue(u"NamedRanges"_ustr),
        uno::UNO_QUERY_THROW);
    xNames->addNewByName(u"Second"_ustr, u"$Data.$A$2"_ustr, {}, 0);
    sheet(0).queryThrow<table::XTableChartsSupplier>()->getCharts()->addNewByName(
        u"Chart"_ustr, { 5000, 1000, 8000, 5000 }, { { 1, 0, 0, 0, 4 } }, false, false);
    undoManager()->clear();
    const OString aBefore = saved();

    call([this] {
        mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets()->removeByName(
            u"Data"_ustr);
    });
    const OString aAfter = saved();
    CPPUNIT_ASSERT(aBefore != aAfter);

    undoManager()->undo();
    assertSame("undo", aBefore, saved());
    undoManager()->redo();
    assertSame("redo", aAfter, saved());
    undoManager()->undo();
    assertSame("second undo", aBefore, saved());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFormulasOfOtherSheets)
{
    // Given formulas of every kind, some of which need another sheet, when that sheet is deleted
    // over UNO, then Undo brings back these and does not touch any other.
    createWorkbook(false);
    auto xSheets = mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets();
    xSheets->insertNewByName(u"Last"_ustr, 2);
    const auto addName = [](const uno::Reference<uno::XInterface>& xWhere, const OUString& rName,
                            const OUString& rContent) {
        uno::Reference<sheet::XNamedRanges>(
            xWhere.queryThrow<beans::XPropertySet>()->getPropertyValue(u"NamedRanges"_ustr),
            uno::UNO_QUERY_THROW)
            ->addNewByName(rName, rContent, {}, 0);
    };
    addName(mxComponent, u"Everywhere"_ustr, u"$Data.$A$2"_ustr);
    addName(sheet(0), u"OnlyHere"_ustr, u"$Data.$A$3"_ustr);
    addName(sheet(0), u"Own"_ustr, u"$Sheet1.$A$1"_ustr);
    const auto write = [this](sal_Int32 nSheet, const OUString& rCell, const OUString& rFormula) {
        sheet(nSheet)->getCellRangeByName(rCell)->getCellByPosition(0, 0)->setFormula(rFormula);
    };
    for (sal_Int32 i = 1; i <= 4; ++i)
    {
        const OUString aRow = OUString::number(i);
        // Next to each other, so that they share one formula.
        write(0, "B" + aRow, "=A" + aRow + "*2");
        write(0, "C" + aRow, "=$Data.A" + aRow + "*2");
        write(2, "B" + aRow, "=A" + aRow + "+$Sheet1.A" + aRow);
    }
    write(0, u"D1"_ustr, u"=SUM($Sheet1.A1:$Last.A1)"_ustr);
    write(0, u"D2"_ustr, u"=SUM($Sheet1.A1:$Data.A5)"_ustr);
    write(0, u"D3"_ustr, u"=Everywhere+1"_ustr);
    write(0, u"D4"_ustr, u"=OnlyHere+1"_ustr);
    write(0, u"D5"_ustr, u"=Own+1"_ustr);
    write(2, u"D1"_ustr, u"=$Data.A2+$Data.A3"_ustr);
    sheet(0)->getCellRangeByName(u"F1:G2"_ustr).queryThrow<sheet::XArrayFormulaRange>()
        ->setArrayFormula(u"=$Data.A1:B2+1"_ustr);
    undoManager()->clear();
    const OString aBefore = saved();
    ScDocument& rDoc = *getScDoc();
    const std::vector<ScAddress> aOthers{ { 1, 0, 0 }, { 1, 3, 0 }, { 3, 4, 0 }, { 1, 1, 2 } };
    std::vector<const ScFormulaCell*> aCells;
    for (const ScAddress& rCell : aOthers)
        aCells.push_back(rDoc.GetFormulaCell(rCell));

    call([&xSheets] { xSheets->removeByName(u"Data"_ustr); });
    const OString aAfter = saved();
    undoManager()->undo();
    for (size_t i = 0; i < aOthers.size(); ++i)
        CPPUNIT_ASSERT_EQUAL_MESSAGE("cell " + std::to_string(i), aCells[i],
                                     std::as_const(rDoc).GetFormulaCell(aOthers[i]));
    assertSame("undo", aBefore, saved());
    undoManager()->redo();
    assertSame("redo", aAfter, saved());
    undoManager()->undo();
    assertSame("second undo", aBefore, saved());

    // The formulas do not only look right.
    sheet(1)->getCellByPosition(0, 1)->setValue(100);
    CPPUNIT_ASSERT_EQUAL(200.0, sheet(0)->getCellByPosition(2, 1)->getValue());
    CPPUNIT_ASSERT_EQUAL(101.0, sheet(0)->getCellByPosition(3, 2)->getValue());
    sheet(1)->getCellByPosition(0, 2)->setValue(1000);
    CPPUNIT_ASSERT_EQUAL(1001.0, sheet(0)->getCellByPosition(3, 3)->getValue());
    CPPUNIT_ASSERT_EQUAL(1100.0, sheet(2)->getCellByPosition(3, 0)->getValue());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testRangeOfFormat)
{
    // Given a conditional format, when its range is changed over UNO, then the cells know of it
    // from the start, and not only after Undo and Redo.
    createWorkbook(false);
    auto xFormat = addEveryKind();
    ScDocument& rDoc = *getScDoc();
    const auto marks = [&rDoc] {
        std::vector<size_t> aMarks;
        for (SCROW nRow = 0; nRow < 8; ++nRow)
            aMarks.push_back(rDoc.GetAttr(0, nRow, 1, ATTR_CONDITIONAL).GetCondFormatData().size());
        return aMarks;
    };
    const std::vector<size_t> aThen = marks();
    uno::Reference<sheet::XSheetCellRangeContainer> xRanges(
        mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
            u"com.sun.star.sheet.SheetCellRanges"_ustr),
        uno::UNO_QUERY_THROW);
    xRanges->addRangeAddress({ 1, 0, 3, 0, 6 }, false);

    call([&] {
        xFormat.queryThrow<beans::XPropertySet>()->setPropertyValue(
            u"Range"_ustr, uno::Any(xRanges.queryThrow<sheet::XSheetCellRanges>()));
    });
    const std::vector<size_t> aExpected{ 0, 0, 0, 1, 1, 1, 1, 0 };
    CPPUNIT_ASSERT(aExpected == marks());
    undoManager()->undo();
    CPPUNIT_ASSERT(aThen == marks());
    undoManager()->redo();
    CPPUNIT_ASSERT(aExpected == marks());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testArrays)
{
    // Given cells of which some are empty, when an array of values or formulas is written into them
    // over UNO, then Undo empties these again and brings back the others, and Redo writes it again.
    const auto data = [](const uno::Reference<table::XCellRange>& xCells) {
        xCells.queryThrow<sheet::XCellRangeData>()->setDataArray(
            { { uno::Any(u"x"_ustr), uno::Any(7.0) }, { uno::Any(8.0), uno::Any(u"y"_ustr) } });
    };
    const auto formulas = [](const uno::Reference<table::XCellRange>& xCells) {
        xCells.queryThrow<sheet::XCellRangeFormula>()->setFormulaArray(
            { { u"=1+1"_ustr, u"z"_ustr }, { u"9"_ustr, u"=A5"_ustr } });
    };
    const auto cells = [this](const OUString& rRange) {
        return sheet(1)->getCellRangeByName(rRange);
    };
    // Only the first column has values, in five rows, and G1:G2 is one cell.
    for (const OUString& rRange : { u"D1:E2"_ustr, u"A1:B2"_ustr, u"A5:B6"_ustr, u"G1:H2"_ustr })
    {
        for (const auto & [ rKind, rWrite ] :
             std::vector<std::pair<std::string,
                                   std::function<void(const uno::Reference<table::XCellRange>&)>>>{
                 { "data", data }, { "formulas", formulas } })
        {
            for (bool bRecord : { false, true })
            {
                const std::string aWhat = rKind + " " + std::string(rRange.toUtf8())
                                          + (bRecord ? ", recorded" : "");
                createWorkbook(false);
                cells(u"G1:G2"_ustr).queryThrow<util::XMergeable>()->merge(true);
                undoManager()->clear();
                const OString aBefore = saved();
                if (bRecord)
                    call([&] { rWrite(cells(rRange)); });
                else
                    rWrite(cells(rRange));
                const OString aAfter = saved();
                CPPUNIT_ASSERT_EQUAL_MESSAGE(
                    aWhat, sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
                undoManager()->undo();
                assertSame(aWhat + ": undo", aBefore, saved());
                undoManager()->redo();
                assertSame(aWhat + ": redo", aAfter, saved());
                undoManager()->undo();
                assertSame(aWhat + ": second undo", aBefore, saved());
            }
        }
    }

    // A comment goes with the contents, and comes back with them.
    for (const auto& rWrite : { std::function(data), std::function(formulas) })
    {
        createWorkbook(false);
        auto xComments = sheet(1).queryThrow<sheet::XSheetAnnotationsSupplier>()->getAnnotations();
        xComments->insertNew({ 1, 1, 1 }, u"Comment"_ustr);
        undoManager()->clear();
        rWrite(cells(u"A1:B2"_ustr));
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xComments->getCount());
        undoManager()->undo();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(1), xComments->getCount());
        CPPUNIT_ASSERT_EQUAL(u"Comment"_ustr, uno::Reference<text::XSimpleText>(
                                                  xComments->getByIndex(0), uno::UNO_QUERY_THROW)
                                                  ->getString());
        undoManager()->redo();
        CPPUNIT_ASSERT_EQUAL(sal_Int32(0), xComments->getCount());
    }

    // A protected sheet still refuses it.
    createWorkbook(false);
    sheet(1).queryThrow<util::XProtectable>()->protect(OUString());
    undoManager()->clear();
    const OString aBefore = saved();
    CPPUNIT_ASSERT_THROW(data(cells(u"D1:E2"_ustr)), uno::RuntimeException);
    CPPUNIT_ASSERT_THROW(formulas(cells(u"D1:E2"_ustr)), uno::RuntimeException);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), undoManager()->getAllUndoActionTitles().getLength());
    assertSame("protected", aBefore, saved());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testOtherWorkbookInFront)
{
    // Given two workbooks, when Undo and Redo run over UNO in the one that is not in front, then
    // they change its sheets, and never those of the other one.
    typedef uno::Reference<sheet::XSpreadsheets> Sheets;
    const std::vector<std::pair<std::string, std::function<void(const Sheets&)>>> aChanges{
        { "delete", [](const Sheets& xSheets) { xSheets->removeByName(u"Data"_ustr); } },
        { "insert", [](const Sheets& xSheets) { xSheets->insertNewByName(u"New"_ustr, 1); } },
        { "append", [](const Sheets& xSheets) { xSheets->insertNewByName(u"New"_ustr, 2); } },
        { "move", [](const Sheets& xSheets) { xSheets->moveByName(u"Data"_ustr, 0); } },
        { "copy",
          [](const Sheets& xSheets) { xSheets->copyByName(u"Data"_ustr, u"Copy"_ustr, 0); } },
        { "rename",
          [](const Sheets& xSheets) {
              uno::Reference<container::XNamed>(xSheets->getByName(u"Data"_ustr),
                                                uno::UNO_QUERY_THROW)
                  ->setName(u"Other"_ustr);
          } },
    };
    for (const auto& [ rWhat, rChange ] : aChanges)
    {
        if (mxComponent2.is())
        {
            mxComponent2->dispose();
            mxComponent2.clear();
        }
        createWorkbook(false);
        Sheets xSheets = mxComponent.queryThrow<sheet::XSpreadsheetDocument>()->getSheets();
        const uno::Sequence<OUString> aBefore = xSheets->getElementNames();
        call([&] { rChange(xSheets); });
        const uno::Sequence<OUString> aAfter = xSheets->getElementNames();
        CPPUNIT_ASSERT_MESSAGE(rWhat, aBefore != aAfter);

        mxComponent2 = mxDesktop->loadComponentFromURL(u"private:factory/scalc"_ustr,
                                                       u"_blank"_ustr, 0, {});
        Sheets xOthers = mxComponent2.queryThrow<sheet::XSpreadsheetDocument>()->getSheets();
        for (const OUString& rName : { u"B2"_ustr, u"B3"_ustr, u"B4"_ustr })
            xOthers->insertNewByName(rName, xOthers->getElementNames().getLength());
        const uno::Sequence<OUString> aOthers = xOthers->getElementNames();

        undoManager()->undo();
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": undo, the other", aOthers == xOthers->getElementNames());
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": undo", aBefore == xSheets->getElementNames());
        undoManager()->redo();
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": redo, the other", aOthers == xOthers->getElementNames());
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": redo", aAfter == xSheets->getElementNames());
    }
}

/// What a window shows of the sheet in front: whether and where it is split, and every pane.
std::vector<sal_Int32> getPanes(const uno::Reference<frame::XController>& xController)
{
    auto xSplit = xController.queryThrow<sheet::XViewSplitable>();
    std::vector<sal_Int32> aPanes{ xController.queryThrow<sheet::XViewFreezable>()->hasFrozenPanes(),
                                   xSplit->getSplitColumn(), xSplit->getSplitRow() };
    auto xPanes = xController.queryThrow<container::XIndexAccess>();
    for (sal_Int32 i = 0; i < xPanes->getCount(); ++i)
    {
        const table::CellRangeAddress aRange
            = uno::Reference<sheet::XViewPane>(xPanes->getByIndex(i), uno::UNO_QUERY_THROW)
                  ->getVisibleRange();
        aPanes.insert(aPanes.end(),
                      { aRange.StartColumn, aRange.StartRow, aRange.EndColumn, aRange.EndRow });
    }
    return aPanes;
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFreezeShowsTheSame)
{
    // Given a window with frozen panes, when they are changed over UNO, then after Undo and after
    // Redo every pane shows the same cells as before.
    createWorkbook(false);
    const uno::Reference<frame::XController> xWindow(view(), uno::UNO_QUERY_THROW);
    auto xFreeze = xWindow.queryThrow<sheet::XViewFreezable>();
    for (const auto & [ nFirst, nThen ] : { std::pair(0, 2), std::pair(2, 3), std::pair(3, 0) })
    {
        if (nFirst)
            xFreeze->freezeAtPosition(nFirst, nFirst);
        const auto aBefore = getPanes(xWindow);
        call([&, nThen = nThen] {
            if (nThen)
                xFreeze->freezeAtPosition(nThen, 1);
            else
                xWindow.queryThrow<sheet::XViewSplitable>()->splitAtPosition(0, 0);
        });
        const auto aAfter = getPanes(xWindow);
        CPPUNIT_ASSERT(aBefore != aAfter);
        undoManager()->undo();
        CPPUNIT_ASSERT(aBefore == getPanes(xWindow));
        undoManager()->redo();
        CPPUNIT_ASSERT(aAfter == getPanes(xWindow));
    }
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFreezeWithTwoWindows)
{
    // Given two windows on one workbook, when the panes of the first are frozen over UNO, then
    // Undo and Redo change this window, not the one in front with the panes of the user.
    createWorkbook(false);
    const uno::Reference<frame::XController> xFirst(view(), uno::UNO_QUERY_THROW);
    dispatchCommand(mxComponent, u".uno:NewWindow"_ustr, {});
    uno::Reference<frame::XController> xSecond;
    auto xAll = mxComponent.queryThrow<frame::XModel2>()->getControllers();
    while (xAll->hasMoreElements())
    {
        const uno::Reference<frame::XController> xOne(xAll->nextElement(), uno::UNO_QUERY_THROW);
        if (xOne != xFirst)
            xSecond = xOne;
    }
    CPPUNIT_ASSERT(xSecond.is());
    xSecond.queryThrow<sheet::XViewFreezable>()->freezeAtPosition(3, 4);
    const auto aFirst = getPanes(xFirst);
    const auto aSecond = getPanes(xSecond);

    call([&] { xFirst.queryThrow<sheet::XViewFreezable>()->freezeAtPosition(1, 2); });
    const auto aFrozen = getPanes(xFirst);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());

    undoManager()->undo();
    CPPUNIT_ASSERT_MESSAGE("undo: the user's window", aSecond == getPanes(xSecond));
    CPPUNIT_ASSERT_MESSAGE("undo", aFirst == getPanes(xFirst));
    undoManager()->redo();
    CPPUNIT_ASSERT_MESSAGE("redo: the user's window", aSecond == getPanes(xSecond));
    CPPUNIT_ASSERT_MESSAGE("redo", aFrozen == getPanes(xFirst));

    // The window may be gone by the time of Undo.
    xFirst->getFrame().queryThrow<util::XCloseable>()->close(false);
    undoManager()->undo();
    CPPUNIT_ASSERT_MESSAGE("closed: the user's window", aSecond == getPanes(xSecond));
}

class Activations : public cppu::WeakImplHelper<sheet::XActivationEventListener>
{
public:
    int mnCount = 0;
    virtual void SAL_CALL activeSpreadsheetChanged(const sheet::ActivationEvent&) override
    {
        ++mnCount;
    }
    virtual void SAL_CALL disposing(const lang::EventObject&) override {}
};

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testEndOfCallKeepsSheetInFront)
{
    // Given panes that were frozen on a sheet behind, when the call ends, then the sheet in front
    // is not left for a look at the other one: that would end what the user is typing.
    createWorkbook(false);
    undoManager()->enterUndoContext(u"AI Edits"_ustr);
    record(true);
    view()->setActiveSheet(sheet(1));
    view().queryThrow<sheet::XViewFreezable>()->freezeAtPosition(1, 2);
    view()->setActiveSheet(sheet(0));
    rtl::Reference<Activations> xCount(new Activations);
    view().queryThrow<sheet::XActivationBroadcaster>()->addActivationEventListener(xCount);
    record(false);
    CPPUNIT_ASSERT_EQUAL(0, xCount->mnCount);
    undoManager()->leaveUndoContext();
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFormatsWithoutChange)
{
    // Given conditional formats of every kind, when a call sets what they have already, then no
    // step is left; but it is when only the length of the bars differs.
    createWorkbook(false);
    auto xFormat = addEveryKind();
    const std::vector<OUString> aKinds{ u"StyleName"_ustr, u""_ustr, u"ShowValue"_ustr,
                                        u"ShowValue"_ustr, u"StyleName"_ustr };
    for (size_t i = 0; i < aKinds.size(); ++i)
    {
        uno::Reference<beans::XPropertySet> xEntry(xFormat->getByIndex(i), uno::UNO_QUERY_THROW);
        const OUString& rName = aKinds[i];
        call([&] {
            if (rName.isEmpty())
            {
                uno::Sequence<uno::Reference<sheet::XColorScaleEntry>> aEntries;
                xEntry->getPropertyValue(u"ColorScaleEntries"_ustr) >>= aEntries;
                aEntries[0]->setColor(aEntries[0]->getColor());
            }
            else
                xEntry->setPropertyValue(rName, xEntry->getPropertyValue(rName));
        });
        CPPUNIT_ASSERT_EQUAL_MESSAGE("kind " + std::to_string(i), sal_Int32(0),
                                     undoManager()->getAllUndoActionTitles().getLength());
    }

    uno::Reference<beans::XPropertySet> xBars(xFormat->getByIndex(2), uno::UNO_QUERY_THROW);
    call([&] { xBars->setPropertyValue(u"MinimumLength"_ustr, uno::Any(25.0)); });
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testFormatEntriesWait)
{
    // Given the main lock held here, when another thread sets a part of a colour scale, of data
    // bars or of an icon set, then it has to wait: what is recorded must not change meanwhile.
    createWorkbook(false);
    auto xFormat = addEveryKind();
    const auto entry = [&xFormat](sal_Int32 i, const OUString& rName) {
        return uno::Reference<beans::XPropertySet>(xFormat->getByIndex(i), uno::UNO_QUERY_THROW)
            ->getPropertyValue(rName);
    };
    uno::Sequence<uno::Reference<sheet::XColorScaleEntry>> aScale;
    uno::Sequence<uno::Reference<sheet::XDataBarEntry>> aBar;
    uno::Sequence<uno::Reference<sheet::XIconSetEntry>> aIcons;
    entry(1, u"ColorScaleEntries"_ustr) >>= aScale;
    entry(2, u"DataBarEntries"_ustr) >>= aBar;
    entry(3, u"IconSetEntries"_ustr) >>= aIcons;
    const std::vector<std::function<void()>> aSetters{
        [&] { aScale[0]->setColor(1); },
        [&] { aScale[0]->setType(sheet::ColorScaleEntryType::COLORSCALE_VALUE); },
        [&] { aScale[0]->setFormula(u"1"_ustr); },
        [&] { aBar[0]->setType(sheet::DataBarEntryType::DATABAR_VALUE); },
        [&] { aBar[0]->setFormula(u"1"_ustr); },
        [&] { aIcons[0]->setType(sheet::IconSetFormatEntry::ICONSET_VALUE); },
        [&] { aIcons[0]->setFormula(u"1"_ustr); },
    };
    for (size_t i = 0; i < aSetters.size(); ++i)
    {
        auto aSet = std::async(std::launch::async, aSetters[i]);
        const bool bWaited
            = aSet.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout;
        {
            SolarMutexReleaser aReleaser;
            aSet.get();
        }
        CPPUNIT_ASSERT_MESSAGE("setter " + std::to_string(i), bWaited);
    }
}

CPPUNIT_TEST_FIXTURE(ScUnoUndoTest, testNoChange)
{
    // Given steps to undo and to redo, when a call writes what is there already, then both lists
    // are as they were.
    createWorkbook(true);
    sheet(1)->getCellByPosition(3, 0)->setValue(42);
    sheet(1)->getCellByPosition(3, 1)->setValue(43);
    undoManager()->undo();

    const auto check = [this](const std::string& rWhat, const std::function<void()>& rChange) {
        call(rChange);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat, sal_Int32(1),
                                     undoManager()->getAllUndoActionTitles().getLength());
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat, sal_Int32(1),
                                     undoManager()->getAllRedoActionTitles().getLength());
    };
    check("nothing", [] {});
    check("place", [this] {
        auto xShape = shape(0).queryThrow<drawing::XShape>();
        xShape->setPosition(xShape->getPosition());
    });
    check("panes", [this] { view().queryThrow<sheet::XViewSplitable>()->splitAtPosition(0, 0); });
}
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
