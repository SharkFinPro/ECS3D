# Editor undo and redo

The root `AGENTS.md` summarizes this topic and links here. Read this file before changing the code it describes,
and update it in the same change when that behavior moves.

## Model

`data/edits/EditCommand.h` and `EditHistory.h` hold the undo/redo stack. It is
headless by design (it links `ECS3DData` and nothing UI-side). The design decision that shapes it: **undo is a new edit, not a
local rewind** - undoing sends an ordinary reverse edit back through the normal replication path and waits
for the rebroadcast like any other change, so the server stays the single source of truth and every
connected view converges the same way. A command records its target uuid(s) and a before/after state in
replicated form (a component's `serialize()` blob, an object's name/parent, a whole removed subtree, a
whole asset record); the payload to send is built on demand from `Replication.h`'s own builders, rather than
stored as a built `net::Message` (a `Command` stays a plain, copyable, comparable value that way).
**Validation happens once, at the moment of undo/redo - not on every snapshot**, which would invalidate
the whole stack on every structural edit even in single-user editing. It compares the command's
after-state (undo) or before-state (redo) against the live scene/registry; a mismatch refuses the whole
step, naming the uuid that conflicted. It drops that entry and the ones depending on it (see
[Refused steps](#refused-steps)). Every kind is reversible today. `removeObject` undoes through `restoreObject`'s
`"adopt"` field (see [replication.md](replication.md)): `ObjectManager::deleteObjectsMarkedForDeletion`
promotes the removed object's children up to its own parent (preserving their world placement) rather than
deleting them, so undo has to both recreate the removed object and reclaim those already-live children
back under it, in one atomic `Command` payload - `EditCommand::buildUndoJSON`'s `removeObject` case builds
exactly that from the recorded subtree, and its `validateForUndo` checks the object is absent, the
recorded parent exists, and every recorded direct child is still living under that parent (where
`deleteObjectsMarkedForDeletion` left it) before undo is attempted. `isReversible()` stays a real check
(not a constant `true`) as the extension point for a future kind with no faithful reverse. Every structural
kind *is* reversible: `removeComponent` undoes through `addComponent`'s optional `"data"` field (the removed
component's own `serialize()` blob, loaded onto the freshly created component in the same op that creates
it, rather than the blank default a bare `addComponent` normally makes) and redoes through the ordinary
`removeComponent` op. `addComponent` records the `"data"` its edit carried, if any, and redo sends it again. A
static mesh's `mesh` text in a component step is held once for all the steps with the same mesh
(`edits::StoredComponent`); a subtree step keeps its own copy. `duplicateObject`/`instantiatePrefab` undo through `removeSubtree` (named by the
created root's uuid alone - it deletes the whole subtree immediately, unlike `removeObject`, so it needs
none of the descendants' uuids) and redo by re-sending the original creating op (`instantiatePrefab`'s
command also carries the prefab asset's body as it was at record time, since `AssetRegistry` lets a
prefab's body be replaced in place under the same uuid - a re-save between undo and redo - and
`validateForRedo` refuses rather than silently instantiating whatever the registry holds now). Redoing that way - rather
than replaying a captured subtree - needs nothing extra in the history or on the wire. A duplicate's or prefab
instance's descendants keep their uuids across redo, because they are derived from the root's: the three
creating ops (`addObject`, `duplicateObject`, `instantiatePrefab`) must name the uuid of what they create,
`RecordEdits` records no command
for one that does not (absent, unparseable or nil), and each redo re-sends the op with that same uuid
(`EditCommand::buildRedoJSON`), so the entry left on the undo stack still targets a live object. The editor
waits for the server to apply a structural edit and send it back rather than applying it to its own
view up front, so the command does not store the descendants' uuids. Instead
`ObjectManager` derives each one as a version 5 UUID (Universally Unique Identifier). The namespace is the
root's uuid, and the name is the node's uuid in the copied tree, or its position when that is missing or
repeated. If another live object already holds a derived uuid, such as a child moved out of an earlier copy,
that node gets a random one. **Every
editor mutation is recorded**: each of `EditorApp`'s mutation callbacks (component edit, scene edit, add
asset, rename/remove asset) asks `edits/RecordEdits.h` for the command before it sends, deriving the
before state from the replicated view while that view still holds it, and records what comes back; an edit
nothing faithful can be derived for (a stale view, an op with no matching kind, a creating op with no
usable uuid) is logged at debug and
skipped rather than refused. Terrain asset removal is recorded when the caller passes a `TerrainStore` that holds the terrain completely and a terrain create is recorded by the create flow, see
[terrain.md](terrain.md#undo-and-redo). The `replaceAsset` kind exists for the other asset recording: an `addAsset` that updates the body of a
prefab or particle effect the registry already holds replaces a record rather than adding one
(a prefab body edit,
"Save as Prefab" over an existing name, which mints a fresh uuid the name-keyed registry then discards),
and `addAsset`'s reverse would delete the prefab instead of restoring its previous body.
A new scene is recorded under the unique name the server gives it, so a taken name still undoes.
An op over a held uuid that the registry ignores (a scene or file asset, an identical body, a new name) records
nothing. A `renameAsset` of a scene
records the scene's name (its record's `path`) as the before value, since a scene has no display override, and
its undo and redo validations compare against that name. Both stacks are cleared wherever the authored scene they refer to is replaced: load project
(New/Open), scene switch, and (re)connect (any stashed authored history goes too). A snapshot clears them too when its active scene
differs from the one the history was recorded against, as after another editor's load or scene switch.
A script's scene change during play clears the editor's undo history as any scene switch does.
`edits/HistoryScope.h` tracks that scene. Play does not clear them:
pressing Start stashes the authored history (`edits/PlaySessionHistory.h`) and runs the session on a fresh
one, keeping authored commands apart from play-time ones (only structural and name edits made while playing
yield usable entries, since `Transform::serialize` reads authored values, so a live component edit records
before == after and is dropped); pressing Stop discards the play-session history and restores the stash, which is valid because `SceneAsset::stop()` rebuilds the authored
tree with uuids preserved. The swap happens when the request is sent, not when the status returns, since the
server applies edits in the order sent and an edit sent just after Start belongs to the runtime scene; a
`sceneStatus` the server reports before it has seen the request is stale and ignored: outstanding requests are
matched to statuses in order, so a stale one cannot confirm a later request. The reported status is
followed only for a start/stop made elsewhere. A pause/resume leaves the scene, and so the history, as it is.

