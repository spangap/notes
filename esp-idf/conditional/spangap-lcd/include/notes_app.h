/**
 * notes_app.h — the Notes launcher app on the device screen: the list of notes
 * and the editor, over the notes store (notes.h).
 */
#pragma once

#include "lcd_app.h"

class NotesApp : public LcdApp {
public:
    NotesApp();

    void onCreate(lv_obj_t* root) override;
    void onShow() override;
    void onHide() override;
    bool onBack() override;
    void onClose() override;

protected:
    void appInit() override;
};
