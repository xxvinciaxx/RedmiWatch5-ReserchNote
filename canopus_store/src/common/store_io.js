/*
 * Vela QuickApp I/O layer for Canopus Store:
 *   - @system.fetch (manifest JSON & native responseType:'file' binary download with 204 retry + fallback)
 *   - @system.file  (SHA-256 verification via readArrayBuffer + stage move/copy + install_cmd.txt)
 *   - @system.storage (persist source preference & custom Pages URL)
 */

import fetch from '@system.fetch'
import file from '@system.file'
import storage from '@system.storage'
import {
  DEFAULT_CN_PROXY_BASE,
  DEFAULT_PAGES_BASE,
  DEFAULT_GITHUB_RELEASE_BASE,
  MAX_MODULE_BYTES,
  buildManifestCandidates,
  resolveModuleUrl,
  parseManifest,
  verifyModulePayload,
  formatFetchError,
  buildInstallCommand,
  buildMassInstallCommand,
  MAX_OTA_BYTES,
  buildDisableCommand,
  buildRemoveCommand,
  buildOtaManifestCandidates,
  parseOtaManifest,
  resolveOtaPackageUrls,
  buildOtaStageCommand,
  buildOtaClearCommand,
} from './store_core.js'

const PREFS_KEY = 'canopus_store_prefs_v1'
const INSTALLED_CACHE_KEY = 'canopus_store_installed_v1'
const CACHE_MANIFEST_URI = 'internal://files/manifest_cache.json'
const STATUS_URI = 'internal://files/store_status.json'
const INSTALL_CMD_URI = 'internal://files/install_cmd.txt'
const STAGE_DIR_URI = 'internal://files/stage'
const STAGE_PREFIX = 'internal://files/stage/'
const TIMEOUT_RETRY_DELAY_MS = 800

export function defaultPrefs() {
  return {
    sourceMode: 'auto', // 'auto' | 'cn_proxy' | 'pages' | 'github' | 'custom'
    cnProxyBase: DEFAULT_CN_PROXY_BASE,
    pagesBase: DEFAULT_PAGES_BASE,
    githubBase: DEFAULT_GITHUB_RELEASE_BASE,
    customManifestUrl: '',
  }
}

export function loadPrefs(cb) {
  storage.get({
    key: PREFS_KEY,
    default: '',
    success: (val) => {
      if (!val) {
        cb(defaultPrefs())
        return
      }
      try {
        const parsed = JSON.parse(val)
        cb(Object.assign(defaultPrefs(), parsed || {}))
      } catch (e) {
        cb(defaultPrefs())
      }
    },
    fail: () => cb(defaultPrefs()),
  })
}

export function savePrefs(prefs, cb) {
  const merged = Object.assign(defaultPrefs(), prefs || {})
  storage.set({
    key: PREFS_KEY,
    value: JSON.stringify(merged),
    success: () => { if (cb) cb(true, merged) },
    fail: () => { if (cb) cb(false, merged) },
  })
}

export function loadInstalledCache(cb) {
  storage.get({
    key: INSTALLED_CACHE_KEY,
    default: '',
    success: (val) => {
      if (!val) {
        cb({})
        return
      }
      try {
        const parsed = JSON.parse(val)
        cb(parsed && typeof parsed === 'object' ? parsed : {})
      } catch (e) {
        cb({})
      }
    },
    fail: () => cb({}),
  })
}

export function saveInstalledCache(installedMap, cb) {
  const safe = installedMap && typeof installedMap === 'object' ? installedMap : {}
  storage.set({
    key: INSTALLED_CACHE_KEY,
    value: JSON.stringify(safe),
    success: () => { if (cb) cb(true) },
    fail: () => { if (cb) cb(false) },
  })
}

