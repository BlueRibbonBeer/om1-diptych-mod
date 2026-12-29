// MN10300 machine-code verification for E14P A53 + PlayDB/DCF diptych extension.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { R, SP, PC, resetCpu, step } from '../../om-emu/emu/src/core/cpu.mjs';
import * as m from '../../om-emu/emu/src/core/mem.mjs';

const BUILD = new URL('../build/a53-v58/', import.meta.url);
const readB = n => readFileSync(new URL(n, BUILD));
const syms = Object.fromEntries(
  readB('symbols.txt').toString().trim().split(/\r?\n/).map(line => {
    const [a, , name] = line.split(/\s+/);
    return [name, parseInt(a, 16)];
  }),
);
for (const k of [
  'dp_bg_poll', 'dp_cpu1_worker', 'dp_sbuf_hook', 'dp_gvf', 'dp_gvf_next', 'dp_gvl', 'dp_gvl_next',
  'dp_gv', 'dp_gv_next', 'dp_gc269', 'dp_gc269_next', 'dp_za1', 'dp_za2', 'dp_cz1_next', 'dp_cz2_next',
  'dp_is_diptych', 'dp_recview_hook', 'dp_recview_cfg', 'dp_done_prev', 'dp_review_publish',
  'dp_tid', 'dp_a53_loaded', 'dp_have_left', 'dp_own_dir', 'dp_own_num', 'dp_dat_ok', 'dp_dat_checked',
  'dp_pair_seq', 'dp_predec_seq', 'dp_prewarm_a53', 'dp_prewarm_cnt', 'dp_prewarm_fail',
  'dp_img2_tramp', 'dp_lvl_tramp', 'dp_ov_on', 'dp_ov_ch', 'dp_ov_sadr0', 'dp_ov_sadr1',
  'dp_ov_sadr2', 'dp_ov_buf0', 'dp_ov_buf1', 'dp_prev_buf', 'dp_prev_ready', 'dp_split_on',
  'dp_ov_sync', 'dp_ov_release', 'dp_ov_render', 'dp_active_ch', 'dp_th_tramp', 'dp_split_publish',
  'dp_gray_render', 'dp_gray_drawn', 'dp_yield_img2', 'dp_ic_hook', 'dp_ic_ent', 'dp_ic_next',
  'dp_clock_hook', 'dp_commit_image',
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
  [0x601ee02f, 0xb0, 16, 'dp_th_dump'],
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
  m.st32(0x603679cc, 0x62000f00); // CR_GUI -> shooting class byte ptr
  m.st8(0x62000f00, 1);         // shooting class 1
  m.st32(0xa32db38c, 3);        // TH_PERMIT = TFT(1) | EVF(2)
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
  const thCaptured = [];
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
  const events = [];
  let onPwrSync = null;
  let simUsclk = 0x10000000;

  const execSub = (entry, regs = {}, maxSteps = 5_000_000, kind = 'call64') => {
    R[0] = regs.d0 ?? 0; R[1] = regs.d1 ?? 0; R[2] = regs.d2 ?? 0; R[3] = regs.d3 ?? 0;
    R[4] = regs.a0 ?? 0; R[5] = regs.a1 ?? 0; R[6] = regs.a2 ?? 0; R[7] = regs.a3 ?? 0;
    const savedSp = R[SP] || STACK_TOP;
    const spStart = kind === 'nested' ? savedSp - 256 : STACK_TOP - 64;
    R[SP] = spStart;
    const tramp = kind === 'nested' ? 0x60000040 : 0x60000020;
    if (kind === 'call64' || kind === 'call48' || kind === 'call32' || kind === 'call24' || kind === 'call16') {
      const fsz = kind === 'call64' ? 64 : (kind === 'call48' ? 48 : (kind === 'call32' ? 32 : (kind === 'call24' ? 24 : 16)));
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
    const donePc = (kind === 'call64' || kind === 'call48' || kind === 'call32' || kind === 'call24' || kind === 'call16') ? tramp + 7 : (kind === 'nested' ? tramp + 2 : RET_SENTINEL);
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
        else if (name === 'ov_hold') {
          holdLog.push({ ch: R[0], v: R[1] });
          if (R[1] === 1 && m.ld32(0x9bb903ac) === 96) events.push({ ev: 'ov_hold_rev', ch: R[0] });
          if (R[1] === 0 && (m.ld32(0x9bb90060) & 0x10) !== 0) events.push({ ev: 'ov_hold_off', ch: R[0] });
        }
        else if (name === 'dp_th_dump') {
          thCaptured.push({
            dev: m.ld32(R[4] + 0),
            fmt: m.ld32(R[4] + 12),
            rsz: m.ld32(R[4] + 16),
            fx: m.ld16(R[4] + 40),
            fy: m.ld16(R[4] + 42),
            sw: m.ld16(R[4] + 48),
            sh: m.ld16(R[4] + 50),
            dw: m.ld16(R[4] + 52),
            dh: m.ld16(R[4] + 54),
            tx: m.ld16(R[4] + 56),
            ty: m.ld16(R[4] + 58),
          });
        }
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
            if (path === 'C:\\DIPTYCH\\DIPTLOG.TXT') events.push({ ev: 'log_write' });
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
          const img2Bit4 = (m.ld32(0x9bb90060) & 0x10) !== 0;
          const ovOn = m.ld32(syms.dp_ov_on);
          dmaOps.push({ src: srcLo, dst: dstLo, len, img2Bit4, ovOn });
          if (len === 537600) events.push({ ev: 'dma_prev', img2Bit4, ovOn });
          if (len === 786432) events.push({ ev: 'dma_rev', img2Bit4, ovOn });
          const tmp = Buffer.from(readBytes(srcLo, len));
          writeBytes(dstLo, tmp);
          R[0] = 0;
        } else if (name === 'a53_pwr_sync') {
          pwrCalls.push({ qid: R[0], on: R[1] });
          m.st8(0xa32a8749, R[1] ? 1 : 0);
          if (onPwrSync) onPwrSync({ qid: R[0], on: R[1] });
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
              // Simulate A53 448x600 YUV422 preview at POOL_ADDR + 0x02f00000
              const prev = Buffer.alloc(537600);
              for (let i = 0; i < prev.length; i += 4) prev.writeUInt32LE(0x80608060, i);
              writeBytes(POOL_ADDR + 0x02f00000, prev);
              m.st32(ctrlVa + 32, 0x50524531); // "PRE1"
              m.st32(ctrlVa + 36, seqId);
              m.st32(ctrlVa + 40, 537600);
            }
          } else if (mg === 0x44495032 && forceDip2Err) {
            m.st32(ctrlVa + 32, 0x45525231);
            m.st32(ctrlVa + 36, 0);
          } else if (forceA53Err) {
            m.st32(ctrlVa + 32, 0x45525231);
            m.st32(ctrlVa + 36, 0);
          } else {
            writeBytes(POOL_ADDR + 0x02000000, a53JpgOut);
            // Simulate A53 768x512 YUV422 stitched auto-review at POOL_ADDR + 0x02f00000
            const rev = Buffer.alloc(786432);
            for (let i = 0; i < rev.length; i += 4) rev.writeUInt32LE(0x80908090, i);
            writeBytes(POOL_ADDR + 0x02f00000, rev);
            m.st32(ctrlVa + 32, 0x4a504731);
            m.st32(ctrlVa + 36, a53JpgOut.length);
            m.st32(ctrlVa + 44, 786432);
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
    setAspect: v => { curAspect = v; m.st8(CR_BUF + 0x286, v); m.st8(0x62920986, v); },
    readBytes,
    a53JpgOut,
    setFailPid10: v => { failPid10 = v; },
    setFailAllPools: v => { failAllPools = v; },
    setForceA53Err: v => { forceA53Err = v; },
    setForceDip2Err: v => { forceDip2Err = v; },
    setForceDippErr: v => { forceDippErr = v; },
    setPendingReport: v => { pendingReport = v; },
    setOnPwrSync: fn => { onPwrSync = fn; },
    events,
    ctrlMagics,
    fileReads,
    fileOpenModes,
    getHbCount: () => hbCount,
    holdLog,
    thCaptured,
    writeBytes,
    getLockDepth: () => lockDepth,
    resetTrace: () => {
      pwrCalls.length = 0; rpcCmds.length = 0; dmaOps.length = 0; poolOps.length = 0;
      logs.length = 0; ctrlMagics.length = 0; fileReads.length = 0; fileOpenModes.length = 0;
      holdLog.length = 0; thCaptured.length = 0; hbCount = 0; events.length = 0;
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
  e.setAspect(8);
  // Seed recognizable stock IMG2 register values on TFT
  const stockRegs = [
    [0x394, 0x111111], [0x3ac, 0x22], [0x3c4, 0x33], [0x404, 7],
    [0x438, 0x4444], [0x43c, 0x5555], [0x504, 1], [0x508, 2],
    [0x50c, 3], [0x510, 4], [0x514, 5], [0x518, 6], [0x624, 0x80],
  ];
  for (const [off, val] of stockRegs) m.st32(0x9bb90000 + off, val);
  m.st32(0x9bb903d8, 0x00002a00); // SPOS bits 14:8
  m.st32(0x9bb90440, 0x00000123); // AREA3

  // Publish STITCH 60% on TFT (ch=2) -> v5.1 renders right-half matte gray panel with centered card
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 60 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  assert.equal(m.ld32(syms.dp_ov_ch), 2);
  assert.equal(m.ld32(syms.dp_split_on), 1, 'STITCH must keep left-live/right-gray (split=1)');
  assert.equal(m.ld32(syms.dp_gray_drawn), 1, 'dp_gray_drawn must be 1');
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0x10, 'IMG2 bit 4 must be enabled');
  assert.equal(m.ld32(0x9bb903ac), 56, 'DMALD must be 56 for 448x600 gray panel');
  assert.equal(m.ld32(0x9bb903c4), 56, 'DMABN must be 56 for 448x600 gray panel');
  assert.equal(m.ld32(0x9bb90404), 0);
  assert.equal(m.ld32(0x9bb90624), 0x100);
  assert.equal(m.ld32(0x9bb90438) >>> 0, ((98 + 452) << 16) | 448, 'TFT right-half AREA1');
  assert.equal(m.ld32(0x9bb90504), 0, 'TFT 1:1 unscaled IMG2RSZ1=0');
  assert.equal((m.ld32(0x9bb903d8) & 0x7f00), 0);
  assert(e.holdLog.length >= 2 && e.holdLog[0].v === 0 && e.holdLog[1].v === 1, 'must bracket with ov_hold(ch,0/1)');
  // Verify white left-edge divider & matte-gray + centered status card pixels in 448x600 dp_prev_buf
  assert.equal(m.ld32(syms.dp_prev_buf) >>> 0, 0x80eb80eb, 'x=0..1 divider must be YUV_WHITE');
  assert.equal(m.ld32(syms.dp_prev_buf + 64) >>> 0, 0x80408040, 'background must be YUV_GRAY');
  const px = e.readBytes(syms.dp_prev_buf + 282 * 896 + 192, 256 * 2);
  const uniq = new Set();
  for (let i = 0; i < px.length; i += 4) uniq.add(px.readUInt32LE(i));
  const cardPx = e.readBytes(syms.dp_prev_buf + 297 * 896 + 192, 256 * 2);
  for (let i = 0; i < cardPx.length; i += 4) uniq.add(cardPx.readUInt32LE(i));
  const barPx = e.readBytes(syms.dp_prev_buf + 307 * 896 + 192, 256 * 2);
  for (let i = 0; i < barPx.length; i += 4) uniq.add(barPx.readUInt32LE(i));
  assert(uniq.size >= 4, `expected >=4 distinct YUV colors in centered card, got ${uniq.size}`);

  // Verify dp_img2_tramp preserves IMG2 bit 4 in Live View, yields when GUI_STATE != 0x0801
  const stateVa = 0x62005000;
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  m.st32(stateVa + 4, 0); // stock IMG2 slot empty
  m.st32(stateVa + 16, 0); // stock planc[1] = 0
  const runImg2Tramp = (guiState, stockImg2 = 0, thPermit = 3) => {
    m.st32(0x603679e4, guiState);
    m.st32(0xa32db38c, thPermit);
    m.st32(stateVa + 4, stockImg2);
    // Fake caller frame: (4,sp)=stateVa, (8,sp)=2 (TFT)
    R[SP] = STACK_TOP - 64;
    m.st32(R[SP] + 4, stateVa);
    m.st32(R[SP] + 8, 2);
    R[1] = 0x20; // IMG1 set
    R[PC] = syms.dp_img2_tramp;
    for (let i = 0; i < 250; i++) {
      if (R[PC] === 0x60209482) return { dst: 'skip', d1: R[1], a0: R[4] };
      if (R[PC] === 0x6020945d) return { dst: 'native', d1: R[1], a0: R[4] };
      step();
    }
    assert.fail('dp_img2_tramp did not exit');
  };
  const rKeep = runImg2Tramp(0x0108, 0, 3);
  assert.deepEqual({ dst: rKeep.dst, d1: rKeep.d1 }, { dst: 'skip', d1: 0x30 }, 'must keep IMG2 bit 4 in LV');
  const rTh0 = runImg2Tramp(0x0108, 0, 0);
  assert.deepEqual({ dst: rTh0.dst, d1: rTh0.d1 }, { dst: 'skip', d1: 0x20 }, 'must yield when TH_PERMIT=0 (RecView/shutter)');
  const rGui = runImg2Tramp(0x0417, 0, 3);
  assert.deepEqual({ dst: rGui.dst, d1: rGui.d1 }, { dst: 'skip', d1: 0x20 }, 'must yield when GUI_STATE != 0x0108');
  // Test 6b: stock IMG2 takeover triggers dp_yield_img2 -> restores 12 non-SADR regs + SPOS + AREA3!
  const yRes = runImg2Tramp(0x0108, 0x98d4d800, 3);
  assert.deepEqual(yRes, { dst: 'native', d1: 0x20, a0: stateVa + 4 }, 'stock IMG2 must restore & jump to native');
  assert.equal(m.ld32(syms.dp_ov_on), 0, 'dp_yield_img2 must clear dp_ov_on');
  for (const [off, val] of stockRegs.slice(1)) {
    assert.equal(m.ld32(0x9bb90000 + off) >>> 0, val, `dp_yield_img2 failed to restore TFT reg ${off.toString(16)}`);
  }
  assert.equal(m.ld32(0x9bb903d8) >>> 0, 0x2a00, 'dp_yield_img2 TFT SPOS not restored');
  assert.equal(m.ld32(0x9bb90440) >>> 0, 0x123, 'dp_yield_img2 TFT AREA3 not restored');
  // Simulate stock IMG2 takeover finishing & releasing before re-publish for EVF switch test
  m.st32(0x9bb90394, 0x111111);
  m.st32(0x9bb90060, 0x20);
  m.st32(0xa32db38c, 3);
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 60 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 1);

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
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 65 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_ch), 1);
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0, 'old TFT IMG2 must be disabled');
  for (const [off, val] of stockRegs) assert.equal(m.ld32(0x9bb90000 + off) >>> 0, val, `TFT reg ${off.toString(16)} not restored`);
  assert.equal(m.ld32(0x9bb903d8) >>> 0, 0x2a00, 'TFT SPOS not restored');
  assert.equal(m.ld32(0x9bb90440) >>> 0, 0x123, 'TFT AREA3 not restored');
  assert.equal(m.ld32(0x9bb88440) >>> 0, 41 + 33, 'two-field EVF IMG2AREA3 must be vstart + 33');
  assert.equal((m.ld32(0x9bb8843c) & 0xffff), 533, 'two-field EVF height must be 533');
  assert.equal(m.ld32(0x9bb88438) >>> 0, ((48 + 802) << 16) | 798, 'two-field EVF right-half AREA1');

  // Release on leaving mode 8 (even with DMAEN bit 4 already cleared — tests Bug #1/#2 fix!)
  m.st32(0x9bb88060, 0x20); // bit 4 cleared before release
  e.execSub(syms.dp_ov_release, {}, 1_000_000, 'call24');
  assert.equal(m.ld32(syms.dp_ov_on), 0);
  assert.equal(m.ld32(syms.dp_gray_drawn), 0);
  assert.equal((m.ld32(0x9bb88060) & 0x10), 0);
  assert.equal(m.ld32(0x9bb883ac), 0, 'EVF DMALD must be restored even when bit 4 was cleared');
  assert.equal(e.getLockDepth(), 0);
  // Test 6c: TH_PERMIT == 0 releases overlay in dp_ov_sync
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 60 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  m.st32(0xa32db38c, 0);
  e.execSub(syms.dp_ov_sync, { d0: 5, d1: 60 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 0, 'dp_ov_sync must release when TH_PERMIT=0');
  m.st32(0xa32db38c, 3);
  console.log('[pass] Test 6: IMG2 gray panel lifecycle (TFT, EVF, dp_yield_img2, TH_PERMIT, 13-reg restore)');
}

