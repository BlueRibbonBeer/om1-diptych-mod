# OM-1 (`E14P`) Phase 2 ISP / MultiExposure / RecView Reverse-Engineering Map

This document records the **verified disassembled addresses** found inside `OM-1 II ported (E14P)` (`e14p-ccwheel-5p-crop-main.bin`, `BASE = 0x60021020`) to guide full **Half-Frame Diptych** capture, freeze-frame Live View overlay, and JPEG stitching.

## 1. Verified Pipeline Anchors

| Subsystem | Address (VA) | Type | Disassembled Notes |
| --- | --- | --- | --- |
| `DSP_MULTI_EXP_LV` | `0x606ed03a` | Function | Logs Multi-Exposure Live View DSP params when `0x606ec3af(4, 3, 2, 0) == 1`; struct `a2` holds `AddrIn0` at `(8, a2)`, `AddrIn1` at `(12, a2)`, `AddrIn2` at `(16, a2)` |
| `DSP_MULTI_EXP_LV` xref | `0x606ed052` | String ref | Points to `--DSP_MULTI_EXP_LV------` (`0x606f63c7`) |
| `entryMesCombineImage` | `0x60c9d6b4` | Function | Wrapper logging call to `0x60c9e63f(this=a0, param=a1, d0=0)` |
| `setMesCombineImage` | `0x60c9e63f` | Function | Pushes captured handle into `queue[count + 1]` at `0x603636e4` (`20 B = 5 × u32`, slot `0` reserved for output target; count `u16` at `0x603636dc`); allocates via `0x60dcdb1f(size, file, line)` |
| `entryEXECUTE` | `0x60c9dfc3` | Function | Sets state `3` via `0x60c9e71d`, fetches output handle via `0x60bb31aa` into `queue[0]`, sets params via `0x60c1a9bb` / `0x60c1a9ad`, constructs `36 B` command object via `0x60c21b4e(cmd, queue, count)`, submits combine job via `0x60db19ef(executor, cmd, ctx)` |
| `MesCombineCmd ctor` | `0x60c21b4e` | Function | Initializes `36 B` event packet: `+0` vtable `0x60e8f950`, `+4` (`u16`) event ID **`1268` (`0x04f4`)**, `+28` `queue` (`0x603636e4`), `+32` (`u16`) `count` (`0x603636dc`) |
| `MesCombineCmd::isType` | `0x60c21b70` | Function | Returns `1` iff `d0 == 1268` (`0x04f4`) |
| `getOutputBufferHandle` | `0x60bb31aa` | Function | Allocates/fetches output handle via `0x60bb37d4` → `0x60bb3770(d0=11)` → `0x60bb37f0` → `0x60bb5848(d0=0x10006)` |
| `DispHandle` global | `0x603636e0` | Global ptr | Populated by `getDispHandle` (`0x60c9da4b`) via `0x60c19e0e(*(ctrl + 248))`; freed by `freeDispHandle` (`0x60c9d7a3`) |
| `BufferManager::trace` | `0x60bb3db4` | Function | 100-entry ring-buffer trace logger at `BufferManager + 316` (NOT pixel allocator) |
| **SD Card File I/O (Hardware Verified v0.15)** | `0x608d0772` / `0x608d0250` / `0x608d01d2` | Functions | Confirmed live on real OM-1: `fileif_wfopen(a0=path_utf16le, a1=mode_utf16le)`, `fileif_fwrite(a0=buf, d0=size, d1=count, a1=fp)`, `fileif_fclose(a0=fp)`. Note: **must use UTF-16LE** strings (ASCII `C:\DIPTDUMP.BIN` wrote as `䑜偉䑔䵕⹐䥂Nw`, exact 1536 B!) |
| **Live Handle Dump (`DIPT16.BIN`, v0.16)** | `0x623dbe00` / `0x623ca400` / `0x623d3100` | 1568 B dump | Exact live MultiExp combine handles: `q_cnt=2`, `out_h=0x623dbe00` (`BufferID=3`, `+0x14=0x62b66d00`, `+0x3c=0x4`), `h1=0x623ca400` (`BufferID=1`, `+0x3c=0x21115`), `h2=0x623d3100` (`BufferID=2`, `+0x3c=0x21115`). All share vtable **`0x60e64d78`**, doubly-linked via `+0x18`/`+0x28`, `+0x48=0x62b5b4e0`, `+0x4c=0x62b5bae8` |
| `regCombineObserver` | `0x60c1a9ad` / `0x60c1a9bb` | Functions | Registers completion/status observers at `executor + 284` and `executor + 308` via `0x60db153c` |
| `rcvOperationSuccessIn_EXECUTE` | `0x60c9e50c` | Function | Completion callback after combine (`editDoneEditBuffer`, updates `TakeHandle`) |
| `getDispHandle` | `0x60c9da4b` | Function | Returns display handle for frozen Shot #1 Live View overlay |
| `changeScaleDisp` | `0x60c9d586` | Function | Toggles Multi-Exposure Live View overlay scaling (`ScaleOn` / `ScaleOff` / `DispOff`) |
| `CapMex_MultiExposure` | `0x60c1aa55` / `0x60c1aad1` | String refs | Capture-side Multi-Exposure controller anchors |
| `RECVIEW_MULTIEXP_AFTER_COMBINE` | `0x60cb2c9a` | Branch | Handles RecView after Multi-Exposure combine; helper `0x60cb488d` returns count/state |
| `EditImageOverlay::adjustGain` | `0x6035f130` | String ref | Points to `EditImageOverlay::adjustGain` (`0x60ded851`) |
| `Format JPG422_ROTATE180` | `0x60641697` | String | Hardware/DSP image format enum string |
| `Format YCC444_PLANE_ROTATE90` | `0x606416c3` | String | Hardware/DSP 90°-rotated YCC444 planar format string |