export function sendProbeInstalled(moduleIds, cb) {
  const ids = (moduleIds || [])
    .map((id) => String(id || '').trim())
    .filter((id) => /^[a-z0-9][a-z0-9_-]{0,30}$/.test(id))
  if (!ids.length) {
    if (cb) cb(false)
    return
  }
  const cmd = `probe ${ids.join(' ')}\n`
  writeTextOverwrite(INSTALL_CMD_URI, cmd, cb)
}

export function sendDisableModule(id, cb) {
  let cmd = ''
  try {
    cmd = buildDisableCommand(id)
  } catch (e) {
    if (cb) cb(false, e && e.message ? e.message : 'invalid_id')
    return
  }
  writeTextOverwrite(INSTALL_CMD_URI, cmd, cb)
}

export function sendRemoveModule(id, cb) {
  let cmd = ''
  try {
    cmd = buildRemoveCommand(id)
  } catch (e) {
    if (cb) cb(false, e && e.message ? e.message : 'invalid_id')
    return
  }
  writeTextOverwrite(INSTALL_CMD_URI, cmd, cb)
}

export function sendMassInstall(filename, cb) {
  let cmd = ''
  try {
    cmd = buildMassInstallCommand(filename)
  } catch (e) {
    if (cb) cb(false, e && e.message ? e.message : 'invalid_filename')
    return
  }
  writeTextOverwrite(INSTALL_CMD_URI, cmd, cb)
}

export function readStoreStatus(cb) {
  file.readText({
    uri: STATUS_URI,
    success: (res) => {
      try {
        const obj = JSON.parse((res && res.text) || '{}')
        cb(obj && typeof obj === 'object' ? obj : {})
      } catch (e) {
        cb({})
      }
    },
    fail: () => cb({}),
  })
}

export function readCachedManifest(cb) {
  file.readText({
    uri: CACHE_MANIFEST_URI,
    success: (res) => {
      try {
        const parsed = parseManifest(res.text)
        cb(parsed)
      } catch (e) {
        cb(null)
      }
    },
    fail: () => cb(null),
  })
}

function writeTextOverwrite(uri, text, onDone) {
  file.delete({
    uri,
    complete: () => {
      file.writeText({
        uri,
        text,
        success: () => { if (onDone) onDone(true) },
        fail: (data, code) => { if (onDone) onDone(false, `${code || ''} ${data || ''}`.trim()) },
      })
    },
  })
}

function ensureStageDir(onDone) {
  file.mkdir({
    uri: STAGE_DIR_URI,
    recursive: true,
    complete: () => { if (onDone) onDone() },
  })
}

function writeBufferOverwrite(uri, buffer, onDone) {
  ensureStageDir(() => {
    file.delete({
      uri,
      complete: () => {
        file.writeArrayBuffer({
          uri,
          buffer,
          success: () => { if (onDone) onDone(true) },
          fail: (data, code) => { if (onDone) onDone(false, `${code || ''} ${data || ''}`.trim()) },
        })
      },
    })
  })
}

function moveTempToStage(tempUri, stageUri, onDone) {
  ensureStageDir(() => {
    file.delete({
      uri: stageUri,
      complete: () => {
        file.move({
          srcUri: tempUri,
          dstUri: stageUri,
          success: () => onDone(true),
          fail: () => {
            file.copy({
              srcUri: tempUri,
              dstUri: stageUri,
              success: () => {
                file.delete({ uri: tempUri, complete: () => onDone(true) })
              },
              fail: (data, code) => {
                file.delete({
                  uri: tempUri,
                  complete: () => onDone(false, `${code || ''} ${data || ''}`.trim()),
                })
              },
            })
          },
        })
      },
    })
  })
}

function safeDelete(uri, cb) {
  if (!uri) {
    if (cb) cb()
    return
  }
  file.delete({ uri, complete: () => { if (cb) cb() } })
}

