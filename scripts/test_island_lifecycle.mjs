import test from 'node:test'
import assert from 'node:assert/strict'
import { readFileSync } from 'node:fs'
import vm from 'node:vm'

const read = path => readFileSync(new URL('../' + path, import.meta.url), 'utf8')
const sdk = read('canopus/modules/o65m-core-o65m/quickapp_sdk/o65m_core_sdk.js')
const apps = ['canopus_store', 'debug_quickapp', 'hrv_quickapp']

function client() {
  const files = new Map()
  const commands = []
  let now = 1800000000000
  const env = {
    file: {
      writeText({ uri, text, success }) {
        files.set(uri, text)
        if (uri.endsWith('notify_cmd.json')) commands.push(JSON.parse(text))
        success()
      },
      readText({ uri, success, fail }) {
        if (files.has(uri)) success({ text: files.get(uri) })
        else fail()
      },
      delete({ uri, success, fail }) { files.delete(uri) ? success() : fail() }
    },
    Date: { now: () => now },
    setTimeout(fn, delay) {
      const tick = Math.floor(now / 4000)
      now += delay
      if (tick !== Math.floor(now / 4000)) {
        const cmd = commands.at(-1)
        files.set('internal://files/notify_status.json', JSON.stringify({ ok: true, seq: cmd.seq }))
      }
      setImmediate(fn)
    }
  }
  vm.runInNewContext(sdk.replace("import file from '@system.file'", '')
    .replace('export class', 'class').replace('export const o65mCore', 'this.core')
    .replace('export default O65mCoreClient', ''), env)
  return { core: env.core, files, commands, advance: sec => { now += sec * 1000 } }
}

