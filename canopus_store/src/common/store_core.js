/*
 * Pure logic for Canopus Store:
 *   - Source URL resolution (CN Reverse Proxy primary -> Cloudflare Pages -> GitHub Releases fallback)
 *   - Manifest parsing, normalization & schema validation
 *   - SHA-256 & payload size verification
 *   - Staging command serialization
 */

import { sha256Hex } from './sha256.js'

export const DEFAULT_CN_PROXY_BASE = 'https://store-cf.luomu-theend.xyz'
export const DEFAULT_PAGES_BASE = 'https://canopus-store-o65m.pages.dev'
export const DEFAULT_GITHUB_RELEASE_BASE =
  'https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/latest/download'

export const MAX_MODULE_BYTES = 2 * 1024 * 1024 // 2 MB hard safety cap for watch RAM
export const MAX_OTA_BYTES = 25 * 1024 * 1024 // 25 MiB hard cap matching Cloudflare Pages OTA gate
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
 *   mode === 'auto'     -> [CN Proxy, Pages, GitHub]
 *   mode === 'cn_proxy' -> [CN Proxy]
 *   mode === 'pages'    -> [Pages]
 *   mode === 'github'   -> [GitHub]
 *   mode === 'custom'   -> [Custom, GitHub]
 */
export function buildManifestCandidates(prefs) {
  const cfg = prefs || {}
  const mode = cfg.sourceMode || 'auto'
  const cnProxyBase = normalizeBaseUrl(cfg.cnProxyBase || DEFAULT_CN_PROXY_BASE)
  const pagesBase = normalizeBaseUrl(cfg.pagesBase || DEFAULT_PAGES_BASE)
  const ghBase = normalizeBaseUrl(cfg.githubBase || DEFAULT_GITHUB_RELEASE_BASE)
  const customManifest = String(cfg.customManifestUrl || '').trim()

  const cnProxyItem = cnProxyBase
    ? { source: 'cn_proxy', label: '国内反代', baseUrl: cnProxyBase, url: `${cnProxyBase}/manifest.json` }
    : null
  const pagesItem = pagesBase
    ? { source: 'pages', label: 'CF Pages', baseUrl: pagesBase, url: `${pagesBase}/manifest.json` }
    : null
  const ghItem = ghBase
    ? { source: 'github', label: 'GitHub', baseUrl: ghBase, url: `${ghBase}/canopus_manifest.json` }
    : null

  if (mode === 'cn_proxy') return cnProxyItem ? [cnProxyItem] : []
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
  if (cnProxyItem) out.push(cnProxyItem)
  if (pagesItem) out.push(pagesItem)
  if (ghItem) out.push(ghItem)
  return out
}

