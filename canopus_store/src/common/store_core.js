/*
 * Pure logic for Canopus Store:
 *   - Source URL resolution (Cloudflare Pages primary -> GitHub Releases fallback)
 *   - Manifest parsing, normalization & schema validation
 *   - SHA-256 & payload size verification
 *   - Staging command serialization
 */

import { sha256Hex } from './sha256.js'

export const DEFAULT_PAGES_BASE = 'https://canopus-store-o65m.pages.dev'
export const DEFAULT_GITHUB_RELEASE_BASE =
  'https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest/download'

export const MAX_MODULE_BYTES = 2 * 1024 * 1024 // 2 MB hard safety cap for watch RAM
export const TARGET_DEVICE_ID = 'redmi-watch-5-esim-3.110.078'

const SAFE_ID_RE = /^[a-z0-9][a-z0-9_-]{0,47}$/
const SHA256_RE = /^[0-9a-f]{64}$/i

export function normalizeBaseUrl(url) {
  const s = String(url || '').trim()
  if (!s) return ''
  return s.replace(/\/+$/, '')
}

/**
 * Returns ordered list of manifest endpoints to try:
 *   mode === 'auto'   -> [Pages, GitHub]
 *   mode === 'pages'  -> [Pages]
 *   mode === 'github' -> [GitHub]
 *   mode === 'custom' -> [Custom, GitHub]
 */
export function buildManifestCandidates(prefs) {
  const cfg = prefs || {}
  const mode = cfg.sourceMode || 'auto'
  const pagesBase = normalizeBaseUrl(cfg.pagesBase || DEFAULT_PAGES_BASE)
  const ghBase = normalizeBaseUrl(cfg.githubBase || DEFAULT_GITHUB_RELEASE_BASE)
  const customManifest = String(cfg.customManifestUrl || '').trim()

  const pagesItem = pagesBase
    ? { source: 'pages', label: 'CF Pages', baseUrl: pagesBase, url: `${pagesBase}/manifest.json` }
    : null
  const ghItem = ghBase
    ? { source: 'github', label: 'GitHub', baseUrl: ghBase, url: `${ghBase}/canopus_manifest.json` }
    : null

  if (mode === 'pages') return pagesItem ? [pagesItem] : []
  if (mode === 'github') return ghItem ? [ghItem] : []
  if (mode === 'custom') {
    const out = []
    if (customManifest) {
      const base = customManifest.replace(/\/[^/]*$/, '')
      out.push({ source: 'custom', label: '自定义', baseUrl: base, url: customManifest })
    }
    if (ghItem) out.push(ghItem)
    return out
  }

  const out = []
  if (pagesItem) out.push(pagesItem)
  if (ghItem) out.push(ghItem)
  return out
}

export function resolveModuleUrl(mod, activeCandidate, prefs) {
  const cfg = prefs || {}
  const pagesBase = normalizeBaseUrl(cfg.pagesBase || DEFAULT_PAGES_BASE)
  const ghBase = normalizeBaseUrl(cfg.githubBase || DEFAULT_GITHUB_RELEASE_BASE)
  const urls = []

  const addUnique = (source, label, url) => {
    const clean = String(url || '').trim()
    if (!clean) return
    if (!urls.some((u) => u.url === clean)) {
      urls.push({ source, label, url: clean })
    }
  }

  if (activeCandidate && activeCandidate.source === 'custom' && mod.pages_path) {
    const rel = String(mod.pages_path).replace(/^\/+/, '')
    addUnique('custom', '自定义', `${activeCandidate.baseUrl}/${rel}`)
  }

  const preferGithub =
    (cfg.sourceMode === 'github') ||
    (activeCandidate && activeCandidate.source === 'github')

  const pagesUrl = mod.pages_url
    ? mod.pages_url
    : (mod.pages_path && pagesBase ? `${pagesBase}/${String(mod.pages_path).replace(/^\/+/, '')}` : '')
  const ghUrl = mod.github_url
    ? mod.github_url
    : (mod.filename && ghBase ? `${ghBase}/${mod.filename}` : '')

  if (preferGithub) {
    addUnique('github', 'GitHub', ghUrl)
    addUnique('pages', 'CF Pages', pagesUrl)
  } else {
    addUnique('pages', 'CF Pages', pagesUrl)
    addUnique('github', 'GitHub', ghUrl)
  }

  return urls
}

