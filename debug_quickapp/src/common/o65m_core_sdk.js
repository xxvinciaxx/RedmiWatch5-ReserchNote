/**
 * o65m_core_sdk.js — Official Unified QuickApp SDK for Canopus o65m_core (v1.4.0+)
 *
 * Reference SDK demonstrating how Vela QuickApps interact with all three
 * HyperOS 4 native engines inside `o65m_core` over a single sandbox-safe
 * file IPC channel (`internal://files/notify_cmd.json` -> `notify_status.json`):
 *
 *   1. Liquid Glass (Q12 Blur Engine):
 *      - captureGlass({ out, w, h, r, rim, lift, tint })
 *        Captures the live framebuffer behind the card, runs native ARM/Helium
 *        Gaussian blur + rim highlight, writes PNG into `internal://files/<out>`,
 *        and returns a cache-busted URI ready for `<image src="{{ glassBgUri }}" />`.
 *
 *   2. VelaMotion (60 FPS VG-Lite Vector Engine):
 *      - triggerMotionDemo(mode)  // 'pill' | 'morph' | 'breath' | 'gauge'
 *
 *   3. Watch HyperIsland 2.0 & Delegated Notifications:
 *      - showIsland(...)          // Immediate Dynamic Island banner/card
 *      - scheduleNotify(...)      // Persistent CLOCK_REALTIME scheduled reminder
 *      - startLiveCountdown(...)  // Self-driven live countdown pill
 *      - startLiveStopwatch(...)  // Self-driven live stopwatch pill
 *      - updateLive(...) / endLive(id) / cancelNotify(id)
 *      - consumePendingAction(router) // Deep-link handoff when user taps a pill
 *
 * Graceful degradation:
 *   If `o65m_core` is not installed or disabled, every method resolves cleanly
 *   with `{ ok: false, ... }` and never throws into QuickApp UI code.
 */

import file from '@system.file'

const CMD_URI = 'internal://files/notify_cmd.json'
const STATUS_URI = 'internal://files/notify_status.json'
const ACTION_URI = 'internal://files/notify_action.json'
const TOMBSTONE_URI = 'internal://files/o65m_tombstone.json'
const ACK_POLL_MS = 80
const ACK_TIMEOUT_MS = 5500

let queue = Promise.resolve()
let lastSeq = 0
let consumingAction = false
let pageGeneration = 0
let tombstoneQueue = Promise.resolve()

// onHide writes and the next onShow read must run in order even on slow storage.
function withSnapshot(operation) {
  const result = tombstoneQueue.then(operation)
  tombstoneQueue = result.catch(() => {})
  return result
}

function writeTextFile(uri, text) {
  return new Promise((resolve, reject) => {
    try {
      file.writeText({
        uri,
        text,
        success: () => resolve(),
        fail: (data, code) => reject({ data, code })
      })
    } catch (e) {
      reject(e)
    }
  })
}

const MIN_PNG_BYTES = 68

function getPngFileInfo(uri) {
  if (!file || typeof file.get !== 'function') {
    return Promise.resolve({ ok: false, length: 0, mtime: 0 })
  }
  return new Promise((resolve) => {
    try {
      file.get({
        uri,
        success: (res) => {
          const len = res && res.length !== undefined ? Number(res.length) : 0
          const mtime = res && res.lastModifiedTime !== undefined ? Number(res.lastModifiedTime) : 0
          resolve({
            ok: Number.isFinite(len) && len >= MIN_PNG_BYTES,
            length: Number.isFinite(len) ? len : 0,
            mtime: Number.isFinite(mtime) ? mtime : 0
          })
        },
        fail: () => resolve({ ok: false, length: 0, mtime: 0 })
      })
    } catch (e) {
      resolve({ ok: false, length: 0, mtime: 0 })
    }
  })
}

async function checkPngFile(uri) {
  if (!file || typeof file.get !== 'function') {
    return true
  }
  const info = await getPngFileInfo(uri)
  return Boolean(info && info.ok)
}

function readTextFile(uri) {
  return new Promise((resolve, reject) => {
    try {
      file.readText({
        uri,
        success: (res) => resolve(res && res.text ? String(res.text) : ''),
        fail: (data, code) => reject({ data, code })
      })
    } catch (e) {
      reject(e)
    }
  })
}

