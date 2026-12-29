/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#include "sdmodeltestbase.hxx"

#include <com/sun/star/animations/XAnimationNodeSupplier.hpp>
#include <com/sun/star/beans/XMultiPropertyStates.hpp>
#include <com/sun/star/container/XEnumerationAccess.hpp>
#include <com/sun/star/container/XIdentifierContainer.hpp>
#include <com/sun/star/container/XIndexContainer.hpp>
#include <com/sun/star/document/XEventsSupplier.hpp>
#include <com/sun/star/drawing/FillStyle.hpp>
#include <com/sun/star/drawing/GluePoint2.hpp>
#include <com/sun/star/drawing/ShapeCollection.hpp>
#include <com/sun/star/drawing/XDrawPageDuplicator.hpp>
#include <com/sun/star/drawing/XGluePointsSupplier.hpp>
#include <com/sun/star/drawing/XMasterPagesSupplier.hpp>
#include <com/sun/star/drawing/XShapeGrouper.hpp>
#include <com/sun/star/frame/XStorable.hpp>
#include <com/sun/star/lang/IndexOutOfBoundsException.hpp>
#include <com/sun/star/presentation/AnimationEffect.hpp>
#include <com/sun/star/presentation/AnimationSpeed.hpp>
#include <com/sun/star/presentation/ClickAction.hpp>
#include <com/sun/star/presentation/XPresentationPage.hpp>
#include <com/sun/star/style/XStyleFamiliesSupplier.hpp>
#include <com/sun/star/table/XTable.hpp>
#include <com/sun/star/util/XReplaceable.hpp>