export function parseManifest(rawTextOrObj) {
  let data = rawTextOrObj
  if (typeof rawTextOrObj === 'string') {
    data = JSON.parse(rawTextOrObj)
  }
  if (!data || typeof data !== 'object' || !Array.isArray(data.modules)) {
    throw new Error('Invalid manifest: missing modules array')
  }

  const modules = []
  for (let i = 0; i < data.modules.length; i++) {
    const m = data.modules[i]
    if (!m || typeof m !== 'object') continue
    const id = String(m.id || '').trim()
    const version = String(m.version || '').trim()
    const sha256 = String(m.sha256 || '').trim().toLowerCase()
    const filename = String(m.filename || `${id}-${version}.canopus`).trim()
    if (!SAFE_ID_RE.test(id) || !version || !SHA256_RE.test(sha256)) {
      continue
    }
    const size = Number(m.size || 0)
    modules.push({
      id,
      title: String(m.title || id).trim(),
      version,
      version_code: Number(m.version_code || 0),
      description: String(m.description || '').trim(),
      filename,
      size: Number.isFinite(size) && size >= 0 ? size : 0,
      sha256,
      pages_path: String(m.pages_path || `modules/${filename}`).trim(),
      pages_url: String(m.pages_url || '').trim(),
      github_url: String(m.github_url || '').trim(),
      requires_uiboost: Boolean(m.requires_uiboost),
    })
  }

  return {
    schema: Number(data.schema || 1),
    target: String(data.target || TARGET_DEVICE_ID),
    release_tag: String(data.release_tag || ''),
    updated_at: String(data.updated_at || ''),
    modules,
  }
}

export function coerceToUint8Array(input) {
  if (!input) return null
  if (input instanceof Uint8Array) return input
  if (ArrayBuffer.isView(input)) {
    return new Uint8Array(input.buffer, input.byteOffset, input.byteLength)
  }
  if (
    input instanceof ArrayBuffer ||
    Object.prototype.toString.call(input) === '[object ArrayBuffer]'
  ) {
    return new Uint8Array(input)
  }
  if (
    typeof input === 'object' &&
    input.buffer &&
    typeof input.byteLength === 'number'
  ) {
    try {
      return new Uint8Array(input.buffer, input.byteOffset || 0, input.byteLength)
    } catch (e) {
      return null
    }
  }
  if (Array.isArray(input)) {
    return new Uint8Array(input)
  }
  return null
}

export function formatFetchError(code, data) {
  const c = Number(code)
  if (c === 204) return '请求超时(204)'
  if (c === 200) return '网络错误(200)'
  if (c === 201) return '无网络权限(201)'
  if (c === 202) return '参数错误(202)'
  if (code !== undefined && code !== null && String(code) !== '') {
    return `错误(${code})`
  }
  return String(data || '网络错误')
}

export function verifyModulePayload(buffer, mod) {
  if (!mod || !SHA256_RE.test(String(mod.sha256 || ''))) {
    return { ok: false, error: '清单缺少有效 SHA-256' }
  }
  const bytes = coerceToUint8Array(buffer)

  if (!bytes || bytes.byteLength === 0) {
    return { ok: false, error: '下载数据为空' }
  }
  if (bytes.byteLength > MAX_MODULE_BYTES) {
    return { ok: false, error: '模块体积超限' }
  }
  if (mod.size > 0 && bytes.byteLength !== mod.size) {
    return { ok: false, error: `大小不匹配 (${bytes.byteLength}/${mod.size})` }
  }

  const actual = sha256Hex(bytes)
  const expected = String(mod.sha256).toLowerCase()
  if (actual !== expected) {
    return { ok: false, error: 'SHA-256 校验失败', actual, expected }
  }
  return { ok: true, sha256: actual, size: bytes.byteLength, bytes }
}

export function formatBytes(bytes) {
  const n = Number(bytes || 0)
  if (!Number.isFinite(n) || n <= 0) return '0 B'
  if (n < 1024) return `${n} B`
  if (n < 1024 * 1024) return `${(n / 1024).toFixed(1)} KB`
  return `${(n / (1024 * 1024)).toFixed(2)} MB`
}

export function buildInstallCommand(mod) {
  return `install ${mod.id} ${mod.version} ${mod.sha256} ${mod.filename}\n`
}

const BRIDGE_ID_RE = /^[a-z0-9][a-z0-9_-]{0,30}$/

export function isSafeCommandId(id) {
  return BRIDGE_ID_RE.test(String(id || '').trim())
}

export function buildDisableCommand(id) {
  const clean = String(id || '').trim()
  if (!BRIDGE_ID_RE.test(clean)) {
    throw new Error(`Invalid module id for disable: ${clean}`)
  }
  return `disable ${clean}\n`
}

export function buildRemoveCommand(id) {
  const clean = String(id || '').trim()
  if (!BRIDGE_ID_RE.test(clean)) {
    throw new Error(`Invalid module id for remove: ${clean}`)
  }
  return `remove ${clean}\n`
}