// --- Test 7: v5.1 Dual-Side Split-Screen Half-Frame Preview ---
{
  const e = createEnv();
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  m.st32(syms.dp_a53_loaded, 1);
  m.st8(0xa32a8749, 1);
  e.addFnode(100);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));
  e.setAspect(8);
  m.st8(0x62920986, 8);
  // Pre-seed half-width IMG1AREA1 (450 px) to verify atomic VSYNC swap inside ov_hold
  m.st32(0x9bb9042c, ((98 + 450) << 16) | 450);
  m.st32(0x9bb8842c, ((48 + 800) << 16) | 800);
  e.execSub(syms.dp_bg_poll); // arm baseline=100 -> Shot 1 (READY_1)

  // 7a. Shot 1 idle (READY_1): Left = Live (IMG1), Right = Matte Gray + centered card (IMG2)
  assert.equal(m.ld32(syms.dp_split_on), 1, 'Shot 1 READY_1 must set dp_split_on=1');
  assert.equal(m.ld32(syms.dp_gray_drawn), 1, 'Shot 1 must render matte gray canvas');
  assert.equal(m.ld32(0x9bb90438) >>> 0, ((98 + 452) << 16) | 448, 'Shot 1 TFT IMG2 must be on RIGHT half');
  assert.equal(m.ld32(0x9bb9042c) >>> 0, (98 << 16) | 450, 'Shot 1 atomic swap must put TFT IMG1 on LEFT half');
  assert.equal(m.ld32(syms.dp_prev_buf) >>> 0, 0x80eb80eb, 'Shot 1 gray left-edge divider must be white');
  assert.equal(m.ld32(syms.dp_prev_buf + 64) >>> 0, 0x80408040, 'Shot 1 panel must be YUV_GRAY');

  // 7b. Shot 1 DIPP -> DMA copies 537,600 B preview, stamps badge, switches to Shot 2 (split=2)!
  e.addFnode(101);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('SPLIT_L'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_prev_ready), 1, 'dp_prev_ready must be 1 after DIPP');
  assert.equal(m.ld32(syms.dp_gray_drawn), 0, 'dp_gray_drawn must clear when Shot 1 preview arrives');
  assert.equal(m.ld32(syms.dp_split_on), 2, 'dp_split_on must be 2 in READY_2');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  assert.equal(m.ld32(0x9bb90394) >>> 0, ((syms.dp_prev_buf + 0x40000000) >>> 4), 'IMG2 must point to dp_prev_buf');
  assert.equal(m.ld32(0x9bb903ac), 56, 'DMALD must be 56');
  assert.equal(m.ld32(0x9bb903c4), 56, 'DMABN must be 56');
  assert.equal(m.ld32(0x9bb90438) >>> 0, (98 << 16) | 448, 'Shot 2 TFT IMG2 must move to LEFT half');
  assert.equal(m.ld32(0x9bb9043c) >>> 0, (8 << 16) | 600, 'TFT left-half AREA2');
  assert.equal(m.ld32(0x9bb9042c) >>> 0, ((98 + 450) << 16) | 450, 'Shot 2 atomic swap must put TFT IMG1 on RIGHT half');
  assert.equal(m.ld32(0x9bb90504), 0, 'TFT 1:1 unscaled IMG2RSZ1=0');
  assert.equal(m.ld32(0x9bb90508), 4096, 'TFT RSZ2=4096');
  assert.equal(m.ld32(0x9bb90510), 4096, 'TFT RSZ4=4096');
  // Verify "2/2" badge rendered into 448x600 dp_prev_buf
  const ppx = e.readBytes(syms.dp_prev_buf + 571 * 896, 128);
  const buniq = new Set();
  for (let i = 0; i < ppx.length; i += 4) buniq.add(ppx.readUInt32LE(i));
  assert(buniq.size >= 3, `expected >=3 colors in badge area, got ${buniq.size}`);

  // 7c. dp_th_tramp on TFT & EVF for mode 1 (LEFT live), mode 2 (RIGHT live), race-free LV entry (split=0, CR_A1=8)
  const reqVa = 0x62006000;
  const runTh = (dev, fmt, sw, sh, dw, dh, gui = 0x0108, split = 2, aspect = 8, movie = 0, thPermit = 3) => {
    e.thCaptured.length = 0;
    m.st32(0x603679e4, gui);
    m.st32(0x62946da0, movie);
    m.st32(0xa32db38c, thPermit);
    m.st32(syms.dp_split_on, split);
    m.st8(0x62920986, aspect);
    const buf = Buffer.alloc(224, 0);
    buf.writeUInt32LE(dev, 0);
    buf.writeUInt32LE(fmt, 12);
    buf.writeUInt32LE(0, 16);
    buf.writeUInt16LE(sw, 48);
    buf.writeUInt16LE(sh, 50);
    buf.writeUInt16LE(dw, 52);
    buf.writeUInt16LE(dh, 54);
    e.writeBytes(reqVa, buf);
    // Fake dp_th_resume as ret [d2,d3,a2,a3],76
    e.writeBytes(0x601e9d90, Buffer.from([0xdf, 0xf0, 76]));
    const tramp = 0x60000080;
    const b = Buffer.alloc(7);
    b[0] = 0xdd; b.writeInt32LE((syms.dp_th_tramp - tramp) | 0, 1); b[5] = 0xf0; b[6] = 76;
    e.writeBytes(tramp, b);
    R[4] = reqVa; R[SP] = STACK_TOP - 64; R[PC] = tramp;
    for (let i = 0; i < 600 && R[PC] !== tramp + 7; i++) {
      if (R[PC] === 0x601ee02f) {
        e.thCaptured.push({
          dev: m.ld32(R[4] + 0), fmt: m.ld32(R[4] + 12), rsz: m.ld32(R[4] + 16),
          fx: m.ld16(R[4] + 40), fy: m.ld16(R[4] + 42),
          sw: m.ld16(R[4] + 48), sh: m.ld16(R[4] + 50),
          dw: m.ld16(R[4] + 52), dh: m.ld16(R[4] + 54),
          tx: m.ld16(R[4] + 56), ty: m.ld16(R[4] + 58),
        });
      }
      step();
    }
    assert.equal(R[PC], tramp + 7, 'dp_th_tramp did not return cleanly');
    assert(e.readBytes(reqVa, 224).equals(buf), 'caller TH request MUST remain unmodified!');
    assert.equal(e.thCaptured.length, 1);
    return e.thCaptured[0];
  };
  // Shot 1 (split=1): LEFT live
  const rTft1 = runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 1);
  assert.deepEqual(
    { fx: rTft1.fx, sw: rTft1.sw, dw: rTft1.dw, dh: rTft1.dh, tx: rTft1.tx, ty: rTft1.ty },
    { fx: 314, sw: 810, dw: 450, dh: 600, tx: 0, ty: 0 },
  );
  const rEvf1 = runTh(2, 1, 1280, 960, 1600, 1200, 0x0108, 1);
  assert.deepEqual(
    { fx: rEvf1.fx, sw: rEvf1.sw, dw: rEvf1.dw, dh: rEvf1.dh, tx: rEvf1.tx, ty: rEvf1.ty },
    { fx: 280, sw: 720, dw: 800, dh: 1066, tx: 0, ty: 66 },
  );
  // Shot 2 (split=2): RIGHT live
  const rTft2 = runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 2);
  assert.deepEqual(
    { fx: rTft2.fx, sw: rTft2.sw, dw: rTft2.dw, dh: rTft2.dh, tx: rTft2.tx, ty: rTft2.ty },
    { fx: 314, sw: 810, dw: 450, dh: 600, tx: 450, ty: 0 },
  );
  const rEvf2 = runTh(2, 1, 1280, 960, 1600, 1200, 0x0108, 2);
  assert.deepEqual(
    { fx: rEvf2.fx, sw: rEvf2.sw, dw: rEvf2.dw, dh: rEvf2.dh, tx: rEvf2.tx, ty: rEvf2.ty },
    { fx: 280, sw: 720, dw: 800, dh: 1066, tx: 800, ty: 66 },
  );
  // Race-free LV entry (split=0, CR_A1=8, dat_ok=1)
  m.st32(syms.dp_have_left, 0); m.st32(syms.dp_prev_ready, 0);
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 0, 8).tx, 0, 'race-free entry Shot 1 -> tx=0');
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 0, 8).dw, 450, 'race-free entry Shot 1 -> dw=450');
  m.st32(syms.dp_have_left, 1); m.st32(syms.dp_prev_ready, 1);
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 0, 8).tx, 450, 'race-free entry Shot 2 -> tx=450');
  // Pass-through checks: MENU (0x0417), Movie (CR_M44=1), RecView (fmt=0), Mode 1 (CR_A1=1), TH_PERMIT=0
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0417, 2, 8).dw, 900, 'MENU must pass through');
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 2, 8, 1).dw, 900, 'Movie must pass through');
  assert.equal(runTh(1, 0, 1440, 1080, 900, 600, 0x0108, 2, 8).dw, 900, 'RecView fmt=0 must pass through');
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 0, 1).dw, 900, 'Mode 1 must pass through');
  assert.equal(runTh(1, 1, 1440, 1080, 900, 600, 0x0108, 2, 8, 0, 0).dw, 900, 'TH_PERMIT=0 must pass through');
  m.st32(0xa32db38c, 3);
  m.st32(0x603679e4, 0x0108);
  m.st32(0x62946da0, 0);
  m.st8(0x62920986, 8);
  m.st32(syms.dp_split_on, 2);

  // 7d. dp_gvf hides center 3:4 frame lines (8 -> 1) when split_on=1 OR 2, restores (8 -> 9) when split_on=0
  const checkGvf = (splitOn, expect) => {
    m.st32(syms.dp_split_on, splitOn);
    const v = 0x62003000;
    m.st32(v, 0);
    const tramp = 0x60000090;
    const b = Buffer.alloc(7);
    b[0] = 0xdd; b.writeInt32LE((syms.dp_gvf - tramp) | 0, 1); b[5] = 0xf0; b[6] = 28;
    e.writeBytes(tramp, b);
    R[0] = 269; R[4] = v; R[SP] = STACK_TOP - 64; R[PC] = tramp;
    for (let i = 0; i < 200 && R[PC] !== tramp + 7; i++) {
      if (R[PC] === 0x610f1346) { m.st32(R[4], 8); R[0] = 0; }
      step();
    }
    assert.equal(m.ld32(v), expect);
  };
  checkGvf(0, 9);
  checkGvf(1, 1);
  checkGvf(2, 1);
  m.st32(syms.dp_split_on, 2);

  // 7e. Two-field EVF Shot 2 split preview geometry + atomic EVF IMG1AREA1 swap
  m.st32(0x9bb90060, 0x10);
  m.st32(0x9bb88060, 0x20);
  m.st32(0x9bb88720, 0x00000000);
  m.st8(0xa32c1f44, 2);
  e.execSub(syms.dp_ov_sync, { d0: 4, d1: 100 }, 2_000_000, 'call32');
  assert.equal(m.ld32(0x9bb88438) >>> 0, (48 << 16) | 798, 'two-field EVF Shot 2 left-half AREA1');
  assert.equal(m.ld32(0x9bb8843c) >>> 0, ((33 + 41) << 16) | 533, 'two-field EVF split AREA2');
  assert.equal(m.ld32(0x9bb88440) >>> 0, 74, 'two-field EVF split AREA3');
  assert.equal(m.ld32(0x9bb88504), 0x11, 'EVF split IMG2RSZ1=0x11');
  assert.equal(m.ld32(0x9bb88508), 2297, 'EVF split RSZ2');
  assert.equal(m.ld32(0x9bb88510), 2296, 'two-field EVF split RSZ4');
  assert.equal(m.ld32(0x9bb8842c) >>> 0, ((48 + 800) << 16) | 800, 'EVF Shot 2 atomic swap IMG1 right half');

  // 7f. Shot 2 stitch switches straight back to Left-Live / Right-Gray (split=1) + DONE 100% card
  m.st32(0x9bb88060, 0x10);
  m.st32(0x9bb90060, 0x20);
  m.st8(0xa32c1f44, 1);
  e.resetTrace();
  e.setPendingReport(true);
  e.addFnode(102);
  e.files.set('C:\\DCIM\\100OMSYS\\P2040102.JPG', e.fakeJpg('SPLIT_R'));
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_split_on), 1, 'Shot 2 stitch/DONE must keep left-live/right-gray (split=1)');
  assert.equal(m.ld32(syms.dp_prev_ready), 0, 'Shot 2 must clear dp_prev_ready');
  assert.equal(m.ld32(syms.dp_gray_drawn), 1, 'DONE must render matte gray right panel');
  assert.equal(m.ld32(0x9bb90438) >>> 0, ((98 + 452) << 16) | 448, 'DONE TFT IMG2 must be on RIGHT half');
  assert.equal(m.ld32(0x9bb9042c) >>> 0, (98 << 16) | 450, 'DONE atomic swap must put TFT IMG1 on LEFT half');
  assert.equal(e.dcfRegistered.length, 1);
  assert.equal(e.getLockDepth(), 0);
  console.log('[pass] Test 7: v5.1 Dual-Side Split-Screen (Shot 1 L-live/R-gray, Shot 2 L-frozen/R-live, atomic swap, race-free TH)');
}