function deleteFileSilent(uri) {
  return new Promise((resolve) => {
    try {
      file.delete({
        uri,
        success: () => resolve(true),
        fail: () => resolve(false)
      })
    } catch (e) {
      resolve(false)
    }
  })
}

function safeJsonParse(raw) {
  try {
    return raw ? JSON.parse(raw) : null
  } catch (e) {
    return null
  }
}

export class O65mCoreClient {
  /** Cancel page-local effects on hide. Hosted tasks and reminders stay live. */
  cancelPageEffects() {
    pageGeneration++
  }

  _sendCmd(payload, timeoutMs = ACK_TIMEOUT_MS) {
    // Never replay transient UI commands after a suspended app or offline bridge resumes.
    if (['glass_capture', 'motion_demo', 'mini_window', 'send', 'bg_lease', 'media'].indexOf(payload.op) >= 0) {
      payload.validUntil = Math.ceil((Date.now() + timeoutMs) / 1000)
    }
    const generation = ['glass_capture', 'motion_demo', 'probe'].indexOf(payload.op) >= 0 ? pageGeneration : null
    const result = queue.then(() => this._writeAndWait(payload, timeoutMs, generation))
    queue = result.then(() => {}, () => {})
    return result
  }

  async _writeAndWait(payload, timeoutMs, generation) {
    try {
      if (!lastSeq) {
        lastSeq = Math.max(1, Math.floor(Date.now() / 1000))
        for (const uri of [STATUS_URI, CMD_URI]) {
          const prev = safeJsonParse(await readTextFile(uri).catch(() => ''))
          const seq = prev && Number(prev.seq)
          if (seq > lastSeq && seq <= 0xffffffff && seq === Math.floor(seq)) {
            lastSeq = seq
          }
        }
      }
      if (lastSeq >= 0xffffffff) {
        return { ok: false, code: -1, error: 'seq_exhausted' }
      }
      if (generation !== null && generation !== pageGeneration) {
        return { ok: false, code: -1, error: 'hidden' }
      }
      if (payload.validUntil && Date.now() >= payload.validUntil * 1000) {
        return { ok: false, code: -1, error: 'expired' }
      }
      const seq = ++lastSeq
      const body = Object.assign({ seq }, payload)
      if (body.action && typeof body.action === 'object') {
        if (body.action.uri) body.uri = String(body.action.uri)
        if (body.action.params && typeof body.action.params === 'object') {
          body.params = body.action.params
        }
        delete body.action
      }
      await writeTextFile(CMD_URI, JSON.stringify(body))
      return await this._waitForAck(seq, timeoutMs, generation)
    } catch (e) {
      return { ok: false, code: -1, error: 'io_error' }
    }
  }

  _waitForAck(targetSeq, timeoutMs, generation) {
    return new Promise((resolve) => {
      const deadline = Date.now() + timeoutMs
      const check = async () => {
        if (generation !== null && generation !== pageGeneration) {
          // The queue still owns the command file. Never remove a newer request.
          const pending = safeJsonParse(await readTextFile(CMD_URI).catch(() => ''))
          if (pending && pending.seq === targetSeq) await deleteFileSilent(CMD_URI)
          resolve({ ok: false, seq: targetSeq, code: -1, error: 'hidden' })
          return
        }
        readTextFile(STATUS_URI)
          .then((raw) => {
            const st = safeJsonParse(raw)
            if (st && Number(st.seq) === targetSeq) {
              resolve(st)
              return
            }
            if (Date.now() >= deadline) {
              resolve({ ok: false, seq: targetSeq, code: -1, error: 'timeout' })
              return
            }
            setTimeout(check, ACK_POLL_MS)
          })
          .catch(() => {
            if (Date.now() >= deadline) {
              resolve({ ok: false, seq: targetSeq, code: -1, error: 'offline' })
              return
            }
            setTimeout(check, ACK_POLL_MS)
          })
      }
      setTimeout(check, ACK_POLL_MS)
    })
  }

  /** Probe whether Canopus o65m_core is active and responding. */
  probe() {
    return this._sendCmd({ op: 'probe' })
  }

