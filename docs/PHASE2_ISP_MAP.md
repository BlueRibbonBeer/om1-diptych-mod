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

## 2. E14P Route 1 v0.35

Verified statically on the pinned main block by [route1_trace.py](../tools/route1_trace.py). This supersedes the earlier hypothesis about the v16 four-byte word `0x62b66d00`.

### Controller success: metadata exchange, not a Bayer copy

- `0x603636e4` holds a pointer to the queue. At `0x60c9dfef` the new output is still in `a0`; the store to slot 0 is at `0x60c9dff7`. The cmd carries the actual queue pointer and count.
- On success, `u8(*0x603636e8) == 1` (`MES_PLAYSCALE_ON`) selects input `queue[2]` at `0x60c9e556`; otherwise `0x60c9e573` selects `queue[1]`. Both use output `queue[0]`. `0x60bb5b9d` skips a null input; otherwise `0x6042eacc` receives **input ID in d0** via vtable[1] and **output ID in d1** from output +16.
- `0x6042eb0e` calls `0x603d18e5`. For IDs 1..232 with both shot pointers present, `0x603d193c/1945` cross-assign them through `0x603d19f4` (store at `0x603d1a44`). Then selector 6 (`0x605a3474 → 0x603d183e`, flags & 4) resolves both TAKE entry +24 addresses. If both exist, `0x603d1988` swaps their u16 values. The pointer writes precede this second check; do not assume atomicity. **The ID-to-shot association changes**: after a successful exchange the output ID resolves to the selected input's former shot record. This routine does not exchange the Bayer handles at +2 or copy pixels. The meaning of +24 is unknown.
- `editDoneEditBuffer` (`0x60c9e58c`) precedes cleanup `0x60c9d917`. Its count-guarded loop starts at 1 (ON: 2), stops before 5, passes each processed handle to `0x60bb35e3`, clears its slot and decrements the count. It skips slot 0. `0x60c9e60e` **reloads** slot 0 and passes it in a1 to `0x60ca14a6` at `0x60c9e627`. This shows post-cleanup use, not a reference guarantee, final release time or permission to cache a pointer.

### REC preparation: local ordering only

- Worker `0x6054e344` receives a 276-byte packet via selectors `*0x60043292/94`. It calls `0x6054e55b` at `0x6054e3d6` **before** `0x60537e65` forwards it via `*0x60043298` if u32(packet +36) == 19, else `*0x600432a0`. Another caller prepares at `0x6054e44c` and forwards via `*0x600436d8`. These are selector addresses, not resolved queue identities.
- The 4098 loop below starts at **+44**, not +40. At `0x6054e6d2`, if u16(shot +0x9302) & 0x10, four selected u16 values are halved and stored at shot +0x9256 + {0,6,2,4}; otherwise `0x6054e739` passes shot, current ID and mode to `0x6054e523`. Iteration ends at the common `0x6054edc1` path. This is shot processing, not evidence of pixel combination.
- Separately, `0x6054bf23` uses packet +100 for the first Bayer lookup when u32(+176) is zero; nonzero bypasses that lookup. Neither +100 nor +40 is proven equal to `queue[0]`'s ID. No verified edge yet connects the request to this worker, this worker to development for 4098, or this loop to the success callback in time. Compare IDs **and** TAKE +20/+24 before and after exchange; a later shot pointer alone cannot reconstruct the input list.
- State 4 calls `0x60c1acb5`; `0x60c1ad28` checks event 1268, logs `evTraCapMex_CombineBayer`, loads cmd +28/+32 and calls `0x60c1aa17`. That routine collects IDs from slots 0 through count via vtable[1] (`0x60bb59fc`, u32 +16). `0x60bb57a5`, `0x60bb5c09` and `0x60bb595a` clear, set and test **one byte** at +20. Its neighboring bytes are not a verified field.
- `0x6042ee29` prepares a 148-byte request with IDs at +8..+24, u16 mode 4098 at +72 and u16 count at +124. It uses the queue selector at `0x6004320e` and calls `0x60408b72`. This is not the REC_IMAGE queue selector `0x6004328e`. The transition between these packets is still unknown.
- REC mode 4098 at `0x6054e5d1` enters a loop over `packet + 40 + 4*i`, i = 1..u16(+224). `0x603d0d1a` checks 1 ≤ ID < 233, reads flags from `0x62a75c34 + 32*ID` and, only with bit mask 4 set, returns the shot record pointer at slot +20. **This is a different object from TakeBuff.** v0.31 samples these fixed slots as a correlation test, never the pointed-to records. A populated slot alone cannot prove the ID mapping.
- E14P `rec_jpeg_make_image` at `0x60548c49` has create, parameter, run, result and release calls matching E146. Whether mode 4098 reaches it with addressable YCC is unverified. No format or stride inferred from enum strings.

