import { ref } from 'vue'
import { registerApp } from 'spangap-browser/lib/apps'
import { registerWindowMount } from 'spangap-browser/lib/windowMounts'
import NotesWindow from '../panels/NotesWindow.vue'

/* FloatingWindow restores its own saved visibility on mount and emits it back. */
export const notesVisible = ref(false)
export const notesFocus = ref(0)
export function showNotes() {
  notesVisible.value = true
  notesFocus.value++
}

export function registerNotes() {
  /* Dock app; self-mounts its window, so no buildable MainLayout edit. */
  registerApp({ id: 'notes', label: 'Notes', icon: 'notes', placement: 7,
                open: showNotes, isOpen: () => notesVisible.value })
  registerWindowMount({ id: 'notes', title: 'Notes', component: NotesWindow,
                        visible: notesVisible, focusToken: notesFocus })
}
