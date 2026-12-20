/* OM-1 Half-Frame Diptych Mod — v0.16 Dynamic Live Handle Dumper (UTF-16LE)
 *
 * Fixes UTF-16LE filename/mode for fileif_wfopen so the camera writes a clean
 * C:\DIPT16.BIN (1568 B) on the FIRST Multi-Exposure entryEXECUTE call:
 *   [0x000..0x01F] header: 'DIPT', ver, out_h(a0), q_ptr, q_cnt, h1, h2, disp_h
 *   [0x020..0x21F] 512 B live OutputCombineHandle (a0)
 *   [0x220..0x41F] 512 B live TakeHandle #1 (queue[1], if non-NULL)
 *   [0x420..0x61F] 512 B live TakeHandle #2 (queue[2], if non-NULL)
 */

 .set DP_ST0,        0x7f80
 .set DP_NSTR,       7
 .set DP_IC0,        0x7fd0
 .set DP_NIC,        3
 .set DP_ASPECT_VAL, 8

 .set DP_MAGIC_VAL,  0x54504944
 .set DP_VER_VAL,    0x001e0000   /* v0.29.0 (stable auto-capture + Diptych 3:4 gate) */

 .set DP_CR_BUF,     0xa373d280

.section .hook_ic,"ax"
 jmp dp_ic_hook
 .byte 0xcb

.section .hook_str,"ax"
 jmp dp_str_hook
 .byte 0xcb

.section .hook_crg,"ax"
 jmp dp_spec_hook
 .byte 0xcb

.section .hook_crs,"ax"
 jmp dp_sin_hook
 .byte 0xcb, 0xcb, 0xcb

.section .hook_crb,"ax"
 jmp dp_sbuf_hook
 .byte 0xcb

.section .hook_mes,"ax"
 jmp dp_exe_dump
 .byte 0xcb

.section .hook_wf,"ax"
 jmp dp_wfopen_hook
 .byte 0xcb, 0xcb, 0xcb, 0xcb, 0xcb

.section .text,"ax"

 .global dp_state_hdr
 .balign 4
dp_state_hdr:
 .long DP_MAGIC_VAL
 .long DP_VER_VAL
 .global dp_str_next
dp_str_next:
 .long 0
 .global dp_ic_next
dp_ic_next:
 .long 0
 .global dp_crg_next
dp_crg_next:
 .long 0
 .global dp_crs_next
dp_crs_next:
 .long 0
 .global dp_crb_next
dp_crb_next:
 .long 0
 .global dp_gc269_next
dp_gc269_next:
 .long 0
 .global dp_dumped
dp_dumped:
 .long 0
 .global dp_fp_tmp
dp_fp_tmp:
 .long 0
 .global dp_in_stitch
dp_in_stitch:
 .long 0
 .global dp_is_diptych
dp_is_diptych:
 .long 0

/* 32-byte header written at start of C:\DIPT16.BIN */
 .balign 4
dp_hdr:
 .long DP_MAGIC_VAL               /* +0x00 */
 .long DP_VER_VAL                 /* +0x04 */
dp_h_out:
 .long 0                          /* +0x08: OutputCombineHandle (a0) */
dp_h_qptr:
 .long 0                          /* +0x0c: queue_ptr (*(0x603636e4)) */
dp_h_qcnt:
 .long 0                          /* +0x10: queue_cnt (*(u16*)0x603636dc) */
dp_h_h1:
 .long 0                          /* +0x14: queue[1] (TakeHandle #1) */
dp_h_h2:
 .long 0                          /* +0x18: queue[2] (TakeHandle #2) */
dp_h_disp:
 .long 0                          /* +0x1c: DispHandle (*(0x603636e0)) */

/* =========================================================================
 * Hook 6: Real-photo in-camera diptych stitcher (0x60c9dfef, one-shot)
 * v0.26: Allocates 16 KB (<= scheap Pool 2 max 16,448 B!), scans up to
 *        8 chunks of C:\LEFT.JPG & C:\RIGHT.JPG for embedded EXIF thumbnail
 *        FF D8 FF, shifts + tops up the 16 KB buffer, decodes in zero-callback
 *        C, writes C:\DIPT_OUT.JPG and 32-byte C:\DIPT26.BIN status dump.
 * ========================================================================= */
 .global dp_exe_dump
 .balign 2
