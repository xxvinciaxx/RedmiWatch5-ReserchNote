import assert from 'node:assert/strict'
import test from 'node:test'
import { sha256Hex } from '../src/common/sha256.js'
import {
  DEFAULT_PAGES_BASE,
  DEFAULT_GITHUB_RELEASE_BASE,
  buildManifestCandidates,
  resolveModuleUrl,
  parseManifest,
  coerceToUint8Array,
  formatFetchError,
  verifyModulePayload,
  formatBytes,
  buildInstallCommand,
  isSafeCommandId,
  buildDisableCommand,
  buildRemoveCommand,
} from '../src/common/store_core.js'

test('sha256Hex matches FIPS 180-4 test vectors', () => {
  assert.equal(
    sha256Hex(''),
    'e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855'
  )
  assert.equal(
    sha256Hex('abc'),
    'ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad'
  )
  assert.equal(
    sha256Hex('abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq'),
    '248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1'
  )
  const raw = new Uint8Array([0x43, 0x50, 0x43, 0x32, 0x01, 0x02])
  assert.equal(sha256Hex(raw), sha256Hex(raw.buffer))
})

test('buildManifestCandidates orders Cloudflare Pages primary then GitHub fallback', () => {
  const autoList = buildManifestCandidates({ sourceMode: 'auto' })
  assert.equal(autoList.length, 2)
  assert.equal(autoList[0].source, 'pages')
  assert.equal(autoList[0].url, `${DEFAULT_PAGES_BASE}/manifest.json`)
  assert.equal(autoList[1].source, 'github')
  assert.equal(autoList[1].url, `${DEFAULT_GITHUB_RELEASE_BASE}/canopus_manifest.json`)

  const ghOnly = buildManifestCandidates({ sourceMode: 'github' })
  assert.equal(ghOnly.length, 1)
  assert.equal(ghOnly[0].source, 'github')

  const customList = buildManifestCandidates({
    sourceMode: 'custom',
    customManifestUrl: 'https://mods.example.com/manifest.json',
  })
  assert.equal(customList.length, 2)
  assert.equal(customList[0].source, 'custom')
  assert.equal(customList[1].source, 'github')
})

test('parseManifest filters invalid entries and normalizes valid modules', () => {
  const validSha = sha256Hex('demo-module-bytes')
  const parsed = parseManifest(
    JSON.stringify({
      schema: 1,
      release_tag: 'v1.0.17',
      modules: [
        {
          id: 'cpu_freq',
          title: 'CPU 频率控制',
          version: '1.3.0',
          version_code: 4,
          filename: 'cpu_freq-1.3.0.canopus',
          size: 17,
          sha256: validSha.toUpperCase(),
          pages_path: 'modules/cpu_freq-1.3.0.canopus',
          requires_uiboost: false,
        },
        {
          id: '../bad_path',
          version: '1.0.0',
          sha256: validSha,
        },
        {
          id: 'missing_sha',
          version: '1.0.0',
          sha256: 'not-a-hash',
        },
      ],
    })
  )

  assert.equal(parsed.release_tag, 'v1.0.17')
  assert.equal(parsed.modules.length, 1)
  assert.equal(parsed.modules[0].id, 'cpu_freq')
  assert.equal(parsed.modules[0].sha256, validSha)
})

test('resolveModuleUrl respects active source and includes fallback', () => {
  const mod = {
    id: 'scrollbar',
    version: '1.1.0',
    filename: 'scrollbar-1.1.0.canopus',
    pages_path: 'modules/scrollbar-1.1.0.canopus',
  }

  const fromPages = resolveModuleUrl(mod, { source: 'pages' }, { sourceMode: 'auto' })
  assert.equal(fromPages.length, 2)
  assert.equal(fromPages[0].source, 'pages')
  assert.equal(fromPages[1].source, 'github')

  const fromGithub = resolveModuleUrl(mod, { source: 'github' }, { sourceMode: 'auto' })
  assert.equal(fromGithub.length, 2)
  assert.equal(fromGithub[0].source, 'github')
  assert.equal(fromGithub[1].source, 'pages')
})

test('verifyModulePayload validates SHA-256, size, and rejects tampering', () => {
  const payload = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 8])
  const mod = {
    id: 'scrollbar',
    version: '1.1.0',
    filename: 'scrollbar-1.1.0.canopus',
    size: payload.byteLength,
    sha256: sha256Hex(payload),
  }

  const okRes = verifyModulePayload(payload.buffer, mod)
  assert.equal(okRes.ok, true)
  assert.equal(okRes.size, 8)

  const tampered = new Uint8Array([1, 2, 3, 4, 5, 6, 7, 9])
  const badSha = verifyModulePayload(tampered, mod)
  assert.equal(badSha.ok, false)

  const badSize = verifyModulePayload(new Uint8Array([1, 2, 3]), mod)
  assert.equal(badSize.ok, false)

  assert.equal(formatBytes(1536), '1.5 KB')
  assert.equal(
    buildInstallCommand(mod),
    `install scrollbar 1.1.0 ${mod.sha256} scrollbar-1.1.0.canopus\n`
  )
})

test('coerceToUint8Array handles views, ArrayBuffers, duck-typed buffers, and arrays', () => {
  const src = new Uint8Array([10, 20, 30, 40])
  const dv = new DataView(src.buffer, 1, 2)
  assert.deepEqual(Array.from(coerceToUint8Array(dv)), [20, 30])
  assert.deepEqual(Array.from(coerceToUint8Array({ buffer: src.buffer, byteOffset: 2, byteLength: 2 })), [30, 40])
  assert.deepEqual(Array.from(coerceToUint8Array([1, 2, 3])), [1, 2, 3])
  assert.equal(coerceToUint8Array(null), null)
})

test('formatFetchError translates Vela error codes clearly', () => {
  assert.equal(formatFetchError(204, ''), '请求超时(204)')
  assert.equal(formatFetchError('204', 'timeout'), '请求超时(204)')
  assert.equal(formatFetchError(200, ''), '网络错误(200)')
  assert.equal(formatFetchError(undefined, 'offline'), 'offline')
})

test('disable and remove command builders enforce safe module IDs', () => {
  assert.equal(isSafeCommandId('o65m_core'), true)
  assert.equal(isSafeCommandId('ui-demo-1'), true)
  assert.equal(isSafeCommandId('../evil'), false)
  assert.equal(isSafeCommandId('a/b'), false)
  assert.equal(isSafeCommandId(''), false)
  assert.equal(isSafeCommandId('a'.repeat(32)), false)

  assert.equal(buildDisableCommand('cpu_freq'), 'disable cpu_freq\n')
  assert.equal(buildRemoveCommand('cpu_freq'), 'remove cpu_freq\n')
  assert.equal(buildDisableCommand('  scrollbar  '), 'disable scrollbar\n')

  assert.throws(() => buildDisableCommand('../etc/passwd'))
  assert.throws(() => buildRemoveCommand('foo;rm'))
  assert.throws(() => buildRemoveCommand('BAD_CASE'))
})
