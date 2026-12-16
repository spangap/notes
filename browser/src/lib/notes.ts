/**
 * notes.ts — the browser's view of the notes store (the device's notes.h):
 * s.notes.<id>.{text,mtime}, read from the device mirror and written back key
 * by key. Titles and previews follow the same rules as the device.
 */

export interface Note { id: string; text: string; mtime: number }

/** A note's title: its first line, trimmed, or "New Note" when that is empty. */
export function noteTitle(text: string): string {
  return text.split('\n', 1)[0].trim() || 'New Note'
}

/** The first line with text in it after the title ("" when none). */
export function notePreview(text: string): string {
  const lines = text.split('\n')
  for (let i = 1; i < lines.length; i++) if (lines[i].trim()) return lines[i].trim()
  return ''
}

/** "n" and eight hex digits: never all digits, which the mirror would read as
 *  an array index. */
export function newNoteId(): string {
  const b = new Uint8Array(4)
  crypto.getRandomValues(b)
  return 'n' + [...b].map(x => x.toString(16).padStart(2, '0')).join('')
}

/** Today's notes show the time, yesterday's say so, this year's the day and
 *  month, older the year too. Empty for a note stamped before the device's
 *  clock was set. */
export function whenText(mtime: number, full = false): string {
  if (!mtime || mtime < 1600000000) return ''
  const d = new Date(mtime * 1000), now = new Date()
  const time = d.toLocaleTimeString(undefined, { hour: '2-digit', minute: '2-digit' })
  if (full) return `${d.toLocaleDateString(undefined, { day: 'numeric', month: 'long', year: 'numeric' })} at ${time}`
  const day = (x: Date) => new Date(x.getFullYear(), x.getMonth(), x.getDate()).getTime()
  const diff = Math.round((day(now) - day(d)) / 86400000)
  if (diff === 0) return time
  if (diff === 1) return 'Yesterday'
  if (d.getFullYear() === now.getFullYear()) return d.toLocaleDateString(undefined, { day: 'numeric', month: 'short' })
  return d.toLocaleDateString(undefined, { day: 'numeric', month: 'short', year: 'numeric' })
}

/** The notes in the mirror's s.notes subtree, most recently changed first. */
export function notesFrom(tree: unknown): Note[] {
  if (!tree || typeof tree !== 'object') return []
  const out: Note[] = []
  for (const [id, v] of Object.entries(tree as Record<string, unknown>)) {
    if (!v || typeof v !== 'object') continue
    const n = v as { text?: unknown; mtime?: unknown }
    if (n.text === undefined) continue
    out.push({ id, text: String(n.text ?? ''), mtime: Number(n.mtime) || 0 })
  }
  return out.sort((a, b) => b.mtime - a.mtime)
}
