// Execute the actual linked trampolines. Only file I/O is stubbed.
import assert from 'node:assert/strict';
import { readFileSync } from 'node:fs';
import { R, SP, PC, resetCpu, step } from '../../om-emu/emu/src/core/cpu.mjs';
import * as m from '../../om-emu/emu/src/core/mem.mjs';
const read = name => readFileSync(new URL(`../build/route1-v36/${name}`,import.meta.url));
const sym = Object.fromEntries(read('symbols.txt').toString().trim().split(/\r?\n/).map(line=>{
  const [addr,,name] = line.split(/\s+/); return [name,parseInt(addr,16)];
}));
const sites = [0x60c9dfef,0x60c9e53c,0x60c9e60e];
const base = 0x60000000, queue = 0x623d3300, ctrl = 0x62700100;
const ptrs = [0x623dbe00,0x623ca400,0x623d3100];
const pool = 0xa31f4e58, slot = id => 0x62a75c34+32*id;
const buf = (addr,n) => Buffer.from(m.buf,m.DRAM_OFF+addr-base,n);
const put = (addr,data) => data.copy(buf(addr,data.length));

function run(test) {
  m.initMemory(48<<20); resetCpu(50000);
  m.addRegion({base,kind:m.K_RAM,off:m.DRAM_OFF,size:48<<20});
  m.addRegion({base:0xa31f0000,kind:m.K_RAM,off:m.LOW_OFF,size:65536});
  put(sym.dp_exe_dump, read('text.bin'));
  ['mes','success','clean'].forEach((name,i)=>put(sites[i],read(`hook_${name}.bin`)));
  put(sym.fileif_wfopen,Buffer.from([0xdf,0xf0,36]));
  put(sym.fileif_fwrite,Buffer.from([0xdf,0xf0,24]));
  put(sym.fileif_fclose,Buffer.from([0xdf,0xb0,16]));
  m.st32(sym.QUEUE,queue); m.st16(sym.COUNT,2); m.st8(sym.MODE,test==='on'?1:0);
  m.st32(0x606c1414,pool); m.st32(pool,0x606c1b9c);
  m.st32(pool+8,0xb8000000); m.st32(pool+12,0x1ffec00);
  m.st16(pool+24,88); m.st16(pool+386,33); m.st32(pool+64,7);
  for (const [i,id] of [3,1,2].entries()) {
    m.st32(queue+i*4, i ? ptrs[i] : 0xdeadbeef);
    m.st32(ptrs[i],sym.VT); m.st32(ptrs[i]+16,id);
    m.st32(slot(id),(id<<16)|(i?0x77:0x75));
    m.st32(slot(id)+20,0xb4000000+id*0x16c00); m.st16(slot(id)+24,10+id);
  }
  const blocks = [];
  for (const i of [0,1,2]) {
    const addr = 0xb8fce200+i*0x01ffec00;
    const page = Math.floor(addr/65536)*65536;
    const off = m.ROM_OFF+i*0x20000;
    m.addRegion({base:page,kind:m.K_RAM,off,size:0x20000});
    blocks.push(Buffer.from(m.buf,off+addr-page,8576+32));
    blocks[i].fill(0x20+i); blocks[i].fill(0x40+i,8576);
  }
  const calls = [];
  let record;
  function hit(i,owner=ctrl) {
    const args = [100,101,102,103,ptrs[0],105,i?106:owner,i?owner:107,0x60100000];
    const before = [buf(queue,12),buf(slot(1),96),...ptrs.map(p=>buf(p,80)),...blocks];
    const copies = before.map(b=>Buffer.from(b));
    R.set(args); R[PC]=sites[i];
    for (let n=0; R[PC]!==sites[i]+6; n++) {
      assert(n<2000, `no return at ${R[PC].toString(16)}`);
      if (R[PC]===sym.fileif_wfopen) {
        assert.equal(i,0); calls.push('open');
        assert.equal(buf(R[4],28).toString('utf16le'),'C:\\DIPT36.BIN\0');
        assert.equal(buf(R[5],4).toString('utf16le'),'w\0');
        R[4]=test==='open'?0:0x1234;
      } else if (R[PC]===sym.fileif_fwrite) {
        assert.equal(i,0); calls.push('write');
        assert.deepEqual([R[0],R[1],R[5]],[1,560,0x1234]);
        record=Buffer.from(buf(R[4],560)); R[0]=test==='short'?100:560;
      } else if (R[PC]===sym.fileif_fclose) {
        assert.equal(i,0); calls.push('close'); assert.equal(R[4],0x1234); R[0]=test==='close'?-1:0;
      }
      step();
    }
    args[i===1?0:5]=i===1?m.ld8(sym.MODE):m.ld32(sym.QUEUE);
    assert.deepEqual([...R.slice(0,SP+1)],args);
    before.forEach((b,j)=>assert(b.equals(copies[j]),`modified source ${j}`));
  }
  hit(1); hit(2); m.st16(sym.COUNT,1); hit(0); m.st16(sym.COUNT,2);
  assert.equal(m.ld32(sym.state),0);
  if(test==='pool') m.st32(pool+12,0);
  if(test==='bits') m.st32(pool+64,3);
  if(test==='badID') m.st32(ptrs[1]+16,7);
  if(test==='badPtr') m.st32(queue+4,0xdeadbeef);
  if(test==='badQueue') m.st32(sym.QUEUE,0xfffffffc);
  hit(0); assert.equal(m.ld32(sym.state),1); m.st32(queue,ptrs[0]);
  if(test==='outLost') m.st32(pool+64,3);
  if(test==='swap') m.st32(queue+8,ptrs[1]);
  if(test!=='noSuccess') { hit(1,test==='ctrl'?ctrl+4:ctrl); hit(1); }
  const input = test==='on'?2:1;
  for (const delta of [20,24]) {
    const a = slot(input)+delta, b = slot(3)+delta, v=m.ld32(a);
    m.st32(a,m.ld32(b)); m.st32(b,v);
  }
  // Stale inputs must not be looked up in the clean hook.
  m.st32(queue+4,0xdeadbeef); m.st32(queue+8,0xffffffff); m.st16(sym.COUNT,0);
  m.st32(pool+64,test==='released'?0:4);
  if(test==='changed') blocks[2][0]++;
  if(test!=='noClean') { hit(2); hit(2); }
  assert.deepEqual(calls,[]);
  m.st16(sym.COUNT,2); hit(0); hit(1); hit(2); hit(0);
  assert.deepEqual(calls,test==='open'?['open']:['open','write','close']);
  assert.equal(m.ld32(sym.state),['open','short','close'].includes(test)?8:9);
  if(!record) return;
  const mask = test==='noSuccess'?1:test==='noClean'?3:7;
  assert.equal(record.readUInt32LE(12),mask);
  const ok = !['bits','pool','badID','badPtr','badQueue'].includes(test);
  const success = ok && mask>=3 && !['ctrl','swap','outLost'].includes(test);
  const clean = success && mask===7 && test!=='released';
  for(const [j,valid] of [ok,ok,success,clean].entries()) {
    const want = Buffer.alloc(64);
    if(valid) { want.fill(0x20+Math.min(j,2),0,32); want.fill(0x40+Math.min(j,2),32); }
    if(j===3 && test==='changed') want[0]++;
    assert.deepEqual(record.subarray(304+64*j,368+64*j),want,test);
  }
  if(process.argv.includes('--records')) process.stdout.write(record);
}
const cases=['ok','on','pool','bits','badID','badPtr','badQueue','ctrl','swap','outLost','released','noSuccess','noClean','changed','open','short','close'];
for(const test of cases) run(test);
console.error(`[ok] ${cases.length} three-stage CPU scenarios; synthetic pools and stubbed fileif`);
