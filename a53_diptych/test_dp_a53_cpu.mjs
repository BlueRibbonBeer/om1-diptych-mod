// MN10300 machine-code verification for E14P A53 + PlayDB/DCF diptych extension.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { R, SP, PC, resetCpu, step } from '../../om-emu/emu/src/core/cpu.mjs';
import * as m from '../../om-emu/emu/src/core/mem.mjs';

const BUILD = new URL('../build/a53-v4/', import.meta.url);
const readB = n => readFileSync(new URL(n, BUILD));
const syms = Object.fromEntries(
  readB('symbols.txt').toString().trim().split(/\r?\n/).map(line => {
    const [a, , name] = line.split(/\s+/);
    return [name, parseInt(a, 16)];
  }),
);
for (const k of [
  'dp_bg_poll', 'dp_cpu1_worker', 'dp_sbuf_hook', 'dp_gvf', 'dp_gvf_next', 'dp_tid',
  'dp_a53_loaded', 'dp_have_left', 'dp_own_dir', 'dp_own_num', 'dp_dat_ok', 'dp_dat_checked',
  'dp_pair_seq', 'dp_predec_seq', 'dp_prewarm_a53', 'dp_prewarm_cnt', 'dp_prewarm_fail',
  'dp_img2_tramp', 'dp_lvl_tramp', 'dp_ov_on', 'dp_ov_ch', 'dp_ov_sadr0', 'dp_ov_sadr1',
  'dp_ov_buf0', 'dp_ov_buf1', 'dp_ov_sync', 'dp_ov_release', 'dp_ov_render', 'dp_active_ch',
]) {
  assert(syms[k], `Missing symbol ${k}`);
}

const bootBin = readB('dp_boot.bin');
const extBin = readB('dp_ext.bin');
const BOOT_VA = 0x60310b40;
const EXT_VA = 0x60f42000;
const CR_BUF = 0xa373d280;
const POOL_ADDR = 0x63000000; // simulated upper DDR returned by s2_pool_alloc
const STACK_TOP = 0x60100000;
const RET_SENTINEL = 0x60000010;

// Service stubs: [va, regMask, frameBytes, name]
// Exact E14P ret masks/frames verified by disassembly!
const SERVICES = [
  [0x610f1346, 0xf0, 28, 'gv_fn'],
  [0x603e63fb, 0x00,  4, 'aget'],
  [0x6007112c, 0xc0, 16, 'FLUSH'],
  [0x608d01c9, 0x00,  4, 'OS_FOPEN'],
  [0x608d01d2, 0xb0, 16, 'OS_FCLOSE'],
  [0x608d0250, 0xf0, 24, 'fwrite'],
  [0x608d035e, 0xf0, 24, 'OS_FREAD'],
  [0x608b010f, 0xe0, 24, 'dcffnode_count'],
  [0x608af9ba, 0xf0, 36, 'dcffnode_get'],
  [0x608b1876, 0xb0, 16, 'dcf_regist_file'],
  [0x608b2c99, 0xf0, 36, 'dcfnum_exec'],
  [0x6054a125, 0xf0, 52, 's2_pool_alloc'],
  [0x6054a21c, 0xf0, 36, 's2_pool_free'],     // E14P is 36, NOT E143's 32!
  [0x604a2415, 0xa0, 64, 's2_dma_copy'],      // E14P is 64-bit [d2,a2],64!
  [0x6004f437, 0xf0, 72, 'a53_pwr_sync'],
  [0x60057571, 0xf0, 56, 'a53_cpu_rpc'],
  [0x6004cfdb, 0x80, 12, 'a53_isc_send'],
  [0x6004cfe9, 0x00,  4, 'a53_isc_recv'],
  [0x60ace031, 0x80, 24, 'a53_isc_poll'],
  [0x6004cffd, 0x00,  4, 'a53_isc_alloc'],
  [0x6004d007, 0x00,  4, 'a53_isc_free'],
  [0x6004d011, 0x00,  4, 'a53_isc_attach'],
  [0x6004d01b, 0x00,  4, 'a53_isc_detach'],
  [0x60031581, 0xb0, 16, 'sdl_dly_tsk'],
  [0x60076960, 0x80,  8, 'LOCK'],
  [0x600769a9, 0x80,  8, 'UNLOCK'],
  [0x60207652, 0xc0,  8, 'ov_hold'],
];

const svcByVa = new Map(SERVICES.map(s => [s[0], s]));