// --- Test 8: v5.2 dp_gvl (8->1) + dp_ic_hook SCP cell/topbar swap + d1 preservation ---
{
  const e = createEnv();
  const varVa = 0x62003000;
  const gvlNextStub = 0x60000120;
  const icNextStub = 0x60000140;
  m.st32(syms.dp_gvl_next, gvlNextStub);
  m.st32(syms.dp_ic_next, icNextStub);

  // 8a. dp_gvl maps 8 -> 1 and tail-jumps to dp_gvl_next for XPan (6)
  e.setAspect(8);
  m.st8(0x62920986, 8);
  m.st32(varVa, 0);
  const tramp = 0x600000a0;
  const b = Buffer.alloc(7);
  b[0] = 0xdd; b.writeInt32LE((syms.dp_gvl - tramp) | 0, 1); b[5] = 0xf0; b[6] = 28;
  e.writeBytes(tramp, b);
  R[0] = 269; R[4] = varVa; R[SP] = STACK_TOP - 64; R[PC] = tramp;
  for (let i = 0; i < 200 && R[PC] !== tramp + 7; i++) {
    if (R[PC] === 0x610f1346) { m.st32(R[4], 8); R[0] = 0; }
    step();
  }
  assert.equal(m.ld32(varVa), 1, 'dp_gvl must map 8 -> 1');

  m.st8(0x62920986, 6);
  R[0] = 269; R[4] = varVa; R[SP] = STACK_TOP - 64; R[PC] = syms.dp_gvl;
  for (let i = 0; i < 20 && R[PC] !== gvlNextStub; i++) step();
  assert.equal(R[PC], gvlNextStub, 'dp_gvl must tail-jump to dp_gvl_next for XPan (6)');

  // 8b. dp_ic_hook swaps 5869/5919 -> 0x7fd2, 10939 -> 0x7fd1 (shooting only), preserves d1 on chain
  const callIc = (id, guiClass = 1, aspect = 8) => {
    m.st8(0x62920986, aspect);
    m.st8(0x62000f00, guiClass);
    e.writeBytes(icNextStub, Buffer.from([0xde, 0x00, 0x00])); // retf [],0
    const icTramp = 0x600000c0;
    const cb = Buffer.alloc(7);
    cb[0] = 0xdd; cb.writeInt32LE((syms.dp_ic_hook - icTramp) | 0, 1); cb[5] = 0x00; cb[6] = 0x00;
    e.writeBytes(icTramp, cb);
    R[0] = id; R[1] = 0xdeadbeef; R[4] = 0; R[SP] = STACK_TOP - 64;
    R[PC] = icTramp;
    for (let i = 0; i < 120 && R[PC] !== icTramp + 7; i++) step();
    assert.equal(R[PC], icTramp + 7, `dp_ic_hook did not return for id=${id}`);
    return { a0: R[4] >>> 0, d1: R[1] >>> 0 };
  };
  assert.equal(callIc(0x7fd0).a0, syms.dp_ic_ent + 0);
  assert.equal(callIc(0x7fd1).a0, syms.dp_ic_ent + 4);
  assert.equal(callIc(0x7fd2).a0, syms.dp_ic_ent + 8);
  assert.equal(callIc(5869, 1, 8).a0, syms.dp_ic_ent + 8, 'SCP cell 5869 -> 0x7fd2');
  assert.equal(callIc(5919, 1, 8).a0, syms.dp_ic_ent + 8, 'SCP cell 5919 -> 0x7fd2');
  assert.equal(callIc(10939, 1, 8).a0, syms.dp_ic_ent + 4, 'top-bar 10939 -> 0x7fd1 in shooting');
  assert.deepEqual(callIc(10939, 5, 8), { a0: icNextStub, d1: 10939 }, 'Playback class 5 must NOT swap 10939 and must restore d1');
  assert.deepEqual(callIc(5869, 1, 1), { a0: icNextStub, d1: 5869 }, 'Mode 1 must NOT swap 5869 and must restore d1');
  console.log('[pass] Test 8: v5.2 dp_gvl (8->1) + dp_ic_hook SCP cell/topbar swap & d1 preservation');
}

