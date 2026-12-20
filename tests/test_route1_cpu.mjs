// Execute the linked hook in om-emu's CPU core, not a model of our assembly.
// Synthetic RAM and three stubbed fileif calls; no camera peripherals or files.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { R, PC, SP, A0, resetCpu, step } from '../../om-emu/emu/src/core/cpu.mjs';
import * as m from '../../om-emu/emu/src/core/mem.mjs';

const read = name => readFileSync(new URL(`../build/route1/${name}`, import.meta.url));
const sym = Object.fromEntries(read('symbols.txt').toString().trim().split(/\r?\n/).map(line => {
  const [va, , name] = line.split(/\s+/);
  return [name, parseInt(va, 16)];
}));
const hook = 0x60c9dfef, base = 0x60000000;
const handles = [0x623dbe00, 0x623ca400, 0x623d3100];
const addr = va => m.DRAM_OFF + va - base;
const bytes = (va, size) => Buffer.from(m.buf, addr(va), size);
const put = (va, data) => data.copy(bytes(va, data.length));
const frame = [0x110, 0x111, 0x112, 0x113, handles[0], 0x115, 0x116, 0x117, 0x60100000];

function run({count = 2, queue = 0x623d3300, badType = false, right = handles[2],
              mask = 15, fail = '', repeat = false, ids = [3,1,2]} = {}) {
  m.initMemory(48 << 20);
  m.addRegion({base, kind: m.K_RAM, off: m.DRAM_OFF, size: 48 << 20});
  resetCpu(5000);
  put(sym.dp_exe_dump, read('text.bin'));
  put(hook, read('hook_mes.bin'));
  m.st32(sym.QUEUE, queue);
  m.st32(sym.DISPLAY, 0xdeadbeef);
  m.st16(sym.COUNT, count);
  if (mask & 1) {
    m.st32(queue, 0x11111111); // a stale output, not the one being submitted
    m.st32(queue + 4, handles[1]);
    m.st32(queue + 8, right);
  }
  for (const [i, ptr] of handles.entries()) {
    bytes(ptr, 80).fill(50 + i);
    m.st32(ptr, badType && i === 1 ? 0 : sym.TAKE_VT);
    m.st32(ptr + 16, ids[i]);
    const entry = 0x62a75c34 + 32 * ids[i];
    m.st32(entry, 0xfefe0000 | [4,1,5][i]);
    m.st32(entry + 20, 0xbadc0000 + i); // deliberately unmapped
    m.st32(ptr + 20, 0x62b66d00);
  }
  // RET masks and stack sizes are those of v0.16's original fileif call sites.
  put(sym.fileif_wfopen, Buffer.from([0xdf, 0xf0, 36]));
  put(sym.fileif_fwrite, Buffer.from([0xdf, 0xf0, 24]));
  put(sym.fileif_fclose, Buffer.from([0xdf, 0xb0, 16]));
  const before = Buffer.from(bytes(0x623c0000, 0x20000));
  const calls = [];
  let record;
  for (let round = 0; round < (repeat ? 2 : 1); round++) {
    R.set(frame);
    R[PC] = hook;
    for (let i = 0; R[PC] !== sym.exe_back; i++) {
      assert(i < 1200, 'hook did not return');
      if (R[PC] === sym.fileif_wfopen) {
        calls.push('open');
        assert.equal(bytes(R[A0], 28).toString('utf16le'), 'C:\\DIPT31.BIN\0');
        assert.equal(bytes(R[A0+1], 4).toString('utf16le'), 'w\0');
        R[A0] = fail === 'open' ? 0 : 0x1234;
      } else if (R[PC] === sym.fileif_fwrite) {
        calls.push('write');
        assert.equal(R[A0+1], 0x1234);
        assert.equal(R[0], 1);
        assert.equal(R[1], 312);
        record = Buffer.from(bytes(R[A0], R[1]));
        R[0] = fail === 'short' ? 100 : 312;
        R[A0] = 0;
      } else if (R[PC] === sym.fileif_fclose) {
        calls.push('close');
        assert.equal(R[A0], 0x1234);
        R[0] = fail === 'close' ? -1 : 0;
      }
      step();
    }
    const expected = [...frame];
    expected[A0+1] = queue | 0; // the only displaced instruction loads a1
    assert.deepEqual([...R.slice(0, SP+1)], expected);
  }
  assert.deepEqual(bytes(0x623c0000, 0x20000), before);
  assert.deepEqual(calls, count !== 2 ? [] : fail === 'open' ? ['open'] : ['open','write','close']);
  assert.equal(m.ld32(sym.dp_once), count !== 2 ? 0 : fail ? 1 : 2);
  if (!record) return;
  const fields = Array.from({length: 12}, (_, i) => record.readUInt32LE(i * 4));
  assert.deepEqual(fields, [0x54504944, 0x001f0000, 312, mask, handles[0], queue, 2,
    mask & 1 ? handles[1] : 0, mask & 1 ? right : 0, 0xdeadbeef, hook, 0]);
  for (const [i, ptr] of handles.entries()) {
    assert.deepEqual(record.subarray(48+i*80, 128+i*80), mask & (2 << i) ? bytes(ptr,80) : Buffer.alloc(80));
    const flags = (mask & (2 << i)) && ids[i] >= 1 && ids[i] < 233 ? [4,1,5][i] : 0;
    assert.equal(record.readUInt32LE(288+i*8), flags);
    assert.equal(record.readUInt32LE(292+i*8), flags & 4 ? 0xbadc0000 + i : 0);
  }
}

const cases = [{repeat:true}, {count:1}, {count:3}, {queue:0, mask:0}, {queue:0xfffffffc, mask:0},
  {queue:0x623d3301, mask:0}, {badType:true, mask:11}, {right:0x62ffffb4, mask:7},
  {right:0, mask:7}, {ids:[0,233,232]}, ...['open','short','close'].map(fail => ({fail, repeat:true}))];
for (const scenario of cases) run(scenario);
console.log(`[ok] ${cases.length} hook scenarios, CPU only; fileif stubbed`);