dp_exe_dump:
 add -36,sp
 mov d0,(0,sp)
 mov d1,(4,sp)
 mov d2,(8,sp)
 mov d3,(12,sp)
 mov a0,(16,sp)
 mov a1,(20,sp)
 mov a2,(24,sp)
 mov a3,(28,sp)

 /* Gate: only trigger when Diptych 3:4 (setting 269 == 8) is active! */
 mov (dp_is_diptych),d0
 cmp 1,d0
 beq 101f
 mov DP_CR_BUF,a0
 movbu (0x286,a0),d0
 cmp DP_ASPECT_VAL,d0
 bne 8f
101:
 /* Re-entrancy guard */
 mov (dp_in_stitch),d0
 cmp 0,d0
 bne 8f
 mov 1,d0
 mov d0,(dp_in_stitch)
 mov d0,(dp_dumped)

 /* Allocate 5 x 16 KB buffers from OM-1 scheap Pool 2 (<= 16,448 B each!)
  *   bl, br   : raw embedded EXIF thumbnails (LEFT, RIGHT)
  *   bo1, bo2 : 32 KB split output JPEG buffer (no truncation!)
  *   col      : 1-row rotated DCT collector (45x faster than v0.27!) */
 mov 0x4000,d0
 call om_malloc,[],4
 mov a0,(_g_v28_bl)
 mov a0,(dp_hdr)                  /* +0x00: buf_l */
 cmp 0,a0
 beq 78f

 mov 0x4000,d0
 call om_malloc,[],4
 mov a0,(_g_v28_br)
 cmp 0,a0
 beq 76f

 mov 0x4000,d0
 call om_malloc,[],4
 mov a0,(_g_v28_bo1)
 cmp 0,a0
 beq 75f

 mov 0x4000,d0
 call om_malloc,[],4
 mov a0,(_g_v28_bo2)
 cmp 0,a0
 beq 741f

 mov 0x4000,d0
 call om_malloc,[],4
 mov a0,(_g_v28_col)
 cmp 0,a0
 beq 742f

 /* 1. Scan Shot #1 (auto-captured \DCIM\*.JPG, fallback C:\LEFT.JPG) -> bl */
 mov (_g_v28_bl),a0
 mov a0,(dp_hdr)
 mov _g_last2_path,a0
 movhu (a0),d0
 cmp 0,d0
 bne 102f
 mov dp_left_path,a0
102:
 calls dp_read_thumb
 mov d0,(dp_h_out)                /* +0x08: left thumb off */
 mov d1,(dp_h_qptr)               /* +0x04: left thumb len */
 mov d1,(_g_v28_ll)

 /* 2. Scan Shot #2 (auto-captured \DCIM\*.JPG, fallback C:\RIGHT.JPG) -> br */
 mov (_g_v28_br),a0
 mov a0,(dp_hdr)
 mov _g_last1_path,a0
 movhu (a0),d0
 cmp 0,d0
 bne 103f
 mov dp_right_path,a0
103:
 calls dp_read_thumb
 mov d0,(dp_h_h2)                 /* +0x14: right thumb off */
 mov d1,(dp_h_h1)                 /* +0x10: right thumb len */
 mov d1,(_g_v28_lr)

 /* 3. Fast single-pass lossless DCT-domain stitch -> bo1+bo2 */
 call _dp_dct_stitch_run,[],0
 mov d0,(dp_out_len)              /* +0x1c: total output JPG len (<= 32 KB) */
 mov d0,(dp_h_qcnt)               /* +0x0c: out len copy */
 cmp 0,d0
 beq 74f

 /* 4. Write auto-numbered C:\DIPT_001.JPG .. DIPT_999.JPG from bo1 (+bo2) */
 call _dp_fmt_out_path,[],0
 mov _g_out_auto_path,a0
 mov dp_dump_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq 74f
 mov a0,(dp_fp_tmp)
 mov (dp_out_len),d1
 cmp 0x4000,d1
 ble 731f
 mov 0x4000,d1                    /* chunk 1 = 0x4000 B */
731:
 mov (_g_v28_bo1),a0
 mov 1,d0
 mov (dp_fp_tmp),a1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov (dp_out_len),d1
 cmp 0x4000,d1
 ble 732f
 add -0x4000,d1                   /* chunk 2 = out_len - 0x4000 B */
 mov (_g_v28_bo2),a0
 mov 1,d0
 mov (dp_fp_tmp),a1
 call fileif_fwrite,[d2,d3,a2,a3],24