// --- Test 9: v5.3 Touch-AF dp_gv (8->1) + Stitched Auto-Review (dp_recview_hook + full-screen IMG2) ---
{
  const e = createEnv();
  const varVa = 0x62003000;
  const gvNextStub = 0x60000160;
  m.st32(syms.dp_gv_next, gvNextStub);

  // 9a. dp_gv maps 8 -> 1 and tail-jumps to dp_gv_next for XPan (6)
  e.setAspect(8);
  m.st8(0x62920986, 8);
  m.st32(varVa, 0);
  const tramp = 0x600000d0;
  const b = Buffer.alloc(7);
  b[0] = 0xdd; b.writeInt32LE((syms.dp_gv - tramp) | 0, 1); b[5] = 0xf0; b[6] = 28;
  e.writeBytes(tramp, b);
  R[0] = 269; R[4] = varVa; R[SP] = STACK_TOP - 64; R[PC] = tramp;
  for (let i = 0; i < 200 && R[PC] !== tramp + 7; i++) {
    if (R[PC] === 0x610f1346) { m.st32(R[4], 8); R[0] = 0; }
    step();
  }
  assert.equal(m.ld32(varVa), 1, 'dp_gv must map 8 -> 1');

  m.st8(0x62920986, 6);
  R[0] = 269; R[4] = varVa; R[SP] = STACK_TOP - 64; R[PC] = syms.dp_gv;
  for (let i = 0; i < 20 && R[PC] !== gvNextStub; i++) step();
  assert.equal(R[PC], gvNextStub, 'dp_gv must tail-jump to dp_gv_next for XPan (6)');

  // 9b. dp_recview_hook suppresses single-shot RecView in mode 8 & records user config
  const objVa = 0x62004000;
  m.st32(objVa + 416, 4); // user stock RecView = 4 (e.g. 2s)
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  const callRv = (aspect, movie = 0) => {
    m.st8(0x62920986, aspect);
    m.st32(0x62946da0, movie);
    const rt = 0x600000e0;
    const rb = Buffer.alloc(7);
    rb[0] = 0xdd; rb.writeInt32LE((syms.dp_recview_hook - rt) | 0, 1); rb[5] = 0x00; rb[6] = 0x00;
    e.writeBytes(rt, rb);
    R[4] = objVa; R[0] = 99; R[SP] = STACK_TOP - 64; R[PC] = rt;
    for (let i = 0; i < 60 && R[PC] !== rt + 7; i++) step();
    assert.equal(R[PC], rt + 7);
    return R[0];
  };
  assert.equal(callRv(1, 0), 4, 'Mode 1 must return stock RecView untouched');
  assert.equal(callRv(8, 1), 4, 'Movie mode must return stock RecView untouched');
  assert.equal(callRv(8, 0), 0, 'Diptych photo mode must suppress single-shot RecView');
  assert.equal(m.ld32(syms.dp_recview_cfg), 4, 'dp_recview_cfg must latch stock RecView=4');

  // 9c. Shot 2 stitch with dp_recview_cfg=4 shows full-screen 900x600 stitched review on TFT & 1600x1066 on EVF!
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  m.st32(syms.dp_a53_loaded, 1);
  m.st8(0xa32a8749, 1);
  e.setAspect(8);
  m.st8(0x62920986, 8);
  e.addFnode(100); e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));
  e.execSub(syms.dp_bg_poll);
  e.addFnode(101); e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('REV_L'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  e.addFnode(102); e.files.set('C:\\DCIM\\100OMSYS\\P2040102.JPG', e.fakeJpg('REV_R'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_done_prev), 1, 'dp_done_prev must be 1 after Shot 2 stitch');
  assert.equal(m.ld32(syms.dp_split_on), 1, 'dp_split_on stays 1 for left-live return');
  assert.equal(m.ld32(0x9bb90438) >>> 0, (98 << 16) | 900, 'TFT full-screen review AREA1');
  assert.equal(m.ld32(0x9bb9043c) >>> 0, (8 << 16) | 600, 'TFT full-screen review AREA2');
  assert.equal(m.ld32(0x9bb903ac), 96, 'Review DMALD=96 (1536 B stride)');
  assert.equal(m.ld32(0x9bb903c4), 96, 'Review DMABN=96');
  assert.equal(m.ld32(0x9bb90508), 3494, 'TFT review RSZ2');
  assert.equal(m.ld32(0x9bb90510), 3488, 'TFT review RSZ4');

  // EVF progressive & two-field review geometry
  m.st32(0x9bb90060, 0x10);
  m.st32(0x9bb88060, 0x20);
  m.st32(0x9bb88720, 0x01000000);
  m.st8(0xa32c1f44, 2);
  e.execSub(syms.dp_ov_sync, { d0: 6, d1: 100 }, 2_000_000, 'call32');
  assert.equal(m.ld32(0x9bb88438) >>> 0, (48 << 16) | 1600, 'EVF review AREA1');
  assert.equal(m.ld32(0x9bb8843c) >>> 0, ((41 + 66) << 16) | 1066, 'EVF progressive review AREA2');
  assert.equal(m.ld32(0x9bb88508), 1964, 'EVF review RSZ2');
  assert.equal(m.ld32(0x9bb88510), 1960, 'EVF progressive review RSZ4');

  m.st32(0x9bb88720, 0x00000000); // two-field EVF
  e.execSub(syms.dp_review_publish, { d0: 1 }, 2_000_000, 'call48');
  assert.equal(m.ld32(0x9bb88440) >>> 0, 74, 'EVF two-field review AREA3');
  assert.equal(m.ld32(0x9bb8843c) >>> 0, (74 << 16) | 533, 'EVF two-field review AREA2');
  assert.equal(m.ld32(0x9bb88510), 1956, 'EVF two-field review RSZ4');

  // Switch back to TFT & let dp_done_ticks expire -> returns to right-half matte gray panel!
  m.st32(0x9bb88060, 0x10);
  m.st32(0x9bb90060, 0x20);
  m.st8(0xa32c1f44, 1);
  for (let i = 0; i < 51; i++) e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(syms.dp_done_prev), 0, 'dp_done_prev must clear after review expires');
  assert.equal(m.ld32(0x9bb90438) >>> 0, ((98 + 452) << 16) | 448, 'must return to right-half gray panel');
  assert.equal(m.ld32(0x9bb903ac), 56, 'gray panel DMALD=56');

  // 9d. When user has RecView OFF (dp_recview_cfg == 0), Shot 2 shows right-half gray DONE card (no full-screen review)
  m.st32(syms.dp_recview_cfg, 0);
  e.addFnode(103); e.files.set('C:\\DCIM\\100OMSYS\\P2040103.JPG', e.fakeJpg('OFF_L'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  e.addFnode(104); e.files.set('C:\\DCIM\\100OMSYS\\P2040104.JPG', e.fakeJpg('OFF_R'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  assert.equal(m.ld32(0x9bb90438) >>> 0, ((98 + 452) << 16) | 448, 'RecView OFF must show right-half gray DONE card');
  assert.equal(m.ld32(0x9bb903ac), 56, 'RecView OFF DMALD=56');
  assert.equal(e.getLockDepth(), 0);
  console.log('[pass] Test 9: v5.3 Touch-AF dp_gv (8->1) + stitched auto-review (TFT/EVF, RecView gate)');
}

// --- Test 10: v5.4 dp_gc269 stack-safe tail-jump & 8->1 remap preserving d2, d3, a3 ---
{
  const e = createEnv();
  const clientObj = 0x62007000;
  const vtable = 0x62007100;
  const getFn = 0x60000180;
  const gcNextStub = 0x600001a0;
  const outVa = 0x62007200;
  m.st32(clientObj, vtable);
  m.st32(vtable + 12, getFn);
  m.st32(syms.dp_gc269_next, gcNextStub);
  // getFn stub: writes curAspect to *a1 and returns via retf [],0
  e.writeBytes(getFn, Buffer.from([0xde, 0x00, 0x00])); // retf [],0

  // Case A: CR_A1 == 8 -> calls (12,*a0), remaps 8 -> 1, sets dp_is_diptych=1, preserves d2/d3/a3 & SP
  e.setAspect(8);
  m.st8(0x62920986, 8);
  m.st32(outVa, 0);
  m.st32(syms.dp_is_diptych, 0);
  const spIn = STACK_TOP - 64;
  const tramp = 0x600000f0;
  const cb = Buffer.alloc(7);
  cb[0] = 0xdd; cb.writeInt32LE((syms.dp_gc269 - tramp) | 0, 1); cb[5] = 0x00; cb[6] = 12;
  e.writeBytes(tramp, cb);
  R[0] = 0; R[2] = 0x11223344; R[3] = 0x55667788; R[4] = clientObj; R[5] = outVa; R[7] = 0x88776655;
  R[SP] = spIn; R[PC] = tramp;
  for (let i = 0; i < 120 && R[PC] !== tramp + 7; i++) {
    if (R[PC] === getFn) {
      assert.equal(R[0], 269, 'dp_gc269 must query setting 269');
      m.st32(R[5], 8);
    }
    step();
  }
  assert.equal(R[PC], tramp + 7, 'dp_gc269 did not return cleanly for val=8');
  assert.equal(R[SP], spIn, 'dp_gc269 must restore exact caller SP');
  assert.equal(m.ld32(outVa), 1, 'dp_gc269 must remap 8 -> 1');
  assert.equal(m.ld32(syms.dp_is_diptych), 1, 'dp_gc269 must set dp_is_diptych=1');
  assert.equal(R[2] >>> 0, 0x11223344, 'dp_gc269 must preserve d2');
  assert.equal(R[3] >>> 0, 0x55667788, 'dp_gc269 must preserve d3');
  assert.equal(R[7] >>> 0, 0x88776655, 'dp_gc269 must preserve a3');

  // Case B: CR_A1 == 6 (XPan) -> tail-jumps straight to dp_gc269_next with untouched SP & regs
  m.st8(0x62920986, 6);
  R[0] = 269; R[2] = 0xaabbccdd; R[3] = 0x13579bdf; R[4] = clientObj; R[5] = outVa; R[7] = 0x2468ace0;
  R[SP] = spIn; R[PC] = syms.dp_gc269;
  for (let i = 0; i < 20 && R[PC] !== gcNextStub; i++) step();
  assert.equal(R[PC], gcNextStub, 'dp_gc269 must tail-jump to dp_gc269_next for XPan (6)');
  assert.equal(R[SP], spIn, 'dp_gc269 tail-jump must leave SP untouched');
  assert.equal(R[2] >>> 0, 0xaabbccdd);
  assert.equal(R[3] >>> 0, 0x13579bdf);
  assert.equal(R[7] >>> 0, 0x2468ace0);
  assert.equal(R[4] >>> 0, clientObj);
  assert.equal(R[5] >>> 0, outVa);
  console.log('[pass] Test 10: v5.4 dp_gc269 stack-safe tail-jump & 8->1 remap (preserves d2,d3,a3,SP)');
}

// --- Test 11: v5.5 dp_za1 / dp_za2 CapThr_ThroughImage aspect hooks (8->1, Movie 10 passthrough, XPan tail-jump) ---
{
  const e = createEnv();
  const crGar = 0x60c03559;
  const cz1Back = 0x60c043a3;
  const cz2Back = 0x60c02eb1;
  const cz1Next = 0x600001c0;
  const cz2Next = 0x600001d0;
  m.st32(syms.dp_cz1_next, cz1Next);
  m.st32(syms.dp_cz2_next, cz2Next);
  // cr_gar stub: ret [d2],16
  e.writeBytes(crGar, Buffer.from([0xdf, 0x80, 0x10]));

  const cases = [
    ['dp_za1', syms.dp_za1, cz1Back, cz1Next],
    ['dp_za2', syms.dp_za2, cz2Back, cz2Next],
  ];
  for (const [name, entry, back, next] of cases) {
    const spIn = STACK_TOP - 64;

    // Case A: CR_A1 == 8, cr_gar returns 8 -> remaps to 1, preserves d2, d3 (0x43870000), a2, a3, SP
    m.st8(0x62920986, 8);
    R[0] = 0; R[1] = 0;
    R[2] = 0x11223344; R[3] = 0x43870000; R[6] = 0x22334455; R[7] = 0x33445566;
    R[SP] = spIn; R[PC] = entry;
    for (let i = 0; i < 60 && R[PC] !== back; i++) {
      if (R[PC] === crGar) R[0] = 8;
      step();
    }
    assert.equal(R[PC], back, `${name} Case A did not reach back target`);
    assert.equal(R[0] >>> 0, 1, `${name} Case A must remap 8 -> 1`);
    assert.equal(R[2] >>> 0, 0x11223344, `${name} Case A must preserve d2`);
    assert.equal(R[3] >>> 0, 0x43870000, `${name} Case A must preserve d3`);
    assert.equal(R[6] >>> 0, 0x22334455, `${name} Case A must preserve a2`);
    assert.equal(R[7] >>> 0, 0x33445566, `${name} Case A must preserve a3`);
    assert.equal(R[SP], spIn, `${name} Case A must preserve SP`);

    // Case B: CR_A1 == 8, Movie mode (cr_gar returns 10) -> stays 10 untouched
    m.st8(0x62920986, 8);
    R[0] = 0; R[1] = 0;
    R[2] = 0x11223344; R[3] = 0x43870000; R[6] = 0x22334455; R[7] = 0x33445566;
    R[SP] = spIn; R[PC] = entry;
    for (let i = 0; i < 60 && R[PC] !== back; i++) {
      if (R[PC] === crGar) R[0] = 10;
      step();
    }
    assert.equal(R[PC], back, `${name} Case B did not reach back target`);
    assert.equal(R[0] >>> 0, 10, `${name} Case B must keep Movie aspect 10`);
    assert.equal(R[3] >>> 0, 0x43870000, `${name} Case B must preserve d3`);
    assert.equal(R[SP], spIn, `${name} Case B must preserve SP`);

    // Case C: CR_A1 == 6 (XPan) -> tail-jumps directly to next with untouched regs & SP
    m.st8(0x62920986, 6);
    R[0] = 0xdeadbeef; R[2] = 0xaabbccdd; R[3] = 0x43870000; R[6] = 0x55667788; R[7] = 0x99aabbcc;
    R[SP] = spIn; R[PC] = entry;
    for (let i = 0; i < 20 && R[PC] !== next; i++) step();
    assert.equal(R[PC], next, `${name} Case C must tail-jump to next for XPan (6)`);
    assert.equal(R[0] >>> 0, 0xdeadbeef, `${name} Case C must preserve d0`);
    assert.equal(R[2] >>> 0, 0xaabbccdd, `${name} Case C must preserve d2`);
    assert.equal(R[3] >>> 0, 0x43870000, `${name} Case C must preserve d3`);
    assert.equal(R[6] >>> 0, 0x55667788, `${name} Case C must preserve a2`);
    assert.equal(R[7] >>> 0, 0x99aabbcc, `${name} Case C must preserve a3`);
    assert.equal(R[SP], spIn, `${name} Case C must preserve SP`);
  }
  console.log('[pass] Test 11: v5.5 dp_za1/dp_za2 CapThr aspect hooks (8->1, Movie 10, XPan tail-jump)');
}

// --- Test 12: v5.6 Bug 1 (DMA blanking + review-before-log + RecView-OFF skip) & Bug 2 (instant WARM A53 abort/release) ---
{
  // 12a. Bug 1: Shot 1 preview DMA & Shot 2 review DMA must run with IMG2 bit 4 OFF (ov_on==0);
  //      full-screen review (DMALD=96) must publish BEFORE dp_write_log;
  //      RecView OFF must skip 786,432 B DMA; review expiry must blank IMG2 before repainting gray.
  const e = createEnv();
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  m.st32(syms.dp_dat_checked, 1);
  m.st32(syms.dp_dat_ok, 1);
  m.st32(syms.dp_a53_loaded, 1);
  m.st8(0xa32a8749, 1);
  m.st32(syms.dp_recview_cfg, 4); // RecView ON
  e.setAspect(8);
  e.addFnode(100); e.files.set('C:\\DCIM\\100OMSYS\\P2040100.JPG', e.fakeJpg('OLD'));
  e.execSub(syms.dp_bg_poll);

  // Shot 1 pre-decode -> dma_prev must happen while IMG2 bit 4 == 0 and dp_ov_on == 0
  e.resetTrace();
  e.addFnode(101); e.files.set('C:\\DCIM\\100OMSYS\\P2040101.JPG', e.fakeJpg('V56_L'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  const prevDma = e.events.find(x => x.ev === 'dma_prev');
  assert(prevDma, 'Shot 1 must perform 537,600 B preview DMA');
  assert.equal(prevDma.img2Bit4, false, 'IMG2 bit 4 must be OFF during Shot 1 preview DMA');
  assert.equal(prevDma.ovOn, 0, 'dp_ov_on must be 0 during Shot 1 preview DMA');

  // Shot 2 stitch -> dma_rev must happen while IMG2 bit 4 == 0 and dp_ov_on == 0;
  // ov_hold_rev (DMALD=96) must occur BEFORE log_write!
  e.resetTrace();
  e.addFnode(102); e.files.set('C:\\DCIM\\100OMSYS\\P2040102.JPG', e.fakeJpg('V56_R'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  const revIdx = e.events.findIndex(x => x.ev === 'dma_rev');
  const pubIdx = e.events.findIndex(x => x.ev === 'ov_hold_rev');
  const logIdx = e.events.findIndex(x => x.ev === 'log_write');
  assert(revIdx >= 0, 'Shot 2 with RecView ON must perform 786,432 B review DMA');
  assert.equal(e.events[revIdx].img2Bit4, false, 'IMG2 bit 4 must be OFF during Shot 2 review DMA');
  assert.equal(e.events[revIdx].ovOn, 0, 'dp_ov_on must be 0 during Shot 2 review DMA');
  assert(pubIdx > revIdx, 'review publish (DMALD=96) must happen after review DMA');
  assert(logIdx > pubIdx, 'review publish (DMALD=96) must happen BEFORE dp_write_log SD I/O');

  // Review expiry -> must release IMG2 (ov_hold_off) before returning to DMALD=56 gray panel
  e.resetTrace();
  for (let i = 0; i < 51; i++) e.execSub(syms.dp_bg_poll);
  assert(e.events.some(x => x.ev === 'ov_hold_off'), 'review expiry must release IMG2 before gray render');
  assert.equal(m.ld32(0x9bb903ac), 56, 'must return to gray DMALD=56');

  // RecView OFF -> must NOT DMA 786,432 B review at all
  m.st32(syms.dp_recview_cfg, 0);
  e.resetTrace();
  e.addFnode(103); e.files.set('C:\\DCIM\\100OMSYS\\P2040103.JPG', e.fakeJpg('OFF56_L'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  e.addFnode(104); e.files.set('C:\\DCIM\\100OMSYS\\P2040104.JPG', e.fakeJpg('OFF56_R'));
  e.setPendingReport(true);
  e.execSub(syms.dp_bg_poll);
  assert(!e.dmaOps.some(d => d.len === 786432), 'RecView OFF must skip 786,432 B review DMA');
  assert.equal(m.ld32(syms.dp_done_prev), 0);
  assert.equal(e.getLockDepth(), 0);
  console.log('[pass] Test 12a: v5.6 Bug 1 (DMA blanking, review-before-log, expiry release, RecView-OFF skip)');

  // 12b. Bug 2: switching CR_A1 from 8 -> 1 during WARM A53
  const e2 = createEnv();
  m.st32(0xa32df2cc, 32); // SEC_READY bit 5
  m.st32(syms.dp_tid, 1);  // worker already spawned so dp_clock_hook skips dp_mkw
  e2.setAspect(8);
  const stockRegs = [
    [0x394, 0x111111], [0x3ac, 0x22], [0x3c4, 0x33], [0x404, 7],
    [0x438, 0x4444], [0x43c, 0x5555], [0x504, 1], [0x508, 2],
    [0x50c, 3], [0x510, 4], [0x514, 5], [0x518, 6], [0x624, 0x80],
  ];
  for (const [off, val] of stockRegs) m.st32(0x9bb90000 + off, val);
  e2.execSub(syms.dp_ov_sync, { d0: 1, d1: 35 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  assert.equal(m.ld32(syms.dp_split_on), 1);
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0x10);

  // Switch CR_A1 to 1 (4:3) while dp_ov_on=1 & dp_split_on=1
  e2.setAspect(1);

  // Layer 1: dp_commit_image must NOT keep IMG2 bit 4 asserted when CR_A1 != 8
  const stateVa = 0x62005000;
  m.st32(stateVa + 16, 0);
  R[SP] = STACK_TOP - 64;
  m.st32(R[SP] + 4, stateVa);
  m.st32(R[SP] + 8, 2);
  R[1] = 0x20;
  R[PC] = syms.dp_commit_image;
  for (let i = 0; i < 80 && R[PC] !== 0x60209482; i++) step();
  assert.equal(R[PC], 0x60209482);
  assert.equal(R[1], 0x20, 'dp_commit_image must clear IMG2 bit 4 when CR_A1 != 8');

  // Layer 2: dp_th_tramp must pass through full-width (dw=900) even when dp_split_on==1
  const reqVa = 0x62006000;
  const thBuf = Buffer.alloc(224, 0);
  thBuf.writeUInt32LE(1, 0); thBuf.writeUInt32LE(1, 12);
  thBuf.writeUInt16LE(1440, 48); thBuf.writeUInt16LE(1080, 50);
  thBuf.writeUInt16LE(900, 52); thBuf.writeUInt16LE(600, 54);
  e2.writeBytes(reqVa, thBuf);
  e2.writeBytes(0x601e9d90, Buffer.from([0xdf, 0xf0, 76]));
  const thTramp = 0x60000080;
  const tb = Buffer.alloc(7);
  tb[0] = 0xdd; tb.writeInt32LE((syms.dp_th_tramp - thTramp) | 0, 1); tb[5] = 0xf0; tb[6] = 76;
  e2.writeBytes(thTramp, tb);
  e2.thCaptured.length = 0;
  R[4] = reqVa; R[SP] = STACK_TOP - 64; R[PC] = thTramp;
  for (let i = 0; i < 200 && R[PC] !== thTramp + 7; i++) {
    if (R[PC] === 0x601ee02f) {
      e2.thCaptured.push({
        dw: m.ld16(R[4] + 52), dh: m.ld16(R[4] + 54),
        tx: m.ld16(R[4] + 56), ty: m.ld16(R[4] + 58),
      });
    }
    step();
  }
  assert.equal(R[PC], thTramp + 7);
  assert.equal(e2.thCaptured.length, 1);
  assert.equal(e2.thCaptured[0].dw, 900, 'dp_th_tramp must pass through when CR_A1 != 8 even if dp_split_on=1');

  // Layer 3: dp_clock_hook must immediately release IMG2 & clear dp_split_on while preserving d1,d2,d3,a0,a1,a2,a3,sp
  const spIn = STACK_TOP - 512;
  m.st32(spIn + 396, 0x12345678);
  R[0] = 0; R[1] = 0x11112222; R[2] = 0x22223333; R[3] = 0x33334444;
  R[4] = 0x55556666; R[5] = 0x77778888; R[6] = 0x9999aaaa; R[7] = 0xbbbbcccc;
  R[SP] = spIn; R[PC] = syms.dp_clock_hook;
  for (let i = 0; i < 500 && R[PC] !== 0x610f0abd; i++) {
    if (R[PC] === 0x60076960) R[0] = 0x55aa; // LOCK
    step();
  }
  assert.equal(R[PC], 0x610f0abd, 'dp_clock_hook did not reach clock_back');
  assert.equal(R[SP], spIn, 'dp_clock_hook must preserve SP');
  assert.equal(R[0] >>> 0, 0x12345678, 'dp_clock_hook must load (396,sp) into d0');
  assert.equal(R[1] >>> 0, 0x11112222, 'dp_clock_hook must preserve d1');
  assert.equal(R[2] >>> 0, 0x22223333, 'dp_clock_hook must preserve d2');
  assert.equal(R[3] >>> 0, 0x33334444, 'dp_clock_hook must preserve d3');
  assert.equal(R[4] >>> 0, 0x55556666, 'dp_clock_hook must preserve a0');
  assert.equal(R[5] >>> 0, 0x77778888, 'dp_clock_hook must preserve a1');
  assert.equal(R[6] >>> 0, 0x9999aaaa, 'dp_clock_hook must preserve a2');
  assert.equal(R[7] >>> 0, 0xbbbbcccc, 'dp_clock_hook must preserve a3');
  assert.equal(m.ld32(syms.dp_ov_on), 0, 'dp_clock_hook must release overlay');
  assert.equal(m.ld32(syms.dp_split_on), 0, 'dp_clock_hook must clear dp_split_on');
  assert.equal((m.ld32(0x9bb90060) & 0x10), 0, 'dp_clock_hook must clear IMG2 bit 4');
  for (const [off, val] of stockRegs) {
    assert.equal(m.ld32(0x9bb90000 + off) >>> 0, val, `dp_clock_hook failed to restore reg ${off.toString(16)}`);
  }

  // Layer 4: dp_ov_sync(1, 50) with CR_A1 == 1 must release instead of redrawing
  e2.setAspect(8);
  e2.execSub(syms.dp_ov_sync, { d0: 1, d1: 35 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 1);
  e2.setAspect(1);
  e2.execSub(syms.dp_ov_sync, { d0: 1, d1: 50 }, 2_000_000, 'call32');
  assert.equal(m.ld32(syms.dp_ov_on), 0, 'dp_ov_sync must release when CR_A1 != 8');
  assert.equal(m.ld32(syms.dp_split_on), 0, 'dp_ov_sync must clear dp_split_on when CR_A1 != 8');

  // Layer 5: dp_prewarm_a53 aborts cleanly after a53_pwr_sync if user switched CR_A1 != 8
  e2.resetTrace();
  e2.setAspect(8);
  m.st8(0xa32a8749, 0); // A53 cold
  m.st32(syms.dp_prewarm_fail, 0);
  e2.setOnPwrSync(() => { e2.setAspect(1); });
  e2.execSub(syms.dp_prewarm_a53, {}, 2_000_000, 'call64');
  assert.equal(e2.pwrCalls.length, 1, 'a53_pwr_sync should have been entered once');
  assert.equal(e2.rpcCmds.length, 0, 'dp_prewarm_a53 must skip a53_cpu_rpc if CR_A1 changed during pwr_sync');
  assert.equal(m.ld32(syms.dp_prewarm_fail), 0, 'abort must not latch dp_prewarm_fail');
  assert.equal(m.ld32(syms.dp_ov_on), 0, 'abort must release overlay');
  assert.equal(m.ld32(syms.dp_split_on), 0, 'abort must clear dp_split_on');
  assert.equal(e2.getLockDepth(), 0);
  console.log('[pass] Test 12b: v5.6 Bug 2 (commit/th/clock_hook/ov_sync/prewarm abort on CR_A1!=8)');
}

// --- Test 13: v5.8 E143 v1.9 lineage + stock next==0 fallbacks (dp_ic_hook, dp_sin_hook, dp_dma_xfer, dp_free_pool, dp_th_orig) ---
{
  const E143_BUILD = new URL('../build/a53-v58/e143/', import.meta.url);
  const readB3 = n => readFileSync(new URL(n, E143_BUILD));
  const syms3 = Object.fromEntries(
    readB3('symbols.txt').toString().trim().split(/\r?\n/).map(line => {
      const [a, , name] = line.split(/\s+/);
      return [name, parseInt(a, 16)];
    }),
  );
  const boot3 = readB3('dp_boot.bin');
  const ext3 = readB3('dp_ext.bin');
  m.initMemory(128 << 20);
  resetCpu(500_000_000);
  m.addRegion({ base: 0x60000000, kind: m.K_RAM, off: m.DRAM_OFF, size: 128 << 20 });
  m.addRegion({ base: 0xa0000000, kind: m.K_RAM, off: m.DRAM_OFF, size: 128 << 20 });
  m.addRegion({ base: 0x9bb88000, kind: m.K_RAM, off: m.DRAM_OFF + 0x07f10000, size: 0x1000 });
  m.addRegion({ base: 0x9bb90000, kind: m.K_RAM, off: m.DRAM_OFF + 0x07f20000, size: 0x1000 });
  const wr = (va, buf) => {
    const phys = (va >>> 0) >= 0xa0000000 ? (va >>> 0) - 0xa0000000 : (va >>> 0) - 0x60000000;
    Buffer.from(m.buf, m.DRAM_OFF + phys, buf.length).set(buf);
  };
  wr(0x602f5000, boot3);
  wr(0x60f29000, ext3);

  // Stubs with EXACT E143 v1.9 ret masks/frames!
  const E143_STUBS = [
    [0x604afe59, 0xf0, 56], // s2_dma_copy (32-bit, frame 56!)
    [0x6056c108, 0xf0, 32], // s2_pool_free (frame 32!)
    [0x601e9124, 0x30, 12], // dp_th_dump ([a2,a3],12!)
    [0x60060379, 0x00, 0],  // cr_ef (retf [],0)
    [0x60074ede, 0x80, 8],  // LOCK
    [0x60074f27, 0x80, 8],  // UNLOCK
    [0x602014d7, 0xc0, 8],  // ov_hold (retf)
  ];
  for (const [va, mask, frame] of E143_STUBS) {
    const op = (va === 0x60060379 || va === 0x602014d7) ? 0xde : 0xdf;
    wr(va, Buffer.from([op, mask, frame]));
  }
  wr(0x610dc00e, Buffer.from([0xde, 0x00, 0x00])); // ic_get_nz
  wr(0x60060605, Buffer.from([0xdf, 0x00, 0x10])); // cr_sin_back (ret [],16 — pops caller frame)
  wr(0x601e4f75, Buffer.from([0xdf, 0xf0, 76]));   // dp_th_resume

  // 13a. dp_ic_hook stock fallback (dp_ic_next == 0): d0==0 -> a0=0; d0==1234 -> ic_get_nz
  m.st32(syms3.dp_ic_next, 0);
  m.st8(0x62920986, 1);
  const tr = 0x60000040;
  const callIt = (entry, regs = {}, fsz = 0) => {
    const b = Buffer.alloc(7);
    b[0] = 0xdd; b.writeInt32LE((entry - tr) | 0, 1); b[5] = fsz ? 0xf0 : 0x00; b[6] = fsz;
    wr(tr, b);
    R[0] = regs.d0 ?? 0; R[1] = regs.d1 ?? 0; R[4] = regs.a0 ?? 0; R[5] = regs.a1 ?? 0;
    R[SP] = STACK_TOP - 64; R[PC] = tr;
    let hits = [];
    for (let i = 0; i < 200 && R[PC] !== tr + 7; i++) {
      hits.push(R[PC] >>> 0);
      if (R[PC] === 0x604afe59) {
        assert.equal(R[5] >>> 0, 0x62001000, 'E143 s2_dma_copy src must be a1');
        assert.equal(R[4] >>> 0, 0x62002000, 'E143 s2_dma_copy dst must be a0');
        assert.equal(R[0] >>> 0, 256, 'E143 s2_dma_copy len must be d0');
        R[0] = 0;
      }
      if (R[PC] === 0x60074ede) R[0] = 0x55aa;
      step();
    }
    assert.equal(R[PC], tr + 7, `call 0x${entry.toString(16)} did not return`);
    return { d0: R[0] >>> 0, d1: R[1] >>> 0, a0: R[4] >>> 0, hits };
  };
  const r0 = callIt(syms3.dp_ic_hook, { d0: 0, a0: 0xdead });
  assert.equal(r0.a0, 0, 'E143 dp_ic_hook(0) with next==0 must return a0=0');
  assert(!r0.hits.includes(0x610dc00e), 'E143 dp_ic_hook(0) must NOT jump to ic_get_nz');
  const r1 = callIt(syms3.dp_ic_hook, { d0: 1234 });
  assert(r1.hits.includes(0x610dc00e), 'E143 dp_ic_hook(1234) with next==0 must jump to ic_get_nz');

  // 13b. dp_sin_hook stock fallback (dp_crs_next == 0) must call cr_ef (0x60060379) then cr_sin_back
  m.st32(syms3.dp_crs_next, 0);
  const rSin = callIt(syms3.dp_sin_hook, { a0: 0x62003000, a1: 0x62004000 }, 16);
  assert(rSin.hits.includes(0x60060379), 'E143 dp_sin_hook with next==0 must call cr_ef');
  assert(rSin.hits.includes(0x60060605), 'E143 dp_sin_hook with next==0 must jump to cr_sin_back');

  // 13c. E143 dp_dma_xfer invokes 32-bit s2_dma_copy [d2,d3,a2,a3],56
  const rDma = callIt(syms3.dp_dma_xfer, { a1: 0x62001000, a0: 0x62002000, d0: 256 }, 32);
  assert.equal(rDma.d0, 0);
  assert(rDma.hits.includes(0x604afe59), 'E143 dp_dma_xfer must call 0x604afe59');

  // 13d. E143 dp_th_orig invokes dp_th_dump [a2,a3],12 then dp_th_resume
  const rTh = callIt(syms3.dp_th_orig, { a0: 0x62005000 }, 76);
  assert(rTh.hits.includes(0x601e9124), 'E143 dp_th_orig must call dp_th_dump 0x601e9124');
  assert(rTh.hits.includes(0x601e4f75), 'E143 dp_th_orig must jump to dp_th_resume 0x601e4f75');

  // 13e. E143 dp_free_pool invokes s2_pool_free [d2,d3,a2,a3],32
  m.st32(syms3.dp_pool_cur, 0x63000000);
  m.st32(syms3.dp_pool_id, 10);
  const rFp = callIt(syms3.dp_free_pool, {}, 36);
  assert(rFp.hits.includes(0x6056c108), 'E143 dp_free_pool must call 0x6056c108');
  assert.equal(m.ld32(syms3.dp_pool_cur), 0);

  console.log('[pass] Test 13: v5.8 E143 v1.9 lineage (stock fallbacks, 32-bit DMA, pool_free 32, th_dump 12)');
}

console.log('[done] All MN10300 machine-code tests passed!');
