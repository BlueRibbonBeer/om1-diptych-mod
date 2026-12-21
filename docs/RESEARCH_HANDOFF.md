# OM-1 Half-Frame Diptych Mod — Research Handoff & Route Comparison

Updated: 2026-12-21 | Target: **OM-1 II ported (`E14P`)** (base `E1431900-fs1-ccwheel-5p-crop.BIN`, `BASE = 0x60021020`)

**Active: Route 1, v0.36 E14P observation build. Hardware confirmation pending.** The camera still performs stock Multi-Exposure. The offline stitch engine is not linked into the probe. No writable interval for the output has been verified.

### Current handoff

- [Test steps and build commands](../README.md) · [Three-stage protocol](PHASE2_ISP_MAP.md#3-v036-observation-protocol) · [Probe](../route1/probe36.s) · [Decoder](../tools/parse_dipt36.py)
- Pinned base: `../om1-color-mod/out-fs1/E1431900-fs1-ccwheel-5p-crop.BIN`. Build with `python -I -B route1/build.py --check-only`, then `node tests/test_route36_cpu.mjs`. Omit `--check-only` to publish the versioned image in `out/route1/` and replace **`out/to-card/DCOLYMP/E1439999.BIN`**. These are local artifacts, not tracked source files.
- v0.36 image SHA-256: `50cabee0364023c470e7b458245fd33188c2b6a754e2a3526cb439b45e9bd7bb`. Only the probe and three instruction sites change in the decoded main block. The 17 CPU scenarios use synthetic memory and file I/O stubs; they do not validate hardware ISP behavior.
- Keep the camera on for two two-shot Multi-Exposure sequences (four shutters). The second submission writes the first pair's `DIPT36.BIN` to Slot 1 once. Preserve even incomplete captures. Run `python -I -B tools/parse_dipt36.py om1test/DIPT36.BIN`.

### Evidence by version

| Version | Evidence | Result and limit |
|---|---|---|
| 0.31 | Camera, 312 B | TAKE IDs 3/1/2 (output/left/right), flags 0x75/0x77/0x77. A shot pointer is not pixel data. |
| 0.32 | Camera, 420 B | Bank 0 base `0xb8000000`, block `0x01ffec00`. Input blocks `0xb8000000`, `0xb9ffec00`; output `0xbbffd800` for this allocation. Do not assume a permanent assignment. |
| 0.33 | Camera, 1144 B | Ten little-endian 12-bit codes per 16-byte group. Dark sample 254–256. The older 8040/8192-byte pitch candidates are superseded. |
| 0.34 | Camera, 15784 B | Two 80×48 crops: pitch 8576 B, 768/768 group pads zero, 96/96 observed boundaries at byte 8352. This is not a full-frame CFA or active-area calibration. |
| 0.35 | Offline | [C engine](../c_engine/bayer35.c): 5160×3360 synthetic output tested on host; real small crops match MN10300 execution. No in-camera stitching test. |
| 0.36 | Offline + diagnostic image | Same 7680 output bytes; 902160 → 597788 simulated steps, 264 B peak SP drop including test harness. Not a camera timing measurement. |

For older captures use `python -I -B tools/parse_dipt31.py om1test/DIPT34.BIN`. The 424-byte v0.34 fallback has no pixels. **v0.36 uses a separate decoder.**

---

## 1. Confirmed Live-Hardware Milestones (`v0.3` → `v0.28`)

| Milestone | Status | Key Verified Facts |
| --- | --- | --- |
| Image Aspect menu entry | **Verified on camera (`v0.4`)** | `setting 269 = 8` (`"Diptych 3:4"`, str `0x7f80`), `VR`/`RR (8,8)`/`SR`/`SCP`/`Menu[0..2]`/`ia_rec`/`RT` (`L=5160×3360`) |
| NVRAM / Store M safety | **Verified on camera (`v0.5`)** | `dp_sbuf_hook` rewrites `8 → 1` on Store M (`a3 == *(0xa32bb920)`) and compensates `CR_BUF + 2` 16-bit checksum by **`+14`**; no language/time reset on reboot |
| Custom OSD type-11 icons | **Verified on camera (`v0.6`)** | Chained `hook_ic` (`0x610e9069 → 0x6034c846`), preserving `d1 = zero-extended d0`; IDs `0x7fd0..0x7fd2` (`[|] DIPT` in SCP) |
| AF / Display safety guards | **Verified on camera (`v0.6`)** | Row/slot `[8]` copied from `[1]` (`4:3`) in 3 `disp_areas`, 2 `af_grids`, 4 `frame_boxes`, 10 jump tables; 7 `gc269_sites` wrapped via `dp_gc269` |
| Direct SD card file write | **Verified on camera (`v0.15`/`v0.16`)** | `fileif_wfopen @ 0x608d0772(path_utf16le, mode_utf16le)`, `fileif_fwrite @ 0x608d0250(buf, size, count, fp)`, `fileif_fclose @ 0x608d01d2(fp)` on `C:\` (Slot 1). **Paths & modes must be UTF-16LE** (`.short`). |
| In-camera C JPEG encoder | **Verified on camera (`v0.21`)** | `mn10300-elf-gcc 14.2.0` **MUST NOT use `-mam33` / `exreg1`** (`cf f2` = 0 in stock E14P — use `-ffixed-r4 -ffixed-r5 -ffixed-r6 -ffixed-r7`!). Pure-C encode into static `g_jpg_buf` → pure-asm `fileif_*` write produced valid `384×240` `C:\DIPT_OUT.JPG` (3,427 B, left teal \| 16px white gap \| right amber) on real OM-1! |
| Live MultiExp handle dump | **Verified on camera (`v0.16`)** | `C:\DIPT16.BIN` (1,568 B) captured cleanly inside `entryEXECUTE` (`0x60c9dfef`) |
| SD card `fileif_fread` | **Verified on camera (`v0.24`)** | Pure-asm `fileif_fread @ 0x608d035e` read first 512 B of `C:\LEFT.JPG` → `C:\READ512.BIN` (starts with `APP1 Exif` len `0x9ae0`) |
| Real in-camera photo stitch | **Verified on camera (`v0.26`)** | `scheap_alloc(0x4000)` (Pool 2 hard limit **`<= 16,448 B`**!) chunk-scans `C:\LEFT.JPG` & `C:\RIGHT.JPG` for embedded EXIF thumbnail `FF D8 FF`, zero-callback pure-C decodes/rotates 90° CW/stitches with 16px white gap, writes `C:\DIPT_OUT.JPG` (`272×160`) + 32-byte `C:\DIPT26.BIN` |
| Sharp DCT-domain diptych | **Verified on camera (`v0.28`)** | Lossless DCT-domain 90° CW rotate (transpose + odd-col negate + transposed `DQT`), single-pass `col_buf` (45× faster), split `32 KB` output (`bo1+bo2`), verified valid **`256×160` (`21,596 B`, `FFD8..FFD9`)** `C:\DIPT_OUT.JPG` on real OM-1 |

---

## 2. Verified Firmware Addresses & Structs

### Multi-Exposure Controller (`CmpSts_MultiExposureFunctionController.cpp`)
- `entryMesCombineImage`: `0x60c9d6b4` → `setMesCombineImage`: `0x60c9e63f`
- `queue_ptr`: `0x603636e4` (`5 × u32`, slot `0` = output target, slots `1..4` = shots)
- `queue_cnt`: `0x603636dc` (`u16`)
- `DispHandle`: `0x603636e0` (via `getDispHandle @ 0x60c9da4b` → `0x60c19e0e(*(ctrl+248))`)
- `entryEXECUTE`: `0x60c9dfc3` (`hook_mes` @ `0x60c9dfef` captures live `a0` + `queue[1..2]`)
- `MesCombineCmd` ctor: `0x60c21b4e` (`36 B`, vtable `0x60e8f950`, event ID **`1268` / `0x04f4`**)
- `changeScaleDisp`: `0x60c9d586` | `freeDispHandle`: `0x60c9d7a3` | `rcvOperationSuccessIn_EXECUTE`: `0x60c9e50c`
- `getOutputBufferHandle`: `0x60bb31aa` | `regCombineObserver`: `0x60c1a9ad` / `0x60c1a9bb`

### Live `DIPT16.BIN` Handle Snapshot
- `q_cnt = 2`, `q_ptr = 0x623d3300`, `disp_h = 0x00000000`
- All handles share vtable **`0x60e64d78`** (`[0] 0x60bb57d8` dtor, `[1] 0x60bb59fc` `getBufferID`), doubly-linked via `+0x18`/`+0x28`:
  - `OutputCombineHandle` (`queue[0]`): **`0x623dbe00`** — `BufferID = 3`, **`+0x14 = 0x62b66d00`**, `+0x3c = 0x00000004`
  - `TakeHandle #1` (`queue[1]`): **`0x623ca400`** — `BufferID = 1`, `+0x3c = 0x00021115`
  - `TakeHandle #2` (`queue[2]`): **`0x623d3100`** — `BufferID = 2`, `+0x3c = 0x00021115`
  - Shared: `+0x48 = 0x62b5b4e0` (`BufferManager`, vtable `0x60e640c0`, 100-entry trace ring at `+0x148`), `+0x4c = 0x62b5bae8` (`sub_mgr`)

### Dead / Unused Debug Paths (Confirmed `D:00000000` on `E14P`)
- `DSP_MULTI_EXP_LV` (`0x606ed03a`, caller `0x606ee147`) — did not fire during standard Multi-Exposure shoot.
- `DSP_MULTI_EXP_STL` (`0x606ece63`, 0 callers in `0x60600000..0x60700000`) — unused/dead debug code on `E14P`.

### SD Card File I/O (`fileif.c` / `wfiletest`, `0x608cf178..0x608cf2b2`)
- `fileif_wfopen`: `0x608d0772(a0 = utf16le_path, a1 = utf16le_mode) -> a0 = fp` *(verified on camera!)*
- `fileif_fwrite`: `0x608d0250(a0 = buf, d0 = size, d1 = count, a1 = fp) -> d0 = written` *(verified on camera!)*
- `fileif_fread`: `0x608d035e(a0 = buf, d0 = size, d1 = count, a1 = fp) -> d0 = read`
- `fileif_fseek`: `0x608d0458(a0 = fp, d0 = offset, d1 = whence) -> d0 = err`
- `fileif_fclose`: `0x608d01d2(a0 = fp) -> d0` *(verified on camera!)*
- `scheap_alloc` (`om_malloc`): `0x60dcdb1f → 0x60023ffd(d0 = size) -> a0 = ptr` *(verified on camera; Pool 0 `<= 192 B`, Pool 1 `<= 2,112 B`, Pool 2 **`<= 16,448 B`**; returns `NULL` above 16,448 B!)*
- `scheap_free` (`om_free`): `0x60dcdb01 → 0x6002402f(a0 = ptr)` *(verified on camera!)*
- `memcmp`: `0x6004b542(a0, a1, d0)`
- Drive prefix for SD Slot 1: **`C:\`** (e.g. `C:\DCIM\100OMSYS\`)
- JPEG codec note: no software `libjpeg` in `E14P`; the WSL cross-compiler is `/opt/mn10300/bin/mn10300-elf-gcc`. Hardware JPEG edit APIs:
  - `OlyApiEditImageOverlay`: singleton ptr `0x60360064`, vtable **`0x60e4a100`** — thin `OlyApi` (`0x60ae7806` / `0x60ae42ce`) IPC wrapper dispatching commands **`0x30a01..0x30a0b`**:
    - `[0] 0x60b6f01c`: `0x30a0b` | `[1] 0x60b6ecbb`: `0x30a04` | `[2] 0x60b6ebed`: `0x30a03` | `[3] 0x60b6eb18`: `0x30a02` | `[4] 0x60b6efb9`: `0x30a0a`
    - `[5] 0x60b6eaa8`: `0x30a01` | `[6] 0x60b6ee12`: `0x30a07` | `[7] 0x60b6ef58`: `0x30a09` | `[8] 0x60b6ee75`: `0x30a08` | `[9] 0x60b6ed1e`: `0x30a05`
  - `OlyApiEditResize` / `OlyApiEditColor`

---

## 3. Active route and fallback

**Route 1 — Bayer first.** `TakeBuff +0x10` gives BufferID; `TakeBuff +0x14` is a byte, not a plane pointer. `TAKE[id] +2` is the Bayer handle when flags & 1; `TAKE[id] +20` is the shot record when flags & 4. See the [ISP map](PHASE2_ISP_MAP.md#2-e14p-route-1-v035). Native ISP development and JPEG/DCF storage remain goals. A full-size YCC surface has not been established.

**Route 2 — paused.** v0.28 produced a 256×160 thumbnail-based stitch from manually supplied `LEFT.JPG` and `RIGHT.JPG`. The v0.29d IPC and v0.30 SOF experiments are not dependencies of v0.36. Historical output samples need not be present in a current `om1test/` directory.

## 4. Current entry points

- Firmware: [build and publish](../route1/build.py), [linker](../route1/probe36.ld), [machine-code tests](../tests/test_route36_cpu.mjs).
- Offline: [E14P trace](../tools/route1_trace.py), [C build](../c_engine/build_bayer35.sh), [target comparison](../tests/test_bayer35_cpu.mjs), [reference and preview](../tests/verify_bayer35.py).
- Historical: [v0.34 probe](../route1/probe.s), [older decoder](../tools/parse_dipt31.py), [JPEG geometry reference](../tools/diptych_stitch.py). Do not run the old `build_diptych.py` to produce a Route 1 image.

## 5. Resume after receiving DIPT36.BIN

1. Verify the stage mask **and** each reason code before interpreting pixels. A 560-byte file can still omit both callbacks. Check the selected input via `MES_PLAYSCALE`, and compare TAKE +20/+24 independently from +2.
2. Compare allocation bits and CPU-visible samples before and after cleanup. Do not infer a safe write interval from an unchanged output or from a surviving handle. If the record is incomplete, localize the rejected check before changing any guard.
3. Trace the missing link between the 148-byte `api_rec.c` request and the 276-byte REC packet, then establish actual ISP consumption, cache synchronization, active crop and processing budget before integrating the C engine. The RAW divider code does not guarantee pure white after development.

### Key Technical Gotchas to Remember
- Stock E14P has **`0` `movm [...,exreg1]` (`cf f2`)** — always compile C with `-ffixed-r4 -ffixed-r5 -ffixed-r6 -ffixed-r7` (NO `-mam33`).
- `scheap_alloc` (`0x60dcdb1f → 0x60023ffd`) Pool 2 hard limit is **`16,448 B`** (`0x4040`); requesting more returns `NULL`.
- `fileif_wfopen` (`0x608d0772`) requires **UTF-16LE** paths & modes; `C:\` = SD Slot 1.
- Zero C → OM-1 callbacks; pure C runs strictly on RAM buffers, pure ASM calls `fileif_*` and `om_malloc`/`om_free`.
- v0.36 uses the existing Section 1 load range; the old Section 2 menu/icon layout is not part of this probe.