function createEnv() {
  m.initMemory(128 << 20); // 128 MiB guest DRAM @ 0x60000000
  // Note: om-emu maps DRAM linearly; we map 0x60000000 (128 MiB) + uncached alias 0xa0000000 (128 MiB)
  resetCpu(500_000_000);
  m.addRegion({ base: 0x60000000, kind: m.K_RAM, off: m.DRAM_OFF, size: 128 << 20 });
  m.addRegion({ base: 0xa0000000, kind: m.K_RAM, off: m.DRAM_OFF, size: 128 << 20 });
  m.addRegion({ base: 0x98900000, kind: m.K_RAM, off: m.DRAM_OFF + 0x07f00000, size: 0x1000 });
  m.addRegion({ base: 0x9bb88000, kind: m.K_RAM, off: m.DRAM_OFF + 0x07f10000, size: 0x1000 });
  m.addRegion({ base: 0x9bb90000, kind: m.K_RAM, off: m.DRAM_OFF + 0x07f20000, size: 0x1000 });
  const vaToOff = va => {
    const u = va >>> 0;
    if (u >= 0x98900000 && u < 0x98901000) return m.DRAM_OFF + 0x07f00000 + (u - 0x98900000);
    if (u >= 0x9bb88000 && u < 0x9bb89000) return m.DRAM_OFF + 0x07f10000 + (u - 0x9bb88000);
    if (u >= 0x9bb90000 && u < 0x9bb91000) return m.DRAM_OFF + 0x07f20000 + (u - 0x9bb90000);
    const phys = (u >= 0xa0000000 && u < 0xa8000000) ? (u - 0xa0000000) : (u - 0x60000000);
    return m.DRAM_OFF + phys;
  };
  const writeBytes = (va, data) => {
    Buffer.from(m.buf, vaToOff(va), data.length).set(data);
  };
  const readBytes = (va, len) => {
    return Buffer.from(m.buf, vaToOff(va), len);
  };
  const readCstr = va => {
    let s = '';
    for (let i = 0; i < 4096; i++) {
      const b = m.ld8(va + i);
      if (b === 0) break;
      s += String.fromCharCode(b);
    }
    return s;
  };
  const writeAscii = (va, str) => writeBytes(va, Buffer.from(str, 'ascii'));

  writeBytes(BOOT_VA, bootBin);
  writeBytes(EXT_VA, extBin);
  for (const [va, mask, frame] of SERVICES) {
    writeBytes(va, Buffer.from([0xdf, mask, frame])); // ret [mask],frame
  }
  // Return sentinel: halt loop / stop
  writeBytes(RET_SENTINEL, Buffer.from([0xdf, 0x00, 0x00]));
  // Set a53_pwr_qid & Live View VSC defaults (TFT active progressive 900x600, EVF idle)
  m.st16(0x600435e0, 0x0042);
  m.st32(0x603679e4, 0x0108);   // GUI_STATE = Live View (E14P big-endian 0x0108)
  m.st32(0x62946da0, 0);        // CR_M44 = Photo
  m.st8(0xa32c1f44, 1);         // EYE_WORD = TFT
  // TFT (ch=2, 0x9bb90000)
  m.st32(0x9bb90060, 0x20);     // IMG1 enabled
  m.st32(0x9bb90420, (98 << 16) | 900);
  m.st32(0x9bb90424, (8 << 16) | 600);
  m.st32(0x9bb90720, 0x01000000); // progressive
  // EVF (ch=1, 0x9bb88000)
  m.st32(0x9bb88060, 0x00);
  m.st32(0x9bb88420, (48 << 16) | 1600);
  m.st32(0x9bb88424, (41 << 16) | 1200);
  m.st32(0x9bb88720, 0x01000000); // progressive default
  const holdLog = [];
  let lockDepth = 0;

  // Simulated PlayDB fnode/dnode pool in 0x62000000
  const dnodeVa = 0x62001000;
  writeBytes(dnodeVa + 11, Buffer.from('OMSYS', 'ascii'));
  m.st16(dnodeVa + 22, 100);
  const fnodes = [];
  function addFnode(num) {
    const va = 0x62002000 + fnodes.length * 128;
    const name = `P204${String(num).padStart(4, '0')}`;
    m.st32(va + 8, dnodeVa);
    writeAscii(va + 12, name);
    m.st16(va + 38, num);
    m.st32(va + 52, 0x1111);
    m.st32(va + 56, 0x2222);
    m.st8(va + 88, 1);
    fnodes.push({ va, dir: 100, num, name, path: `C:\\DCIM\\100OMSYS\\${name}.JPG` });
    return fnodes.length;
  }

  // Simulated SD files
  const files = new Map();
  const fakeJpg = (tag) => {
    const b = Buffer.alloc(70000, 0x33);
    b[0] = 0xff; b[1] = 0xd8;
    b.write(tag, 4, 'ascii');
    b[b.length - 2] = 0xff; b[b.length - 1] = 0xd9;
    return b;
  };
  files.set('C:\\DIPTYCH\\DIPTA53.DAT', Buffer.alloc(7000, 0x41)); // > 2 chunks of 3072

  const openFds = new Map();
  let nextFd = 1;
  const logs = [];
  const pwrCalls = [];
  const rpcCmds = [];
  const dmaOps = [];
  const poolOps = [];
  let failPid10 = false, failAllPools = false;
  let curAspect = 1;
  let dcfRegistered = [];
  let pendingReport = true;
  let pendingWarmRep = false;
  let nextDcfNum = 200;
  let iscMemBase = 0x62100000;
  let iscAllocCnt = 0;
  let a53JpgOut = fakeJpg('OUT_DIPTYCH');
  let forceA53Err = false;
  let forceDip2Err = false;
  let forceDippErr = false;
  const ctrlMagics = [];
  let hbCount = 0;
  const fileReads = [];
  const fileOpenModes = [];
  let simUsclk = 0x10000000;

  const execSub = (entry, regs = {}, maxSteps = 5_000_000, kind = 'call64') => {
    R[0] = regs.d0 ?? 0; R[1] = regs.d1 ?? 0; R[2] = regs.d2 ?? 0; R[3] = regs.d3 ?? 0;
    R[4] = regs.a0 ?? 0; R[5] = regs.a1 ?? 0; R[6] = regs.a2 ?? 0; R[7] = regs.a3 ?? 0;
    const savedSp = R[SP] || STACK_TOP;
    const spStart = kind === 'nested' ? savedSp - 256 : STACK_TOP - 64;
    R[SP] = spStart;
    const tramp = kind === 'nested' ? 0x60000040 : 0x60000020;
    if (kind === 'call64' || kind === 'call24' || kind === 'call16') {
      const fsz = kind === 'call64' ? 64 : (kind === 'call24' ? 24 : 16);
      // dd rel32 (call entry,[d2,d3,a2,a3],fsz)
      const rel = (entry - tramp) | 0;
      const b = Buffer.alloc(7);
      b[0] = 0xdd; b.writeInt32LE(rel, 1); b[5] = 0xf0; b[6] = fsz;
      writeBytes(tramp, b);
      R[PC] = tramp;
    } else if (kind === 'nested') {
      // calls (a1)
      const savedA1 = R[5];
      R[5] = entry;
      writeBytes(tramp, Buffer.from([0xfa, 0xf1])); // placeholder overwritten below
      // Actually use f0 f1 (calls (a1)) followed by nop!
      writeBytes(tramp, Buffer.from([0xf0, 0xf1, 0xcb]));
      R[PC] = tramp;
      R[5] = entry;
      void savedA1;
    } else {
      R[PC] = entry;
    }
    const donePc = (kind === 'call64' || kind === 'call24' || kind === 'call16') ? tramp + 7 : (kind === 'nested' ? tramp + 2 : RET_SENTINEL);
    let steps = 0;
    while (steps < maxSteps) {
      const pc = R[PC];
      if (pc === donePc || pc === RET_SENTINEL) {
        if (kind === 'nested') R[SP] = savedSp;
        return steps;
      }
      const svc = svcByVa.get(pc);
      if (svc) {
        const [, , , name] = svc;
        if (name === 'gv_fn') {
          assert.equal(R[0], 269, 'gv_fn must query setting 269');
          m.st32(R[4], curAspect);
          R[0] = 0;
        }
        else if (name === 'aget') {
          assert.equal(R[0], 269, 'aget must query setting 269');
          R[0] = curAspect;
        }
        else if (name === 'FLUSH') { /* no-op */ }
        else if (name === 'sdl_dly_tsk') { /* no-op */ }
        else if (name === 'LOCK') { lockDepth++; R[0] = 0x55aa; }
        else if (name === 'UNLOCK') { assert.equal(R[0], 0x55aa); lockDepth--; }
        else if (name === 'ov_hold') { holdLog.push({ ch: R[0], v: R[1] }); }
        else if (name === 'OS_FOPEN') {
          const path = readCstr(R[4]);
          const mode = readCstr(R[5]);
          if (mode === 'r' || mode === 'rd') {
            fileReads.push(path);
            fileOpenModes.push(mode);
            const data = files.get(path);
            if (!data) { R[4] = 0; }
            else { const fd = nextFd++; openFds.set(fd, { path, mode, data, pos: 0 }); R[4] = fd; }
          } else {
            const fd = nextFd++; openFds.set(fd, { path, mode, chunks: [] }); R[4] = fd;
          }
        } else if (name === 'OS_FREAD') {
          const fd = R[5], sz = R[0] * R[1], h = openFds.get(fd);
          assert(h && (h.mode === 'r' || h.mode === 'rd'));
          simUsclk = (simUsclk - 1000) >>> 0;
          m.st32(0x98900284, simUsclk);
          const got = Math.min(sz, h.data.length - h.pos);
          if (got > 0) {
            writeBytes(R[4], h.data.subarray(h.pos, h.pos + got));
            h.pos += got;
          }
          R[0] = got;
        } else if (name === 'fwrite') {
          const fd = R[5], sz = R[0] * R[1], h = openFds.get(fd);
          assert(h && h.mode !== 'r');
          h.chunks.push(Buffer.from(readBytes(R[4], sz)));
          R[0] = sz;
        } else if (name === 'OS_FCLOSE') {
          const fd = R[4], h = openFds.get(fd);
          assert(h, `bad fclose fd=${fd}`);
          if (h.mode !== 'r' && h.mode !== 'rd') {
            const full = Buffer.concat(h.chunks);
            files.set(h.path, full);
            if (h.path === 'C:\\DIPTYCH\\DIPTLOG.TXT') logs.push(full.toString('ascii'));
          }
          openFds.delete(fd);
          R[0] = 0;
        } else if (name === 'dcffnode_count') {
          assert.equal(R[0], 0);
          R[0] = fnodes.length;
        } else if (name === 'dcffnode_get') {
          assert.equal(R[0], 0);
          R[4] = fnodes[R[1] - 1]?.va ?? 0;
        } else if (name === 'dcfnum_exec') {
          const req = R[4];
          const cmd = m.ld16(req);
          if (cmd === 1) {
            const idx = addFnode(nextDcfNum++);
            m.st32(req + 24, fnodes[idx - 1].va);
            R[0] = 0;
          } else if (cmd === 2) {
            const fn = m.ld32(req + 24);
            assert.equal(m.ld8(fn + 88), 1, 'fnode+88 must be 1');
            R[0] = 0;
          } else assert.fail(`unexpected dcfnum_exec cmd ${cmd}`);
        } else if (name === 'dcf_regist_file') {
          const h = openFds.get(R[4]);
          assert(h, 'dcf_regist_file called with invalid fd');
          dcfRegistered.push(h.path);
          R[0] = 0;
        } else if (name === 's2_pool_alloc') {
          const sz = R[0], pid = R[5];
          assert.equal(m.ld32(R[SP] + 56), 1, 's2_pool_alloc arg (4,sp) must be 1');
          poolOps.push({ op: 'alloc', sz, pid });
          if (failAllPools || (failPid10 && pid === 10)) R[0] = 0;
          else R[0] = POOL_ADDR;
        } else if (name === 's2_pool_free') {
          const ptr = R[4] || R[0], pid = R[5];
          assert.equal(m.ld32(R[SP] + 40), 1, 's2_pool_free arg (4,sp) must be 1');
          assert.equal(m.ld32(R[SP] + 44), 200, 's2_pool_free arg (8,sp) must be line 200');
          poolOps.push({ op: 'free', ptr, pid });
          R[0] = 0;
        } else if (name === 's2_dma_copy') {
          const srcLo = m.ld32(R[SP] + 68), srcHi = m.ld32(R[SP] + 72);
          const dstLo = R[4], dstHi = R[5], len = R[0];
          assert.equal(srcHi, 0, 'srcHi must be 0');
          assert.equal(dstHi, 0, 'dstHi must be 0');
          assert(len > 0 && (len & 63) === 0, `DMA len ${len} must be 64-byte aligned`);
          dmaOps.push({ src: srcLo, dst: dstLo, len });
          const tmp = Buffer.from(readBytes(srcLo, len));
          writeBytes(dstLo, tmp);
          R[0] = 0;
        } else if (name === 'a53_pwr_sync') {
          pwrCalls.push({ qid: R[0], on: R[1] });
          m.st8(0xa32a8749, R[1] ? 1 : 0);
          R[0] = 0;
        } else if (name === 'a53_cpu_rpc') {
          assert.equal(R[0], 1, 'RPC target must be CPU 1');
          const worker = R[4];
          // Save caller state & run worker synchronously right here
          const savedR = R.slice();
          const savedSp = R[SP];
          const wSteps = execSub(worker, { a0: 0 }, 2_000_000, 'nested');
          steps += wSteps;
          for (let i = 0; i < R.length; i++) R[i] = savedR[i];
          R[SP] = savedSp;
          R[PC] = worker; // no-op overwritten below
          if (rpcCmds.length > 0 && rpcCmds[rpcCmds.length - 1].includes('--warm')) {
            R[0] = 0;
            R[PC] = pc;
          } else {
          // Check control page and write simulated A53 output (DIPP / DIP2 / DIP1)
          const ctrlVa = POOL_ADDR + 0x02ff0000;
          const mg = m.ld32(ctrlVa + 0) >>> 0;
          ctrlMagics.push(mg);
          assert(mg === 0x44495031 || mg === 0x44495032 || mg === 0x44495050, `unexpected magic 0x${mg.toString(16)}`);
          assert.equal(m.ld32(ctrlVa + 4) >>> 0, 0xcafebabe, 'cafe magic');
          const seqId = m.ld32(ctrlVa + 16) >>> 0;
          if (mg === 0x44495050) { // DIPP (pre-decode Left)
            if (forceDippErr || forceA53Err) {
              m.st32(ctrlVa + 32, 0x45525231);
              m.st32(ctrlVa + 36, 0);
            } else {
              m.st32(ctrlVa + 32, 0x50524531); // "PRE1"
              m.st32(ctrlVa + 36, seqId);
            }
          } else if (mg === 0x44495032 && forceDip2Err) {
            m.st32(ctrlVa + 32, 0x45525231);
            m.st32(ctrlVa + 36, 0);
          } else if (forceA53Err) {
            m.st32(ctrlVa + 32, 0x45525231);
            m.st32(ctrlVa + 36, 0);
          } else {
            writeBytes(POOL_ADDR + 0x02000000, a53JpgOut);
            m.st32(ctrlVa + 32, 0x4a504731);
            m.st32(ctrlVa + 36, a53JpgOut.length);
          }
          R[0] = 0;
          R[PC] = pc;
          }
        } else if (name === 'a53_isc_alloc') {
          const h = R[4];
          const buf = iscMemBase + (iscAllocCnt++ * 0x2000);
          m.st32(h, buf);
          R[0] = 0;
        } else if (name === 'a53_isc_attach') {
          R[4] = m.ld32(R[4]);
        } else if (name === 'a53_isc_detach') {
          R[0] = 0;
        } else if (name === 'a53_isc_free') {
          R[0] = 0;
        } else if (name === 'a53_isc_send') {
          const port = R[1];
          if (port === 32) hbCount++;
          if (port === 14) {
            const h = R[4];
            const cmd = readCstr(m.ld32(h));
            rpcCmds.push(cmd);
            if (cmd.includes('--warm')) pendingWarmRep = true;
          }
          R[0] = 0;
        } else if (name === 'a53_isc_recv') {
          R[0] = 0;
        } else if (name === 'a53_isc_poll') {
          if (pendingReport || pendingWarmRep) {
            const isWarm = pendingWarmRep;
            pendingReport = false;
            pendingWarmRep = false;
            const repBuf = iscMemBase + 0x100000;
            m.st32(repBuf + 0, 0x52333541); // "A53R"
            const msg = isWarm ? 'WARM_OK cvac=1\n' : 'DEC: 100.0ms ENC_Q94: 50.0ms OK\n';
            m.st32(repBuf + 4, msg.length);
            writeAscii(repBuf + 16, msg);
            m.st32(R[4], repBuf);
            R[0] = 0;
          } else {
            R[0] = -1;
          }
        }
        // Return cleanly by executing the ret [mask],frame opcode at pc
      }
      try {
        step();
      } catch (err) {
        console.error(`FAULT at PC=0x${R[PC].toString(16)} SP=0x${R[SP].toString(16)} steps=${steps}`);
        console.error('Regs:', Array.from(R).map(x => '0x' + (x >>> 0).toString(16)).join(' '));
        throw err;
      }
      steps++;
    }
    assert.fail(`Timeout after ${maxSteps} steps at PC=0x${R[PC].toString(16)}`);
  };

  return {
    execSub, addFnode, files, fakeJpg, fnodes, logs, pwrCalls, rpcCmds, dmaOps, poolOps, dcfRegistered,
    setAspect: v => { curAspect = v; m.st8(CR_BUF + 0x286, v); },
    readBytes,
    a53JpgOut,
    setFailPid10: v => { failPid10 = v; },
    setFailAllPools: v => { failAllPools = v; },
    setForceA53Err: v => { forceA53Err = v; },
    setForceDip2Err: v => { forceDip2Err = v; },
    setForceDippErr: v => { forceDippErr = v; },
    setPendingReport: v => { pendingReport = v; },
    ctrlMagics,
    fileReads,
    fileOpenModes,
    getHbCount: () => hbCount,
    holdLog,
    getLockDepth: () => lockDepth,
    resetTrace: () => {
      pwrCalls.length = 0; rpcCmds.length = 0; dmaOps.length = 0; poolOps.length = 0;
      logs.length = 0; ctrlMagics.length = 0; fileReads.length = 0; fileOpenModes.length = 0;
      holdLog.length = 0; hbCount = 0;
    },
    openFds,
  };
}