## 2. E14P Route 1 v0.31

Verified statically on the pinned main block by [route1_trace.py](../tools/route1_trace.py). This supersedes the earlier hypothesis about the v16 four-byte word `0x62b66d00`.

- `0x603636e4` holds a pointer to the queue. At `0x60c9dfef` the new output is still in `a0`; the store to slot 0 is at `0x60c9dff7`. The cmd carries the actual queue pointer and count. The success path at `0x60c9e573` uses slots 0 and 1, then calls cleanup `0x60c9d917`. Do not retain live pointers across that boundary.
- State 4 calls `0x60c1acb5`; `0x60c1ad28` checks event 1268, logs `evTraCapMex_CombineBayer`, loads cmd +28/+32 and calls `0x60c1aa17`. That routine collects IDs from slots 0 through count via vtable[1] (`0x60bb59fc`, u32 +16). `0x60bb57a5`, `0x60bb5c09` and `0x60bb595a` clear, set and test **one byte** at +20. Its neighboring bytes are not a verified field.
- `0x6042ee29` prepares a 148-byte request with IDs at +8..+24, u16 mode 4098 at +72 and u16 count at +124. It uses the queue selector at `0x6004320e` and calls `0x60408b72`. This is not the REC_IMAGE queue selector `0x6004328e`. The transition between these packets is still unknown.
- REC mode 4098 at `0x6054e5d1` enters a loop over `packet + 40 + 4*i`, i = 1..u16(+224). `0x603d0d1a` checks 1 ≤ ID < 233, reads flags from `0x62a75c34 + 32*ID` and, only with bit mask 4 set, returns the shot record pointer at slot +20. **This is a different object from TakeBuff.** v0.31 samples these fixed slots as a correlation test, never the pointed-to records. A populated slot alone cannot prove the ID mapping.
- E14P `rec_jpeg_make_image` at `0x60548c49` has create, parameter, run, result and release calls matching E146. Whether mode 4098 reaches it with addressable YCC is unverified. No format or stride inferred from enum strings.

## 3. Earlier Phase-2b design hypothesis (not verified; DSP_MULTI_EXP_LV did not trigger)

1. **Reuse native `MultiExposure` / `DSP_MULTI_EXP_LV` buffer path** instead of allocating a custom 40 MB RAM buffer:
   - Shot `1/2`: capture full-sensor vertical 3:4 frame (`3888×5184`), keep its `AddrIn0` / RecView handle in `dp_left_id`.
   - Between shots: feed the rotated/scaled left half into `AddrIn1` (or OSD/C3D layer) for freeze-frame Live View reference.
   - Shot `2/2`: capture full-sensor vertical 3:4 frame (`dp_right_id`), trigger YCC444 90° rotate + downscale + white-gap stitch (`2520×3360 | 120px | 2520×3360` → `5160×3360`), encode via stock JPG encoder, write via DCF media writer.
2. **Safety rule**: never write unverified DMA/ISP struct offsets blindly on real hardware; probe read-only first using `dp_hook_hits` / `dp_left_id` / `dp_right_id` and test incrementally.