#include <comphelper/processfactory.hxx>
#include <comphelper/propertyvalue.hxx>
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
class SdUnoUndoTest : public SdModelTestBase
{
public:
    SdUnoUndoTest()
        : SdModelTestBase(u"/sd/qa/unit/data/"_ustr)
    {
    }

protected:
    uno::Reference<drawing::XDrawPages> pages()
    {
        return mxComponent.queryThrow<drawing::XDrawPagesSupplier>()->getDrawPages();
    }
    uno::Reference<drawing::XDrawPage> page(sal_Int32 nPage)
    {
        return uno::Reference<drawing::XDrawPage>(pages()->getByIndex(nPage), uno::UNO_QUERY_THROW);
    }
    uno::Reference<beans::XPropertySet> shape(sal_Int32 nPage, sal_Int32 nShape)
    {
        return uno::Reference<beans::XPropertySet>(page(nPage)->getByIndex(nShape),
                                                   uno::UNO_QUERY_THROW);
    }
    static void write(const uno::Reference<beans::XPropertySet>& xShape, const OUString& rText)
    {
        xShape.queryThrow<text::XTextRange>()->setString(rText);
    }
    uno::Reference<table::XCellRange> table()
    {
        return uno::Reference<table::XCellRange>(shape(0, 3)->getPropertyValue(u"Model"_ustr),
                                                 uno::UNO_QUERY_THROW);
    }
    uno::Reference<container::XIdentifierContainer> gluePoints(sal_Int32 nPage, sal_Int32 nShape)
    {
        return uno::Reference<container::XIdentifierContainer>(
            shape(nPage, nShape).queryThrow<drawing::XGluePointsSupplier>()->getGluePoints(),
            uno::UNO_QUERY_THROW);
    }
    static drawing::GluePoint2 gluePoint(sal_Int32 nX)
    {
        return { { nX, 50 }, false, drawing::Alignment_CENTER, drawing::EscapeDirection_RIGHT, true };
    }
    uno::Reference<beans::XPropertySet> add(const uno::Reference<drawing::XShapes>& xWhere,
                                            const OUString& rKind, awt::Point aPoint, awt::Size aSize)
    {
        uno::Reference<drawing::XShape> xShape(
            mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
                "com.sun.star.drawing." + rKind),
            uno::UNO_QUERY_THROW);
        xShape->setPosition(aPoint);
        xShape->setSize(aSize);
        xWhere->add(xShape);
        return xShape.queryThrow<beans::XPropertySet>();
    }
    uno::Reference<document::XUndoManager> undoManager()
    {
        return mxComponent.queryThrow<document::XUndoManagerSupplier>()->getUndoManager();
    }

    /** Slide 1: title, outline, a rectangle with text, a table, a group and an ellipse, slide 2:
        empty placeholders, slide 3: a title. */
    void createDeck()
    {
        if (mxComponent.is())
            dispose();
        createSdImpressDoc();
        while (pages()->getCount() < 3)
            pages()->insertNewByIndex(pages()->getCount());
        for (sal_Int32 i = 0; i < 3; ++i)
            page(i).queryThrow<beans::XPropertySet>()->setPropertyValue(
                u"Layout"_ustr, uno::Any(sal_Int16(i == 2 ? 19 : 1)));
        write(shape(0, 0), u"Alpha beta"_ustr);
        write(shape(0, 1), u"First\nSecond beta"_ustr);
        write(add(page(0), u"RectangleShape"_ustr, { 1000, 9000 }, { 5000, 2000 }), u"Box"_ustr);
        add(page(0), u"TableShape"_ustr, { 10000, 9000 }, { 8000, 2000 });
        uno::Reference<table::XTable> xTable(table(), uno::UNO_QUERY_THROW);
        xTable->getRows()->insertByIndex(0, 1);
        xTable->getColumns()->insertByIndex(0, 1);
        table()->getCellByPosition(1, 0).queryThrow<text::XTextRange>()->setString(u"beta"_ustr);
        uno::Reference<drawing::XShapes> xMembers = drawing::ShapeCollection::create(
            comphelper::getProcessComponentContext());
        for (sal_Int32 nX : { 1000, 4000 })
            xMembers->add(add(page(0), u"RectangleShape"_ustr, { nX, 12000 }, { 2000, 1000 })
                              .queryThrow<drawing::XShape>());
        page(0).queryThrow<drawing::XShapeGrouper>()->group(xMembers);
        add(page(0), u"EllipseShape"_ustr, { 7000, 12000 }, { 2000, 2000 });
        write(shape(2, 0), u"Third"_ustr);
        undoManager()->clear();
    }

    /// The whole document as a flat file, without its dates and what the user looks at.
    OString saved()
    {
        const OUString aUrl = maTempFile.GetURL();
        mxComponent.queryThrow<frame::XStorable>()->storeToURL(
            aUrl, { comphelper::makePropertyValue(
                      u"FilterName"_ustr, u"OpenDocument Presentation Flat XML"_ustr) });
        SvFileStream aStream(aUrl, StreamMode::READ);
        OString aText = read_uInt8s_ToOString(aStream, aStream.TellEnd());
        const auto cut = [&aText](const OString& rBegin, const OString& rEnd) {
            for (sal_Int32 nStart = 0; (nStart = aText.indexOf(rBegin, nStart)) >= 0;)
            {
                const sal_Int32 nEnd = aText.indexOf(rEnd, nStart);
                CPPUNIT_ASSERT(nEnd > nStart);
                aText = aText.replaceAt(nStart, nEnd + rEnd.getLength() - nStart, "");
            }
        };
        cut("<office:meta>"_ostr, "</office:meta>"_ostr);
        cut("<office:settings>"_ostr, "</office:settings>"_ostr);
        // On a master page it is the number of the slide that was painted last.
        cut("<text:page-number>"_ostr, "</text:page-number>"_ostr);
        return aText;
    }

    static void assertSame(const std::string& rWhat, const OString& rExpected, const OString& rFound)
    {
        sal_Int32 i = 0;
        while (i < rExpected.getLength() && i < rFound.getLength() && rExpected[i] == rFound[i])
            ++i;
        if (rExpected == rFound)
            return;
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
    void check(const std::string& rWhat, const std::function<void()>& rChange)
    {
        createDeck();
        const OString aStart = saved();
        page(0)->remove(shape(0, 5).queryThrow<drawing::XShape>());
        const OString aBefore = saved();
        const uno::Sequence<OUString> aTitles = undoManager()->getAllUndoActionTitles();

        call(rChange);
        const OString aAfter = saved();
        CPPUNIT_ASSERT_MESSAGE(rWhat + ": has an effect", aBefore != aAfter);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat + ": one step", aTitles.getLength() + 1,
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
};

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testObjects)
{
    // Given a deck and a step of the user, when a drawing object is changed over UNO, then one
    // Undo brings the deck back, Redo does the change again, and the step of the user still works.
    check("text", [this] { write(shape(0, 2), u"New"_ustr); });
    check("text of an outline", [this] { write(shape(0, 1), u"New"_ustr); });
    check("text of an empty placeholder", [this] { write(shape(1, 1), u"New"_ustr); });
    check("part of a text", [this] {
        auto xCursor = shape(0, 1).queryThrow<text::XText>()->createTextCursor();
        xCursor->gotoStart(false);
        xCursor->goRight(3, true);
        xCursor.queryThrow<beans::XPropertySet>()->setPropertyValue(u"CharColor"_ustr,
                                                                    uno::Any(sal_Int32(255)));
    });
    check("looks", [this] {
        shape(0, 2)->setPropertyValue(u"FillColor"_ustr, uno::Any(sal_Int32(255)));
        shape(0, 2)->setPropertyValue(u"CharHeight"_ustr, uno::Any(float(30)));
        shape(0, 2)->setPropertyValue(u"RotateAngle"_ustr, uno::Any(sal_Int32(3000)));
        shape(0, 2)->setPropertyValue(u"Name"_ustr, uno::Any(u"x"_ustr));
        shape(0, 2)->setPropertyValue(u"Visible"_ustr, uno::Any(false));
    });
    check("place", [this] {
        auto xShape = shape(0, 0).queryThrow<drawing::XShape>();
        xShape->setPosition({ 100, 200 });
        xShape->setSize({ 3000, 4000 });
    });
    check("group", [this] {
        shape(0, 4).queryThrow<drawing::XShape>()->setPosition({ 100, 200 });
        uno::Reference<beans::XPropertySet> xMember(
            shape(0, 4).queryThrow<container::XIndexAccess>()->getByIndex(0), uno::UNO_QUERY_THROW);
        write(xMember, u"x"_ustr);
        add(shape(0, 4).queryThrow<drawing::XShapes>(), u"EllipseShape"_ustr, { 500, 500 },
            { 700, 700 });
    });
    check("glue points", [this] {
        auto xPoints = gluePoints(0, 2);
        const sal_Int32 nFirst = xPoints->insert(uno::Any(gluePoint(100)));
        const sal_Int32 nSecond = xPoints->insert(uno::Any(gluePoint(200)));
        xPoints->replaceByIdentifer(nFirst, uno::Any(gluePoint(300)));
        xPoints->removeByIdentifier(nSecond);
        xPoints.queryThrow<container::XIndexContainer>()->insertByIndex(
            0, uno::Any(gluePoint(400)));
    });
    check("order", [this] {
        shape(0, 1)->setPropertyValue(u"ZOrder"_ustr, uno::Any(sal_Int32(3)));
    });
    check("interaction", [this] {
        shape(0, 2)->setPropertyValue(u"OnClick"_ustr,
                                      uno::Any(presentation::ClickAction_BOOKMARK));
        shape(0, 2)->setPropertyValue(u"Bookmark"_ustr, uno::Any(u"https://example.com"_ustr));
    });
    check("new and deleted", [this] {
        auto xNew = add(page(0), u"RectangleShape"_ustr, { 1, 2 }, { 300, 400 });
        page(0)->remove(shape(0, 2).queryThrow<drawing::XShape>());
        write(xNew, u"x"_ustr);
        page(0)->remove(shape(0, 0).queryThrow<drawing::XShape>());
        write(shape(0, 0), u"y"_ustr);
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testTable)
{
    // The same for a table.
    check("cells", [this] {
        table()->getCellByPosition(1, 1).queryThrow<text::XTextRange>()->setString(u"x"_ustr);
        table()->getCellByPosition(0, 0).queryThrow<beans::XPropertySet>()->setPropertyValue(
            u"FillColor"_ustr, uno::Any(sal_Int32(255)));
    });
    check("rows and columns", [this] {
        auto xTable = table().queryThrow<table::XTable>();
        xTable->getRows()->insertByIndex(1, 2);
        xTable->getColumns()->removeByIndex(0, 1);
        table()->getCellByPosition(0, 1).queryThrow<text::XTextRange>()->setString(u"x"_ustr);
    });
    check("size", [this] {
        shape(0, 3).queryThrow<drawing::XShape>()->setSize({ 12000, 5000 });
    });

    // Which parts of the table style are used is not in the file of a table without one.
    createDeck();
    const OUString aName = u"UseFirstRowStyle"_ustr;
    const bool bBefore = shape(0, 3)->getPropertyValue(aName).get<bool>();
    call([this, &aName, bBefore] { shape(0, 3)->setPropertyValue(aName, uno::Any(!bBefore)); });
    undoManager()->undo();
    CPPUNIT_ASSERT_EQUAL(bBefore, shape(0, 3)->getPropertyValue(aName).get<bool>());
    undoManager()->redo();
    CPPUNIT_ASSERT_EQUAL(!bBefore, shape(0, 3)->getPropertyValue(aName).get<bool>());
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testTableCellProperties)
{
    // Given a table cell, when all of its properties are read, then LibreOffice does not crash on
    // those that belong to a single paragraph.
    createDeck();
    auto xCell = table()->getCellByPosition(0, 0).queryThrow<beans::XPropertySet>();
    for (const beans::Property& rProperty : xCell->getPropertySetInfo()->getProperties())
        xCell->getPropertyValue(rProperty.Name);
    CPPUNIT_ASSERT_THROW(
        xCell->setPropertyValue(u"NumberingStartValue"_ustr, uno::Any(sal_Int16(2))),
        lang::IllegalArgumentException);
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testPages)
{
    // The same for whole slides and what belongs to them.
    check("new in front", [this] {
        auto xPage = pages()->insertNewByIndex(0);
        xPage.queryThrow<beans::XPropertySet>()->setPropertyValue(u"Layout"_ustr,
                                                                  uno::Any(sal_Int16(1)));
        write(shape(1, 0), u"x"_ustr);
    });
    check("duplicate", [this] {
        mxComponent.queryThrow<drawing::XDrawPageDuplicator>()->duplicate(page(0));
    });
    check("new, deleted and duplicated", [this] {
        pages()->remove(pages()->insertNewByIndex(0));
        mxComponent.queryThrow<drawing::XDrawPageDuplicator>()->duplicate(page(1));
        pages()->remove(page(0));
    });
    for (sal_Int16 nLayout : { 3, 19, 20 })
        check("layout " + std::to_string(nLayout), [this, nLayout] {
            for (sal_Int32 i : { 0, 1 })
                page(i).queryThrow<beans::XPropertySet>()->setPropertyValue(u"Layout"_ustr,
                                                                            uno::Any(nLayout));
        });
    check("properties", [this] {
        auto xPage = page(0).queryThrow<beans::XPropertySet>();
        xPage->setPropertyValue(u"TransitionType"_ustr, uno::Any(sal_Int16(37)));
        xPage->setPropertyValue(u"TransitionSubtype"_ustr, uno::Any(sal_Int16(101)));
        xPage->setPropertyValue(u"Visible"_ustr, uno::Any(false));
        xPage->setPropertyValue(u"IsFooterVisible"_ustr, uno::Any(true));
        xPage->setPropertyValue(u"FooterText"_ustr, uno::Any(u"x"_ustr));
        page(0).queryThrow<container::XNamed>()->setName(u"Named"_ustr);
    });
    check("background", [this] {
        uno::Reference<beans::XPropertySet> xGround(
            mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
                u"com.sun.star.drawing.Background"_ustr),
            uno::UNO_QUERY_THROW);
        xGround->setPropertyValue(u"FillStyle"_ustr, uno::Any(drawing::FillStyle_SOLID));
        xGround->setPropertyValue(u"FillColor"_ustr, uno::Any(sal_Int32(255)));
        page(0).queryThrow<beans::XPropertySet>()->setPropertyValue(u"Background"_ustr,
                                                                    uno::Any(xGround));
    });
    check("size", [this] {
        page(0).queryThrow<beans::XPropertySet>()->setPropertyValue(u"Width"_ustr,
                                                                    uno::Any(sal_Int32(20000)));
    });
    check("notes", [this] {
        auto xNotes = page(1).queryThrow<presentation::XPresentationPage>()->getNotesPage();
        write(uno::Reference<beans::XPropertySet>(xNotes->getByIndex(1), uno::UNO_QUERY_THROW),
              u"Say this"_ustr);
    });
    check("master and style", [this] {
        uno::Reference<drawing::XDrawPage> xMaster(
            mxComponent.queryThrow<drawing::XMasterPagesSupplier>()->getMasterPages()->getByIndex(0),
            uno::UNO_QUERY_THROW);
        add(xMaster, u"RectangleShape"_ustr, { 0, 0 }, { 500, 500 });
        uno::Reference<container::XNameAccess> xFamily(
            mxComponent.queryThrow<style::XStyleFamiliesSupplier>()->getStyleFamilies()->getByName(
                xMaster.queryThrow<container::XNamed>()->getName()),
            uno::UNO_QUERY_THROW);
        uno::Reference<beans::XPropertySet> xStyle(xFamily->getByName(u"title"_ustr),
                                                   uno::UNO_QUERY_THROW);
        xStyle->setPropertyValue(u"CharColor"_ustr, uno::Any(sal_Int32(255)));
        xStyle->setPropertyValue(u"CharHeight"_ustr, uno::Any(float(20)));
    });
    check("replace", [this] {
        auto xReplace = page(0).queryThrow<util::XReplaceable>();
        auto xWhat = xReplace->createReplaceDescriptor();
        xWhat->setSearchString(u"beta"_ustr);
        xWhat->setReplaceString(u"zeta"_ustr);
        CPPUNIT_ASSERT(xReplace->replaceAll(xWhat) > 0);
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testAnimation)
{
    // The same for the effects. They are built into the slide with a delay.
    check("effect", [this] {
        shape(0, 2)->setPropertyValue(u"Effect"_ustr,
                                      uno::Any(presentation::AnimationEffect_APPEAR));
    });
    check("deleted with its effect", [this] {
        shape(0, 2)->setPropertyValue(u"Effect"_ustr,
                                      uno::Any(presentation::AnimationEffect_APPEAR));
        page(0)->remove(shape(0, 2).queryThrow<drawing::XShape>());
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testNoChange)
{
    // Given steps to undo and to redo, when a call reads the deck and writes what is there
    // already, then both lists are as they were.
    createDeck();
    page(0)->remove(shape(0, 5).queryThrow<drawing::XShape>());
    page(0)->remove(shape(0, 4).queryThrow<drawing::XShape>());
    undoManager()->undo();

    const auto check = [this](const std::string& rWhat, const std::function<void()>& rChange) {
        call(rChange);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat, sal_Int32(1),
                                     undoManager()->getAllUndoActionTitles().getLength());
        CPPUNIT_ASSERT_EQUAL_MESSAGE(rWhat, sal_Int32(1),
                                     undoManager()->getAllRedoActionTitles().getLength());
    };
    check("nothing", [] {});
    check("text", [this] { write(shape(0, 2), u"Box"_ustr); });
    check("place", [this] {
        auto xShape = shape(0, 2).queryThrow<drawing::XShape>();
        xShape->setPosition(xShape->getPosition());
    });
    check("there and back", [this] {
        auto xShape = shape(0, 2).queryThrow<drawing::XShape>();
        const awt::Point aPlace = xShape->getPosition();
        xShape->setPosition({ 1, 2 });
        xShape->setPosition(aPlace);
    });
    check("slide", [this] {
        auto xPage = page(0).queryThrow<beans::XPropertySet>();
        xPage->setPropertyValue(u"Duration"_ustr, xPage->getPropertyValue(u"Duration"_ustr));
    });
    check("effects", [this] {
        page(0).queryThrow<animations::XAnimationNodeSupplier>()->getAnimationNode();
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testOnlyGluePointsDiffer)
{
    // Given a shape with a glue point, when only that point differs after a call, then Undo brings
    // it back: that there are as many as before does not make the call one without effect.
    createDeck();
    const uno::Any aFill(sal_Int32(0x112233));
    shape(0, 2)->setPropertyValue(u"FillColor"_ustr, aFill);
    const sal_Int32 nPoint = gluePoints(0, 2)->insert(uno::Any(gluePoint(100)));
    undoManager()->clear();
    const OString aBefore = saved();

    call([&] {
        shape(0, 2)->setPropertyValue(u"FillColor"_ustr, uno::Any(sal_Int32(255)));
        gluePoints(0, 2)->replaceByIdentifer(nPoint, uno::Any(gluePoint(200)));
        shape(0, 2)->setPropertyValue(u"FillColor"_ustr, aFill);
    });

    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
    undoManager()->undo();
    assertSame("undo", aBefore, saved());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(100), gluePoints(0, 2)
                                             ->getByIdentifier(nPoint)
                                             .get<drawing::GluePoint2>()
                                             .Position.X);
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testReadGluePointsOfCustomShape)
{
    // Given a star, when a call sets its place again and reads its glue points, for which the shape
    // makes its own ones, then nothing has changed.
    createDeck();
    auto xStar = add(page(0), u"CustomShape"_ustr, { 100, 100 }, { 2000, 2000 });
    xStar->setPropertyValue(
        u"CustomShapeGeometry"_ustr,
        uno::Any(uno::Sequence<beans::PropertyValue>{
            comphelper::makePropertyValue(u"Type"_ustr, u"star5"_ustr) }));
    undoManager()->clear();
    const sal_Int32 nStar = page(0)->getCount() - 1;

    call([&] {
        auto xShape = shape(0, nStar).queryThrow<drawing::XShape>();
        xShape->setPosition(xShape->getPosition());
        gluePoints(0, nStar)->getIdentifiers();
    });

    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), undoManager()->getAllUndoActionTitles().getLength());
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testTableAccessWaits)
{
    // Given a table and the main lock held here, when another thread asks for a row or a column,
    // then it has to wait, because the table may just be changing.
    createDeck();
    auto xTable = table().queryThrow<table::XTable>();
    const uno::Reference<container::XIndexAccess> xRows(xTable->getRows());
    const uno::Reference<container::XIndexAccess> xColumns(xTable->getColumns());
    CPPUNIT_ASSERT_THROW(xRows->getByIndex(2), lang::IndexOutOfBoundsException);
    CPPUNIT_ASSERT_THROW(xRows->getByIndex(-1), lang::IndexOutOfBoundsException);
    CPPUNIT_ASSERT_THROW(xColumns->getByIndex(2), lang::IndexOutOfBoundsException);

    for (const auto& xParts : { xRows, xColumns })
    {
        auto aRead = std::async(std::launch::async, [&xParts] { return xParts->getByIndex(0); });
        const bool bWaited
            = aRead.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout;
        {
            SolarMutexReleaser aReleaser;
            CPPUNIT_ASSERT(aRead.get().hasValue());
        }
        CPPUNIT_ASSERT(bWaited);
    }
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testStepInsideStep)
{
    // Given a step that changes or makes a table, when another step inside of it only reads and
    // turns recording off, then Undo and Redo of the outer one are as exact as without it.
    const auto readInside = [this] {
        undoManager()->enterUndoContext(u"inner"_ustr);
        record(true);
        shape(0, 2)->getPropertyValue(u"FillColor"_ustr);
        record(false);
        undoManager()->leaveUndoContext();
        record(true);
    };
    check("rows and columns", [&] {
        auto xTable = table().queryThrow<table::XTable>();
        xTable->getRows()->insertByIndex(1, 2);
        xTable->getColumns()->removeByIndex(0, 1);
        table()->getCellByPosition(0, 1).queryThrow<text::XTextRange>()->setString(u"x"_ustr);
        readInside();
    });
    check("new", [&] {
        auto xTable = add(page(1), u"TableShape"_ustr, { 1000, 1000 }, { 8000, 1000 });
        uno::Reference<table::XTable> xModel(xTable->getPropertyValue(u"Model"_ustr),
                                             uno::UNO_QUERY_THROW);
        xModel->getRows()->insertByIndex(0, 2);
        xModel->getColumns()->insertByIndex(0, 1);
        xModel->getCellByPosition(0, 0).queryThrow<text::XTextRange>()->setString(u"x"_ustr);
        xTable.queryThrow<drawing::XShape>()->setSize({ 9000, 3000 });
        readInside();
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testReadEffectThatDims)
{
    // Given an effect that dims its shape afterwards, which one node of the effects tells of
    // another, when a call only reads the effects, then no step is left.
    createDeck();
    shape(0, 2)->setPropertyValue(u"Effect"_ustr, uno::Any(presentation::AnimationEffect_APPEAR));
    shape(0, 2)->setPropertyValue(u"DimPrevious"_ustr, uno::Any(true));
    shape(0, 2)->setPropertyValue(u"DimColor"_ustr, uno::Any(sal_Int32(0x00FF00)));
    page(0).queryThrow<animations::XAnimationNodeSupplier>()->getAnimationNode();
    undoManager()->clear();

    call([this] {
        page(0).queryThrow<animations::XAnimationNodeSupplier>()->getAnimationNode();
    });
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), undoManager()->getAllUndoActionTitles().getLength());
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testVanish)
{
    // Given a shape that vanishes at a click, when only the speed of that is changed over UNO,
    // then Undo brings the speed back.
    createDeck();
    const auto events = [this] {
        return shape(0, 2).queryThrow<document::XEventsSupplier>()->getEvents();
    };
    const auto vanish = [](presentation::AnimationSpeed eSpeed) {
        return uno::Any(uno::Sequence<beans::PropertyValue>{
            comphelper::makePropertyValue(u"EventType"_ustr, u"Presentation"_ustr),
            comphelper::makePropertyValue(u"ClickAction"_ustr, presentation::ClickAction_VANISH),
            comphelper::makePropertyValue(u"Effect"_ustr,
                                          presentation::AnimationEffect_FADE_FROM_LEFT),
            comphelper::makePropertyValue(u"Speed"_ustr, eSpeed) });
    };
    const auto speed = [&events] {
        uno::Sequence<beans::PropertyValue> aEvent;
        events()->getByName(u"OnClick"_ustr) >>= aEvent;
        presentation::AnimationSpeed eSpeed = presentation::AnimationSpeed_MEDIUM;
        for (const beans::PropertyValue& rValue : aEvent)
            if (rValue.Name == "Speed")
                rValue.Value >>= eSpeed;
        return eSpeed;
    };
    events()->replaceByName(u"OnClick"_ustr, vanish(presentation::AnimationSpeed_SLOW));
    undoManager()->clear();

    call([&] { events()->replaceByName(u"OnClick"_ustr, vanish(presentation::AnimationSpeed_FAST)); });
    CPPUNIT_ASSERT(speed() == presentation::AnimationSpeed_FAST);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
    undoManager()->undo();
    CPPUNIT_ASSERT(speed() == presentation::AnimationSpeed_SLOW);
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testMasterBackgroundInDraw)
{
    // Given a drawing and a step of the user, when the background of the master page is changed
    // over UNO, then Undo takes that back and not the step of the user.
    createSdDrawDoc();
    auto xRect = add(page(0), u"RectangleShape"_ustr, { 100, 100 }, { 1000, 1000 });
    undoManager()->clear();
    page(0)->remove(xRect.queryThrow<drawing::XShape>());
    uno::Reference<drawing::XDrawPage> xMaster(
        mxComponent.queryThrow<drawing::XMasterPagesSupplier>()->getMasterPages()->getByIndex(0),
        uno::UNO_QUERY_THROW);
    const auto color = [&xMaster] {
        uno::Reference<beans::XPropertySet> xGround(
            xMaster.queryThrow<beans::XPropertySet>()->getPropertyValue(u"Background"_ustr),
            uno::UNO_QUERY_THROW);
        return std::pair(xGround->getPropertyValue(u"FillStyle"_ustr).get<drawing::FillStyle>(),
                         xGround->getPropertyValue(u"FillColor"_ustr).get<sal_Int32>());
    };
    const auto aBefore = color();

    call([&] {
        uno::Reference<beans::XPropertySet> xGround(
            mxComponent.queryThrow<lang::XMultiServiceFactory>()->createInstance(
                u"com.sun.star.drawing.Background"_ustr),
            uno::UNO_QUERY_THROW);
        xGround->setPropertyValue(u"FillStyle"_ustr, uno::Any(drawing::FillStyle_SOLID));
        xGround->setPropertyValue(u"FillColor"_ustr, uno::Any(sal_Int32(0x123456)));
        xMaster.queryThrow<beans::XPropertySet>()->setPropertyValue(u"Background"_ustr,
                                                                    uno::Any(xGround));
    });
    const auto aAfter = color();
    CPPUNIT_ASSERT(aBefore != aAfter);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(2), undoManager()->getAllUndoActionTitles().getLength());
    undoManager()->undo();
    CPPUNIT_ASSERT(aBefore == color());
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), page(0)->getCount());
    undoManager()->redo();
    CPPUNIT_ASSERT(aAfter == color());
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testObjectWithoutAttributes)
{
    // Given an object that has no attributes of its own, before or after the call, then Undo and
    // Redo work as for any other.
    check("all attributes removed", [this] {
        shape(0, 2).queryThrow<beans::XMultiPropertyStates>()->setAllPropertiesToDefault();
    });
    check("picture of the slide on its notes", [this] {
        auto xNotes = page(1).queryThrow<presentation::XPresentationPage>()->getNotesPage();
        uno::Reference<drawing::XShape> xPicture(xNotes->getByIndex(0), uno::UNO_QUERY_THROW);
        CPPUNIT_ASSERT_EQUAL(u"com.sun.star.presentation.PageShape"_ustr,
                             xPicture->getShapeType());
        xPicture->setPosition({ 1000, 2000 });
    });
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testSceneInGroup)
{
    // Given a 3D scene in a group, whose objects have different colours, so that the scene itself
    // has no colour to tell, when the group is changed over UNO, then Undo brings back all of them
    // and what only the scene has.
    createDeck();
    auto xScene = add(page(2), u"Shape3DSceneObject"_ustr, { 1000, 1000 }, { 5000, 5000 });
    std::vector<uno::Reference<beans::XPropertySet>> aCubes;
    for (sal_Int32 nColor : { 0xFF0000, 0x00FF00 })
    {
        aCubes.push_back(add(xScene.queryThrow<drawing::XShapes>(), u"Shape3DCubeObject"_ustr,
                             { 0, 0 }, { 1000, 1000 }));
        aCubes.back()->setPropertyValue(u"FillColor"_ustr, uno::Any(nColor));
    }
    xScene->setPropertyValue(u"D3DSceneShadowSlant"_ustr, uno::Any(sal_Int16(30)));
    uno::Reference<drawing::XShapes> xMembers
        = drawing::ShapeCollection::create(comphelper::getProcessComponentContext());
    xMembers->add(xScene.queryThrow<drawing::XShape>());
    xMembers->add(add(page(2), u"RectangleShape"_ustr, { 7000, 1000 }, { 1000, 1000 })
                      .queryThrow<drawing::XShape>());
    uno::Reference<beans::XPropertySet> xGroup(
        page(2).queryThrow<drawing::XShapeGrouper>()->group(xMembers), uno::UNO_QUERY_THROW);
    undoManager()->clear();
    const auto looks = [&] {
        return std::vector<sal_Int32>{
            aCubes[0]->getPropertyValue(u"FillColor"_ustr).get<sal_Int32>(),
            aCubes[1]->getPropertyValue(u"FillColor"_ustr).get<sal_Int32>(),
            xScene->getPropertyValue(u"D3DSceneShadowSlant"_ustr).get<sal_Int16>()
        };
    };
    const std::vector<sal_Int32> aBefore = looks();
    CPPUNIT_ASSERT((aBefore == std::vector<sal_Int32>{ 0xFF0000, 0x00FF00, 30 }));

    const std::vector<std::pair<std::string, std::function<void()>>> aChanges{
        { "name", [&] { xGroup->setPropertyValue(u"Name"_ustr, uno::Any(u"x"_ustr)); } },
        { "place", [&] { xGroup.queryThrow<drawing::XShape>()->setPosition({ 2000, 3000 }); } },
    };
    for (const auto & [ aWhat, rChange ] : aChanges)
    {
        call(rChange);
        CPPUNIT_ASSERT_EQUAL_MESSAGE(aWhat, sal_Int32(1),
                                     undoManager()->getAllUndoActionTitles().getLength());
        const std::vector<sal_Int32> aAfter = looks();
        undoManager()->undo();
        CPPUNIT_ASSERT_MESSAGE(aWhat + ": undo", aBefore == looks());
        undoManager()->redo();
        CPPUNIT_ASSERT_MESSAGE(aWhat + ": redo", aAfter == looks());
        undoManager()->undo();
        CPPUNIT_ASSERT_MESSAGE(aWhat + ": second undo", aBefore == looks());
    }
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testEventsWait)
{
    // Given the main lock held here, when another thread reads or sets what a click on a shape
    // does, then it has to wait: Undo replaces what both of them use.
    createDeck();
    auto xEvents = shape(0, 2).queryThrow<document::XEventsSupplier>()->getEvents();
    const uno::Any aNothing(uno::Sequence<beans::PropertyValue>{
        comphelper::makePropertyValue(u"EventType"_ustr, u"Presentation"_ustr),
        comphelper::makePropertyValue(u"ClickAction"_ustr, presentation::ClickAction_NONE) });
    const std::vector<std::pair<std::string, std::function<void()>>> aUses{
        { "set", [&] { xEvents->replaceByName(u"OnClick"_ustr, aNothing); } },
        { "read", [&] { xEvents->getByName(u"OnClick"_ustr); } },
    };
    for (const auto & [ rWhat, rUse ] : aUses)
    {
        auto aDone = std::async(std::launch::async, rUse);
        const bool bWaited
            = aDone.wait_for(std::chrono::milliseconds(300)) == std::future_status::timeout;
        {
            SolarMutexReleaser aReleaser;
            aDone.get();
        }
        CPPUNIT_ASSERT_MESSAGE(rWhat, bWaited);
    }
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testOnlyConnectionDiffers)
{
    // Given a connector at one of two shapes in the same place, when it is connected to the other
    // one, which nobody can see, then that is a step and Undo connects it to the first again.
    createDeck();
    auto xFirst = add(page(2), u"RectangleShape"_ustr, { 1000, 9000 }, { 2000, 2000 });
    auto xSecond = add(page(2), u"RectangleShape"_ustr, { 1000, 9000 }, { 2000, 2000 });
    auto xLine = add(page(2), u"ConnectorShape"_ustr, { 0, 0 }, { 100, 100 });
    const OUString aStart = u"StartShape"_ustr;
    xLine->setPropertyValue(aStart, uno::Any(xFirst.queryThrow<drawing::XShape>()));
    xLine->setPropertyValue(u"StartGluePointIndex"_ustr, uno::Any(sal_Int32(1)));
    undoManager()->clear();
    const auto start = [&] {
        return uno::Reference<beans::XPropertySet>(xLine->getPropertyValue(aStart), uno::UNO_QUERY);
    };

    call([&] {
        xLine->setPropertyValue(aStart, uno::Any(xSecond.queryThrow<drawing::XShape>()));
        xLine->setPropertyValue(u"StartGluePointIndex"_ustr, uno::Any(sal_Int32(1)));
    });
    CPPUNIT_ASSERT(start() == xSecond);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(1), undoManager()->getAllUndoActionTitles().getLength());
    undoManager()->undo();
    CPPUNIT_ASSERT(start() == xFirst);
    undoManager()->redo();
    CPPUNIT_ASSERT(start() == xSecond);
}

CPPUNIT_TEST_FIXTURE(SdUnoUndoTest, testOff)
{
    // Given nobody has asked for it, or no undo context is open, when an object is changed over
    // UNO, then nothing is recorded, as ever.
    createDeck();
    undoManager()->enterUndoContext(u"x"_ustr);
    write(shape(0, 2), u"New"_ustr);
    undoManager()->leaveUndoContext();
    record(true);
    write(shape(0, 2), u"Newer"_ustr);
    CPPUNIT_ASSERT_EQUAL(sal_Int32(0), undoManager()->getAllUndoActionTitles().getLength());
}
}

CPPUNIT_PLUGIN_IMPLEMENT();

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