function page(app, env) {
  const script = read(app + '/src/pages/index/index.ux').split('<script>')[1].split('</script>')[0]
  assert.equal(script.match(/\bonHide\s*\(/g).length, 1)
  env.o65mCore.cancelPageEffects = () => {}
  vm.runInNewContext(script.replace(/^import [^']*'[^']+'\s*$/gm, '')
    .replace('export default', 'this.page ='), env)
  return Object.assign(env.page, env.page.private)
}

test('all preinstalled clients use the same SDK and wait for a full scan', async () => {
  for (const app of apps) assert.equal(read(app + '/src/common/o65m_core_sdk.js'), sdk)
  const { core, commands } = client()
  assert.ok((await core.probe()).ok)
  assert.ok((await core.triggerMotionDemo()).ok)
  await core.requestBackground({ mode: 'hosted', ttlSec: 60 })
  assert.equal(commands[2].endAt, 1800000068)
})

test('hiding a page cancels queued foreground effects without cancelling hosted work', async () => {
  const { core, commands } = client()
  const shot = core.captureGlass()
  const hosted = core.requestBackground({ id: 'timer', mode: 'hosted' })
  core.cancelPageEffects()
  assert.equal((await shot).error, 'hidden')
  assert.ok((await hosted).ok)
  assert.deepEqual(commands.map(c => c.op), ['bg_lease'])
})

test('only one action consumer launches a page, no self-push or stale route', async () => {
  const { core, files } = client()
  const pushes = []
  const router = { push: ({ uri }) => pushes.push(uri) }
  const set = (uri, clickedAt = 1800000000) => files.set('internal://files/notify_action.json',
    JSON.stringify({ uri, clickedAt, params: { cmd: 'stop' } }))
  set('pages/index')
  assert.equal((await core.consumePendingAction(router)).params.cmd, 'stop')
  set('pages/history')
  await Promise.all([core.consumePendingAction(router), core.consumePendingAction(router)])
  set('pages/history', 1799999900)
  assert.equal(await core.consumePendingAction(router), null)
  assert.deepEqual(pushes, ['pages/history'])
})

test('snapshot write and restore are ordered, one-shot and expire at the boundary', async () => {
  const { core, advance } = client()
  const write = core.saveTombstone({ busyId: 'item' })
  assert.equal((await core.restoreTombstone({ consume: true })).state.busyId, 'item')
  await write
  assert.equal(await core.restoreTombstone(), null)
  await core.saveTombstone({}, { ttlSec: 60 })
  advance(60)
  assert.equal(await core.restoreTombstone(), null)
})

test('store onHide stops both timers and saves the actual bridge transaction', () => {
  const cleared = []
  let saved
  const p = page('canopus_store', {
    o65mCore: { saveTombstone: (state, opts) => { saved = { state, opts } } },
    clearInterval: id => cleared.push(id), clearTimeout: id => cleared.push(id)
  })
  Object.assign(p, { busyId: 'core', awaitingResult: true, pollTimer: 10, probeTimer: 11 })
  p.onHide()
  assert.equal(saved.state.busyId, 'core')
  assert.ok(saved.opts.pinIsland)
  assert.deepEqual(cleared, [10, 11])
  p.waitForBridgeResult({ id: 'core' })
  assert.equal(p.pollTimer, null)
})

test('debug stop waits for confirmation, does not reacquire, and snapshots on hide', async () => {
  let saved
  let state = 'connected'
  let action = { id: 'dbg_conn', action: 'secondary', params: { cmd: 'sleep' } }
  const p = page('debug_quickapp', {
    DEFAULT_OCT3: 1, DEFAULT_OCT4: 2, DEBUG_STAGE_PORT: 0, DEBUG_TCP_PORT: 0, router: {},
    o65mCore: {
      consumePendingAction() { const act = action; action = null; return act },
      saveTombstone(s) { saved = s }
    },
    parseDebugStatus: () => ({ state }), formatDebugStateLabel: s => s,
    file: { readText({ fail }) { fail() }, writeText({ text, success }) {
      assert.equal(text, 'sleep\n')
      success()
    } },
    setTimeout: () => 1, clearTimeout() {}, clearInterval() {}
  })
  p.pageVisible = true
  await p.checkAgentStatus()
  assert.ok(p.sleepPending && p.isAwake)
  state = 'standby'
  await p.checkAgentStatus()
  assert.ok(!p.sleepPending && !p.isAwake)
  p.onHide()
  assert.equal(saved.oct4, 2)
  assert.equal(p.cmdCheckTimer, null)
})

test('manual stop on cold launch reads live state first, ignores auto runs and late reads', async () => {
  const sent = []
  const keep = []
  let done
  const p = page('hrv_quickapp', {
    router: {}, brightness: { setKeepScreenOn: ({ keepScreenOn }) => keep.push(keepScreenOn) },
    o65mCore: {
      consumePendingAction: () => ({ id: 'hrv_60s', action: 'secondary', params: { cmd: 'stop' } }),
      requestBackground() { assert.fail('must not recreate the countdown while stopping') }, endLive() {}
    }, clearInterval() {}, clearTimeout() {}
  })
  p.pageVisible = true
  p.$app = { readLive: cb => { done = cb }, sendCmd: cmd => sent.push(cmd) }
  await p.pollNow()
  done({ run: true, st: 'manual_run' })
  await p.pollNow()
  done({ run: true, st: 'auto_run' })
  await p.pollNow()
  p.onHide()
  done({ run: true, st: 'manual_run' })
  assert.deepEqual(sent, ['stop'])
  assert.equal(keep.at(-1), false)
})

test('captureGlass returns clean internal://files URI without query string and alternates ping-pong slots', async () => {
  const { core, commands } = client()
  const a = await core.captureGlass({ out: 'store_glass.png' })
  const b = await core.captureGlass({ out: 'store_glass.png' })
  assert.ok(a.ok && b.ok)
  assert.equal(a.uri.includes('?'), false)
  assert.equal(b.uri.includes('?'), false)
  assert.notEqual(a.uri, b.uri)
  assert.equal(a.uri, `internal://files/${commands[0].out}`)
  assert.equal(b.uri, `internal://files/${commands[1].out}`)
})

test('captureGlass validates generated PNG via file.get and falls back on missing or truncated files', async () => {
  const { core, files, commands } = client()
  const envFile = {
    get: ({ uri, success, fail }) => {
      if (!files.has(uri)) return fail()
      const content = files.get(uri)
      success({ length: content.length })
    }
  }
  const sdkCode = sdk.replace("import file from '@system.file'", '')
    .replace('export class', 'class').replace('export const o65mCore', 'this.core')
    .replace('export default O65mCoreClient', '')
  let now = 1800000000000
  const env = {
    file: {
      writeText({ uri, text, success }) {
        files.set(uri, text)
        if (uri.endsWith('notify_cmd.json')) commands.push(JSON.parse(text))
        success()
      },
      readText({ uri, success, fail }) {
        if (files.has(uri)) success({ text: files.get(uri) })
        else fail()
      },
      delete({ uri, success, fail }) { files.delete(uri) ? success() : fail() },
      get: envFile.get
    },
    Date: { now: () => now },
    setTimeout(fn, delay) {
      const tick = Math.floor(now / 4000)
      now += delay
      if (tick !== Math.floor(now / 4000)) {
        const cmd = commands.at(-1)
        files.set('internal://files/notify_status.json', JSON.stringify({ ok: true, seq: cmd.seq }))
      }
      setImmediate(fn)
    }
  }
  vm.runInNewContext(sdkCode, env)
  // Missing file -> fallback
  const miss = await env.core.captureGlass({ out: 'store_glass.png' })
  assert.equal(miss.ok, false)
  assert.equal(miss.uri, '')
  assert.equal(miss.error, 'glass_file_invalid')
  // Too-small/truncated file -> fallback
  files.set('internal://files/store_glass_0.png', 'short')
  const trunc = await env.core.captureGlass({ out: 'store_glass.png' })
  assert.equal(trunc.ok, false)
  assert.equal(trunc.uri, '')
  assert.equal(trunc.error, 'glass_file_invalid')
  // Valid non-empty PNG size (>= 68 B) -> ok
  files.set('internal://files/store_glass_1.png', 'x'.repeat(128))
  const ok = await env.core.captureGlass({ out: 'store_glass.png' })
  assert.equal(ok.ok, true)
  assert.equal(ok.uri, 'internal://files/store_glass_1.png')
  void core
})
