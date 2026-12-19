/**
 * vp_client.js — QuickApp JS SDK for Canopus video_player v2.1.6 (o65m)
 *
 * Usage in Vela QuickApp (.ux):
 *   import VideoCapability from '../common/vp_client.js'
 *
 *   onInit() {
 *     this.vp = new VideoCapability()
 *     this.vp.probe().then(st => { ... })
 *   }
 *   playFullscreen() {
 *     this.vp.play({ path: 'internal://files/demo.mp4', hud: 1, ttlSec: 15 })
 *     this.vp.startPolling(st => { this.playerState = st })
 *   }
 *   playEmbedded() {
 *     this.vp.play({
 *       path: 'internal://files/demo.mp4',
 *       x: 16, y: 80, w: 400, h: 225,
 *       hud: 0, touchPass: 0, ttlSec: 10
 *     })
 *   }
 *   onHide() { this.vp.destroy() }
 *   onDestroy() { this.vp.destroy() }
 */

import file from '@system.file'

const CMD_URI = 'internal://files/vp_cmd.json'
const STATUS_URI = 'internal://files/vp_status.json'
const IPC_MIN_GAP_MS = 280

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

export default class VideoCapability {
  constructor() {
    /* Monotonic timestamp-based seed prevents stale vp_status.json seq hits on re-entry */
    this._seq = Math.max(1, Math.floor(Date.now() / 100) % 100000000)
    this._pollTimer = null
    this._hbTimer = null
    this._ttlSec = 0
    this._lastStatus = null
    this._queue = []
    this._draining = false
    this._lastSendTs = 0
  }

  _send(payload, priority = false) {
    return new Promise((resolve, reject) => {
      if (priority) {
        /* Drop pending lower-priority commands (e.g. ping/toast) before urgent stop */
        while (this._queue.length > 0) {
          const dropped = this._queue.shift()
          dropped.resolve(this._seq)
        }
        this._queue.unshift({ payload, resolve, reject })
      } else {
        /* Coalesce redundant queued ping/toast/volume/rect to keep IPC responsive */
        if (payload.cmd === 'ping') {
          const hasOther = this._queue.length > 0
          if (hasOther) {
            resolve(this._seq)
            return
          }
        }
        this._queue.push({ payload, resolve, reject })
      }
      this._drainQueue()
    })
  }

  _drainQueue() {
    if (this._draining || this._queue.length === 0) return
    this._draining = true
    const item = this._queue.shift()
    const now = Date.now()
    const waitMs = Math.max(0, IPC_MIN_GAP_MS - (now - this._lastSendTs))

    const run = () => {
      this._seq += 1
      const seq = this._seq
      const body = Object.assign({ seq }, item.payload)
      this._lastSendTs = Date.now()
      const done = () => {
        this._draining = false
        if (this._queue.length > 0) {
          this._drainQueue()
        }
      }
      writeTextFile(CMD_URI, JSON.stringify(body))
        .then(() => {
          item.resolve(seq)
          done()
        })
        .catch((err) => {
          item.reject(err)
          done()
        })
    }

    if (waitMs > 0) {
      setTimeout(run, waitMs)
    } else {
      run()
    }
  }

  readStatus() {
    return readTextFile(STATUS_URI)
      .then((txt) => {
        if (!txt) return null
        const obj = JSON.parse(txt)
        this._lastStatus = obj
        return obj
      })
      .catch(() => null)
  }

  /**
   * Check whether Canopus video_player service is active.
   * Resolves with status object on success, or null on timeout.
   */
  probe(timeoutMs = 1500) {
    return this._send({ cmd: 'ping' }).then((seq) => {
      const start = Date.now()
      return new Promise((resolve) => {
        const tick = () => {
          this.readStatus().then((st) => {
            if (st && st.service === 'video_player' && st.seq >= seq) {
              resolve(st)
              return
            }
            if (Date.now() - start >= timeoutMs) {
              resolve(null)
              return
            }
            setTimeout(tick, 180)
          })
        }
        setTimeout(tick, 180)
      })
    })
  }

