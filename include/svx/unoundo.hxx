/* -*- Mode: C++; tab-width: 4; indent-tabs-mode: nil; c-basic-offset: 4; fill-column: 100 -*- */
/*
 * This file is part of the LibreOffice project.
 *
 * This Source Code Form is subject to the terms of the Mozilla Public
 * License, v. 2.0. If a copy of the MPL was not distributed with this
 * file, You can obtain one at http://mozilla.org/MPL/2.0/.
 */

#pragma once

#include <svx/svdundo.hxx>
#include <svx/svxdllapi.h>

#include <rtl/ref.hxx>

#include <functional>
#include <memory>
#include <utility>
#include <vector>

class SdrObject;
class SdrModel;
class SdrText;
class SfxUndoAction;
class SfxUndoManager;

namespace svx
{
/** What an application keeps for a drawing object beside what the drawing layer knows. */
class SVXCORE_DLLPUBLIC UnoUndoExtra
{
public:
    virtual ~UnoUndoExtra();

    virtual void restore(SdrObject& rObject) const = 0;
    virtual bool isEqual(const UnoUndoExtra& rOther) const = 0;
};

/** An undo action that holds a former state and can tell whether anything differs from it now. */
class SVXCORE_DLLPUBLIC UnoUndoState
{
public:
    virtual ~UnoUndoState();

    virtual bool isCurrent() const = 0;
};

/** Records undo actions for the changes made to a drawing model over UNO.

    LibreOffice records what its own interface changes, but only little of what comes over UNO:
    Undo then leaves such a change in place and takes back what the user did before. A caller that
    wants its changes to be undone turns recording on (the document property RecordUnoUndo) and
    opens an undo context around them. Nothing is recorded outside of an undo context, so that a
    recorder left on does not touch the undo list.

    The first change of an object saves its whole state. Later ones need no action of their own,
    until another step comes in between that may depend on the object.
*/
class SVXCORE_DLLPUBLIC UnoUndoRecorder
{
public:
    UnoUndoRecorder(SdrModel& rModel, SfxUndoManager& rUndoManager);
    virtual ~UnoUndoRecorder();
    UnoUndoRecorder(const UnoUndoRecorder&) = delete;
    UnoUndoRecorder& operator=(const UnoUndoRecorder&) = delete;

    /** Turns recording on or off for the model, at the start and the end of a step. That may be a
        step inside of another one, which goes on afterwards. rCreate makes the recorder. */
    static void set(SdrModel& rModel, bool bRecord,
                    const std::function<std::unique_ptr<UnoUndoRecorder>()>& rCreate);
    static bool isOn(const SdrModel& rModel);

    /// The recorder of the model, or null while nothing is to be recorded.
    static UnoUndoRecorder* get(const SdrModel& rModel);

    /// To be called before anything about the object changes.
    void objectChanges(SdrObject& rObject);
    /// The same for the rows and columns of a table, for which LibreOffice has actions of its own.
    void tableChanges(SdrObject& rTable);
    /// The same for a text of the object, which may be a table cell.
    void textChanges(SdrObject& rObject, SdrText& rText);
    /// To be called after the object was put into its page or group.
    void objectInserted(SdrObject& rObject);
    /// To be called before the object is taken out of its page or group, where it goes elsewhere.
    void objectRemoved(SdrObject& rObject);
    /** Lets rAdd add an action with the state of something, unless one from before is enough.
        The action has to keep pOf alive. */
    void once(const void* pOf, const std::function<void()>& rAdd);

protected:
    /// The state inside an action of the undo list, if it is one.
    virtual const UnoUndoState* getState(const SfxUndoAction& rAction) const;

private:
    std::pair<size_t, size_t> getPosition() const;
    /** At the end, inside of the undo context: takes off the top of the list what has changed
        nothing after all, so that a call without effect leaves no step behind. */
    void finish();

    SdrModel& mrModel;
    SfxUndoManager& mrUndoManager;
    bool mbOn = true;
    /// Whose state is saved, as long as the list has not grown past maPosition.
    std::vector<const void*> maSaved;
    std::pair<size_t, size_t> maPosition;
    /** Objects that LibreOffice would not bring back exactly with Redo: it puts a new object in and
        a table together again, and lets both adapt to their texts. */
    std::vector<rtl::Reference<SdrObject>> maDerived;
    /// Those from before recording was turned on or off again in the same step, a step inside of
    /// it included, and which step that is.
    std::vector<rtl::Reference<SdrObject>> maDerivedBefore;
    size_t mnStep = 0;
};

/** Everything about a drawing object, and about the objects inside of it. */
class SVXCORE_DLLPUBLIC SdrUndoUnoObject final : public SdrUndoObj, public UnoUndoState
{
public:
    explicit SdrUndoUnoObject(SdrObject& rObject);
    virtual ~SdrUndoUnoObject() override;

    virtual void Undo() override;
    virtual void Redo() override;
    virtual OUString GetComment() const override;
    virtual bool isCurrent() const override;

private:
    struct State;
    static std::unique_ptr<State> getState(SdrObject& rObject);
    static void setState(SdrObject& rObject, const State& rState);
    static bool isSame(const State& rOne, const State& rOther);

    std::unique_ptr<State> mpUndo;
    std::unique_ptr<State> mpRedo;
};
}

/* vim:set shiftwidth=4 softtabstop=4 expandtab cinoptions=b1,g0,N-s cinkeys+=0=break: */
