import assert from 'node:assert/strict'
import test from 'node:test'
import { sha256Hex } from '../src/common/sha256.js'
import {
  DEFAULT_CN_PROXY_BASE,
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
  isSafeMassFilename,
  buildMassInstallCommand,
  describeBridgeResult,
  MAX_OTA_BYTES,
  buildOtaManifestCandidates,
  parseOtaManifest,
  findMatchingOtaPackage,
  resolveOtaPackageUrls,
  buildOtaStageCommand,
  buildOtaClearCommand,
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

test('buildManifestCandidates orders CN proxy primary then CF Pages and GitHub fallback', () => {
  const autoList = buildManifestCandidates({ sourceMode: 'auto' })
  assert.equal(autoList.length, 3)
  assert.equal(autoList[0].source, 'cn_proxy')
  assert.equal(autoList[0].url, `${DEFAULT_CN_PROXY_BASE}/manifest.json`)
  assert.equal(autoList[1].source, 'pages')
  assert.equal(autoList[1].url, `${DEFAULT_PAGES_BASE}/manifest.json`)
  assert.equal(autoList[2].source, 'github')
  assert.equal(autoList[2].url, `${DEFAULT_GITHUB_RELEASE_BASE}/canopus_manifest.json`)

  const cnOnly = buildManifestCandidates({ sourceMode: 'cn_proxy' })
  assert.equal(cnOnly.length, 1)
  assert.equal(cnOnly[0].source, 'cn_proxy')
  assert.equal(cnOnly[0].url, `${DEFAULT_CN_PROXY_BASE}/manifest.json`)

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

  const fromCnProxy = resolveModuleUrl(mod, { source: 'cn_proxy' }, { sourceMode: 'auto' })
  assert.equal(fromCnProxy.length, 3)
  assert.equal(fromCnProxy[0].source, 'cn_proxy')
  assert.equal(fromCnProxy[0].url, `${DEFAULT_CN_PROXY_BASE}/modules/scrollbar-1.1.0.canopus`)
  assert.equal(fromCnProxy[1].source, 'pages')
  assert.equal(fromCnProxy[2].source, 'github')

  const fromPages = resolveModuleUrl(mod, { source: 'pages' }, { sourceMode: 'auto' })
  assert.equal(fromPages.length, 3)
  assert.equal(fromPages[0].source, 'pages')
  assert.equal(fromPages[1].source, 'cn_proxy')
  assert.equal(fromPages[2].source, 'github')

  const fromGithub = resolveModuleUrl(mod, { source: 'github' }, { sourceMode: 'auto' })
  assert.equal(fromGithub.length, 3)
  assert.equal(fromGithub[0].source, 'github')
  assert.equal(fromGithub[1].source, 'cn_proxy')
  assert.equal(fromGithub[2].source, 'pages')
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

test('isSafeMassFilename and buildMassInstallCommand match bridge rules', () => {
  assert.equal(isSafeMassFilename('o65m_core-1.2.0.tar'), true)
  assert.equal(isSafeMassFilename('bundle_A1.mass'), true)
  assert.equal(isSafeMassFilename('a'.repeat(95)), true)

  assert.equal(isSafeMassFilename(''), false)
  assert.equal(isSafeMassFilename('a'.repeat(96)), false)
  assert.equal(isSafeMassFilename('.hidden'), false)
  assert.equal(isSafeMassFilename('-flag'), false)
  assert.equal(isSafeMassFilename('dir/bundle.tar'), false)
  assert.equal(isSafeMassFilename('dir\\bundle.tar'), false)
  assert.equal(isSafeMassFilename('a..b.tar'), false)
  assert.equal(isSafeMassFilename('../evil.tar'), false)
  assert.equal(isSafeMassFilename('bundle.tar.part'), false)
  assert.equal(isSafeMassFilename('bundle.tar.tmp'), false)
  assert.equal(isSafeMassFilename('bad space.tar'), false)
  assert.equal(isSafeMassFilename('bad;cmd'), false)

  assert.equal(buildMassInstallCommand('o65m_core-1.2.0.tar'), 'mass_install o65m_core-1.2.0.tar\n')
  assert.equal(buildMassInstallCommand('  demo.tar  '), 'mass_install demo.tar\n')

  assert.throws(() => buildMassInstallCommand('../evil.tar'))
  assert.throws(() => buildMassInstallCommand('demo.tar.part'))
  assert.throws(() => buildMassInstallCommand('demo.tar.tmp'))
  assert.throws(() => buildMassInstallCommand('a'.repeat(96)))
})

test('describeBridgeResult translates crash quarantine (-28) and bridge statuses cleanly', () => {
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: -28, last_msg: 'cpc_activate_err' }),
    '上次加载崩溃已自动隔离停用，请更新或卸载该模块'
  )
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: '-28', last_msg: '' }),
    '上次加载崩溃已自动隔离停用，请更新或卸载该模块'
  )
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: -17, last_msg: 'mass_unpack_failed' }),
    '离线包校验或解包失败，请检查文件完整性'
  )
  assert.equal(
    describeBridgeResult({ last_ok: true, last_rc: 5, last_msg: 'mass_installed' }),
    '离线包已安装并激活'
  )
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: -33, last_msg: 'mass_stage_failed' }),
    '离线包写入暂存区失败，请检查存储空间'
  )
  assert.equal(
    describeBridgeResult({ last_ok: true, last_rc: 8, last_msg: 'disabled_reboot' }),
    '已禁用，常驻模块重启手表后生效'
  )
  assert.equal(
    describeBridgeResult({ last_ok: true, last_rc: 8, last_msg: 'removed_reboot' }),
    '已标记卸载，常驻模块重启手表后生效'
  )
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: -1, last_msg: 'invalid_cmd' }),
    '指令无效或文件名不合规'
  )
  assert.equal(
    describeBridgeResult({ last_ok: true, last_rc: 8, last_msg: 'unknown_ok' }),
    '操作完成，重启手表后生效'
  )
  assert.equal(
    describeBridgeResult({ last_ok: false, last_rc: -99, last_msg: 'unknown_err' }),
    '操作失败，请重试'
  )
  assert.equal(describeBridgeResult(null), '')
  assert.equal(describeBridgeResult({}), '')
})