  /**
   * Start hardware video playback.
   * @param {Object} opts
   * @param {string} opts.path       'internal://files/a.mp4', 'internal://cache/a.mp4', or '/data/...'
   * @param {number} [opts.x=0]      Overlay left px (0..432)
   * @param {number} [opts.y=0]      Overlay top px (0..514)
   * @param {number} [opts.w=432]    Overlay width px (64..432)
   * @param {number} [opts.h=514]    Overlay height px (64..514)
   * @param {number} [opts.hud]      1 to show built-in HUD, 0 to hide (default 1 fullscreen / 0 embedded)
   * @param {number} [opts.loop=0]   1 to loop, 0 to emit state="eof" at end
   * @param {number} [opts.volume]   0..100
   * @param {number} [opts.touchPass=0] 1 to pass touches through overlay (only when hud=0)
   * @param {number} [opts.ttlSec=10] Watchdog lease in seconds (0 disables); auto-heartbeats while active
   * @param {number} [opts.duration] Optional known VOD duration in seconds (for HUD progress & seek clamp)
   * @param {string} [opts.referer]    HTTP Referer header (e.g. "https://www.bilibili.com/")
   * @param {string} [opts.userAgent]  HTTP User-Agent header override
   * @param {string} [opts.cookie]     HTTP Cookie header value
   * @param {string} [opts.headers]    Extra raw HTTP headers (CRLF-separated)
   * @param {number} [opts.reconnect]  1/0 enable FFmpeg HTTP auto-reconnect (default 1 for http/https)
   * @param {number} [opts.outputWidth]  Hantro PP output width (32..640, default 480; e.g. 432 for 640x360)
   * @param {number} [opts.outputHeight] Hantro PP output height (32..480, default 480; e.g. 240 for 640x360)
   * @param {number} [opts.extBufNum]    Hantro PP extra output buffers (0..16, default 3)
   * @param {string} [opts.options]    Advanced raw FFmpeg key=val:key2=val2 options (local & network)
   */
  play(opts) {
    if (!opts || !opts.path) {
      return Promise.reject(new Error('path is required'))
    }
    const payload = {
      cmd: 'play',
      path: opts.path
    }
    if (typeof opts.x === 'number') payload.x = Math.round(opts.x)
    if (typeof opts.y === 'number') payload.y = Math.round(opts.y)
    if (typeof opts.w === 'number') payload.w = Math.round(opts.w)
    if (typeof opts.h === 'number') payload.h = Math.round(opts.h)
    if (typeof opts.hud !== 'undefined') payload.hud = opts.hud ? 1 : 0
    if (typeof opts.loop !== 'undefined') payload.loop = opts.loop ? 1 : 0
    if (typeof opts.volume === 'number') payload.volume = Math.max(0, Math.min(100, Math.round(opts.volume)))
    if (typeof opts.touchPass !== 'undefined') payload.touch_pass = opts.touchPass ? 1 : 0
    if (typeof opts.duration === 'number' && opts.duration > 0) payload.duration = Math.round(opts.duration)
    if (typeof opts.referer === 'string' && opts.referer) payload.referer = opts.referer
    if (typeof opts.userAgent === 'string' && opts.userAgent) payload.user_agent = opts.userAgent
    if (typeof opts.cookie === 'string' && opts.cookie) payload.cookie = opts.cookie
    if (typeof opts.headers === 'string' && opts.headers) payload.headers = opts.headers
    if (typeof opts.reconnect !== 'undefined') payload.reconnect = opts.reconnect ? 1 : 0
    if (typeof opts.outputWidth === 'number' && opts.outputWidth >= 32 && opts.outputWidth <= 640) payload.output_width = Math.round(opts.outputWidth)
    if (typeof opts.outputHeight === 'number' && opts.outputHeight >= 32 && opts.outputHeight <= 480) payload.output_height = Math.round(opts.outputHeight)
    if (typeof opts.extBufNum === 'number' && opts.extBufNum >= 0 && opts.extBufNum <= 16) payload.ext_buffer_num = Math.round(opts.extBufNum)
    if (typeof opts.options === 'string' && opts.options) payload.options = opts.options

    const ttl = typeof opts.ttlSec === 'number' ? Math.max(0, Math.round(opts.ttlSec)) : 10
    payload.ttl_sec = ttl
    this._ttlSec = ttl
    this._restartHeartbeat()

    return this._send(payload)
  }

  pause() {
    return this._send({ cmd: 'pause' })
  }

  resume() {
    return this._send({ cmd: 'resume' })
  }

  seek(sec) {
    return this._send({ cmd: 'seek', sec: Math.max(0, Math.round(sec)) })
  }

  seekDelta(deltaSec) {
    return this._send({ cmd: 'seek', delta: Math.round(deltaSec) })
  }

  setVolume(pct) {
    return this._send({ cmd: 'volume', value: Math.max(0, Math.min(100, Math.round(pct))) })
  }

  setRect(x, y, w, h) {
    return this._send({
      cmd: 'rect',
      x: Math.round(x),
      y: Math.round(y),
      w: Math.round(w),
      h: Math.round(h)
    })
  }

  setHud(visible) {
    return this._send({ cmd: 'hud', visible: visible ? 1 : 0 })
  }

  toast(text, ms = 1600) {
    return this._send({ cmd: 'toast', text: String(text || ''), ms: Math.max(400, Math.round(ms)) })
  }

  stop() {
    this._stopHeartbeat()
    return this._send({ cmd: 'stop' }, true)
  }

  startPolling(onStatus, intervalMs = 500) {
    this.stopPolling()
    this._pollTimer = setInterval(() => {
      this.readStatus().then((st) => {
        if (st && typeof onStatus === 'function') {
          onStatus(st)
        }
      })
    }, intervalMs)
  }

  stopPolling() {
    if (this._pollTimer) {
      clearInterval(this._pollTimer)
      this._pollTimer = null
    }
  }

  _restartHeartbeat() {
    this._stopHeartbeat()
    if (this._ttlSec >= 4) {
      const interval = Math.max(1500, Math.floor((this._ttlSec * 1000) / 2))
      this._hbTimer = setInterval(() => {
        this._send({ cmd: 'ping' }).catch(() => {})
      }, interval)
    }
  }

  _stopHeartbeat() {
    if (this._hbTimer) {
      clearInterval(this._hbTimer)
      this._hbTimer = null
    }
  }

  destroy() {
    this.stopPolling()
    this._stopHeartbeat()
    return this._send({ cmd: 'stop' }, true).catch(() => {})
  }
}