732:
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
 mov 2,d0
 mov d0,(dp_dumped)


 /* v0.30 High-Res Probe: scan up to 2 MB of Shot #2 for SOF0/SOF2 markers -> C:\DIPT30.BIN */
 call _dp_v30_reset,[],0
 mov _g_last1_path,a0
 movhu (a0),d0
 cmp 0,d0
 bne 201f
 mov dp_right_path,a0
201:
 mov dp_read_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq 209f
 mov a0,(dp_fp_tmp)
 clr d2                           /* chunk idx 0..127 (2 MB) */
202:
 mov (_g_v28_bl),a0
 mov 1,d0
 mov 0x4000,d1
 mov (dp_fp_tmp),a1
 call fileif_fread,[d2,d3,a2,a3],24
 cmp 0,d0
 beq 208f
 mov d0,d1                        /* arg1: len */
 mov (_g_v28_bl),d0               /* arg0: buf */
 call _dp_v30_scan_chunk,[],0
 mov (_g_v30_base),d0
 add 0x4000,d0
 mov d0,(_g_v30_base)
 add 1,d2
 cmp 128,d2
 blt 202b
208:
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
 mov dp_v30_path,a0
 mov dp_dump_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq 209f
 mov a0,(dp_fp_tmp)
 mov _g_v30_tbl,a0
 mov 1,d0
 mov 128,d1
 mov (dp_fp_tmp),a1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
209:
74:
 mov (_g_v28_col),a0
 call om_free,[],4
742:
 mov (_g_v28_bo2),a0
 call om_free,[],4
741:
 mov (_g_v28_bo1),a0
 call om_free,[],4
75:
 mov (_g_v28_br),a0
 call om_free,[],4
76:
 mov (_g_v28_bl),a0
 call om_free,[],4

78:
 /* 5. Always write 32-byte C:\DIPT26.BIN diagnostic dump */
 mov dp_dbg_path,a0
 mov dp_dump_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq 8f
 mov a0,(dp_fp_tmp)
 mov dp_hdr,a0
 mov 1,d0
 mov 32,d1
 mov (dp_fp_tmp),a1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
8:
 clr d0
 mov d0,(dp_in_stitch)
 mov (0,sp),d0
 mov (4,sp),d1
 mov (8,sp),d2
 mov (12,sp),d3
 mov (16,sp),a0
 mov (20,sp),a1
 mov (24,sp),a2
 mov (28,sp),a3
 add 36,sp
9:
 mov (0x603636e4),a1
 jmp exe_back

/* Helper: open UTF-16LE path in a0, scan up to 8 x 16KB chunks for nested
 * FF D8 FF {DB,C0,E0,C4}, shift in-place in pure asm, top up buffer, close.
 * Returns d0 = found offset (or -1), d1 = valid bytes in buf (0 on failure). */
 .balign 2
dp_read_thumb:
 add -16,sp
 mov d2,(0,sp)
 mov d3,(4,sp)
 mov a2,(8,sp)
 mov a3,(12,sp)
 mov dp_read_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 bne 10f
 mov -1,d0
 clr d1
 bra 19f
10:
 mov a0,(dp_fp_tmp)
 clr d2                           /* chunk index 0..7 */
20:
 mov (dp_hdr),a0
 mov 1,d0
 mov 0x4000,d1
 mov (dp_fp_tmp),a1
 call fileif_fread,[d2,d3,a2,a3],24
 cmp 0,d0
 beq 18f                          /* EOF without finding thumb */
 mov d0,a2                        /* save bytes read in a2 */
 mov (dp_hdr),d0                  /* arg0: buf */
 mov a2,d1                        /* arg1: len */
 call _dp_find_thumb,[],0
 cmp 0,d0
 bge 25f                          /* FOUND at offset d0! */
 add 1,d2
 cmp 8,d2
 blt 20b
 bra 18f

25:
 /* Found thumb at offset d0 inside chunk of length a2 -> shift to buf[0] */
 mov d0,a3                        /* save found offset */
 mov a2,d1
 sub a3,d1                        /* d1 = rem = len - off */
 mov (dp_hdr),a0                  /* dst = buf */
 mov a0,a1
 add a3,a1                        /* src = buf + off */
 mov d1,d3                        /* loop counter = rem */
 cmp 0,d3
 ble 26f
