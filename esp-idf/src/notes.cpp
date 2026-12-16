/**
 * notes.cpp — the notes store (notes.h) and NotesService, which gives every
 * note its own storage file.
 */
#include "notes.h"
#include "storage.h"
#include "log.h"

#include "esp_random.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <set>

namespace {

const char* const PREFIX = "s.notes.";
const size_t PREFIX_LEN = 8;

std::string notePath(const std::string& id, const char* leaf)
{
    return std::string(PREFIX) + id + (leaf ? std::string(".") + leaf : std::string());
}

/* The id in a key under s.notes., or "" when the key is not under one. */
std::string idOf(const char* key)
{
    if (strncmp(key, PREFIX, PREFIX_LEN) != 0) return "";
    const char* s = key + PREFIX_LEN;
    const char* dot = strchr(s, '.');
    return dot ? std::string(s, dot - s) : std::string(s);
}

/* storageForEach calls back under the storage lock, so the walk only collects,
 * into the calling task's own set. */
thread_local std::set<std::string>* s_ids = nullptr;
void collectId(const char* key, const char*)
{
    std::string id = idOf(key);
    if (!id.empty() && s_ids) s_ids->insert(id);
}

std::string trim(const std::string& s)
{
    size_t a = s.find_first_not_of(" \t\r");
    if (a == std::string::npos) return "";
    size_t b = s.find_last_not_of(" \t\r");
    return s.substr(a, b - a + 1);
}

/* A note that appears gets its own file. Runs on the storage task for every
 * change under s.notes.; a deletion leaves nothing to register. */
void onNoteChange(const char* key, const char*)
{
    std::string id = idOf(key);
    if (!notesExists(id)) return;
    storageNewTreeFile(notePath(id, nullptr).c_str());
}

}  // namespace

std::vector<NoteInfo> notesList()
{
    std::set<std::string> ids;
    s_ids = &ids;
    storageForEach(PREFIX, collectId);
    s_ids = nullptr;
    std::vector<NoteInfo> out;
    for (const std::string& id : ids) {
        NoteInfo n;
        n.id = id;
        std::string text = notesText(id);
        n.title = notesTitle(text);
        n.preview = notesPreview(text);
        n.mtime = storageGetInt(notePath(id, "mtime").c_str(), 0);
        out.push_back(std::move(n));
    }
    std::stable_sort(out.begin(), out.end(),
                     [](const NoteInfo& a, const NoteInfo& b) { return a.mtime > b.mtime; });
    return out;
}

std::string notesCreate()
{
    char id[12];
    do snprintf(id, sizeof id, "n%08lx", (unsigned long)esp_random());
    while (notesExists(id));
    /* the file first, so not even the first write lands in root.json */
    storageNewTreeFile(notePath(id, nullptr).c_str());
    notesSetText(id, "");
    return id;
}

void notesDelete(const std::string& id)
{
    if (id.empty()) return;
    storageDeleteTree(notePath(id, nullptr).c_str());
}

bool notesExists(const std::string& id)
{
    return !id.empty() && storageExists(notePath(id, "text").c_str());
}

std::string notesText(const std::string& id)
{
    return storageGetStr(notePath(id, "text").c_str(), "");
}

void notesSetText(const std::string& id, const std::string& text)
{
    storageBegin();
    storageSet(notePath(id, "text").c_str(), text);
    storageSet(notePath(id, "mtime").c_str(), (int)time(nullptr));
    storageEnd();
}

std::string notesTitle(const std::string& text)
{
    std::string first = trim(text.substr(0, text.find('\n')));
    return first.empty() ? "New Note" : first;
}

std::string notesPreview(const std::string& text)
{
    size_t p = text.find('\n');
    while (p != std::string::npos) {
        size_t e = text.find('\n', p + 1);
        std::string line = trim(text.substr(p + 1, e == std::string::npos ? std::string::npos : e - p - 1));
        if (!line.empty()) return line;
        p = e;
    }
    return "";
}

/* The browser's delete. A browser's own null write deletes silently — no
 * subscriber hears it — so it names the note here instead, and the delete is
 * made where every watcher (the LCD app, other browsers) is told. */
void onDeleteCmd(const char*, const char* val)
{
    if (val && *val) notesDelete(val);
}

void NotesService::onInit()
{
    storageSubscribeChanges(PREFIX, onNoteChange, true);
    storageSubscribeChanges("notes.cmd.delete", onDeleteCmd, true);
}
