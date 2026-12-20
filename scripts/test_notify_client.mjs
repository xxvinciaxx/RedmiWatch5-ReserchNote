import test from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import vm from 'node:vm'

const source = readFileSync(new URL('../canopus/modules/o65m-core-o65m/quickapp_sdk/notify_client.js', import.meta.url), 'utf8')
  .replace("import file from '@system.file'", '')
  .replace('export default class NotifyClient', 'this.NotifyClient = class NotifyClient')

// Advance a virtual foreground clock. One file holds the most recent command.
function bridge({ priorSeq = 0, failOnce = false, stray = false, offline = false } = {}) {
  let ms = 0
  let pending
  let status = { ok: true, seq: priorSeq }
  const consumed = []
  const file = {
    writeText({ text, success, fail }) {
      if (failOnce) {
        failOnce = false
        fail('busy', 4)
        return
      }
      pending = JSON.parse(text)
      if (stray) status = { ok: true, seq: pending.seq + 1, op: 'other' }
      success()
    },
    readText({ uri, success, fail }) {
      const data = uri.endsWith('status.json') ? status : pending
      if (!data || offline) return fail('missing', 1)
      success({ text: JSON.stringify(data) })
    }
  }
  const sandbox = {
    file,
    Date: { now: () => 1800000000000 + ms },
    setTimeout(fn, delay) {
      setImmediate(() => {
        const tick = Math.floor(ms / 4000)
        ms += delay
        if (!offline && pending && tick !== Math.floor(ms / 4000)) {
          status = { ok: true, seq: pending.seq, op: pending.op }
          consumed.push(pending)
          pending = null
        }
        fn()
      })
    }
  }
  vm.runInNewContext(source, sandbox)
  return { Client: sandbox.NotifyClient, consumed }
}

test('waits through the next 4s scan and rejects a mismatched ACK', async () => {
  const { Client, consumed } = bridge({ stray: true })
  const ack = await new Client().probe()
  assert.equal(ack.op, 'probe')
  assert.equal(ack.seq, consumed[0].seq)
})

test('serializes multiple clients and continues the on-disk sequence after a restart', async () => {
  const { Client, consumed } = bridge({ priorSeq: 1900000000 })
  const first = new Client()
  const second = new Client()
  const results = await Promise.all([first.probe(), second.cancel('a'), first.endLive('b')])
  assert.deepEqual(consumed.map(c => c.op), ['probe', 'cancel', 'live_end'])
  assert.deepEqual(results.map(r => r.seq), [1900000001, 1900000002, 1900000003])
})

test('a rejected write does not block the next request', async () => {
  const { Client } = bridge({ failOnce: true })
  const client = new Client()
  await assert.rejects(client.probe())
  assert.equal((await client.probe()).ok, true)
})

test('offline timeouts stay bounded', async () => {
  const { Client } = bridge({ offline: true })
  assert.equal((await new Client().probe()).error, 'offline')
})
