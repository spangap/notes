<template>
  <FloatingWindow
    id="notes"
    :title="title"
    :visible="visible"
    :focus-token="focusToken"
    :default-geom="defaultGeom"
    :min-size="{ w: 20, h: 25 }"
    flush
    @update:visible="v => emit('update:visible', v)"
  >
    <template #default>
      <div ref="rootRef" class="nt" :class="{ narrow, editing: !!openId }">
        <!-- the list -->
        <div class="side">
          <div class="shead">
            <span class="big">Notes</span>
            <span class="count">{{ countText }}</span>
            <span class="sp" />
            <button class="icon" title="New note" @click="newNote">
              <svg viewBox="0 0 64 64" width="20" height="20" fill="none" stroke="currentColor" stroke-width="4.5"
                   stroke-linecap="round" stroke-linejoin="round">
                <path d="M30 10 H15 a5 5 0 0 0 -5 5 V49 a5 5 0 0 0 5 5 H49 a5 5 0 0 0 5 -5 V34" />
                <path d="M46.5 8.5 a4.6 4.6 0 0 1 6.5 6.5 L33 35 L24 38 L27 29 Z" />
              </svg>
            </button>
          </div>
          <div class="search">
            <input v-model="query" type="search" placeholder="Search" spellcheck="false">
          </div>
          <div class="rows">
            <div v-if="!notes.length" class="empty">No notes yet.<br>Click the pen to write one.</div>
            <div v-else-if="!shown.length" class="empty">No notes match.</div>
            <div v-for="n in shown" :key="n.id" class="row" :class="{ on: n.id === openId }" @click="open(n.id)">
              <div class="rtitle">{{ noteTitle(n.text) }}</div>
              <div class="rsub">
                <span class="rwhen">{{ whenText(n.mtime) }}</span>
                <span class="rprev">{{ notePreview(n.text) || 'No additional text' }}</span>
              </div>
            </div>
          </div>
        </div>

        <!-- the open note -->
        <div class="main">
          <template v-if="openId">
            <div class="mhead">
              <button v-if="narrow" class="back" @click="close">‹ Notes</button>
              <span class="when">{{ whenText(openNote?.mtime ?? 0, true) }}</span>
              <button class="del" :class="{ armed }" :title="armed ? 'Click again to delete' : 'Delete note'"
                      @click="del">{{ armed ? 'Delete?' : '' }}
                <svg viewBox="0 0 24 24" width="16" height="16" fill="none" stroke="currentColor" stroke-width="2"
                     stroke-linecap="round" stroke-linejoin="round">
                  <path d="M3 6h18" /><path d="M8 6V4h8v2" /><path d="M19 6l-1 14H6L5 6" />
                </svg>
              </button>
            </div>
            <textarea ref="taRef" v-model="draft" class="ta" placeholder="New Note" spellcheck="true"
                      maxlength="8000" @input="onInput" @focus="editing = true" @blur="editing = false" />
          </template>
          <div v-else class="none">{{ notes.length ? 'Select a note' : '' }}</div>
        </div>
      </div>
    </template>
  </FloatingWindow>
</template>

<script setup lang="ts">
import { computed, nextTick, onBeforeUnmount, onMounted, ref, watch } from 'vue'
import FloatingWindow from 'spangap-browser/components/FloatingWindow.vue'
import { useDeviceStore } from 'spangap-browser/stores/device'
import { newNoteId, notePreview, notesFrom, noteTitle, whenText } from '../lib/notes'

const props = defineProps<{ visible: boolean; title: string; focusToken?: number }>()
const emit = defineEmits<{ 'update:visible': [value: boolean] }>()

const device = useDeviceStore()
const isPhone = window.matchMedia?.('(max-width: 599px)').matches ?? false
const defaultGeom = isPhone ? { x: 0, y: 0, w: 100, h: 92 } : { x: 30, y: 10, w: 44, h: 70 }

const notes = computed(() => notesFrom(device.get('s.notes')))
const countText = computed(() => (notes.value.length === 1 ? '1 note' : notes.value.length ? `${notes.value.length} notes` : ''))

const query = ref('')
const shown = computed(() => {
  const q = query.value.trim().toLowerCase()
  return q ? notes.value.filter(n => n.text.toLowerCase().includes(q)) : notes.value
})

/* ---- the open note ---- */

const openId = ref('')
const openNote = computed(() => notes.value.find(n => n.id === openId.value))
const draft = ref('')
const editing = ref(false)
const taRef = ref<HTMLTextAreaElement | null>(null)

const path = (id: string, leaf: string) => `s.notes.${id}.${leaf}`
const now = () => Math.floor(Date.now() / 1000)

/* Deleting is asked of the device (notes.cmd.delete): a null written from here
 * would delete silently, unheard by the device screen and other browsers. */
function deleteNote(id: string) {
  device.sendCommand({ notes: { cmd: { delete: id } } })
}

/* Leaving a note that holds nothing deletes it, as on the device. */
function dropIfEmpty(id: string) {
  const n = notes.value.find(x => x.id === id)
  if (n && !n.text.trim()) deleteNote(id)
}

function open(id: string) {
  if (id === openId.value) return
  if (openId.value) dropIfEmpty(openId.value)
  openId.value = id
  draft.value = notes.value.find(n => n.id === id)?.text ?? ''
  armed.value = false
}

function close() {
  if (openId.value) dropIfEmpty(openId.value)
  openId.value = ''
}