## 3. v0.36 observation protocol

[Probe](../route1/probe36.s) · [Linker](../route1/probe36.ld) · [Decoder](../tools/parse_dipt36.py) · [CPU tests](../tests/test_route36_cpu.mjs). These are observation points, not verified pixel-write sites. The CPU tests simulate RAM, the original callback sequence and file I/O; v0.36 hardware evidence is pending.

| Stage | Hook → resume | What is observed |
|---|---|---|
| `submit` | `0x60c9dfef` → `0x60c9dff5` | First count-2 submission. Output from `a0` before slot 0 is populated; sample the two inputs only. |
| `success` | `0x60c9e53c` → `0x60c9e542` | Before the metadata exchange. Check the same controller, queue and handles, then sample the output. |
| `clean` | `0x60c9e60e` → `0x60c9e614` | After cleanup, before forwarding slot 0. Recheck the output; never follow stale input handles. |

Only the next `entryEXECUTE` attempts to flush the first observation, even if a stage was missed. Both callbacks are RAM-only. `state` is internal and distinct from the stored stage mask. Reboot discards an unflushed record. A failed write does not retry in this boot.

### DIPT36.BIN layout

560 bytes, little-endian. All offsets below are **decimal bytes**. Header at 0: `DIPT`, version `0x00240000`, size `560`, stage mask `1` (submit), `3` (+success) or `7` (+clean), each four bytes. Three 96-byte snapshots begin at 16, 112 and 208. Absent stages are zero-filled.

| Within snapshot | Meaning |
|---|---|
| 0, 4, 8 | Queue pointer, count, `MES_PLAYSCALE` |
| 12, 16, 20 | Output, first input, second input handle pointers |
| 24, 28, 32 | Corresponding BufferIDs; input pointers and IDs are not collected at `clean` |
| 36, 48, 60 | Fixed TAKE slots 3, 1, 2. Each triple: flags in low 16 bits and Bayer handle in high 16 bits, shot pointer (+20), zero-extended u16 (+24) |
| 72, 76 | First 32 bits of the two Bank 0 allocation maps, only if pool checks passed |
| 80, 84 | Reason, valid pixel mask (`3` for both inputs, `4` for output, `0` skipped) |
| 88, 92 | Controller address, reserved zero |

Reason `0` = sampled, `1` = queue/controller/identity mismatch, `2` = handle check failed, `3` = pool mismatch, `4` = TAKE or allocation mismatch, `5` = prior sample unavailable or output inactive. Read the stage mask first: a missing stage is not a successful zero-valued snapshot. TAKE triples are fixed-slot observations, not proof that a slot was live; check flags, ID and pool before interpreting them.

Four 64-byte windows at offsets 304/368/432/496: input 1, input 2, success output, clean output. Each contains 32 bytes from each of two rows starting at block + `1932*8576 + 4096`. Under the v0.34 layout this is 20×2 samples. Unavailable windows are zero-filled. Interpret only valid windows. Compare success to clean, noting that cleared slots may hide an earlier exchange. Equal samples do not prove cache coherence, ownership, or ISP timing.

## 4. Earlier Phase-2b design hypothesis (not verified; DSP_MULTI_EXP_LV did not trigger)

1. **Reuse native `MultiExposure` / `DSP_MULTI_EXP_LV` buffer path** instead of allocating a custom 40 MB RAM buffer:
   - Shot `1/2`: capture full-sensor vertical 3:4 frame (`3888×5184`), keep its `AddrIn0` / RecView handle in `dp_left_id`.
   - Between shots: feed the rotated/scaled left half into `AddrIn1` (or OSD/C3D layer) for freeze-frame Live View reference.
   - Shot `2/2`: capture full-sensor vertical 3:4 frame (`dp_right_id`), trigger YCC444 90° rotate + downscale + white-gap stitch (`2520×3360 | 120px | 2520×3360` → `5160×3360`), encode via stock JPG encoder, write via DCF media writer.
2. **Safety rule**: never write unverified DMA/ISP struct offsets blindly on real hardware; probe read-only first using `dp_hook_hits` / `dp_left_id` / `dp_right_id` and test incrementally.