// --- Test 1: Full cold -> warm -> own-output-ignored -> fallback pid=9 -> error recovery ---
{
  const e = createEnv();
  // Seed DIPTA53.DAT check
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  // Pre-existing photo before entering mode 8
  e.addFnode(100);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));

  // Mode 1 (4:3): ignores shots
  e.setAspect(1);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_armed), 0);

  // Switch to Mode 8 (Diptych 3:4): baselines P2040100 without triggering!
  e.setAspect(8);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_armed), 1);
  assert.equal(m.ld32(syms.dp_last_num), 100);
  assert.equal(m.ld32(syms.dp_have_left), 0);

  // Shot 1: P2040101 (left) -> cold DIPP pre-decode (uploads DAT, powers on A53, frees pool!)
  e.addFnode(101);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('LEFT1'));
  e.execSub(syms.dp_bg_poll); // settle tick 1 -> DIPP pre-decode!
  assert.equal(m.ld32(syms.dp_have_left), 1);
  assert(e.fileOpenModes.includes('rd'), 'Shot 1 stream must try Direct-DMA "rd"');
  assert.equal(e.pwrCalls.length, 1);
  assert.equal(e.pwrCalls[0].on, 1);
  assert.equal(e.ctrlMagics[0], 0x44495050, 'Shot 1 must send DIPP');
  assert.equal(m.ld32(syms.dp_a53_loaded), 1, 'DIPP PRE1 must latch warm mode');
  assert.equal(m.ld32(syms.dp_predec_seq), m.ld32(syms.dp_pair_seq), 'predec_seq must match pair_seq');
  assert.equal(e.poolOps[0].op, 'alloc');
  assert.equal(e.poolOps[1].op, 'free', '48 MiB pool must be freed right after Shot 1 pre-decode');
  assert.equal(e.getHbCount(), 10, 'cold run must do 10x heartbeat');
  assert(e.rpcCmds.some(c => c.includes('/tmp/dp.s')), 'cold run must upload DIPTA53.DAT');
  assert(e.rpcCmds.some(c => c.includes('zcat /tmp/dp.gz')), 'cold run must extract tarball');
  const leftExp = e.files.get('C:\\DCIM\\100OMSYS\\P2040101.JPG');
  assert(e.readBytes(POOL_ADDR + 0x00000000, leftExp.length).equals(leftExp), 'L_JPG DMA mismatch on DIPP');

  // Shot 2: P2040102 (right) -> WARM DIP2 fast stitch (skips Left read + skips 10x heartbeat!)
  e.resetTrace();
  e.setPendingReport(true);
  e.addFnode(102);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040102.JPG', e.fakeJpg('RIGHT1'));
  e.execSub(syms.dp_bg_poll); // settle tick 1 -> FAST DIP2!
  assert.equal(m.ld32(syms.dp_have_left), 0);
  assert.equal(m.ld32(syms.dp_predec_seq), 0, 'predec_seq cleared after stitch');
  assert(e.fileOpenModes.includes('rd'), 'Shot 2 stream must try Direct-DMA "rd"');
  assert.equal(e.ctrlMagics[0], 0x44495032, 'Shot 2 must use DIP2 fast path');
  assert.equal(e.getHbCount(), 0, 'warm DIP2 must skip 10x Port 32 heartbeat');
  assert(!e.fileReads.includes('C:\\DCIM\\100OMSYS\\P2040101.JPG'), 'DIP2 must NOT re-read Left JPEG!');
  assert.equal(e.rpcCmds.length, 1, 'warm DIP2 must issue single exec cmd');
  assert.equal(e.poolOps[0].pid, 10);
  assert.equal(e.poolOps[0].sz, 0x03000000);
  assert.equal(e.poolOps[1].op, 'free');
  assert.equal(e.poolOps[1].pid, 10);
  assert.equal(e.dcfRegistered.length, 1);
  assert.equal(e.dcfRegistered[0], 'C:\\DCIM\\100OMSYS\\P2040200.JPG');
  assert.equal(e.openFds.size, 0, 'all files must be closed');
  const rightExp = e.files.get('C:\\DCIM\\100OMSYS\\P2040102.JPG');
  assert(e.readBytes(POOL_ADDR + 0x01000000, rightExp.length).equals(rightExp), 'R_JPG DMA mismatch');
  assert(e.files.get('C:\\DCIM\\100OMSYS\\P2040200.JPG').equals(e.a53JpgOut), 'saved DCF JPEG mismatch');
  const lastLog = e.logs[e.logs.length - 1];
  assert(lastLog.includes('00000009'), 'log must record D0=9 success');
  assert(lastLog.includes('PROF_US='), 'log must include USCLK PROF_US= line');
  console.log('[pass] Test 1a: Shot 1 cold DIPP ("rd") -> Shot 2 warm DIP2 ("rd") + PROF_US + DCF save');

  // Next poll sees our own output P2040200 -> MUST IGNORE!
  e.resetTrace();
  e.execSub(syms.dp_bg_poll);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_have_left), 0);
  assert.equal(e.poolOps.length, 0);
  console.log('[pass] Test 1b: Own saved diptych ignored');

  // Second pair -> pid=10 failure falls back cleanly to pid=9 + DIP2 returns ERR1 -> transparent DIP1 fallback!
  e.setFailPid10(true);
  e.setForceDip2Err(true);
  e.setPendingReport(true);
  e.addFnode(201); e.files.set('C:\\DCIM\\100OMSYS\\P2040201.JPG', e.fakeJpg('L2'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll); // Shot 1 DIPP
  e.resetTrace();
  e.setPendingReport(true);
  e.addFnode(202); e.files.set('C:\\DCIM\\100OMSYS\\P2040202.JPG', e.fakeJpg('R2'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll); // Shot 2 DIP2 (ERR1) -> DIP1 fallback!
  assert.equal(e.poolOps[0].pid, 10);
  assert.equal(e.poolOps[1].pid, 9);
  assert.equal(e.poolOps[2].op, 'free');
  assert.equal(e.poolOps[2].pid, 9);
  assert.deepEqual(e.ctrlMagics, [0x44495032, 0x44495031], 'DIP2 ERR1 must fall back to DIP1');
  assert(e.fileReads.includes('C:\\DCIM\\100OMSYS\\P2040201.JPG'), 'DIP1 fallback must re-read Left JPEG');
  assert.equal(e.dcfRegistered.length, 2);
  e.setForceDip2Err(false);
  console.log('[pass] Test 1c: pid=9 fallback + DIP2 ERR1 transparent DIP1 fallback');

  // Pool OOM test -> clean abort, no dangling fds
  e.resetTrace();
  e.setFailAllPools(true);
  e.addFnode(203); e.files.set('C:\\DCIM\\100OMSYS\\P2040203.JPG', e.fakeJpg('L3'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll);
  e.addFnode(204); e.files.set('C:\\DCIM\\100OMSYS\\P2040204.JPG', e.fakeJpg('R3'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll);
  assert.equal(e.dcfRegistered.length, 2);
  assert.equal(e.openFds.size, 0);
  console.log('[pass] Test 1d: Pool OOM fails cleanly without leaking');

  // Test 1f: Shot 1 DIPP failure -> Shot 2 goes straight to DIP1 + ERR1 recovery
  e.resetTrace();
  e.setFailAllPools(false);
  e.setFailPid10(false);
  e.setForceDippErr(true);
  e.setForceA53Err(false);
  e.setPendingReport(true);
  e.addFnode(205); e.files.set('C:\\DCIM\\100OMSYS\\P2040205.JPG', e.fakeJpg('L4'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll); // DIPP fails
  assert.equal(m.ld32(syms.dp_predec_seq), 0, 'failed DIPP must leave predec_seq=0');
  e.resetTrace();
  e.setForceDippErr(false);
  e.setPendingReport(true);
  e.addFnode(206); e.files.set('C:\\DCIM\\100OMSYS\\P2040206.JPG', e.fakeJpg('R4'));
  e.execSub(syms.dp_bg_poll); e.execSub(syms.dp_bg_poll); // goes straight to DIP1!
  assert.deepEqual(e.ctrlMagics, [0x44495031], 'Shot 2 after failed DIPP must go straight to DIP1');
  assert.equal(e.dcfRegistered.length, 3);
  assert.equal(e.openFds.size, 0);
  console.log('[pass] Test 1f: Shot 1 DIPP failure -> Shot 2 straight DIP1 fallback');

  // Leaving mode 8 powers off A53!
  e.resetTrace();
  e.setAspect(1);
  e.execSub(syms.dp_bg_poll);
  assert.equal(e.pwrCalls.length, 1);
  assert.equal(e.pwrCalls[0].on, 0);
  assert.equal(m.ld32(syms.dp_a53_loaded), 0);
  console.log('[pass] Test 1e: Leaving mode 8 powers off A53');
}

// --- Test 2: Store M dp_sbuf_hook rewrites 8 -> 1 and compensates checksum by +14 ---
{
  const e = createEnv();
  m.st32(0xa32bb920, 0x12345678);
  m.st8(CR_BUF + 0x286, 8);
  m.st16(CR_BUF + 2, 100);
  // Install dummy dp_crb_next -> RET_SENTINEL
  m.st32(syms.dp_crb_next, RET_SENTINEL);
  e.execSub(syms.dp_sbuf_hook, { a3: 0x12345678 }, 1000, 'jmp');
  assert.equal(m.ld8(CR_BUF + 0x286), 1);
  assert.equal(m.ld8(CR_BUF + 0x26a24), 1);
  assert.equal(m.ld16(CR_BUF + 2), 114);
  console.log('[pass] Test 2: Store M dp_sbuf_hook 8->1 and checksum +14');
}

// --- Test 3: dp_gvf maps 8 -> 9 for frame_site and tail-jumps to cr_gvf for 6/XPan ---
{
  const e = createEnv();
  const varVa = 0x62003000;
  const gvfNextStub = 0x60000100;
  m.st32(syms.dp_gvf_next, gvfNextStub);

  // Case A: CR_A1 == 8 (Diptych 3:4) -> calls gv_fn, rewrites 8 -> 9
  e.setAspect(8);
  m.st8(0x62920986, 8);
  m.st32(varVa, 0);
  // Execute with exact frame [d2,d3,a2,a3],28 so caller frame matches frame_site
  R[0] = 269; R[4] = varVa; R[7] = 0x12340000; R[SP] = STACK_TOP - 64;
  const tramp = 0x60000060;
  const rel = (syms.dp_gvf - tramp) | 0;
  const b = Buffer.alloc(7);
  b[0] = 0xdd; b.writeInt32LE(rel, 1); b[5] = 0xf0; b[6] = 28;
  Buffer.from(m.buf, m.DRAM_OFF + (tramp - 0x60000000), 7).set(b);
  R[PC] = tramp;
  for (let i = 0; i < 200 && R[PC] !== tramp + 7; i++) {
    if (R[PC] === 0x610f1346) { m.st32(R[4], 8); R[0] = 0; }
    step();
  }
  assert.equal(R[PC], tramp + 7, 'dp_gvf did not return cleanly for val=8');
  assert.equal(m.ld32(varVa), 9, 'dp_gvf must rewrite 8 -> 9');
  assert.equal(R[7], 0x12340000, 'dp_gvf must preserve a3');
  console.log('[pass] Test 3a: dp_gvf maps 8 -> 9 (native 3:4 center guide)');

  // Case B: CR_A1 == 6 (XPan) -> tail-jumps directly to dp_gvf_next with untouched sp/regs
  m.st8(0x62920986, 6);
  const spIn = STACK_TOP - 128;
  R[0] = 269; R[4] = varVa; R[7] = 0x56780000; R[SP] = spIn; R[PC] = syms.dp_gvf;
  for (let i = 0; i < 20 && R[PC] !== gvfNextStub; i++) step();
  assert.equal(R[PC], gvfNextStub, 'dp_gvf must tail-jump to dp_gvf_next for XPan (6)');
  assert.equal(R[SP], spIn, 'tail-jump must leave sp untouched');
  assert.equal(R[0], 269, 'tail-jump must preserve d0=269');
  assert.equal(R[4], varVa, 'tail-jump must preserve a0=&var');
  assert.equal(R[7], 0x56780000, 'tail-jump must preserve a3');
  console.log('[pass] Test 3b: dp_gvf tail-jumps cleanly to cr_gvf for XPan (6)');
}

// --- Test 4: Mode-entry pre-warm (10 idle ticks, zero pool alloc, Shot 1 runs warm) ---
{
  const e = createEnv();
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  e.addFnode(100);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));
  e.setAspect(8);
  e.execSub(syms.dp_bg_poll); // arm baseline
  assert.equal(m.ld32(syms.dp_a53_loaded), 0);
  for (let i = 0; i < 10; i++) e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_a53_loaded), 1, 'pre-warm must latch dp_a53_loaded=1');
  assert.equal(e.poolOps.length, 0, 'pre-warm must allocate ZERO DDR pool');
  assert.equal(e.pwrCalls.length, 1);
  assert.equal(e.pwrCalls[0].on, 1);
  assert(e.rpcCmds.some(c => c.includes('--warm')), 'pre-warm must run a53dipt64 --warm');
  assert.equal(m.ld32(syms.dp_ov_on), 1, 'IMG2 pill must be published on TFT');
  assert.equal(e.getLockDepth(), 0);
  // Shot 1 immediately runs warm (0 heartbeat, 0 DAT re-upload!)
  e.resetTrace();
  e.setPendingReport(true);
  e.addFnode(101);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('L1'));
  e.execSub(syms.dp_bg_poll);
  assert.equal(e.getHbCount(), 0, 'Shot 1 after pre-warm must skip 10x heartbeat');
  assert(!e.rpcCmds.some(c => c.includes('/tmp/dp.s')), 'Shot 1 after pre-warm must skip DAT upload');
  assert.equal(e.ctrlMagics[0], 0x44495050);
  console.log('[pass] Test 4: Mode-entry A53 pre-warm (zero pool alloc, warm Shot 1)');
}

