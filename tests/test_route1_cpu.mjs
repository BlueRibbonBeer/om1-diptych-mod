// Execute the linked hook in om-emu's CPU core, not a model of our assembly.
// Synthetic RAM and three stubbed fileif calls; no camera peripherals or files.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { R, PC, SP, A0, resetCpu, step } from '../../om-emu/emu/src/core/cpu.mjs';
import * as m from '../../om-emu/emu/src/core/mem.mjs';

const read = name => readFileSync(new URL(`../build/route1-v34/${name}`, import.meta.url));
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
              mask = 15, fail = '', repeat = false, ids = [3,1,2], flagList = [0x75,0x77,0x77], bayer = [3,1,2],
              block = 0x01ffec00, bits = 7, status = 4, wrongBank = false, wrongClass = false} = {}) {
  m.initMemory(48 << 20);
  m.addRegion({base, kind: m.K_RAM, off: m.DRAM_OFF, size: 48 << 20});
  resetCpu(80000);
  const pool = 0xa31f4e58;
  if (!wrongBank) m.addRegion({base:0xa31f0000, kind:m.K_RAM, off:m.LOW_OFF, size:65536});
  m.st32(0x606c1414, wrongBank ? 0xf0000000 : pool);
  const values = [0xb8000000,block,88,33,0x08000000,55,0];
  const maps = Array.from({length:16}, (_, i) => i === 0 ? bits : 0);
  if (!wrongBank) {
    m.st32(pool, wrongClass ? 1 : 0x606c1b9c);
    [8,12,24,386,388,392,396].forEach((off,i) => {
      if ([24,386,392].includes(off)) m.st16(pool+off,values[i]);
      else m.st32(pool+off,values[i]);
    });
    maps.forEach((value,i) => m.st32(pool+64+i*4,value));
  }
  const eligible = count === 2 && mask === 15 && !wrongClass && !wrongBank && status === 4;
  const sampled = eligible && fail !== 'alloc';
  const length = sampled ? 15784 : 424;
  const expectedPixels = Buffer.alloc(length-424);
  const heap = 0x62400000;
  bytes(heap, 16384).fill(0xcd);
  const spans = [];
  if (sampled) {
    for (const [frame, start] of [0xb8fce200, 0xbafcce00].entries()) {
      const off = m.ROM_OFF + frame * 0x80000;
      const page = Math.floor(start/65536)*65536;
      m.addRegion({base:page, kind:m.K_RAM, off, size:0x80000});
      const area = Buffer.from(m.buf,off,0x80000);
      area.fill(0xab);
      for (let y=0; y<48; y++) {
        const row = Buffer.alloc(160);
        for (let g=0; g<9; g++) {
          for (let k=0; k<5; k++) {
            const a = frame ? 300 + y*32 + g*10 + k*2 : 255;
            row.writeUIntLE(a + ((a+frame)<<12),g*16+k*3,3);
          }
        }
        row.fill(255,144);
        const pos = start-page+y*8576;
        row.copy(area,pos,0,128);
        row.copy(area,pos+4240,128);
        row.copy(expectedPixels,(frame*48+y)*160);
      }
      spans.push([area,Buffer.from(area)]);
    }
  }
  put(sym.om_malloc, Buffer.from([0xdf,0,4]));
  put(sym.om_free, Buffer.from([0xdf,0,4]));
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
    m.st32(entry, (bayer[i]<<16) | flagList[i]);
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
      assert(i < 35000, 'hook did not return');
      if (R[PC] === sym.om_malloc) {
        calls.push('alloc');
        assert.equal(R[0], 16384);
        R[A0] = sampled ? heap : 0;
      } else if (R[PC] === sym.om_free) {
        calls.push('free');
        assert.equal(R[A0],heap);
      } else if (R[PC] === sym.fileif_wfopen) {
        calls.push('open');
        assert.equal(bytes(R[A0], 28).toString('utf16le'), 'C:\\DIPT34.BIN\0');
        assert.equal(bytes(R[A0+1], 4).toString('utf16le'), 'w\0');
        R[A0] = fail === 'open' ? 0 : 0x1234;
      } else if (R[PC] === sym.fileif_fwrite) {
        calls.push('write');
        assert.equal(R[A0+1], 0x1234);
        assert.equal(R[0], 1);
        assert.equal(R[1], length);
        record = Buffer.from(bytes(R[A0], R[1]));
        R[0] = fail === 'short' ? 100 : length;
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
  const io = fail === 'open' ? ['open'] : ['open','write','close'];
  assert.deepEqual(calls, count !== 2 ? [] : [...(eligible ? ['alloc'] : []), ...io, ...(sampled ? ['free'] : [])]);
  assert.equal(m.ld32(sym.dp_once), count !== 2 ? 0 : fail && fail !== 'alloc' ? 1 : 2);
  assert.equal(m.ld32(sym.dp_heap),0);
  assert(bytes(heap+length,16384-length).every(x => x === 0xcd));
  for (const [area, original] of spans) assert.deepEqual(area,original);
  if (!record) return;
  const fields = Array.from({length: 12}, (_, i) => record.readUInt32LE(i * 4));
  assert.deepEqual(fields, [0x54504944, 0x00220000, length, mask, handles[0], queue, 2,
    mask & 1 ? handles[1] : 0, mask & 1 ? right : 0, 0xdeadbeef, hook, 0]);
  for (const [i, ptr] of handles.entries()) {
    assert.deepEqual(record.subarray(48+i*80, 128+i*80), mask & (2 << i) ? bytes(ptr,80) : Buffer.alloc(80));
    const flags = (mask & (2 << i)) && ids[i] >= 1 && ids[i] < 233 ? flagList[i] : 0;
    assert.equal(record.readUInt32LE(312+i*4), flags & 1 ? bayer[i] : 0);
    assert.equal(record.readUInt32LE(288+i*8), flags);
    assert.equal(record.readUInt32LE(292+i*8), flags & 4 ? 0xbadc0000 + i : 0);
  }
  const vt = !mask || wrongBank ? 0 : wrongClass ? 1 : 0x606c1b9c;
  assert.equal(record.readUInt32LE(324), vt);
  const meta = Array.from({length:23}, (_, i) => record.readUInt32LE(328+i*4));
  assert.deepEqual(meta, vt === 0x606c1b9c ? [...values,...maps] : Array(23).fill(0));
  assert.equal(record.readUInt32LE(420), fail === 'alloc' ? 5 : vt !== 0x606c1b9c ? 0 : mask !== 15 ? 1 : status);
  assert.deepEqual(record.subarray(424),expectedPixels);
  if (process.argv.includes('--sample') && repeat && !fail) process.stdout.write(record);
}

const cases = [{wrongBank:true}, {wrongClass:true}, {repeat:true}, {count:1}, {count:3}, {queue:0, mask:0}, {queue:0xfffffffc, mask:0},
  {queue:0x623d3301, mask:0}, {badType:true, mask:11}, {right:0x62ffffb4, mask:7},
  {right:0, mask:7}, {ids:[0,233,232],status:1}, {ids:[1,3,2],status:1},
  {flagList:[4,1,5],status:1}, {bayer:[1,3,2],status:1}, {block:0x10000,status:2}, {bits:3,status:3}, ...['alloc','open','short','close'].map(fail => ({fail, repeat:true}))];
for (const scenario of cases) run(scenario);
console.error(`[ok] ${cases.length} hook scenarios, CPU only; fileif stubbed`);
