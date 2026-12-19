import test from 'node:test'
import assert from 'node:assert/strict'
import {
  formatHostIp,
  formatStageUrl,
  formatDefaultTarget,
  decodeBase64ToBytes,
  validateDebugBundle,
  parseDebugStatus,
  formatDebugStateLabel,
} from '../src/common/debug_core.js'

test('formats LAN IP, staging URL, and reverse-TCP target', () => {
  assert.equal(formatHostIp(1, 124), '192.168.1.124')
  assert.equal(formatStageUrl(31, 42), 'http://192.168.31.42:9998/debug/bundle')
  assert.equal(formatDefaultTarget(31, 42), '192.168.31.42:9999')
})

test('decodes base64 payloads accurately', () => {
  const wasmHeader = Uint8Array.from([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00])
  const b64 = Buffer.from(wasmHeader).toString('base64')
  const decoded = decodeBase64ToBytes(b64)
  assert.deepEqual(Array.from(decoded), Array.from(wasmHeader))
})

test('validates debug bundle fields and WASM magic', () => {
  const goodWasm = Buffer.from([0x00, 0x61, 0x73, 0x6d, 0x01, 0x00, 0x00, 0x00]).toString('base64')
  const okRes = validateDebugBundle({ bootSh: 'echo hi\n', wasmB64: goodWasm })
  assert.equal(okRes.ok, true)
  assert.equal(okRes.bytes.length, 8)

  assert.equal(validateDebugBundle({ bootSh: '', wasmB64: goodWasm }).ok, false)
  assert.equal(
    validateDebugBundle({ bootSh: 'echo hi\n', wasmB64: Buffer.from('notwasm!!').toString('base64') }).ok,
    false
  )
})

test('parseDebugStatus handles standby, connecting, connected, and invalid payloads', () => {
  assert.deepEqual(
    parseDebugStatus('{"state":"standby","target":"192.168.1.124:9999","fails":0,"auto":0}\n'),
    { state: 'standby', target: '192.168.1.124:9999', fails: 0, auto: false }
  )
  assert.deepEqual(
    parseDebugStatus('{"state":"connected","target":"192.168.1.10:9999","fails":0,"auto":1}'),
    { state: 'connected', target: '192.168.1.10:9999', fails: 0, auto: true }
  )
  assert.equal(parseDebugStatus('').state, 'unknown')
  assert.equal(parseDebugStatus('not-json').state, 'unknown')
  assert.equal(formatDebugStateLabel('standby'), '休眠中')
  assert.equal(formatDebugStateLabel('connecting'), '连接中')
  assert.equal(formatDebugStateLabel('connected'), '已连接')
  assert.equal(formatDebugStateLabel('unknown'), '待命')
})