## Pasted and cut subtrees

A `restoreObject` the editor sends records `pasteObject`, and a `removeSubtree` records `cutObject`
(`commandForSceneEdit`). The two are each other's inverse and hold the same data: the root's parent and sibling index,
and the whole serialized subtree. So one direction sends `removeSubtree` and the other `restoreObject` with the recorded
body, which brings back the same uuids, and children are never promoted as they are by `removeObject`. A pasted body
carries fresh uuids, so it has no `"adopt"` list; a `restoreObject` with one records nothing, since only an undo sends
it. Nor does one whose body repeats a uuid or names a live one: the server refuses it, and undoing an entry for it would
remove the object already holding that uuid.

Restoring needs the recorded parent to exist and every uuid of the subtree to be free. Removing needs the root to exist.
Undoing a paste then takes whatever is inside the root. Redoing a cut also needs the root under the recorded parent, and
is refused when an object the cut did not record is inside it, since undoing again could not bring that object back.
It is also refused when a recorded object is live outside the root: its uuid would be in use, so the next undo could
not restore the subtree. A recorded object that no longer exists does not refuse.

## Refused steps

A refusal removes the refused entry and the entries on the same stack that depend on it. The other stack is
left alone. The rest stay, and each is still validated on its own when its turn comes, which keeps reversing
them out of order safe.