// --- Test 5: Rapid 2-shot catch-up (N-1 picked as Shot 1 before N as Shot 2) ---
{
  const e = createEnv();
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  m.st32(syms.dp_a53_loaded, 1);
  m.st8(0xa32a8749, 1);
  e.addFnode(100);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));
  e.setAspect(8);
  e.execSub(syms.dp_bg_poll); // arm baseline=100
  // Both 101 and 102 land before next poll!
  e.addFnode(101); e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('RAPID_L'));
  e.addFnode(102); e.files.set('C:\\DCIM\\100OMSYS\\P2040102.JPG', e.fakeJpg('RAPID_R'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll); // must pick N-1 = 101 (DIPP)!
  assert.equal(m.ld32(syms.dp_have_left), 1);
  assert.equal(m.ld32(syms.dp_last_num), 101, 'catch-up must select N-1 first');
  assert.deepEqual(e.ctrlMagics, [0x44495050]);
  e.resetTrace();
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll); // next poll picks N = 102 (DIP2)!
  assert.equal(m.ld32(syms.dp_have_left), 0);
  assert.deepEqual(e.ctrlMagics, [0x44495032]);
  assert.equal(e.dcfRegistered.length, 1);
  console.log('[pass] Test 5: Rapid 2-shot catch-up (N-1 DIPP -> N DIP2)');
}