export function fetchManifestWithFallback(prefs, cb) {
  const candidates = buildManifestCandidates(prefs)
  if (!candidates.length) {
    cb({ ok: false, error: '未配置可用源' })
    return
  }

  let idx = 0
  const errors = []

  const fetchCandidate = (cand, attempt) => {
    fetch.fetch({
      url: cand.url,
      method: 'GET',
      responseType: 'text',
      header: {
        'Cache-Control': 'no-cache',
      },
      success: (res) => {
        if (!res || (res.code && res.code !== 200)) {
          errors.push(`${cand.label}: HTTP ${res ? res.code : '?'}`)
          tryNext()
          return
        }
        try {
          const text = typeof res.data === 'string' ? res.data : JSON.stringify(res.data)
          const manifest = parseManifest(text)
          writeTextOverwrite(CACHE_MANIFEST_URI, text)
          cb({ ok: true, manifest, activeSource: cand })
        } catch (e) {
          errors.push(`${cand.label}: 解析失败`)
          tryNext()
        }
      },
      fail: (data, code) => {
        if (Number(code) === 204 && attempt === 0) {
          setTimeout(() => fetchCandidate(cand, 1), TIMEOUT_RETRY_DELAY_MS)
          return
        }
        errors.push(`${cand.label}: ${formatFetchError(code, data)}`)
        tryNext()
      },
    })
  }

  const tryNext = () => {
    if (idx >= candidates.length) {
      cb({ ok: false, error: errors.join(' | ') || '全部源不可达' })
      return
    }
    const cand = candidates[idx++]
    fetchCandidate(cand, 0)
  }

  tryNext()
}

export function downloadAndStageModule(mod, activeCandidate, prefs, onProgress, onDone) {
  const urls = resolveModuleUrl(mod, activeCandidate, prefs)
  if (!urls.length) {
    onDone({ ok: false, error: '无有效下载地址' })
    return
  }

  let idx = 0
  const errors = []
  const stageUri = `${STAGE_PREFIX}${mod.id}.canopus`

  const finishStage = (target, size, sha256) => {
    writeTextOverwrite(INSTALL_CMD_URI, buildInstallCommand(mod), (cmdOk) => {
      onDone({
        ok: true,
        source: target.label,
        size,
        sha256,
        stageUri,
        cmdWritten: cmdOk,
      })
    })
  }

  const verifyTempFileAndStage = (target, tempUri) => {
    if (onProgress) onProgress('正在校验 SHA-256...')
    file.get({
      uri: tempUri,
      success: (meta) => {
        const fileLen = Number((meta && meta.length) || 0)
        if (!Number.isFinite(fileLen) || fileLen <= 0) {
          safeDelete(tempUri, () => {
            errors.push(`${target.label}: 下载文件为空`)
            tryNext()
          })
          return
        }
        if (fileLen > MAX_MODULE_BYTES) {
          safeDelete(tempUri, () => {
            errors.push(`${target.label}: 模块体积超限`)
            tryNext()
          })
          return
        }
        if (mod.size > 0 && fileLen !== mod.size) {
          safeDelete(tempUri, () => {
            errors.push(`${target.label}: 大小不匹配 (${fileLen}/${mod.size})`)
            tryNext()
          })
          return
        }

        file.readArrayBuffer({
          uri: tempUri,
          position: 0,
          length: fileLen,
          success: (readRes) => {
            const rawBuf = readRes && readRes.buffer ? readRes.buffer : readRes
            const check = verifyModulePayload(rawBuf, mod)
            if (!check.ok) {
              safeDelete(tempUri, () => {
                errors.push(`${target.label}: ${check.error}`)
                tryNext()
              })
              return
            }

            if (onProgress) onProgress('正在写入手表缓存...')
            moveTempToStage(tempUri, stageUri, (ok, err) => {
              if (!ok) {
                onDone({ ok: false, error: `写入失败: ${err || '未知错误'}` })
                return
              }
              finishStage(target, check.size, check.sha256)
            })
          },
          fail: (data, code) => {
            safeDelete(tempUri, () => {
              errors.push(`${target.label}: 读取校验失败(${code || data || '?'})`)
              tryNext()
            })
          },
        })
      },
      fail: (data, code) => {
        safeDelete(tempUri, () => {
          errors.push(`${target.label}: 读取文件信息失败(${code || data || '?'})`)
          tryNext()
        })
      },
    })
  }

  const fetchTarget = (target, attempt) => {
    if (onProgress) {
      onProgress(attempt > 0
        ? `正在重试 ${target.label}...`
        : `正在从 ${target.label} 下载...`)
    }

    fetch.fetch({
      url: target.url,
      method: 'GET',
      responseType: 'file',
      success: (res) => {
        if (!res || (res.code && res.code !== 200)) {
          errors.push(`${target.label}: HTTP ${res ? res.code : '?'}`)
          tryNext()
          return
        }

        // Vela responseType:'file' downloads directly to a temp URI (e.g. internal://cache/...)
        if (typeof res.data === 'string' && res.data.trim().length > 0) {
          verifyTempFileAndStage(target, res.data.trim())
          return
        }

        // Fallback if runtime returns an in-memory buffer directly
        if (onProgress) onProgress('正在校验 SHA-256...')
        const check = verifyModulePayload(res.data, mod)
        if (!check.ok) {
          errors.push(`${target.label}: ${check.error}`)
          tryNext()
          return
        }

        if (onProgress) onProgress('正在写入手表缓存...')
        const outBuf = check.bytes.buffer.slice(
          check.bytes.byteOffset,
          check.bytes.byteOffset + check.bytes.byteLength
        )
        writeBufferOverwrite(stageUri, outBuf, (ok, err) => {
          if (!ok) {
            onDone({ ok: false, error: `写入失败: ${err || '未知错误'}` })
            return
          }
          finishStage(target, check.size, check.sha256)
        })
      },
      fail: (data, code) => {
        if (Number(code) === 204 && attempt === 0) {
          setTimeout(() => fetchTarget(target, 1), TIMEOUT_RETRY_DELAY_MS)
          return
        }
        errors.push(`${target.label}: ${formatFetchError(code, data)}`)
        tryNext()
      },
    })
  }

  const tryNext = () => {
    if (idx >= urls.length) {
      onDone({ ok: false, error: errors.join(' | ') || '下载失败' })
      return
    }
    const target = urls[idx++]
    fetchTarget(target, 0)
  }

  tryNext()
}

