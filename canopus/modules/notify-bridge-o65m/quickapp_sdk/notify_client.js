/**
 * notify_client.js — QuickApp JS SDK for Canopus notify-bridge-o65m (v0.1.0)
 *
 * Capabilities:
 *   - sendNow():            Immediate Dynamic Pill notification
 *   - schedule():           Delegated scheduled notification (survives QuickApp exit)
 *   - startLiveCountdown(): Self-driven Dynamic Island countdown pill
 *   - startLiveStopwatch(): Self-driven Dynamic Island stopwatch pill
 *   - updateLive():         Update active live pill title/body
 *   - endLive() / cancel(): Dismiss pill or cancel scheduled task
 *   - consumePendingAction(router): Auto-route when launched from a pill tap
 */

import file from '@system.file'

const CMD_URI = 'internal://files/notify_cmd.json'
const STATUS_URI = 'internal://files/notify_status.json'
const ACTION_URI = 'internal://files/notify_action.json'
const ACK_POLL_MS = 180
const ACK_TIMEOUT_MS = 2200

function writeTextFile(uri, text) {
  return new Promise((resolve, reject) => {
    file.writeText({
      uri,
      text,
      success: () => resolve(),
      fail: (data, code) => reject({ data, code })
    })
  })
}

function readTextFile(uri) {
  return new Promise((resolve, reject) => {
    file.readText({
      uri,
      success: (res) => resolve(res && res.text ? res.text : ''),
      fail: (data, code) => reject({ data, code })
    })
  })
}

function deleteFileSilent(uri) {
  return new Promise((resolve) => {
    file.delete({
      uri,
      success: () => resolve(),
      fail: () => resolve()
    })
  })
}

function safeJsonParse(raw) {
  try {
    return raw ? JSON.parse(raw) : null
  } catch (e) {
    return null
  }
}

export default class NotifyClient {
  constructor() {
    this._seq = Math.max(1, Math.floor(Date.now() / 100) % 100000000)
  }

  _nextSeq() {
    this._seq += 1
    return this._seq
  }

  async _sendCmd(payload, waitAck = true) {
    const seq = this._nextSeq()
    const body = Object.assign({ seq }, payload)
    if (body.action && typeof body.action === 'object') {
      if (body.action.uri) body.uri = String(body.action.uri)
      if (body.action.params && typeof body.action.params === 'object') {
        body.params = body.action.params
      }
      delete body.action
    }
    await writeTextFile(CMD_URI, JSON.stringify(body))
    if (!waitAck) return { ok: true, seq }
    return this._waitForAck(seq)
  }

  _waitForAck(targetSeq) {
    return new Promise((resolve) => {
      const deadline = Date.now() + ACK_TIMEOUT_MS
      const check = () => {
        readTextFile(STATUS_URI)
          .then((raw) => {
            const st = safeJsonParse(raw)
            if (st && Number(st.seq) >= targetSeq) {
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

  probe() {
    return this._sendCmd({ op: 'probe' }, true)
  }

  sendNow({ id = 'msg', title, body = '', wake = true, vibrate = true, durationMs = 5000, accentRgb = 0, action = null }) {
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

  schedule({ id, delaySec, fireAt, title, body = '', wake = true, vibrate = true, durationMs = 8000, accentRgb = 0, action = null }) {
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

  startLiveCountdown({ id, title, durationSec, endAt, wake = true, vibrate = true, finishTitle = '', finishBody = '', accentRgb = 0, action = null }) {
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

  cancel(id) {
    return this._sendCmd({ op: 'cancel', id })
  }

  /**
   * Call inside app.ux or landing page onShow().
   * Consumes notify_action.json written by Canopus when the user taps a pill.
   */
  async consumePendingAction(router, { maxAgeSec = 15 } = {}) {
    try {
      const raw = await readTextFile(ACTION_URI)
      const act = safeJsonParse(raw)
      if (!act) return null
      await deleteFileSilent(ACTION_URI)

      const nowSec = Math.floor(Date.now() / 1000)
      if (act.clickedAt && Math.abs(nowSec - Number(act.clickedAt)) > maxAgeSec) {
        return null
      }
      if (act.uri && router && typeof router.push === 'function') {
        router.push({
          uri: String(act.uri),
          params: (act.params && typeof act.params === 'object') ? act.params : {}
        })
      }
      return act
    } catch (e) {
      return null
    }
  }
}
