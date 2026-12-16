# notes — internals

```
boot task     NotesService::onInit   → subscribe s.notes. and notes.cmd.delete on the storage task
boot task     NotesApp (when spangap-lcd) → tile; appInit hops to the lcd task and subscribes s.notes.
storage task  any write under s.notes.<id>  → storageNewTreeFile("s.notes.<id>") (idempotent)
storage task  notes.cmd.delete = <id>       → storageDeleteTree("s.notes.<id>") (file removed at next flush)
lcd task      keystroke in the editor       → notesSetText(): text + mtime in one storageBegin/End batch
lcd task      a change under s.notes.       → one 120 ms timer → redraw the list / re-read the open note
browser       input                          → device.set(text), device.set(mtime)
browser       delete                         → sendCommand notes.cmd.delete
```

Two rules:

- **Storage is the API.** No ITS port, no CLI verb, no protocol between the
  surfaces: each writes the keys and watches them. The browser's mirror is
  its list; the device reads storage on every refresh.
- **Every note is its own storage file.** `notesCreate()` registers
  `s.notes.<id>` with `storageNewTreeFile` before its first write; a note the
  browser (or the CLI) creates is registered by NotesService's storage-task
  subscription as soon as its first key lands, which is before the save timer
  can flush it into `root.json`. Files already on disk register themselves at
  boot. A deleted note's file is removed at the next flush.

## 1. Inventory

| Path | What |
|---|---|
| `esp-idf/include/notes.h`, `src/notes.cpp` | The store: list, create, delete, text, title/preview rules; `NotesService`. Always compiled. |
| `esp-idf/conditional/spangap-lcd/` | `NotesApp` and its two screens. |
| `esp-idf/assets/lcd-icons/notes.svg` | The page-and-pen icon: launcher tile, Dock icon, and the in-app new-note button. |
| `browser/src/lib/notes.ts` | Title/preview/date rules and the mirror reader, matching `notes.cpp`. |
| `browser/src/modules/notes.ts`, `panels/NotesWindow.vue` | Dock app and window. |

## 2. Deleting from the browser

A `null` the browser writes into its mirror reaches the device as a **silent**
delete (spangap-core's `mergeIncomingPatch`): storage applies it without
calling a single subscriber. The device screen would keep showing the note.
So the browser never writes `null` here; it sends the ephemeral
`notes.cmd.delete = <id>`, and NotesService performs `storageDeleteTree` on the
storage task, which notifies every watcher and broadcasts the deletion to all
browsers. The same value twice is deduplicated by storage, which is harmless:
ids are random and never reused.

## 3. The device app

All on the lcd task. One layer, two screens (list, editor) built once in
`onCreate` and shown one at a time. `g_openId` is the note in the editor, empty
on the list.

- **The editor** is an `lcdInputBoxCreate` box with as many lines as fit under
  the header (min = max, so it is a page, not a growing field), submit-on-Enter
  off, max length 8000. It gets the platform's text behaviours: the caret
  that the trackball drives, the sentence capitals, the double-space full stop,
  the on-screen keyboard on touch-only boards. `LV_EVENT_VALUE_CHANGED` writes
  the whole text and the stamp (`notesSetText`) — storage coalesces the flush.
- **Changes from elsewhere** arrive on the lcd task through the `s.notes.`
  subscription made in `appInit` (cross-task callbacks may carry a truncated
  value, so the value is re-read from storage, never taken from the callback).
  A burst folds through one 120 ms one-shot timer. With a note open: gone →
  back to the list; stored text differs from the box → the box takes it, the
  caret kept where it was (clamped). The device's own writes echo back here
  and compare equal, so they are no-ops. On the list: redraw.
- **Empty notes** are deleted when the editor is left — ‹ Notes, Back, the app
  closing — never while it is open, so a new note can be written into.
- **Delete** arms on the first tap (red, "Delete") and a one-shot timer disarms
  it after 3 s; a second tap deletes and returns to the list via
  `lv_async_call`, since the button is on the screen being hidden.
- **The new-note icon** is the launcher SVG rasterized by `lcdIconDsc` and
  tinted with `image_recolor`; it is rasterized off the lcd task, so a short
  settle timer sources it once ready.
- **Dates** use the device's local time (`localtime_r`, the timezone
  spangap-net sets); a stamp before 2020 means the clock was not yet set and
  shows nothing.

## 4. The browser window

The list is `notesFrom(device.get('s.notes'))`, reactive on the mirror.
`device.set` writes text and mtime on every input. The open note's text is
taken from the mirror only while the textarea is not focused, so an echo of
the browser's own typing cannot move its caret. A new note is created by
writing its two keys; the device registers its file. Width under 560 px shows
one pane at a time. The ResizeObserver defers its write to the next frame,
since the width it reads decides the layout it observes.

## 5. Pitfalls

- **Keep the title rules in step.** `notesTitle`/`notesPreview` (C++) and
  `noteTitle`/`notePreview` (TS) must agree, or the list differs per surface.
- **Ids must not be numeric.** A numeric-keyed object is read as an array by
  both storage's merge and the browser mirror.
- **Don't write `null` from the browser for a note** — see §2.
- **Large notes cost per keystroke.** Each edit sets the whole text, which
  storage diffs and broadcasts to browsers; the 8000-character cap bounds that.