24:
 movbu (a1),d0
 movbu d0,(a0)
 add 1,a1
 add 1,a0
 add -1,d3
 bne 24b
26:
 mov 0x4000,d2
 sub d1,d2                        /* d2 = space to top up */
 cmp 0,d2
 ble 27f
 mov (dp_hdr),a0
 add d1,a0                        /* buf + rem */
 mov d1,a2                        /* save rem */
 mov 1,d0
 mov d2,d1                        /* bytes to read */
 mov (dp_fp_tmp),a1
 call fileif_fread,[d2,d3,a2,a3],24
 add a2,d0                        /* total = rem + extra */
 mov d0,d1
27:
 mov a3,a2                        /* save found offset */
 mov d1,a3                        /* save total bytes */
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
 mov a2,d0                        /* return d0 = found offset */
 mov a3,d1                        /* return d1 = total bytes */
 bra 19f

18:
 mov (dp_fp_tmp),a0
 call fileif_fclose,[d2,a2,a3],16
 mov -1,d0
 clr d1
19:
 mov (0,sp),d2
 mov (4,sp),d3
 mov (8,sp),a2
 mov (12,sp),a3
 add 16,sp
 rets

/* Unused callback placeholder removed in v0.25 zero-callback architecture */

/* =========================================================================
 * Hook 0: OSD icon lookup (0x7fd0..0x7fd2)
 * ========================================================================= */
 .global dp_ic_hook
 .balign 2
dp_ic_hook:
 mov d0,d1
 exthu d1
 cmp DP_IC0,d1
 bcs 1f
 cmp DP_IC0 + DP_NIC,d1
 bcc 1f
 add -DP_IC0,d1
 asl2 d1
 mov dp_ic_ent,a0
 add d1,a0
 retf [],0
1:
 mov d0,d1
 exthu d1
 mov (dp_ic_next),a0
 cmp 0,a0
 beq 2f
 jmp (a0)
2:
 jmp ic_get_nz

/* =========================================================================
 * Hook 1: OSD string lookup (0x7f80..0x7f86)
 * ========================================================================= */
 .global dp_str_hook
 .balign 2
dp_str_hook:
 cmp DP_ST0,d0
 bcs 1f
 cmp DP_ST0 + DP_NSTR,d0
 bcc 1f
 cmp DP_ST0,d0
 bne 3f
 mov (dp_dumped),d1
 cmp 2,d1
 bne 4f
 mov dp_s_ok,a0
 ret [d2],8
4:
 cmp 1,d1
 bne 5f
 mov dp_s_err,a0
 ret [d2],8
5:
 mov dp_s_wait,a0
 ret [d2],8
3:
 mov d0,d1
 add -DP_ST0,d1
 asl2 d1
 mov dp_str_tab,a0
 add d1,a0
 mov (a0),a0
 ret [d2],8
1:
 mov (dp_str_next),a0
 cmp 0,a0
 beq 2f
 jmp (a0)
2:
 mov d0,d2
 call str_lang,[],0
 jmp str_back

/* =========================================================================
 * Hooks 2..5: Hardware-verified AF & Store M safety guards
 * ========================================================================= */
 .global dp_spec_hook
 .balign 2
dp_spec_hook:
 mov (8,sp),a0
 mov (a0),d0
 cmp DP_ASPECT_VAL,d0
 bne 1f
 mov 1,d0
 movbu d0,(9,a3)
 jmp cr_spec_back
1:
 mov (dp_crg_next),a0
 cmp 0,a0
 beq 2f
 jmp (a0)
2:
 movbu d0,(9,a3)
 jmp cr_spec_back

 .global dp_gc269
 .balign 2
dp_gc269:
 mov a1,(8,sp)
 mov (dp_gc269_next),a2
 cmp 0,a2
 beq 2f
 calls (a2)
 bra 3f
2:
 mov (a0),a2
 mov (12,a2),a2
 mov 269,d0
 calls (a2)
3:
 mov (8,sp),a1
 mov (a1),d1
 cmp DP_ASPECT_VAL,d1
 bne 8f
 mov 1,d1
 mov d1,(dp_is_diptych)
 mov d1,(a1)
 bra 9f
8:
 clr d1
 mov d1,(dp_is_diptych)
9:
 ret [],12

/* Hook 7: fileif_wfopen (0x608d0772) — records last 2 \DCIM\*.JPG write paths */
 .global dp_wfopen_hook
 .balign 2