test('buildOtaManifestCandidates prioritizes CN proxy then CF Pages in auto mode', () => {
  const cands = buildOtaManifestCandidates({ sourceMode: 'auto' })
  assert.equal(cands.length, 2)
  assert.equal(cands[0].url, 'https://store-cf.luomu-theend.xyz/ota/manifest.json')
  assert.equal(cands[1].url, 'https://canopus-store-o65m.pages.dev/ota/manifest.json')

  const pagesOnly = buildOtaManifestCandidates({ sourceMode: 'pages' })
  assert.equal(pagesOnly.length, 1)
  assert.equal(pagesOnly[0].source, 'pages')
})

test('parseOtaManifest and findMatchingOtaPackage validate version & variant baselines', () => {
  const digest = 'a'.repeat(64)
  const manifest = parseOtaManifest({
    schema: 1,
    release_tag: 'v2.1.0',
    packages: [
      {
        name: '3.110.078_o65m_os4_code_slim.zip',
        variant: 'os4',
        mode: 'slim',
        size: 3145728,
        sha256: digest,
        pages_url: 'https://canopus-store-o65m.pages.dev/ota/3.110.078_o65m_os4_code_slim.zip',
        github_url: 'https://github.com/xxvinciaxx/o65m-hyperos4-hybrid/releases/download/v2.1.0/3.110.078_o65m_os4_code_slim.zip',
        compatible_from_tags: ['v2.0.9'],
      },
    ],
  })

  const avail = findMatchingOtaPackage(manifest, 'v2.0.9', 'os4')
  assert.equal(avail.status, 'available')
  assert.equal(avail.pkg.size, 3145728)

  const upToDate = findMatchingOtaPackage(manifest, 'v2.1.0', 'os4')
  assert.equal(upToDate.status, 'up_to_date')

  const incompat = findMatchingOtaPackage(manifest, 'v2.0.1', 'os4')
  assert.equal(incompat.status, 'incompatible')

  const missingVar = findMatchingOtaPackage(manifest, 'v2.0.9', 'os4_private')
  assert.equal(missingVar.status, 'no_package')

  const unknownLocal = findMatchingOtaPackage(manifest, '', '')
  assert.equal(unknownLocal.status, 'unknown_local')

  const urls = resolveOtaPackageUrls(avail.pkg, { source: 'cn_proxy' }, { sourceMode: 'auto' })
  assert.equal(urls[0].url, 'https://store-cf.luomu-theend.xyz/ota/3.110.078_o65m_os4_code_slim.zip')
  assert.equal(urls[1].source, 'pages')
  assert.equal(urls[2].source, 'github')

  assert.equal(
    buildOtaStageCommand(avail.pkg, 'ota42'),
    `ota_stage ota42 ${digest} 3145728 ota_stage.zip\n`
  )
  assert.equal(buildOtaClearCommand(), 'ota_clear\n')
  assert.throws(() => buildOtaStageCommand({ sha256: digest, size: MAX_OTA_BYTES + 1 }))
})
