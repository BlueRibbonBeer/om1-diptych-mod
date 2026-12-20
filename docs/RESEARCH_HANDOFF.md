# OM-1 Half-Frame Diptych Mod — Research Handoff & Route Comparison

Updated: 2026-12-21 | Target: **OM-1 II ported (`E14P`)** (base `E1431900-fs1-ccwheel-5p-crop.BIN`, `BASE = 0x60021020`)
Status: **Route 1 active — v0.31 E14P probe built and CPU-tested, not yet tested on camera.** Route 2 paused (`v0.28` thumbnail DCT stitch verified on hardware). The v0.31 build starts from FS1 5p-crop, not the v0.29d IPC patch; use stock two-shot Multi-Exposure, not a Diptych menu entry.

- Build: `python -I -B route1/build.py`. Check: `python -I -B tools/route1_trace.py`, `python -I -B tests/test_dipt31.py`, `node tests/test_route1_cpu.mjs` (sibling om-emu CPU, synthetic RAM and file I/O stubs).
- First two-input `entryEXECUTE` per boot attempts to write `C:\DIPT31.BIN` (312 bytes, Slot 1, overwrites this filename). Copy it off the card before rebooting for another sample. Compare with `python -I -B tools/parse_dipt31.py sample1.BIN sample2.BIN`. No pixel data or picture generation in this probe.

---

## 1. Confirmed Live-Hardware Milestones (`v0.3` → `v0.16`)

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
- JPEG codec note: no software `libjpeg` in `E14P`; WSL has `binutils-2.43` only (no `mn10300/am33` GCC). Hardware JPEG edit APIs:
  - `OlyApiEditImageOverlay`: singleton ptr `0x60360064`, vtable **`0x60e4a100`** — thin `OlyApi` (`0x60ae7806` / `0x60ae42ce`) IPC wrapper dispatching commands **`0x30a01..0x30a0b`**:
    - `[0] 0x60b6f01c`: `0x30a0b` | `[1] 0x60b6ecbb`: `0x30a04` | `[2] 0x60b6ebed`: `0x30a03` | `[3] 0x60b6eb18`: `0x30a02` | `[4] 0x60b6efb9`: `0x30a0a`
    - `[5] 0x60b6eaa8`: `0x30a01` | `[6] 0x60b6ee12`: `0x30a07` | `[7] 0x60b6ef58`: `0x30a09` | `[8] 0x60b6ee75`: `0x30a08` | `[9] 0x60b6ed1e`: `0x30a05`
  - `OlyApiEditResize` / `OlyApiEditColor`

---

## 3. Two Implementation Routes (Switchable Fallback)