function newNote() {
  const id = newNoteId()
  if (openId.value) dropIfEmpty(openId.value)
  device.set(path(id, 'text'), '')
  device.set(path(id, 'mtime'), now())
  openId.value = id
  draft.value = ''
  query.value = ''
  nextTick(() => taRef.value?.focus())
}

/* Every edit is written as it happens; the device's save timer coalesces the
 * flushes. */
function onInput() {
  if (!openId.value) return
  device.set(path(openId.value, 'text'), draft.value)
  device.set(path(openId.value, 'mtime'), now())
}

/* The note changed elsewhere: take it, unless this is where it is being typed. */
watch(() => openNote.value?.text, (text) => {
  if (text === undefined) {
    if (openId.value && device.synced) openId.value = ''   /* deleted elsewhere */
    return
  }
  if (!editing.value && text !== draft.value) draft.value = text
})

/* Delete takes a second click within three seconds. */
const armed = ref(false)
let armTimer: ReturnType<typeof setTimeout> | undefined
function del() {
  if (!openId.value) return
  if (!armed.value) {
    armed.value = true
    if (armTimer) clearTimeout(armTimer)
    armTimer = setTimeout(() => { armed.value = false }, 3000)
    return
  }
  armed.value = false
  deleteNote(openId.value)
  openId.value = ''
}

/* ---- layout: one pane at a time when the window is narrow ---- */

const rootRef = ref<HTMLElement | null>(null)
const width = ref(0)
let ro: ResizeObserver | null = null
let raf = 0
const narrow = computed(() => width.value > 0 && width.value < 560)

onMounted(() => {
  ro = new ResizeObserver(() => {
    if (raf) return
    raf = requestAnimationFrame(() => {
      raf = 0
      const w = rootRef.value?.clientWidth ?? 0
      if (w !== width.value) width.value = w
    })
  })
  if (rootRef.value) ro.observe(rootRef.value)
})
onBeforeUnmount(() => {
  ro?.disconnect()
  if (raf) cancelAnimationFrame(raf)
  if (armTimer) clearTimeout(armTimer)
  if (openId.value) dropIfEmpty(openId.value)
})
watch(() => props.visible, (v) => { if (!v) close() })
</script>

<style scoped>
.nt {
  --bg: #101418; --side: #0d1115; --rule: #232b33; --text: #f2f5f8; --sub: #9098a0; --accent: #e8b83a;
  --sel: #2a2414; --hover: #1a2129; --stop: #c8423c;
  height: 100%; display: flex; background: var(--bg); color: var(--text); overflow: hidden;
  font-family: system-ui, -apple-system, "Segoe UI", Roboto, sans-serif;
}
.side { flex: none; width: 34%; min-width: 200px; max-width: 340px; display: flex; flex-direction: column;
        background: var(--side); border-right: 1px solid var(--rule); }
.main { flex: 1; min-width: 0; display: flex; flex-direction: column; }
.narrow .side { width: 100%; max-width: none; border-right: none; }
.narrow .main { display: none; }
.narrow.editing .side { display: none; }
.narrow.editing .main { display: flex; }

.shead { display: flex; align-items: center; gap: 8px; padding: 10px 12px 6px; }
.big { font-size: 20px; font-weight: 700; }
.count { font-size: 12px; color: var(--sub); }
.sp { flex: 1; }
.icon { border: none; background: none; color: var(--accent); cursor: pointer; padding: 4px; border-radius: 6px;
        display: inline-flex; }
.icon:hover { background: var(--hover); }
.search { padding: 0 12px 8px; }
.search input {
  width: 100%; box-sizing: border-box; background: #1a2129; border: 1px solid transparent; border-radius: 8px;
  color: var(--text); padding: 5px 10px; font: inherit; font-size: 13px; outline: none;
}
.search input:focus { border-color: #3a4652; }
.rows { flex: 1; overflow-y: auto; border-top: 1px solid var(--rule); }
.empty { padding: 28px 16px; text-align: center; color: var(--sub); font-size: 13px; line-height: 1.6; }
.row { padding: 8px 14px; border-bottom: 1px solid var(--rule); cursor: pointer; }
.row:hover { background: var(--hover); }
.row.on { background: var(--sel); }
.rtitle { font-weight: 600; font-size: 14px; white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }
.rsub { display: flex; gap: 8px; margin-top: 2px; font-size: 12.5px; color: var(--sub); min-width: 0; }
.rwhen { flex: none; color: #b9c2cb; }
.rprev { white-space: nowrap; overflow: hidden; text-overflow: ellipsis; }

.mhead { display: flex; align-items: center; gap: 8px; padding: 8px 12px; }
.back { border: none; background: none; color: var(--accent); font: inherit; font-size: 14px; cursor: pointer; padding: 2px 4px; }
.when { flex: 1; text-align: center; font-size: 12px; color: var(--sub); }
.del { border: none; background: none; color: var(--accent); cursor: pointer; padding: 4px 6px; border-radius: 6px;
       display: inline-flex; align-items: center; gap: 4px; font: inherit; font-size: 12.5px; }
.del:hover { background: var(--hover); }
.del.armed { color: #fff; background: var(--stop); }
.ta {
  flex: 1; resize: none; border: none; outline: none; background: transparent; color: var(--text);
  padding: 4px 18px 18px; font: inherit; font-size: 15px; line-height: 1.5; caret-color: var(--accent);
}
.none { flex: 1; display: flex; align-items: center; justify-content: center; color: var(--sub); font-size: 13px; }
</style>
