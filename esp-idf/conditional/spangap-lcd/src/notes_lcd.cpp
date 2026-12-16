/**
 * notes_lcd.cpp — the on-device Notes app (LVGL).
 *
 *   list ──tap a note──────────▶ editor ──Back / ‹ Notes──▶ list
 *    └──✎ (new note)──────────▶ editor on an empty "New Note", keys up
 *
 * Two screens on the one app layer, one shown at a time:
 *   - List: "Notes" and the count, the new-note button (the app's own icon),
 *     then every note, most recently changed first: its title (the first line,
 *     or "New Note"), and under it when it changed and the next line of text.
 *   - Editor: ‹ Notes, the time it changed, delete (a second tap within three
 *     seconds confirms), and the text filling the rest.
 *
 * Every edit is written to storage as it happens (notesSetText); storage's
 * save timer coalesces the flushes. A note left empty is deleted on the way
 * back to the list, as a new note nobody wrote in is not a note.
 *
 * The browser edits the same notes. Changes under s.notes. are subscribed on
 * the lcd task (appInit hops there) and fold through one debounced timer: the
 * list is redrawn, and the note open in the editor takes the stored text when
 * it differs from what the editor holds — or, deleted elsewhere, closes.
 */
#include "notes_app.h"
#include "notes.h"
#include "lcd.h"
#include "lcd_input_box.h"
#include "storage.h"

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <ctime>
#include <string>
#include <vector>

namespace {

const char* const APP_NAME = "Notes";
const char* const ICON     = "notes";

/* ---- look & feel: the platform's dark palette, the Notes amber as accent ---- */

const uint32_t C_BG      = 0x101418;
const uint32_t C_TEXT    = 0xF2F5F8;
const uint32_t C_SUB     = 0x9098A0;
const uint32_t C_RULE    = 0x232B33;
const uint32_t C_ACCENT  = 0xE8B83A;   /* back, new note, the caret */
const uint32_t C_SEL     = 0x1B2A3C;   /* pressed / focused row */
const uint32_t C_STOP    = 0xC8423C;   /* delete, armed */

const uint32_t DEBOUNCE_MS = 120;      /* storage bursts fold into one refresh */
const uint32_t ARM_MS      = 3000;     /* how long delete waits for its second tap */
const uint32_t TEXT_MAX    = 8000;     /* characters in one note */

const lv_font_t* kTitle = &lv_font_montserrat_16_latin;   /* "Notes" */
const lv_font_t* kRow   = &lv_font_montserrat_16_latin;   /* a note's title */
const lv_font_t* kSmall = &lv_font_montserrat_12_latin;   /* dates, previews */
const lv_font_t* kBody  = &lv_font_montserrat_16_latin;   /* the editor */
const lv_font_t* kBtn   = &lv_font_montserrat_16_latin;
void refreshFonts()
{
    kTitle = lcdFont(LcdFace::UI_BOLD, lcdPx(20));
    kRow   = lcdFont(LcdFace::UI_BOLD, lcdPx(15));
    kSmall = lcdFont(LcdFace::UI, lcdPx(12));
    kBody  = lcdFont(LcdFace::UI, lcdPx(15));
    kBtn   = lcdFont(LcdFace::UI, lcdPx(15));
}

/* ---- state ---- */

NotesApp*   g_app = nullptr;
lv_obj_t*   s_root = nullptr;
lv_obj_t*   s_list = nullptr;        /* the list screen */
lv_obj_t*   s_rows = nullptr;        /* its scrolling column of notes */
lv_obj_t*   s_count = nullptr;
lv_obj_t*   s_newBtn = nullptr;
lv_obj_t*   s_newIcon = nullptr;
lv_obj_t*   s_edit = nullptr;        /* the editor screen */
lv_obj_t*   s_ta = nullptr;
lv_obj_t*   s_when = nullptr;
lv_obj_t*   s_del = nullptr;
lv_obj_t*   s_delLbl = nullptr;
std::string g_openId;                /* the note in the editor, "" on the list */
lv_timer_t* g_refresh = nullptr;
lv_timer_t* g_disarm = nullptr;
lv_timer_t* g_iconTimer = nullptr;
bool        g_armed = false;
bool        g_applying = false;      /* setting the editor from storage, not typing */
std::vector<std::string> g_rowIds;   /* the ids behind the list's rows, in order */

/* ---- small builders ---- */

lv_obj_t* box(lv_obj_t* parent)
{
    lv_obj_t* o = lv_obj_create(parent);
    lv_obj_remove_style_all(o);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_SCROLLABLE);
    lv_obj_remove_flag(o, LV_OBJ_FLAG_CLICKABLE);
    return o;
}