### Route 1: Native ISP / YCC Zero-Copy Stitch
- **Correction (v0.31)**: `TakeBuff + 0x14` is a byte (`set_handle_type`), **not a plane pointer**. Do not follow `0x62b66d00`. Trace `BufferID` at `+0x10` through `CombineBayer` and the subsequent development stage instead. Goal: rotate 90°, downscale to `2520×3360`, stitch with `120px` white gap onto `5160×3360` canvas, and let stock hardware encode JPEG + DCF write.
- **Pros**: Fast, full hardware acceleration, seamless Live View freeze via `DispHandle` (`0x603636e0`).
- **Cons**: Requires reversing multiple undocumented ISP/DMA tasks and exact pixel formats/strides; higher crash risk during iteration.
- **Next step**: compare candidate TAKE slots with real handle IDs. Trace conversion from the 148-byte `api_rec.c` request to the separate REC packet. See [ISP map](PHASE2_ISP_MAP.md#2-e14p-route-1-v031).

### Route 2: In-Camera SD Card `fileif_*` + JPEG Stitch (**Recommended for Stitching First**)
- **Idea**: Keep original shooting completely stock (safe, zero chance of losing photos!). After capturing Shot #1 and Shot #2 (vertical 3:4, full sensor), read both JPGs from `C:\DCIM\100OMSYS\` via `fileif_wfopen`/`fileif_fread`, decode + rotate 90° (or already portrait!) + downscale + stitch with `120px` pure-white divider gap, encode & write a new diptych JPG back to `C:\DCIM\100OMSYS\` via `fileif_fwrite`.
- **Pros**:
  - Builds directly on **already hardware-verified `fileif_wfopen`/`fileif_fwrite`/`fileif_fclose`**.
  - Zero risk of crashing ISP/DMA or losing original shots.
  - Works cleanly independent of Multi-Exposure's pixel-blend `event 1268`.
  - Can still later integrate Route 1's `DispHandle` (`0x603636e0`) for the Live View Shot #1 freeze overlay!
- **Cons**: Slightly slower per stitch (SD read/write + JPEG codec); need to confirm either OM-1's native JPEG codec wrapper OR embed/link a compact C/ASM decoder-encoder (likely slower on MN10300 CPU — native codec preferred!).
- **Next step if chosen**: Locate `fileif_fread` (`0x608cf219..0x608cf260`) + OM-1's native JPEG decode/encode or `EditResize`/`EditImageOverlay` entry, and prove **read → copy → write** on `C:\` in one flash.

---

## 4. Current Project Layout (`om1-diptych-mod/`)
- [diptych.s](../diptych.s) / [diptych_e14p.ld](../diptych_e14p.ld) / [diptych_e143.ld](../diptych_e143.ld)
- [build_diptych.py](../build_diptych.py) / [asm_diptych.sh](../asm_diptych.sh)
- [generate_diptych_icons.py](../generate_diptych_icons.py) / [diptych_icons.json](../diptych_icons.json)
- [PHASE2_ISP_MAP.md](./PHASE2_ISP_MAP.md)
- [diptych_stitch.py](../tools/diptych_stitch.py) (PC reference stitcher)
- Latest stable UI firmware: [E1431900-e14p-diptych-v06.BIN](../out/E1431900-e14p-diptych-v06.BIN)
- Latest verified SD dumper: [E1431900-e14p-diptych-v16-dump.BIN](../out/E1431900-e14p-diptych-v16-dump.BIN)
- **Latest hardware-verified real in-camera stitcher**: [E1431900-e14p-diptych-v28-dct-fast32k.BIN](../out/E1431900-e14p-diptych-v28-dct-fast32k.BIN) (`256×160`, `21,596 B` complete `FFD8..FFD9`, fast single-pass DCT-domain, requires `C:\LEFT.JPG` + `C:\RIGHT.JPG`)
- Built but untested high-res SOF probe: [E1431900-e14p-diptych-v30-hires-probe.BIN](../out/E1431900-e14p-diptych-v30-hires-probe.BIN) (scans first 2 MB of Shot #2 for `SOF0`/`SOF2` → `C:\DIPT30.BIN`)
- Verified real output sample: [DIPT_OUT.JPG](../om1test/DIPT_OUT.JPG)

---

## 5. Resume Plan (Where to Pick Up Next)
1. **Option A (Finish Route 2 — Lowest Effort)**:
   - Disassemble `dcf_get_filename_from_index` (string @ `0x60a2a1b4`) and `dcf_get_dcfnum_test` (`0x60a2a507`) to read the last 2 real photo paths in `C:\DCIM\100OMSYS\` directly — **no more `fopen`/IPC hooks**.
   - Re-enable the `Diptych 3:4` (`setting 269 == 8`) live gate using the camera's real setting getter (NOT `CR_BUF + 0x286`, which is `0` at runtime).
   - Run `v0.30`'s `SOF0`/`SOF2` scanner (`C:\DIPT30.BIN`) to locate OM-1's larger embedded `PreviewImage` / main image offset for higher resolution.
2. **Route 1 (selected; target `5160×3360`)**:
   - Confirm BufferID → TAKE mapping; distinguish the Bayer job from any later YCC surfaces.
   - Establish format, stride, allocation, lifetime and ISP rectangle support before attempting any pixel operations.
   - Integrate `DispHandle` (`0x603636e0`) for Live View Shot #1 freeze overlay (shared with Route 2).

### Key Technical Gotchas to Remember
- Stock E14P has **`0` `movm [...,exreg1]` (`cf f2`)** — always compile C with `-ffixed-r4 -ffixed-r5 -ffixed-r6 -ffixed-r7` (NO `-mam33`).
- `scheap_alloc` (`0x60dcdb1f → 0x60023ffd`) Pool 2 hard limit is **`16,448 B`** (`0x4040`); requesting more returns `NULL`.
- `fileif_wfopen` (`0x608d0772`) requires **UTF-16LE** paths & modes; `C:\` = SD Slot 1.
- Zero C → OM-1 callbacks; pure C runs strictly on RAM buffers, pure ASM calls `fileif_*` and `om_malloc`/`om_free`.
- Section 2 (`0x6070b400..0x60710000`) holds code + `5,260 B` tables/icons.