export function resolveModuleUrl(mod, activeCandidate, prefs) {
  const cfg = prefs || {}
  const cnProxyBase = normalizeBaseUrl(cfg.cnProxyBase || DEFAULT_CN_PROXY_BASE)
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

  const relPath = mod.pages_path ? String(mod.pages_path).replace(/^\/+/, '') : ''

  if (activeCandidate && activeCandidate.source === 'custom' && relPath) {
    addUnique('custom', '自定义', `${activeCandidate.baseUrl}/${relPath}`)
  }

  const activeSrc = (activeCandidate && activeCandidate.source) || cfg.sourceMode || 'auto'

  const cnProxyUrl = relPath && cnProxyBase ? `${cnProxyBase}/${relPath}` : ''
  const pagesUrl = mod.pages_url
    ? mod.pages_url
    : (relPath && pagesBase ? `${pagesBase}/${relPath}` : '')
  const ghUrl = mod.github_url
    ? mod.github_url
    : (mod.filename && ghBase ? `${ghBase}/${mod.filename}` : '')

  if (activeSrc === 'github') {
    addUnique('github', 'GitHub', ghUrl)
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
    addUnique('pages', 'CF Pages', pagesUrl)
  } else if (activeSrc === 'pages') {
    addUnique('pages', 'CF Pages', pagesUrl)
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
    addUnique('github', 'GitHub', ghUrl)
  } else {
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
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

const SAFE_MASS_FILENAME_RE = /^[A-Za-z0-9_][A-Za-z0-9._-]{0,94}$/

export function isSafeMassFilename(filename) {
  const clean = String(filename || '')
  if (!SAFE_MASS_FILENAME_RE.test(clean)) return false
  if (clean.indexOf('..') >= 0) return false
  if (clean.endsWith('.part') || clean.endsWith('.tmp')) return false
  return true
}

export function buildMassInstallCommand(filename) {
  const clean = String(filename || '').trim()
  if (!isSafeMassFilename(clean)) {
    throw new Error(`Invalid mass bundle filename: ${clean}`)
  }
  return `mass_install ${clean}\n`
}

const BRIDGE_STATUS_MESSAGES = {
  mass_installed: '离线包已安装并激活',
  mass_unpack_failed: '离线包校验或解包失败，请检查文件完整性',
  mass_stage_failed: '离线包写入暂存区失败，请检查存储空间',
  installed: '已安装并激活',
  installed_reboot: '已更新，重启手表后生效',
  disabled: '已禁用',
  disabled_reboot: '已禁用，常驻模块重启手表后生效',
  removed: '已卸载并清理资源',
  removed_reboot: '已标记卸载，常驻模块重启手表后生效',
  invalid_cmd: '指令无效或文件名不合规',
  cpc_install_err: '模块安装失败',
  cpc_enable_err: '模块启用失败',
  cpc_activate_err: '模块激活失败',
  cpc_disable_err: '模块禁用失败',
  cpc_remove_err: '模块卸载失败',
  conflict_remove_err: '冲突模块清理失败',
  probed: '已同步本机模块状态',
}

export function describeBridgeResult(statusObj) {
  if (!statusObj || typeof statusObj !== 'object') return ''
  const rc = Number(statusObj.last_rc)
  if (rc === -28) {
    return '上次加载崩溃已自动隔离停用，请更新或卸载该模块'
  }
  const msg = String(statusObj.last_msg || '').trim()
  if (msg && Object.prototype.hasOwnProperty.call(BRIDGE_STATUS_MESSAGES, msg)) {
    return BRIDGE_STATUS_MESSAGES[msg]
  }
  if (statusObj.last_ok) {
    return statusObj.reboot_required || rc === 8
      ? '操作完成，重启手表后生效'
      : '操作成功'
  }
  if (statusObj.last_ok === false || msg) {
    return '操作失败，请重试'
  }
  return ''
}



/* --------------------------------------------------------------------------
 * Incremental Firmware OTA helpers (eSIM / BT-net -> /data/ota/ota.zip)
 * -------------------------------------------------------------------------- */

export function buildOtaManifestCandidates(prefs) {
  const cfg = prefs || {}
  const mode = cfg.sourceMode || 'auto'
  const cnProxyBase = normalizeBaseUrl(cfg.cnProxyBase || DEFAULT_CN_PROXY_BASE)
  const pagesBase = normalizeBaseUrl(cfg.pagesBase || DEFAULT_PAGES_BASE)
  const customManifest = String(cfg.customManifestUrl || '').trim()

  const cnProxyItem = cnProxyBase
    ? { source: 'cn_proxy', label: '国内反代', baseUrl: cnProxyBase, url: `${cnProxyBase}/ota/manifest.json` }
    : null
  const pagesItem = pagesBase
    ? { source: 'pages', label: 'CF Pages', baseUrl: pagesBase, url: `${pagesBase}/ota/manifest.json` }
    : null

  if (mode === 'cn_proxy') return cnProxyItem ? [cnProxyItem] : []
  if (mode === 'pages') return pagesItem ? [pagesItem] : []
  if (mode === 'custom') {
    const out = []
    if (customManifest) {
      const base = normalizeBaseUrl(customManifest.replace(/\/[^/]*$/, ''))
      if (base) {
        out.push({ source: 'custom', label: '自定义', baseUrl: base, url: `${base}/ota/manifest.json` })
      }
    }
    if (cnProxyItem) out.push(cnProxyItem)
    if (pagesItem) out.push(pagesItem)
    return out
  }

  const out = []
  if (cnProxyItem) out.push(cnProxyItem)
  if (pagesItem) out.push(pagesItem)
  return out
}

export function parseOtaManifest(rawTextOrObj) {
  let data = rawTextOrObj
  if (typeof rawTextOrObj === 'string') {
    data = JSON.parse(rawTextOrObj)
  }
  if (!data || typeof data !== 'object' || !Array.isArray(data.packages)) {
    throw new Error('Invalid OTA manifest: missing packages array')
  }
  const releaseTag = String(data.release_tag || '').trim()
  if (!releaseTag) {
    throw new Error('Invalid OTA manifest: missing release_tag')
  }
  const packages = []
  for (let i = 0; i < data.packages.length; i++) {
    const pkg = data.packages[i]
    if (!pkg || typeof pkg !== 'object') continue
    const name = String(pkg.name || '').trim()
    const sha256 = String(pkg.sha256 || '').trim().toLowerCase()
    const size = Number(pkg.size || 0)
    const variant = String(pkg.variant || '').trim()
    if (!name || !name.endsWith('.zip') || !SHA256_RE.test(sha256) || !Number.isFinite(size) || size <= 0) {
      continue
    }
    const compat = Array.isArray(pkg.compatible_from_tags)
      ? pkg.compatible_from_tags.map((t) => String(t || '').trim()).filter(Boolean)
      : []
    packages.push({
      name,
      variant,
      mode: String(pkg.mode || 'slim').trim(),
      size,
      sha256,
      pages_url: String(pkg.pages_url || '').trim(),
      github_url: String(pkg.github_url || '').trim(),
      compatible_from_tags: compat,
      code_base_tag: String(pkg.code_base_tag || '').trim(),
      resource_base_tag: String(pkg.resource_base_tag || '').trim(),
    })
  }
  return {
    schema: Number(data.schema || 1),
    release_tag: releaseTag,
    max_file_bytes: Number(data.max_file_bytes || MAX_OTA_BYTES),
    packages,
  }
}

export function findMatchingOtaPackage(otaManifest, fwTag, fwVariant) {
  const tag = String(fwTag || '').trim()
  const variant = String(fwVariant || '').trim()
  if (!tag || !variant) {
    return { status: 'unknown_local', reason: '未检测到本地固件版本标记，请用全量包升级一次' }
  }
  if (!otaManifest || !otaManifest.release_tag) {
    return { status: 'invalid_manifest', reason: 'OTA 清单无效' }
  }
  if (otaManifest.release_tag === tag) {
    return { status: 'up_to_date', releaseTag: otaManifest.release_tag }
  }
  const pkgs = Array.isArray(otaManifest.packages) ? otaManifest.packages : []
  const variantPkg = pkgs.find((p) => p.variant === variant && p.size > 0 && p.size < MAX_OTA_BYTES)
  if (!variantPkg) {
    return {
      status: 'no_package',
      releaseTag: otaManifest.release_tag,
      reason: `云端暂无 ${variant} 增量包（可能超 25 MB，请用全量包）`,
    }
  }
  if (!variantPkg.compatible_from_tags.includes(tag)) {
    return {
      status: 'incompatible',
      releaseTag: otaManifest.release_tag,
      pkg: variantPkg,
      reason: `当前 ${tag} 不在增量基线内，请用全量包升级至 ${otaManifest.release_tag}`,
    }
  }
  return {
    status: 'available',
    releaseTag: otaManifest.release_tag,
    pkg: variantPkg,
  }
}

export function resolveOtaPackageUrls(pkg, activeCandidate, prefs) {
  const cfg = prefs || {}
  const cnProxyBase = normalizeBaseUrl(cfg.cnProxyBase || DEFAULT_CN_PROXY_BASE)
  const pagesBase = normalizeBaseUrl(cfg.pagesBase || DEFAULT_PAGES_BASE)
  const urls = []
  const addUnique = (source, label, url) => {
    const clean = String(url || '').trim()
    if (!clean) return
    if (!urls.some((u) => u.url === clean)) {
      urls.push({ source, label, url: clean })
    }
  }

  const relPath = pkg && pkg.name ? `ota/${pkg.name}` : ''
  const cnProxyUrl = relPath && cnProxyBase ? `${cnProxyBase}/${relPath}` : ''
  const pagesUrl = (pkg && pkg.pages_url) ? pkg.pages_url : (relPath && pagesBase ? `${pagesBase}/${relPath}` : '')
  const ghUrl = (pkg && pkg.github_url) ? pkg.github_url : ''

  if (activeCandidate && activeCandidate.source === 'custom' && relPath && activeCandidate.baseUrl) {
    addUnique('custom', '自定义', `${activeCandidate.baseUrl}/${relPath}`)
  }

  const activeSrc = (activeCandidate && activeCandidate.source) || cfg.sourceMode || 'auto'
  if (activeSrc === 'github') {
    addUnique('github', 'GitHub', ghUrl)
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
    addUnique('pages', 'CF Pages', pagesUrl)
  } else if (activeSrc === 'pages') {
    addUnique('pages', 'CF Pages', pagesUrl)
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
    addUnique('github', 'GitHub', ghUrl)
  } else {
    addUnique('cn_proxy', '国内反代', cnProxyUrl)
    addUnique('pages', 'CF Pages', pagesUrl)
    addUnique('github', 'GitHub', ghUrl)
  }
  return urls
}

export function buildOtaStageCommand(pkg, reqId = 'ota1', filename = 'ota_stage.zip') {
  const cleanReq = String(reqId || '').trim()
  if (!/^[a-zA-Z0-9][a-zA-Z0-9._-]{0,22}$/.test(cleanReq)) {
    throw new Error('Invalid OTA reqId')
  }
  if (!pkg || !SHA256_RE.test(String(pkg.sha256 || '').trim())) {
    throw new Error('Invalid OTA sha256')
  }
  const size = Number(pkg.size || 0)
  if (!Number.isInteger(size) || size <= 0 || size > MAX_OTA_BYTES) {
    throw new Error('Invalid OTA size')
  }
  const cleanName = String(filename || '').trim()
  if (!/^[a-zA-Z0-9][a-zA-Z0-9._-]{0,88}\.zip$/.test(cleanName) || cleanName.includes('..')) {
    throw new Error('Invalid OTA stage filename')
  }
  return `ota_stage ${cleanReq} ${String(pkg.sha256).trim().toLowerCase()} ${size} ${cleanName}\n`
}

export function buildOtaClearCommand() {
  return 'ota_clear\n'
}
