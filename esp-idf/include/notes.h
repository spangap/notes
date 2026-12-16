/**
 * notes.h — notes kept in storage, one subtree per note:
 *
 *   s.notes.<id>.text    the note; its first line is its title
 *   s.notes.<id>.mtime   when it last changed, Unix seconds
 *
 * <id> is "n" and eight hex digits — never all digits, which storage and the
 * browser would read as an array index. Each note persists to its own external
 * file (s.notes.<id>.json), so editing one rewrites only that file, coalesced
 * by the normal storage save timer. NotesService registers that file for every
 * note that appears, whoever wrote it — the LCD app, the browser, the CLI.
 *
 * The functions below are for any task; they only read and write storage.
 */
#pragma once

#include "service.h"

#include <string>
#include <vector>

struct NoteInfo {
    std::string id;
    std::string title;     /* the first line, or "New Note" */
    std::string preview;   /* the next line with text in it */
    long        mtime = 0;
};

/** Every note, most recently changed first. */
std::vector<NoteInfo> notesList();
/** Create an empty note and return its id. */
std::string notesCreate();
void        notesDelete(const std::string& id);
bool        notesExists(const std::string& id);
std::string notesText(const std::string& id);
/** Store the note's text and stamp it changed now. */
void        notesSetText(const std::string& id, const std::string& text);
/** A note's title: its first line, trimmed, or "New Note" when that is empty. */
std::string notesTitle(const std::string& text);
/** The first line with text in it after the title ("" when none). */
std::string notesPreview(const std::string& text);

class NotesService : public Service {
public:
    void onInit() override;
};