  /**
   * Look up the most recent valid cached Liquid Glass PNG (`*_0.png` / `*_1.png`)
   * so pages can display liquid glass immediately on frame 0 before live recapture.
   * Also aligns `_glassSlot` so the next `captureGlass()` writes to the opposite slot.
   */
  async findCachedGlass({ out = 'glass_bg.png' } = {}) {
    const cleanOut = String(out || 'glass_bg.png')
    const base = cleanOut.endsWith('.png') ? cleanOut.slice(0, -4) : cleanOut
    const uri0 = `internal://files/${base}_0.png`
    const uri1 = `internal://files/${base}_1.png`
    const [info0, info1] = await Promise.all([getPngFileInfo(uri0), getPngFileInfo(uri1)])
    if (!info0.ok && !info1.ok) return ''
    if (info0.ok && info1.ok) {
      const use1 = info1.mtime >= info0.mtime
      this._glassSlot = use1 ? 1 : 0
      return use1 ? uri1 : uri0
    }
    if (info1.ok) {
      this._glassSlot = 1
      return uri1
    }
    this._glassSlot = 0
    return uri0
  }

  /**
   * Capture a live Liquid Glass blurred PNG into `internal://files/<out>`.
   * Returns `{ ok, uri, seq }` where `uri` is empty on fallback/offline.
   */
  async captureGlass({
    out = 'glass_bg.png',
    w = 108,
    h = 128,
    r = 6,
    rim = true,
    lift = true,
    tint = '1EFFFFFF'
  } = {}) {
    // Vela QuickApp treats `internal://files/...` as a literal NuttX path (NOT an HTTP URL),
    // so appending `?t=...` causes ENOENT and renders a broken-image `!` icon in <image>.
    // Alternate between two real ping-pong filenames (`*_0.png` / `*_1.png`) to bust LVGL cache safely.
    const slot = (this._glassSlot || 0) ^ 1
    this._glassSlot = slot
    const cleanOut = String(out || 'glass_bg.png')
    const slotOut = cleanOut.endsWith('.png')
      ? `${cleanOut.slice(0, -4)}_${slot}.png`
      : `${cleanOut}_${slot}.png`
    const res = await this._sendCmd({
      op: 'glass_capture',
      out: slotOut,
      w,
      h,
      r,
      rim: Boolean(rim),
      lift: Boolean(lift),
      tint: String(tint)
    })
    if (res && res.ok) {
      const uri = `internal://files/${slotOut}`
      const valid = await checkPngFile(uri)
      if (!valid) {
        return Object.assign({}, res, { ok: false, uri: '', error: 'glass_file_invalid' })
      }
      return Object.assign({}, res, { uri })
    }
    return Object.assign({ ok: false, uri: '' }, res || {})
  }

  /** Trigger a native 60 FPS VelaMotion VG-Lite vector morph overlay. */
  triggerMotionDemo(mode = 'pill') {
    return this._sendCmd({ op: 'motion_demo', mode: String(mode || 'pill') })
  }

  /** Show an immediate Watch HyperIsland 2.0 notification pill/card. */
  showIsland({
    id = 'msg',
    title,
    body = '',
    wake = true,
    vibrate = true,
    durationMs = 5000,
    accentRgb = 0,
    action = null
  }) {
    return this._sendCmd({
      op: 'send',
      id,
      title,
      body,
      wake,
      vibrate,
      durationMs,
      accentRgb,
      action
    })
  }

  /** Schedule a persistent CLOCK_REALTIME notification (survives QuickApp exit). */
  scheduleNotify({
    id,
    delaySec,
    fireAt,
    title,
    body = '',
    wake = true,
    vibrate = true,
    durationMs = 8000,
    accentRgb = 0,
    action = null
  }) {
    const cmd = {
      op: 'schedule',
      id,
      title,
      body,
      wake,
      vibrate,
      durationMs,
      accentRgb,
      action
    }
    if (typeof fireAt === 'number') cmd.fireAt = Math.floor(fireAt)
    else if (typeof delaySec === 'number') cmd.delaySec = Math.max(1, Math.floor(delaySec))
    return this._sendCmd(cmd)
  }

  /** Start a self-driven Dynamic Island live countdown pill. */
  startLiveCountdown({
    id,
    title,
    durationSec,
    endAt,
    wake = true,
    vibrate = true,
    finishTitle = '',
    finishBody = '',
    accentRgb = 0,
    action = null
  }) {
    const nowSec = Math.floor(Date.now() / 1000)
    const targetEnd = typeof endAt === 'number'
      ? Math.floor(endAt)
      : nowSec + Math.max(1, Math.floor(durationSec || 60))
    return this._sendCmd({
      op: 'live_start',
      id,
      mode: 'countdown',
      title,
      startAt: nowSec,
      endAt: targetEnd,
      wake,
      vibrate,
      finishTitle,
      finishBody,
      accentRgb,
      action
    })
  }