dp_wfopen_hook:
 mov (dp_in_stitch),d0
 cmp 0,d0
 bne 1f
 cmp 0,a0
 beq 1f
 cmp 0,a1
 beq 1f
 movhu (a1),d0
 cmp 'w',d0
 bne 1f
 add -24,sp
 mov a0,(0,sp)
 mov a1,(4,sp)
 mov d2,(8,sp)
 mov d3,(12,sp)
 mov a2,(16,sp)
 mov a3,(20,sp)
 mov a0,d0
 call _dp_record_jpg_path,[],0
 mov (0,sp),a0
 mov (4,sp),a1
 mov (8,sp),d2
 mov (12,sp),d3
 mov (16,sp),a2
 mov (20,sp),a3
 add 24,sp
1:
 mov a1,(4,sp)
 mov a0,a2
 call wfopen_inner,[],8
 jmp wfopen_back

 .global dp_sin_hook
 .balign 2
dp_sin_hook:
 mov (dp_crs_next),a3
 cmp 0,a3
 beq 2f
 jmp (a3)
2:
 mov a1,(12,sp)
 mov a0,a3
 jmp cr_sin_back

 .global dp_sbuf_hook
 .balign 2
dp_sbuf_hook:
 mov (0xa32bb920),a1
 cmp a1,a3
 bne 1f
 mov DP_CR_BUF,a1
 movbu (0x286,a1),d0
 cmp DP_ASPECT_VAL,d0
 bne 1f
 mov 1,d0
 movbu d0,(0x286,a1)
 movbu d0,(0x26a24,a1)
 movhu (2,a1),d0
 add 14,d0
 movhu d0,(2,a1)
1:
 mov (dp_crb_next),a1
 cmp 0,a1
 beq 2f
 jmp (a1)
2:
 mov DP_CR_BUF,d3
 jmp cr_sbuf_back

/* =========================================================================
 * Custom icon descriptors (0x7fd0..0x7fd2)
 * ========================================================================= */
 .global dp_ic_ent
 .balign 4
dp_ic_ent:
 .long dp_d0, dp_d1, dp_d2
 .global dp_d0
dp_d0:
 .short 14, 100, 76, 8, 0, 0
 .long 0, 0, 0
 .global dp_d1
dp_d1:
 .short 14, 46, 34, 8, 0, 0
 .long 0, 0, 0
 .global dp_d2
dp_d2:
 .short 14, 160, 48, 8, 0, 0
 .long 0, 0, 0

/* =========================================================================
 * UTF-16LE file path/mode & status strings
 * ========================================================================= */
 .balign 2
dp_left_path:
 .short 'C',':','\\','L','E','F','T','.','J','P','G',0
dp_right_path:
 .short 'C',':','\\','R','I','G','H','T','.','J','P','G',0
dp_tag_str:
 .asciz "diptych"
 .balign 2
 .balign 4
dp_out_len:
 .long 0
 .balign 2
dp_dbg_path:
 .short 'C',':','\\','D','I','P','T','2','6','.','B','I','N',0
dp_out_path:
 .short 'C',':','\\','D','I','P','T','_','O','U','T','.','J','P','G',0
dp_read_mode:
 .short 'r',0
dp_dump_mode:
 .short 'w',0

 .balign 4
dp_str_tab:
 .long dp_s_wait, dp_s1, dp_s2, dp_s3, dp_s4, dp_s5, dp_s6

dp_s_wait:
 .short 'D',':','W','A','I','T',0
dp_s_err:
 .short 'D',':','E','R','R',0
dp_s_ok:
 .short 'D',':','O','K',0
dp_s1:
 .short 'H','a','l','f','-','F','r','a','m','e',' ','1','/','2',0
dp_s2:
 .short 'H','a','l','f','-','F','r','a','m','e',' ','2','/','2',0
dp_s3:
 .short 'W','h','i','t','e',' ','G','a','p',0
dp_s4:
 .short 'S','t','i','t','c','h',' ','R','e','a','d','y',0
dp_s5:
 .short 'R','o','t','a','t','e',' ','9','0',0x00b0,0
dp_s6:
 .short 'C','a','n','c','e','l',' ','H','a','l','f',0

 .balign 2
dp_v30_path:
 .short 'C',':','\\','D','I','P','T','3','0','.','B','I','N',0