export function clearStoreCache(cb) {
  file.delete({
    uri: CACHE_MANIFEST_URI,
    complete: () => {
      file.delete({
        uri: INSTALL_CMD_URI,
        complete: () => { if (cb) cb(true) },
      })
    },
  })
}


export function fetchOtaManifestWithFallback(prefs, cb) {
  const candidates = buildOtaManifestCandidates(prefs)
  if (!candidates.length) {
    cb({ ok: false, error: '未配置可用 OTA 源' })
    return
  }

  let idx = 0
  const errors = []

  const fetchCandidate = (cand, attempt) => {
    fetch.fetch({
      url: cand.url,
      method: 'GET',
      responseType: 'text',
      header: { 'Cache-Control': 'no-cache' },
      success: (res) => {
        if (!res || (res.code && res.code !== 200)) {
          errors.push(`${cand.label}: HTTP ${res ? res.code : '?'}`)
          tryNext()
          return
        }
        try {
          const text = typeof res.data === 'string' ? res.data : JSON.stringify(res.data)
          const manifest = parseOtaManifest(text)
          cb({ ok: true, manifest, activeSource: cand })
        } catch (e) {
          errors.push(`${cand.label}: OTA 清单解析失败`)
          tryNext()
        }
      },
      fail: (data, code) => {
        if (Number(code) === 204 && attempt === 0) {
          setTimeout(() => fetchCandidate(cand, 1), TIMEOUT_RETRY_DELAY_MS)
          return
        }
        errors.push(`${cand.label}: ${formatFetchError(code, data)}`)
        tryNext()
      },
    })
  }

  const tryNext = () => {
    if (idx >= candidates.length) {
      cb({ ok: false, error: errors.join(' | ') || 'OTA 源不可达' })
      return
    }
    const cand = candidates[idx++]
    fetchCandidate(cand, 0)
  }

  tryNext()
}