  /** Start a self-driven Dynamic Island live stopwatch pill. */
  startLiveStopwatch({ id, title, startAt, accentRgb = 0, action = null }) {
    const nowSec = Math.floor(Date.now() / 1000)
    return this._sendCmd({
      op: 'live_start',
      id,
      mode: 'stopwatch',
      title,
      startAt: typeof startAt === 'number' ? Math.floor(startAt) : nowSec,
      accentRgb,
      action
    })
  }

  updateLive({ id, title, body = '' }) {
    return this._sendCmd({ op: 'live_update', id, title, body })
  }

  endLive(id) {
    return this._sendCmd({ op: 'live_end', id })
  }

  cancelNotify(id) {
    return this._sendCmd({ op: 'cancel', id })
  }

  /**
   * HyperIsland 2.0 Interactive Floating Mini-Window (o65m_core >= 1.4.0).
   * Renders a floating card on lv_layer_top() without destroying the active foreground app,
   * supporting an optional progress bar (0..100) and up to 2 declarative action buttons + dismiss.
   */
  showMiniWindow({
    id = 'mini_win',
    title = '',
    body = '',
    progress = -1,
    accentRgb = 0x38BDF8,
    durationMs = 12000,
    persistent = true,
    expanded = true,
    wake = false,
    primaryLabel = '打开',
    primaryUri = '',
    primaryParams = null,
    secondaryLabel = '',
    secondaryUri = '',
    secondaryParams = null
  }) {
    const payload = {
      op: 'mini_window',
      id,
      title,
      body,
      progress,
      accentRgb,
      durationMs,
      persistent,
      expanded,
      wake,
      primaryLabel,
      primaryUri
    }
    if (primaryParams && typeof primaryParams === 'object') payload.primaryParams = primaryParams
    if (secondaryLabel) {
      payload.secondaryLabel = secondaryLabel
      if (secondaryUri) payload.secondaryUri = secondaryUri
      if (secondaryParams && typeof secondaryParams === 'object') payload.secondaryParams = secondaryParams
    }
    return this._sendCmd(payload)
  }

  /**
   * Tiered Background Resource Request (o65m_core >= 1.4.0):
   *   - mode: 'tombstone' (zero-CPU resume pill + local state snapshot)
   *   - mode: 'hosted'    (zero-JS-wakeup countdown/reminder managed by o65m_core)
   *   - mode: 'lease'     (time-bounded background lease 30..1800s; video players blocked)
   */
  requestBackground({
    id = 'bg_lease',
    mode = 'hosted',
    ttlSec = 600,
    reason = '',
    title = '',
    body = '',
    accentRgb = 0x10B981,
    uri = '',
    params = null,
    primaryLabel = '',
    secondaryLabel = '',
    stopUri = '',
    stopParams = null
  }) {
    const lifetime = Math.max(30, Math.min(1800, Math.floor(ttlSec || 600)))
    const payload = {
      op: 'bg_lease',
      id,
      mode,
      ttlSec: lifetime,
      endAt: Math.floor(Date.now() / 1000) + lifetime,
      reason,
      title,
      body,
      accentRgb,
      uri
    }
    if (params && typeof params === 'object') payload.params = params
    if (primaryLabel) payload.primaryLabel = primaryLabel
    if (secondaryLabel) payload.secondaryLabel = secondaryLabel
    if (stopUri) payload.stopUri = stopUri
    if (stopParams && typeof stopParams === 'object') payload.stopParams = stopParams
    return this._sendCmd(payload)
  }