`EditCommand::targets()` (`edits/EditDependencies.h`) lists what a command touches, as a uuid and a facet:

| Commands | Targets |
|----------|---------|
| component edit, add, remove | `component:<type or script class>` on the object; all colliders share one facet |
| component edit, remove | also `reference` on every other uuid named in the component JSON |
| rename object, rename asset | `name` |
| set model skeleton | `skeleton` on the model; `reference` on each named skeleton |
| reparent, reorder | `placement` on the object, `reference` on each named parent |
| add, remove, duplicate, instantiate | `existence` on the object; `reference` on parent, source and prefab |
| paste, cut | as add, and `existence` on every object in the recorded subtree |
| remove object | also `existence` on every object in the removed subtree |
| add, remove, replace asset | `existence` |
| scene script kinds | `sceneScripts` on the scene |
| terrain stroke | `terrain` |

Two targets overlap when the uuid matches and either facet is `existence`, or both facets are equal and not
`reference`. Starting from the refused entry, the walk goes from the top of the stack to the bottom. An entry
that overlaps the collected targets is dropped, and its targets join the set. When the refusal is
`targetMissing` and the uuid really is gone, every entry touching that uuid is dropped too. A group's targets
are the union of its commands'.

Undoing an add, duplicate, prefab instantiation or paste removes whatever is inside the created object by then. So
on the undo stack such an entry also depends on every live descendant of that object. A redo never removes an object
its command did not record, so the redo stack needs no such rule.

`HistoryOutcome` carries the refused step's label and the number of further steps dropped, which the editor
logs.

## Refusals by the server

The editor's view can lag the server, so the server may refuse an edit that validation passed. The editor wraps
every message an undo or redo sends in a `historyStep` naming the request (`edits/HistoryWire.h`), each message
of a grouped or terrain step under the same id. The chunk uploads that follow a terrain restore are not wrapped.
`ServerApp::handleHistoryStep` handles the inner message as usual. A throw after the edit applied is not a refusal
(`edits::EditVerdict`). A refused one is answered with
`historyRefused`, carrying that id and a reason, to the sending connection alone. A resync snapshot the refusal
causes goes out first, unless the server is holding it back after many refused edits.

The editor passes the id to `PlaySessionHistory::reportRejected`, which looks in the current history and then in
the one stashed by play. The entry is removed rather than put back, or a step the server keeps refusing would
block every older one. Its dependents are dropped by the rules above:

| Refused | Found on | Dependents dropped from | New tokens |
|---------|----------|-------------------------|------------|
| undo | redo stack | undo stack | undo entries, base, redo entries undone after it |
| redo | undo stack | redo stack | redo entries, undo entries above it |

Each `undo()` or `redo()` gives the entry a new id. So a refusal that arrives after the step was redone (or
undone) again names an id the history no longer holds, and cannot be read in the wrong direction. The same holds
for the later refusals of a step with several messages, and for one that arrives after a new edit cleared the
redo stack. The history is left alone then.

The editor holds the project unsaved after every refusal, since a refused step can be half applied.

## Unsaved changes