// --- Test 6: IMG2 OSD lifecycle (TFT, EVF progressive & field-mode, trampolines, restore) ---
{
  const e = createEnv();
  // Seed recognizable stock IMG2 register values on TFT
  const stockRegs = [
    [0x394, 0x111111], [0x3ac, 0x22], [0x3c4, 0x33], [0x404, 7],
    [0x438, 0x4444], [0x43c, 0x5555], [0x504, 1], [0x508, 2],
    [0x50c, 3], [0x510, 4], [0x514, 5], [0x518, 6], [0x624, 0x80],
  ];
  for (const [off, val] of stockRegs) m.st32(0x9bb90000 + off, val);
  m.st32(0x9bb903d8, 0x00002a00); // SPOS bits 14:8
  m.st32(0x9bb90440, 0x00000123); // AREA3

  // Publish STITCH 60% on TFT (ch=2)
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 60 }, 2_000_000, 'call24');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  assert.equal(m.ld32(syms.dp_ov_ch), 2);
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0x10, 'IMG2 bit 4 must be enabled');
  assert.equal(m.ld32(0x9bb903ac), 32);
  assert.equal(m.ld32(0x9bb903c4), 32);
  assert.equal(m.ld32(0x9bb90404), 0);
  assert.equal(m.ld32(0x9bb90624), 0x100);
  assert.equal(m.ld32(0x9bb90504), 0, '1:1 unscaled RSZ1=0');
  assert.equal((m.ld32(0x9bb903d8) & 0x7f00), 0);
  assert(e.holdLog.length >= 2 && e.holdLog[0].v === 0 && e.holdLog[1].v === 1, 'must bracket with ov_hold(ch,0/1)');
  // Verify non-zero styled pill pixels rendered in active buffer
  const sadr = m.ld32(0x9bb90394) >>> 0;
  const activeBuf = sadr === m.ld32(syms.dp_ov_sadr0) ? syms.dp_ov_buf0 : syms.dp_ov_buf1;
  const px = e.readBytes(activeBuf, 256 * 36 * 2);
  const uniq = new Set();
  for (let i = 0; i < px.length; i += 4) uniq.add(px.readUInt32LE(i));
  assert(uniq.size >= 4, `expected >=4 distinct YUV colors in rendered pill, got ${uniq.size}`);

  // Verify dp_img2_tramp preserves IMG2 bit 4 in Live View, yields when GUI_STATE != 0x0801
  const stateVa = 0x62005000;
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  m.st32(stateVa + 4, 0); // stock IMG2 slot empty
  m.st32(stateVa + 16, 0); // stock planc[1] = 0
  const runImg2Tramp = (guiState, stockImg2 = 0) => {
    m.st32(0x603679e4, guiState);
    m.st32(stateVa + 4, stockImg2);
    // Fake caller frame: (4,sp)=stateVa, (8,sp)=2 (TFT)
    R[SP] = STACK_TOP - 64;
    m.st32(R[SP] + 4, stateVa);
    m.st32(R[SP] + 8, 2);
    R[1] = 0x20; // IMG1 set
    R[PC] = syms.dp_img2_tramp;
    for (let i = 0; i < 80; i++) {
      if (R[PC] === 0x60209482) return { dst: 'skip', d1: R[1] };
      if (R[PC] === 0x6020945d) return { dst: 'native', d1: R[1] };
      step();
    }
    assert.fail('dp_img2_tramp did not exit');
  };
  assert.deepEqual(runImg2Tramp(0x0108, 0), { dst: 'skip', d1: 0x30 }, 'must keep IMG2 bit 4 in LV');
  assert.deepEqual(runImg2Tramp(0x0417, 0), { dst: 'skip', d1: 0x20 }, 'must yield when GUI_STATE != 0x0108');
  assert.deepEqual(runImg2Tramp(0x0108, 0xdeadbeef), { dst: 'native', d1: 0x20 }, 'stock IMG2 must win outright');

  // Verify dp_lvl_tramp sets a0=128 iff our IMG2 is active & stock empty, preserves d0,d1,d2,a1,a2,a3
  m.st32(stateVa + 12, 0); // planc[0]
  m.st32(stateVa + 16, 0); // planc[1] = 0
  m.st32(stateVa + 4, 0);  // img[1] = 0
  const runLvlTramp = (d1Mask, stockLvl = 0) => {
    m.st32(stateVa + 16, stockLvl);
    R[0] = 0xfffffe00; R[1] = d1Mask; R[2] = 0x1055; R[5] = 0x9bb90624; R[6] = 0x10000; R[7] = stateVa + 12;
    R[PC] = syms.dp_lvl_tramp;
    for (let i = 0; i < 40 && R[PC] !== 0x602094ee; i++) step();
    assert.equal(R[PC], 0x602094ee);
    assert.equal(R[0] >>> 0, 0xfffffe00);
    assert.equal(R[2] >>> 0, 0x1000);
    assert.equal(R[5] >>> 0, 0x9bb90624);
    assert.equal(R[6] >>> 0, 0x10000);
    assert.equal(R[7] >>> 0, stateVa + 12);
    return R[4];
  };
  assert.equal(runLvlTramp(0x30, 0), 128, 'dp_lvl_tramp must override level to 128 for our IMG2');
  assert.equal(runLvlTramp(0x20, 0), 0, 'dp_lvl_tramp must not override without bit 4');
  assert.equal(runLvlTramp(0x30, 77), 77, 'dp_lvl_tramp must keep non-zero stock level');

  // Switch to two-field EVF (ch=1) -> TFT restored, EVF AREA3 programmed!
  m.st32(0x9bb90060, 0x10); // drop TFT IMG1 so EVF selected (leave IMG2 bit 4 on TFT to verify restore)
  m.st32(0x9bb88060, 0x20); // EVF IMG1 enabled
  m.st32(0x9bb88720, 0x00000000); // two-field EVF
  m.st8(0xa32c1f44, 2); // EYE_WORD = EVF
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 65 }, 2_000_000, 'call24');
  assert.equal(m.ld32(syms.dp_ov_ch), 1);
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0, 'old TFT IMG2 must be disabled');
  for (const [off, val] of stockRegs) assert.equal(m.ld32(0x9bb90000 + off) >>> 0, val, `TFT reg ${off.toString(16)} not restored`);
  assert.equal(m.ld32(0x9bb903d8) >>> 0, 0x2a00, 'TFT SPOS not restored');
  assert.equal(m.ld32(0x9bb90440) >>> 0, 0x123, 'TFT AREA3 not restored');
  assert.equal(m.ld32(0x9bb88440) >>> 0, 41 + 48, 'two-field EVF IMG2AREA3 must be vstart + y/2');
  assert.equal((m.ld32(0x9bb8843c) & 0xffff), 18, 'two-field EVF height must be 18');

  // Release on leaving mode 8
  e.execSub(syms.dp_ov_release, {}, 1_000_000, 'call16');
  assert.equal(m.ld32(syms.dp_ov_on), 0);
  assert.equal((m.ld32(0x9bb88060) & 0x10), 0);
  assert.equal(e.getLockDepth(), 0);
  console.log('[pass] Test 6: IMG2 OSD lifecycle (TFT, two-field EVF, trampolines, exact 13-reg restore)');
}

console.log('[done] All MN10300 machine-code tests passed!');