lv_obj_t* label(lv_obj_t* parent, const char* text, uint32_t color, const lv_font_t* font)
{
    lv_obj_t* l = lv_label_create(parent);
    lv_label_set_text(l, text);
    lv_obj_set_style_text_color(l, lv_color_hex(color), 0);
    lv_obj_set_style_text_font(l, font, 0);
    return l;
}

void showIf(lv_obj_t* o, bool on)
{
    if (!o) return;
    if (on) lv_obj_remove_flag(o, LV_OBJ_FLAG_HIDDEN);
    else    lv_obj_add_flag(o, LV_OBJ_FLAG_HIDDEN);
}

void focusRing(lv_obj_t* o)
{
    lv_obj_set_style_outline_width(o, lcdPx(2), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_color(o, lv_color_hex(0x7FA6FF), LV_STATE_FOCUS_KEY);
    lv_obj_set_style_outline_pad(o, 1, LV_STATE_FOCUS_KEY);
}

void joinGroup(lv_obj_t* o)
{
    if (lcdInputGroup()) lv_group_add_obj(lcdInputGroup(), o);
}

/* A flat header button: text and/or a symbol, in the accent. */
lv_obj_t* headerButton(lv_obj_t* parent, const char* text, lv_event_cb_t cb, lv_obj_t** lblOut = nullptr)
{
    lv_obj_t* b = lv_button_create(parent);
    lv_obj_remove_style_all(b);
    lv_obj_set_size(b, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(b, lcdPx(4), 0);
    lv_obj_set_style_radius(b, lcdPx(4), 0);
    lv_obj_set_style_bg_opa(b, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(b, lv_color_hex(C_SEL), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(b, lcdPx(8));
    focusRing(b);
    lv_obj_t* l = label(b, text, C_ACCENT, kBtn);
    lv_obj_center(l);
    if (lblOut) *lblOut = l;
    lv_obj_add_event_cb(b, cb, LV_EVENT_CLICKED, nullptr);
    joinGroup(b);
    return b;
}

lv_obj_t* headerRow(lv_obj_t* screen)
{
    lv_obj_t* h = box(screen);
    lv_obj_set_size(h, lv_pct(100), LV_SIZE_CONTENT);
    lv_obj_set_flex_flow(h, LV_FLEX_FLOW_ROW);
    lv_obj_set_flex_align(h, LV_FLEX_ALIGN_START, LV_FLEX_ALIGN_CENTER, LV_FLEX_ALIGN_CENTER);
    lv_obj_set_style_pad_hor(h, lcdPx(8), 0);
    lv_obj_set_style_pad_ver(h, lcdPx(5), 0);
    lv_obj_set_style_pad_column(h, lcdPx(6), 0);
    return h;
}

lv_obj_t* screenBox()
{
    lv_obj_t* s = box(s_root);
    lv_obj_set_size(s, lv_pct(100), lv_pct(100));
    lv_obj_set_flex_flow(s, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_style_bg_color(s, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(s, LV_OPA_COVER, 0);
    return s;
}

/* ---- the new-note icon: rasterized off the lcd task, so a short settle timer
 * sources it once it lands ---- */

int iconPx() { return lcdPx(22); }

void iconTimerCb(lv_timer_t* t)
{
    static int ticks = 0;
    const lv_image_dsc_t* dsc = s_newIcon ? lcdIconDsc(ICON, iconPx()) : nullptr;
    if (dsc) lv_image_set_src(s_newIcon, dsc);
    if (dsc || !s_newIcon || ++ticks >= 50) {   /* ~4 s cap */
        ticks = 0;
        lv_timer_delete(t);
        g_iconTimer = nullptr;
    }
}

void sourceIcon()
{
    const lv_image_dsc_t* dsc = lcdIconDsc(ICON, iconPx());
    if (dsc) { lv_image_set_src(s_newIcon, dsc); return; }
    lcdIconRequest(ICON, iconPx());
    if (!g_iconTimer) g_iconTimer = lv_timer_create(iconTimerCb, 80, nullptr);
}

/* ---- dates ---- */

/* Today's notes show the time, this year's the day and month, older the year. */
std::string whenText(long mtime, bool full)
{
    if (mtime < 1600000000) return "";   /* written before the clock was set */
    time_t t = (time_t)mtime, now = time(nullptr);
    struct tm tm, tn;
    localtime_r(&t, &tm);
    localtime_r(&now, &tn);
    char buf[40];
    if (full)
        strftime(buf, sizeof buf, "%e %B %Y at %H:%M", &tm);
    else if (tm.tm_year == tn.tm_year && tm.tm_yday == tn.tm_yday)
        strftime(buf, sizeof buf, "%H:%M", &tm);
    else if (tm.tm_year == tn.tm_year && tn.tm_yday - tm.tm_yday == 1)
        snprintf(buf, sizeof buf, "Yesterday");
    else if (tm.tm_year == tn.tm_year)
        strftime(buf, sizeof buf, "%e %b", &tm);
    else
        strftime(buf, sizeof buf, "%e %b %Y", &tm);
    std::string s = buf;
    return s[0] == ' ' ? s.substr(1) : s;
}

/* ---- list ---- */

void openNote(const std::string& id, bool fresh);

void onRow(lv_event_t* e)
{
    size_t i = (size_t)(intptr_t)lv_event_get_user_data(e);
    if (i < g_rowIds.size()) openNote(g_rowIds[i], false);
}

void fillList()
{
    if (!s_rows) return;
    std::vector<NoteInfo> notes = notesList();
    char cnt[24];
    snprintf(cnt, sizeof cnt, notes.size() == 1 ? "1 note" : "%u notes", (unsigned)notes.size());
    lv_label_set_text(s_count, notes.empty() ? "" : cnt);

    lv_obj_clean(s_rows);
    g_rowIds.clear();
    if (notes.empty()) {
        lv_obj_t* l = label(s_rows, "No notes yet.\nTap the pen to write one.", C_SUB, kSmall);
        lv_obj_set_style_text_align(l, LV_TEXT_ALIGN_CENTER, 0);
        lv_obj_set_width(l, lv_pct(100));
        lv_obj_set_style_pad_top(l, lcdPx(24), 0);
        return;
    }
    for (size_t i = 0; i < notes.size(); i++) {
        const NoteInfo& n = notes[i];
        g_rowIds.push_back(n.id);
        lv_obj_t* r = lv_button_create(s_rows);
        lv_obj_remove_style_all(r);
        lv_obj_set_size(r, lv_pct(100), LV_SIZE_CONTENT);
        lv_obj_set_flex_flow(r, LV_FLEX_FLOW_COLUMN);
        lv_obj_set_style_pad_hor(r, lcdPx(10), 0);
        lv_obj_set_style_pad_ver(r, lcdPx(6), 0);
        lv_obj_set_style_pad_row(r, lcdPx(2), 0);
        lv_obj_set_style_border_side(r, LV_BORDER_SIDE_BOTTOM, 0);
        lv_obj_set_style_border_width(r, 1, 0);
        lv_obj_set_style_border_color(r, lv_color_hex(C_RULE), 0);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_PRESSED);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_SEL), LV_STATE_PRESSED);
        lv_obj_set_style_bg_opa(r, LV_OPA_COVER, LV_STATE_FOCUS_KEY);
        lv_obj_set_style_bg_color(r, lv_color_hex(C_SEL), LV_STATE_FOCUS_KEY);
        lv_obj_add_event_cb(r, onRow, LV_EVENT_SHORT_CLICKED, (void*)(intptr_t)i);
        joinGroup(r);

        lv_obj_t* t = label(r, n.title.c_str(), C_TEXT, kRow);
        lv_label_set_long_mode(t, LV_LABEL_LONG_DOT);
        lv_obj_set_width(t, lv_pct(100));

        std::string sub = whenText(n.mtime, false);
        std::string pv = n.preview.empty() ? "No additional text" : n.preview;
        sub = sub.empty() ? pv : sub + "   " + pv;
        lv_obj_t* s = label(r, sub.c_str(), C_SUB, kSmall);
        lv_label_set_long_mode(s, LV_LABEL_LONG_DOT);
        lv_obj_set_width(s, lv_pct(100));
    }
}

void onNew(lv_event_t*)
{
    openNote(notesCreate(), true);
}

void buildList()
{
    s_list = screenBox();
    lv_obj_t* h = headerRow(s_list);
    lv_obj_t* t = label(h, "Notes", C_TEXT, kTitle);
    (void)t;
    s_count = label(h, "", C_SUB, kSmall);
    lv_obj_t* sp = box(h);
    lv_obj_set_flex_grow(sp, 1);
    s_newBtn = lv_button_create(h);
    lv_obj_remove_style_all(s_newBtn);
    lv_obj_set_size(s_newBtn, LV_SIZE_CONTENT, LV_SIZE_CONTENT);
    lv_obj_set_style_pad_all(s_newBtn, lcdPx(3), 0);
    lv_obj_set_style_radius(s_newBtn, lcdPx(4), 0);
    lv_obj_set_style_bg_opa(s_newBtn, LV_OPA_COVER, LV_STATE_PRESSED);
    lv_obj_set_style_bg_color(s_newBtn, lv_color_hex(C_SEL), LV_STATE_PRESSED);
    lv_obj_set_ext_click_area(s_newBtn, lcdPx(8));
    focusRing(s_newBtn);
    s_newIcon = lv_image_create(s_newBtn);
    lv_obj_remove_flag(s_newIcon, LV_OBJ_FLAG_CLICKABLE);
    lv_obj_set_size(s_newIcon, iconPx(), iconPx());
    lv_obj_set_style_image_recolor(s_newIcon, lv_color_hex(C_ACCENT), 0);
    lv_obj_set_style_image_recolor_opa(s_newIcon, LV_OPA_COVER, 0);
    lv_obj_add_event_cb(s_newBtn, onNew, LV_EVENT_CLICKED, nullptr);
    joinGroup(s_newBtn);
    sourceIcon();

    s_rows = lv_obj_create(s_list);
    lv_obj_remove_style_all(s_rows);
    lv_obj_set_width(s_rows, lv_pct(100));
    lv_obj_set_flex_grow(s_rows, 1);
    lv_obj_set_flex_flow(s_rows, LV_FLEX_FLOW_COLUMN);
    lv_obj_set_scroll_dir(s_rows, LV_DIR_VER);
    lv_obj_set_style_border_side(s_rows, LV_BORDER_SIDE_TOP, 0);
    lv_obj_set_style_border_width(s_rows, 1, 0);
    lv_obj_set_style_border_color(s_rows, lv_color_hex(C_RULE), 0);
    fillList();
}

/* ---- editor ---- */

void disarm()
{
    g_armed = false;
    if (g_disarm) { lv_timer_delete(g_disarm); g_disarm = nullptr; }
    if (s_delLbl) {
        lv_label_set_text(s_delLbl, LV_SYMBOL_TRASH);
        lv_obj_set_style_text_color(s_delLbl, lv_color_hex(C_ACCENT), 0);
    }
}

void showList();

/* Leave the editor for the list; a note left empty goes with it. */
void closeNote()
{
    if (!g_openId.empty() && notesExists(g_openId)) {
        std::string t = notesText(g_openId);
        if (t.find_first_not_of(" \t\r\n") == std::string::npos) notesDelete(g_openId);
    }
    g_openId.clear();
    lcdKeyboardClose();
    showList();
}

void onDelete(lv_event_t*)
{
    if (!g_armed) {
        g_armed = true;
        lv_label_set_text(s_delLbl, LV_SYMBOL_TRASH " Delete");
        lv_obj_set_style_text_color(s_delLbl, lv_color_hex(C_STOP), 0);
        g_disarm = lv_timer_create([](lv_timer_t*) { g_disarm = nullptr; disarm(); }, ARM_MS, nullptr);
        lv_timer_set_repeat_count(g_disarm, 1);
        return;
    }
    disarm();
    std::string id = g_openId;
    g_openId.clear();
    notesDelete(id);
    lcdKeyboardClose();
    /* the button is on the screen being left */
    lv_async_call([](void*) { showList(); }, nullptr);
}

void onBackBtn(lv_event_t*)
{
    lv_async_call([](void*) { if (s_root) closeNote(); }, nullptr);
}

void onEdited(lv_event_t*)
{
    if (g_applying || g_openId.empty()) return;
    notesSetText(g_openId, lv_textarea_get_text(s_ta));
    lv_label_set_text(s_when, whenText((long)time(nullptr), true).c_str());
}

void buildEditor()
{
    s_edit = screenBox();
    lv_obj_t* h = headerRow(s_edit);
    headerButton(h, LV_SYMBOL_LEFT " Notes", onBackBtn);
    s_when = label(h, "", C_SUB, kSmall);
    lv_obj_set_flex_grow(s_when, 1);
    lv_obj_set_style_text_align(s_when, LV_TEXT_ALIGN_CENTER, 0);
    lv_label_set_long_mode(s_when, LV_LABEL_LONG_DOT);
    s_del = headerButton(h, LV_SYMBOL_TRASH, onDelete, &s_delLbl);

    lv_obj_t* body = box(s_edit);
    lv_obj_set_width(body, lv_pct(100));
    lv_obj_set_flex_grow(body, 1);
    lv_obj_set_style_pad_hor(body, lcdPx(8), 0);
    lv_obj_set_style_pad_bottom(body, lcdPx(4), 0);
    lv_obj_update_layout(s_root);

    /* as many lines as the space under the header holds, fixed: the box is the
     * page, not a field that grows */
    int lineH = lv_font_get_line_height(kBody) + 2;
    int lines = std::max(3, (int)(lv_obj_get_content_height(s_edit) - lv_obj_get_height(h)) / lineH - 1);
    s_ta = lcdInputBoxCreate(body, lines, lines);
    lcdInputBoxSetSubmitOnEnter(s_ta, false);
    lv_obj_set_width(s_ta, lv_pct(100));
    lv_obj_set_style_text_font(s_ta, kBody, 0);
    lv_obj_set_style_text_color(s_ta, lv_color_hex(C_TEXT), 0);
    lv_obj_set_style_bg_opa(s_ta, LV_OPA_TRANSP, 0);
    lv_obj_set_style_border_width(s_ta, 0, 0);
    lv_obj_set_style_pad_all(s_ta, 0, 0);
    lv_obj_set_style_bg_color(s_ta, lv_color_hex(C_ACCENT), LV_PART_CURSOR);
    lv_obj_set_style_border_color(s_ta, lv_color_hex(C_ACCENT), LV_PART_CURSOR);
    lv_textarea_set_max_length(s_ta, TEXT_MAX);
    lv_textarea_set_placeholder_text(s_ta, "New Note");
    joinGroup(s_ta);
    lv_obj_add_event_cb(s_ta, onEdited, LV_EVENT_VALUE_CHANGED, nullptr);
    showIf(s_edit, false);
}

void showList()
{
    if (!s_root) return;
    disarm();
    showIf(s_edit, false);
    showIf(s_list, true);
    fillList();
    if (!g_rowIds.empty() && lcdInputGroup() && !lcdKeyboardOnScreen()) {
        lv_obj_t* first = lv_obj_get_child(s_rows, 0);
        if (first) lv_group_focus_obj(first);
    }
}

void openNote(const std::string& id, bool fresh)
{
    if (!s_root || !notesExists(id)) return;
    g_openId = id;
    disarm();
    g_applying = true;
    lv_textarea_set_text(s_ta, notesText(id).c_str());
    g_applying = false;
    lv_label_set_text(s_when, whenText(storageGetInt(("s.notes." + id + ".mtime").c_str(), 0), true).c_str());
    showIf(s_list, false);
    showIf(s_edit, true);
    lv_textarea_set_cursor_pos(s_ta, fresh ? 0 : LV_TEXTAREA_CURSOR_LAST);
    lv_obj_scroll_to_y(s_ta, fresh ? 0 : LV_COORD_MAX, LV_ANIM_OFF);
    if (lcdInputGroup()) lv_group_focus_obj(s_ta);
    /* a new note is asked for in order to write: its keys come up with it */
    if (fresh) lcdInputBoxActivate(s_ta);
    if (fresh && lcdKeyboardOnScreen()) lcdKeyboardOpen(s_ta);
}

/* ---- changes from elsewhere ---- */

void refreshNow(lv_timer_t*)
{
    g_refresh = nullptr;
    if (!s_root) return;
    if (!g_openId.empty()) {
        if (!notesExists(g_openId)) {        /* deleted elsewhere */
            g_openId.clear();
            lcdKeyboardClose();
            showList();
            return;
        }
        std::string stored = notesText(g_openId);
        if (stored != lv_textarea_get_text(s_ta)) {
            uint32_t pos = lv_textarea_get_cursor_pos(s_ta);
            g_applying = true;
            lv_textarea_set_text(s_ta, stored.c_str());
            g_applying = false;
            lv_textarea_set_cursor_pos(s_ta, (int32_t)pos);   /* clamped to the new end */
        }
        return;
    }
    if (s_list && !lv_obj_has_flag(s_list, LV_OBJ_FLAG_HIDDEN)) fillList();
}

void onNotesChange(const char*, const char*)
{
    if (!s_root || g_refresh) return;
    g_refresh = lv_timer_create(refreshNow, DEBOUNCE_MS, nullptr);
    lv_timer_set_repeat_count(g_refresh, 1);
}

}  // namespace

NotesApp::NotesApp() : LcdApp({ .name = APP_NAME, .iconBasename = ICON }) {}

void NotesApp::appInit()
{
    /* Subscribed on the lcd task, so the callback may touch LVGL; it outlives
     * every layer and tests s_root first. */
    lcdRun([](void*) { storageSubscribeChanges("s.notes.", onNotesChange); });
}

void NotesApp::onCreate(lv_obj_t* root)
{
    g_app = this;
    s_root = root;
    g_openId.clear();
    refreshFonts();
    lv_obj_set_style_bg_color(root, lv_color_hex(C_BG), 0);
    lv_obj_set_style_bg_opa(root, LV_OPA_COVER, 0);
    lv_obj_remove_flag(root, LV_OBJ_FLAG_SCROLLABLE);
    buildList();
    buildEditor();
    showList();
}

void NotesApp::onShow()
{
    if (g_openId.empty()) showList();
    else refreshNow(nullptr);
}

void NotesApp::onHide()
{
    disarm();
    lcdKeyboardClose();
}

bool NotesApp::onBack()
{
    if (!s_root || g_openId.empty()) return false;
    closeNote();
    return true;
}

void NotesApp::onClose()
{
    /* leaving an empty note behind is leaving it, whichever way the app goes */
    if (!g_openId.empty() && notesExists(g_openId)) {
        std::string t = notesText(g_openId);
        if (t.find_first_not_of(" \t\r\n") == std::string::npos) notesDelete(g_openId);
    }
    if (g_refresh) { lv_timer_delete(g_refresh); g_refresh = nullptr; }
    if (g_disarm) { lv_timer_delete(g_disarm); g_disarm = nullptr; }
    if (g_iconTimer) { lv_timer_delete(g_iconTimer); g_iconTimer = nullptr; }
    g_armed = false;
    g_openId.clear();
    g_rowIds.clear();
    s_root = s_list = s_rows = s_count = s_newBtn = s_newIcon = nullptr;
    s_edit = s_ta = s_when = s_del = s_delLbl = nullptr;
}
