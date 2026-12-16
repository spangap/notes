# notes — notes in storage, Apple style, on the screen and in the browser

```
✎ new note          → notesCreate(): s.notes.<id>.{text:"", mtime}   its own storage file
 ↓ type
every edit          → s.notes.<id>.text + .mtime                     flushed on the storage save timer
 ↓ back to the list
the note is empty?  yes → deleted
 ↓ no
list                → first line = title ("New Note" when empty), newest first
```

A notes app. The list shows every note, most recently changed first, each
titled by its first line — a note whose first line is empty is "New Note" —
with when it changed and the next line of text under the title. The pen button
makes a new, empty note and opens it to write in. A note left empty when you go
back to the list is deleted, so a new note nobody wrote in leaves nothing
behind.

There is a launcher app on the device screen (with
[spangap-lcd](../spangap-lcd) in the build) and a Dock window in the browser.
Both read and write the same storage keys, so they show the same notes and
each sees the other's edits as they are typed. Add it to a build with
`--with spangap/notes`, or list it in a buildable's `additional_installs:`.

## On the device screen

**Notes** in the launcher opens the list: "Notes" and the count, the pen
(new note), then the notes. Tap one to open it. The editor shows ‹ Notes, when
the note last changed, and the delete button; the text fills the rest. A new
note opens with the keyboard up (the on-screen keys where there is no hardware
keyboard). Back, or ‹ Notes, returns to the list.

Delete asks twice: the first tap turns it red and reads *Delete*, a second
within three seconds deletes the note; otherwise it turns back. A note deleted
from the browser while it is open closes; one edited there takes the new text.

## In the browser

**Notes** in the Dock opens a window with the list beside the open note — or,
in a narrow window, one at a time, with ‹ Notes to go back. The list has a
search box that filters by any text in a note. The pen makes a new note; delete
asks for a second click within three seconds. Text typed is written to the
device as it is typed; a note being typed in is not overwritten by a change
from elsewhere until it loses focus.

## Storage

Storage is the whole interface; nothing else is kept.

| Key | Kind | Meaning |
|---|---|---|
| `s.notes.<id>.text` | persistent string | the note; its first line is its title; at most 8000 characters from either editor |
| `s.notes.<id>.mtime` | persistent int | when it last changed, Unix seconds (from the device clock or the browser's) |
| `notes.cmd.delete` | ephemeral string | a note id: delete that note |

`<id>` is `n` and eight hex digits. Each note persists to its own file,
`storage/external/s.notes.<id>.json`, so an edit rewrites only that note's file,
and storage's save timer coalesces the writes of a burst of typing into one
flush. The CLI works on the same keys: `show s.notes`, `set s.notes.<id>.text
…`, `unset s.notes.<id>`.

Maintainer detail is in [INTERNALS.md](INTERNALS.md).