  /**
   * Soft-Tombstone: persist lightweight UI state to internal://files/o65m_tombstone.json
   * before exiting/hiding, and optionally pin a zero-CPU HyperIsland resume pill.
   */
  async saveTombstone(state, {
    ttlSec = 1800,
    pinIsland = false,
    id = 'tombstone',
    title = '',
    body = '点击恢复上次进度',
    accentRgb = 0x38BDF8,
    uri = 'pages/index'
  } = {}) {
    const nowSec = Math.floor(Date.now() / 1000)
    const snap = {
      savedAt: nowSec,
      expiresAt: nowSec + Math.max(60, Math.floor(ttlSec || 1800)),
      pinId: pinIsland && title ? id : '',
      uri,
      state: (state && typeof state === 'object') ? state : {}
    }
    try {
      await withSnapshot(() => writeTextFile(TOMBSTONE_URI, JSON.stringify(snap)))
      if (pinIsland && title) {
        await this.requestBackground({
          id,
          mode: 'tombstone',
          ttlSec: snap.expiresAt - nowSec,
          title,
          body,
          accentRgb,
          uri,
          params: { fromTombstone: true }
        })
      }
      return { ok: true, savedAt: nowSec }
    } catch (e) {
      return { ok: false, error: (e && e.message) ? e.message : 'write_failed' }
    }
  }

  /** Restore soft-tombstone state snapshot if present and not expired. */
  restoreTombstone(options = {}) {
    return withSnapshot(() => this._readSnapshot(options))
  }

  async _readSnapshot({ consume = false } = {}) {
    try {
      const raw = await readTextFile(TOMBSTONE_URI)
      const snap = safeJsonParse(raw)
      if (!snap || typeof snap !== 'object') return null
      const nowSec = Math.floor(Date.now() / 1000)
      const valid = Number.isInteger(snap.savedAt) && Number.isInteger(snap.expiresAt) &&
        snap.savedAt <= nowSec && nowSec < snap.expiresAt && snap.state && typeof snap.state === 'object'
      if (consume || !valid) {
        if (snap.pinId && snap.pinId !== '*' && typeof snap.pinId === 'string') this.cancelNotify(snap.pinId)
        if (!(await deleteFileSilent(TOMBSTONE_URI)) || !valid) return null
      }
      return snap
    } catch (e) {
      return null
    }
  }

  /**
   * Show or seamlessly update a QuickApp Media Live Island (HyperIsland 2.0)
   * with track title, artist, play/pause state, and optional 0..100 progress bar.
   * Double-tapping the island launches `uri` with `params` back into this QuickApp.
   */
  updateMediaIsland({
    id = 'media',
    title = '',
    artist = '',
    playing = true,
    progress = -1,
    accentRgb = 0xA78BFA,
    uri = '',
    params = null
  } = {}) {
    const payload = {
      op: 'media',
      id,
      active: true,
      title,
      artist,
      playing: Boolean(playing),
      accentRgb
    }
    if (Number.isFinite(Number(progress)) && Number(progress) >= 0 && Number(progress) <= 100) {
      payload.progress = Math.round(Number(progress))
    }
    if (uri) payload.uri = String(uri)
    if (params && typeof params === 'object') payload.params = params
    return this._sendCmd(payload)
  }

  /** Dismiss an active QuickApp Media Live Island. */
  clearMediaIsland(id = 'media') {
    return this._sendCmd({ op: 'media', id, active: false })
  }

  /** Clear saved soft-tombstone snapshot. */
  async clearTombstone() {
    await withSnapshot(() => deleteFileSilent(TOMBSTONE_URI))
  }

  /**
   * Call inside onShow() of the entry page.
   * Consumes notify_action.json written by o65m_core when the user taps a pill.
   */
  async consumePendingAction(router, { maxAgeSec = 15, currentUri = 'pages/index', routes = null } = {}) {
    if (consumingAction) return null
    consumingAction = true
    try {
      const raw = await readTextFile(ACTION_URI)
      const act = safeJsonParse(raw)
      if (!act || !(await deleteFileSilent(ACTION_URI))) return null

      const nowSec = Math.floor(Date.now() / 1000)
      if (!Number.isInteger(act.clickedAt) || Math.abs(nowSec - act.clickedAt) > maxAgeSec ||
          (routes && act.uri && routes.indexOf(act.uri) < 0)) {
        return null
      }
      if (act.uri && act.uri !== currentUri && router && typeof router.push === 'function') {
        router.push({
          uri: String(act.uri),
          params: (act.params && typeof act.params === 'object') ? act.params : {}
        })
      }
      return act
    } catch (e) {
      return null
    } finally {
      consumingAction = false
    }
  }
}

export const o65mCore = new O65mCoreClient()
export default O65mCoreClient