export function downloadAndStageOta(pkg, activeCandidate, prefs, reqId, onProgress, onDone) {
  const urls = resolveOtaPackageUrls(pkg, activeCandidate, prefs)
  if (!urls.length) {
    onDone({ ok: false, error: '无有效 OTA 下载地址' })
    return
  }
  let cmd = ''
  try {
    cmd = buildOtaStageCommand(pkg, reqId, 'ota_stage.zip')
  } catch (e) {
    onDone({ ok: false, error: e && e.message ? e.message : 'OTA 参数无效' })
    return
  }

  let idx = 0
  const errors = []
  const stageUri = `${STAGE_PREFIX}ota_stage.zip`

  const stageTempFile = (target, tempUri) => {
    if (onProgress) onProgress('核对大小并移交桥接校验...')
    file.get({
      uri: tempUri,
      success: (meta) => {
        const fileLen = Number((meta && meta.length) || 0)
        if (!Number.isFinite(fileLen) || fileLen <= 0 || fileLen > MAX_OTA_BYTES) {
          safeDelete(tempUri, () => {
            errors.push(`${target.label}: OTA 文件大小异常`)
            tryNext()
          })
          return
        }
        if (pkg.size > 0 && fileLen !== pkg.size) {
          safeDelete(tempUri, () => {
            errors.push(`${target.label}: 大小不匹配 (${fileLen}/${pkg.size})`)
            tryNext()
          })
          return
        }
        moveTempToStage(tempUri, stageUri, (ok, err) => {
          if (!ok) {
            onDone({ ok: false, error: `暂存 OTA 失败: ${err || '未知错误'}` })
            return
          }
          writeTextOverwrite(INSTALL_CMD_URI, cmd, (cmdOk) => {
            onDone({
              ok: cmdOk,
              source: target.label,
              size: fileLen,
              sha256: pkg.sha256,
              reqId,
              error: cmdOk ? '' : '写入桥接命令失败',
            })
          })
        })
      },
      fail: (data, code) => {
        safeDelete(tempUri, () => {
          errors.push(`${target.label}: 读取文件信息失败(${code || data || '?'})`)
          tryNext()
        })
      },
    })
  }

  const fetchTarget = (target, attempt) => {
    if (onProgress) {
      onProgress(attempt > 0
        ? `重试 ${target.label} 下载增量包...`
        : `正从 ${target.label} 下载增量包...`)
    }
    fetch.fetch({
      url: target.url,
      method: 'GET',
      responseType: 'file',
      success: (res) => {
        if (!res || (res.code && res.code !== 200)) {
          errors.push(`${target.label}: HTTP ${res ? res.code : '?'}`)
          tryNext()
          return
        }
        if (typeof res.data === 'string' && res.data.trim().length > 0) {
          stageTempFile(target, res.data.trim())
          return
        }
        errors.push(`${target.label}: 运行时未返回临时文件路径`)
        tryNext()
      },
      fail: (data, code) => {
        if (Number(code) === 204 && attempt === 0) {
          setTimeout(() => fetchTarget(target, 1), TIMEOUT_RETRY_DELAY_MS)
          return
        }
        errors.push(`${target.label}: ${formatFetchError(code, data)}`)
        tryNext()
      },
    })
  }

  const tryNext = () => {
    if (idx >= urls.length) {
      onDone({ ok: false, error: errors.join(' | ') || 'OTA 下载失败' })
      return
    }
    const target = urls[idx++]
    fetchTarget(target, 0)
  }

  tryNext()
}

export function sendOtaClear(cb) {
  writeTextOverwrite(INSTALL_CMD_URI, buildOtaClearCommand(), cb)
}