The editor's dirty flag is the headless `editor/UnsavedChanges.h`: the project is dirty when
`EditHistory::position()` differs from the position recorded at the last save, load or New, or when an edit
the history does not hold happened since. So undoing back to the save point reads clean, and redoing away from it
reads dirty. A position is the token of the entry on top of the undo stack, or one for the base state when it
is empty. Tokens come from one process-wide counter, never repeat and survive undo/redo, so undo followed by a
different edit at the same depth is a different position. Trimming the oldest entry or clearing a non-empty
history gives the base state a fresh token, so a save point that is lost stays dirty until the next save
instead of matching by accident; a save point still on the stack survives a trim. A refused undo leaves the
dropped steps' effects in the scene, so it gives every remaining undo entry and the base a fresh token. A
refused redo gives the remaining redo entries fresh tokens and leaves the position alone. `SaveUI` reads the
position through a provider the editor sets to `PlaySessionHistory::authoredPosition()`, at save time and at
check time. Undo and redo move the position when the request is built, before the server confirms it. A
[refusal by the server](#refusals-by-the-server) gives new tokens to every state it invalidates.

`SaveUI::markEdited` is only for an edit with no history entry (an asset op or scene edit nothing could be
derived for, `forgetSaveTarget`, an edit made while a play session runs): it latches until the next save. A
component value edit sends every frame, so `beginUncommittedEdit` holds the project dirty until the gesture
ends (`endUncommittedEdit`, from the inspector's and the gizmo's gesture-ended callbacks, which fire even when
the gesture committed nothing). During play the project stays dirty for any edit, because the play-session
history is discarded on Stop and the authored position does not move; a recorded edit also latches while the
client is disconnected, since the send was dropped. Opening a project during play drops the stash, and the
stopped report that follows keeps the history that replaced it, so the new save point still matches. Load and New take their save point after the load callback has cleared
the old history.

## Scene script panel edits

The `SceneScriptsPanel` is what sends the scene-script ops. A field edit sends a `setSceneScriptFields` on every
change, from a panel-owned copy of the script's fields, so a running script takes the value while it is dragged.
Those sends record nothing. The panel keeps the blob the gesture started from, and when the edited widget lets go the
editor records one command from it to the final copy, since the echoes have moved the replicated view past the
"before" state by then. It keeps the copy until the echo arrives. A pending gate ignores structural clicks until the
list changes, since a duplicate would record a duplicate undo entry.

## Grouped entries

A history entry can also group several commands (`EditHistory::recordBatch`), sent and undone/redone as
one unit. The editor's multi-object delete, duplicate and Inspector change (see [editor.md](editor.md)) each
record one of these instead of one entry per object. A group is all structural commands, all component
edits or all asset commands (`addAsset`, `replaceAsset`, `removeAsset` or `setModelSkeleton`, none on a terrain);
a mixed group is refused. It counts as one entry against the depth limit.

The editor does not apply a structural edit to its own replicated view before sending it (see above), so that
view is still pre-batch when `undo()`/`redo()` reverse a structural group. Each simulates the reverse on a
scratch copy of the live scene (`ObjectManager::makeScratchCopy`), validating and building each command's
undo/redo op in turn against what the ones before it in that group would have left behind. It sends the
collected ops as one `replication::buildBatch`, so one Ctrl+Z reverses the whole group in one sceneEdit. A
single-command entry uses no scratch copy and no batch wrapping.

A group of component edits needs no scratch copy, since each command names its own component. `undo()` and
`redo()` validate every command against the live scene before building any message, so one stale component
refuses the whole step. The result is one `editComponent` per object in `HistoryOutcome::messagePayloads`,
in reverse record order for undo. The in-flight gate (below) stays closed until as many component rebroadcasts
have arrived as messages were sent, or until its timeout. The next step would otherwise validate against objects
that have not echoed yet.

A group of asset commands is what deleting a model or a skeleton records when other assets go with it
(`edits::assetRemoval`), and what applying a rig plan gives (`edits::applyAssetOps`,
[animation.md](animation.md#asset-records)). It is validated and sent like a group of component edits, so no command in
it may depend for its validation on another one's reversal. Redo sends in record order and undo in reverse, so a
removal records the skeleton after its clips, ragdoll and blend spaces, and a rig import the skeleton before them and
the model last. Its label is that of its last command on a model, else on a skeleton, else its last: for a deletion,
the asset the user picked.

A group needs no merging with the previous entry. The Inspector reports one finished gesture, such as a whole
slider drag, as one group, the same as a single object's edit.

## Scene script undo kinds

The four scene script ops each have an undo kind (`addSceneScript`, `removeSceneScript`, `reorderSceneScript`,
`setSceneScriptFields`), recorded from the pre-edit `SceneAsset`. Undo and redo validate them against the
scene passed to `EditHistory::undo`/`redo`; with no scene they are refused, naming the scene's uuid. `recordBatch` refuses
them, since group undo simulates on a scratch `ObjectManager` that has no script list.

## Terrain

A sculpt stroke is one `terrainStroke` entry holding the chunks before and after, so undo and redo send `setChunks`
edits validated against the `TerrainStore` passed as the last argument of `EditHistory::undo` and `redo`. Palette
edits, material removals and moves, and terrain asset create and delete carry their own entry shapes. Stroke entries
pin chunk memory, so `EditHistory` also trims against `maxPinnedBytes` (512 MiB) over both stacks, never trimming the
entry just recorded. A trim treats the save point like a depth trim: it gives the base state a fresh token, so a save
point still on the stack survives and one that was trimmed never matches again. The entry shapes, validation and
editor gating are in [terrain.md](terrain.md#undo-and-redo).

## Editor wiring

`EditorApp::undo()`/`redo()` are what read the stacks back: each peeks the top of the relevant stack with
`EditHistory::nextUndoIsReversible()`/`nextRedoIsReversible()` before calling `undo()`/`redo()`, and sends
whatever payload comes back for any reversible kind - every kind today, but a future non-reversible kind on
top would be refused with a log message and left in place rather than handed to `EditHistory::undo()`/`redo()`.
Those would otherwise treat "a kind with no reverse" the same as a validation conflict and drop it (and its
dependents) even though nothing about it is actually wrong. `reportHistoryOutcome` sends
whichever of `jsonPayload`/`messagePayload` `HistoryOutcome` set, matching `payloadForm()`: a sceneEdit
json payload (`addObject`, `reparentObject`, `reorderObject`, `renameObject`, `addComponent`) is chunked
into a `sceneEdit` message the same way `EditorApp::onSceneEdit` does for a normal edit; a networkMessage
payload (`componentEdit` and every asset kind) is sent unchanged inside its `historyStep`. Ctrl+Z/Ctrl+Shift+Z and an Edit menu (between
File and Window) call `undo()`/`redo()` through `requestUndo()`/`requestRedo()` (`EditorAppUndoMenu.cpp`; holding the chord repeats the step, and the in-flight gate below still paces it);
the menu items read `EditHistory::nextUndoLabel()`/`nextRedoLabel()` (built from
`EditCommand::describeForMenu()`) to name the action they would perform ("Undo Rename Cube") instead of
showing a bare "Undo"/"Redo", and disable themselves with nothing to act on, a read-only server, or a
request already in flight - `requestUndo()`/`requestRedo()` ignore a further request once one has actually
popped a stack entry (the in-flight gate, its injectable clock and the `gainedOneEntry`/`canActOnHistoryItem` checks are the headless `editor/UndoRequestGate.h`) until the server's rebroadcast lands (`handleSnapshot`/`handleSceneEdit`/`handleEditComponent`/`handleAssetChange`), the step is refused (`handleHistoryRefused`), or a
short timeout passes, since undo validates against the editor's replicated view, which only updates on that
rebroadcast, and a second press inside one round trip would otherwise validate against a still-stale value.
A refusal for a stale target (`targetMissing`/`targetChanged`) is logged with the step's label, the
conflicting object's name (or uuid) and the number of dependent steps dropped. An empty stack logs "Nothing
to undo". `targetActive` is a defensive guard for a scene asset op the server would reject
because that scene is the loaded one: undoing a scene's `addAsset` (New Scene) or redoing its `removeAsset`.
The history is cleared when the active scene changes, so it rarely fires. The editor reports "load another
scene first". Undo of a scene `removeAsset` re-adds the scene whole, since the command
records `SceneAsset::serialize()` as its body (`commandForRemoveAsset` reads the `SceneManager`); its redo
validation compares only type, path and display name for a scene, as the registry record has no body.
