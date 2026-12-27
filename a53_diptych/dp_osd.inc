/* Non-destructive hardware IMG2 YUV422 status pill & progress bar for E14P
 * Placed inside .dp_ext (Section 6 @ 0x60f42000).
 *
 * Surface: double-buffered 256 x 36 YUV422 (Y0 Cb Y1 Cr, 512 B stride, 18,432 B/buf).
 * 1:1 unscaled (RSZ1=0) so zero A6 second-tap edge violations on either TFT or EVF.
 *
 * States:
 *   0 = HIDDEN
 *   1 = WARMING   ("WARM A53  XX%", amber progress bar)
 *   2 = READY_1   ("HALF 1/2" + [ ] [ ] mini frame icons)
 *   3 = PREDEC_1  ("1/2 DEC   XX%", cyan progress bar)
 *   4 = READY_2   ("HALF 2/2" + [#] [ ] mini frame icons)
 *   5 = STITCHING ("STITCH    XX%", gold-green progress bar)
 *   6 = DONE      ("DONE     100%", emerald green bar)
 *   7 = ERROR     ("ERR FAIL", red bar)
 */

.section .dp_ext,"ax"
 .set DP_OV_W,        256
 .set DP_OV_H,        36
 .set DP_OV_STRIDE,   512
 .set DP_OV_DMALD,    32              /* (512 / 128) << 3 */
 .set DP_OV_DMABN,    32              /* ceil(256 / 64) << 3 */
 .set DP_OV_WORDS,    4608            /* (256 * 36 * 2) / 4 */

 /* Packed YUV422 macropixels: (Cr<<24)|(Y1<<16)|(Cb<<8)|Y0 */
 .set YUV_BG,         0x80188018      /* deep charcoal (Y=24) */
 .set YUV_BORDER,     0x80908090      /* crisp neutral grey (Y=144) */
 .set YUV_WHITE,      0x80eb80eb      /* pure bright text (Y=235) */
 .set YUV_TRACK,      0x802c802c      /* bar track (Y=44) */
 .set YUV_AMBER,      0xacb038b0      /* warm amber */
 .set YUV_CYAN,       0x4ca8b0a8      /* sky cyan */
 .set YUV_EMERALD,    0x48a854a8      /* emerald green */
 .set YUV_LIME,       0x74c448c4      /* bright gold-green */
 .set YUV_RED,        0xd8606060      /* alert red */

/* =========================================================================
 * dp_active_ch: leaf, returns d0 = 1 (EVF), 2 (TFT), or 0 (none/transition)
 * Clobbers d0, d1.
 * ========================================================================= */
 .global dp_active_ch
 .balign 4
dp_active_ch:
 mov (0x9bb90060),d0                 /* TFT DMAEN */
 and 0x20,d0
 mov (0x9bb88060),d1                 /* EVF DMAEN */
 and 0x20,d1
 cmp 0,d0
 beq 1f
 cmp 0,d1
 bne 2f
 mov 2,d0                            /* TFT only */
 ret [],0
1:
 cmp 0,d1
 beq 3f
 mov 1,d0                            /* EVF only */
 ret [],0
2:
 movbu (EYE_WORD),d0                 /* byte: 1=TFT, 2=EVF */
 cmp 2,d0
 beq 4f
 mov 2,d0
 ret [],0
4:
 mov 1,d0
 ret [],0
3:
 clr d0
 ret [],0

/* =========================================================================
 * dp_commit_image: jumped from dp_img2_tramp when stock IMG2 slot is empty.
 * MUST preserve d0, d3, a1, a2, a3! Only d2 and a0 are scratch.
 * d1 holds the accumulated DMAEN bitmask (we may OR 16 into d1).
 * ========================================================================= */
 .global dp_commit_image
 .balign 4
dp_commit_image:
 mov (8,sp),d2
 mov (DP_OV_CH_UC),a0
 cmp a0,d2
 bne .Lci_skip
 mov d1,d2
 and 0x20,d2                         /* IMG1 Live View must be enabled */
 beq .Lci_skip
 mov (GUI_STATE),d2
 cmp 0x0108,d2                       /* strictly Live View (E14P byte-swapped 0x0108) */
 bne .Lci_skip
 mov (CR_M44),d2
 cmp 1,d2                            /* never in Movie mode */
 beq .Lci_skip
 mov (4,sp),a0
 inc4 a0
 mov (12,a0),d2
 cmp 0,d2
 beq 1f
 cmp 128,d2
 bne .Lci_skip
1:
 mov (8,sp),d2
 asl 15,d2
 add 0x9bb80000,d2
 mov d2,a0
 mov (0x060,a0),d2
 and 0x10,d2
 beq .Lci_skip
 mov (0x394,a0),d2
 mov (DP_OV_SADR0_UC),a0
 cmp a0,d2
 beq .Lci_keep
 mov (DP_OV_SADR1_UC),a0
 cmp a0,d2
 bne .Lci_skip
.Lci_keep:
 or 16,d1                            /* keep IMG2 DMAEN bit 4 asserted */
.Lci_skip:
 jmp dp_native_skip

/* =========================================================================
 * dp_ov_is_ours: checks if channel d0 currently displays our IMG2 buffer.
 * Returns d0 = 1 if active & ours, 0 otherwise. Clobbers d0, d1, a0.
 * ========================================================================= */
dp_ov_is_ours:
 cmp 1,d0
 beq 1f
 cmp 2,d0
 bne 0f
1:
 asl 15,d0
 add 0x9bb80000,d0
 mov d0,a0
 mov (0x060,a0),d0
 and 0x10,d0
 beq 0f
 mov (0x394,a0),d0
 mov (DP_OV_SADR0_UC),d1
 cmp d1,d0
 beq 2f
 mov (DP_OV_SADR1_UC),d1
 cmp d1,d0
 bne 0f
2:
 mov 1,d0
 ret [],0
0:
 clr d0
 ret [],0

/* =========================================================================
 * dp_ov_restore_locked: restore saved 13 IMG2 regs + SPOS + AREA3 on ch d0.
 * Caller MUST hold LOCK. Clobbers d0..d3, a0..a3.
 * ========================================================================= */
dp_ov_restore_locked:
 mov d0,(4,sp)
 cmp 1,d0
 beq 1f
 cmp 2,d0
 bne 9f
1:
 asl 15,d0
 add 0x9bb80000,d0
 mov d0,a3                           /* VSC channel base */
 mov (0x060,a3),d1
 cmp 0,d1
 beq 9f                              /* stopped panel: never touch */
 and 0x10,d1
 beq 9f
 mov (0x394,a3),d1
 mov (DP_OV_SADR0_UC),d2
 cmp d2,d1
 beq 2f
 mov (DP_OV_SADR1_UC),d2
 cmp d2,d1
 bne 9f                              /* stock already took over IMG2 */
2:
 mov (4,sp),d0
 clr d1
 call ov_hold,[d2,d3],8
 mov (0x060,a3),d1
 and -17,d1
 mov d1,(0x060,a3)                   /* clear IMG2 DMAEN bit 4 */
 mov dp_ov_reg_offs,a2
 mov DP_OV_SAVED_UC,a1
 mov 13,d3
3:
 mov (a2),d1
 mov a3,a0
 add d1,a0
 mov (a1),d2
 mov d2,(a0)
 inc4 a2
 inc4 a1
 add -1,d3
 bne 3b
 /* Restore SPOS bits 14:8 and AREA3 */
 mov (0x3d8,a3),d1
 and 0xffff80ff,d1
 mov (DP_OV_SAV_SPOS_UC),d2
 or d2,d1
 mov d1,(0x3d8,a3)
 mov (DP_OV_SAV_A3_UC),d2
 mov d2,(0x440,a3)
 mov (4,sp),d0
 mov 1,d1
 call ov_hold,[d2,d3],8
9:
 ret [d2,d3,a2,a3],16

/* =========================================================================
 * dp_ov_release: safely release our IMG2 overlay and restore stock regs.
 * ========================================================================= */
 .global dp_ov_release
 .balign 4
dp_ov_release:
 clr d0
 call LOCK,[d2],8
 mov d0,(4,sp)
 mov (DP_OV_ON_UC),d0
 cmp 0,d0
 beq 1f
 mov (DP_OV_CH_UC),d0
 call dp_ov_restore_locked,[d2,d3,a2,a3],16
 clr d0
 mov d0,(DP_OV_ON_UC)
 mov d0,(DP_OV_CH_UC)
 mov d0,(DP_OV_LAST_ST_UC)
 mov -1,d0
 mov d0,(DP_OV_LAST_PCT_UC)
1:
 mov (4,sp),d0
 call UNLOCK,[d2],8
 ret [d2,d3,a2,a3],16

/* =========================================================================
 * dp_ov_publish(d0 = ch, a0 = buf_uc): program IMG2 on active channel.
 * Returns d0 = 1 ok, 0 skipped/busy.
 * ========================================================================= */
 .global dp_ov_publish
 .balign 4
dp_ov_publish:
 mov d0,(4,sp)                       /* ch */
 mov a0,(8,sp)                       /* buf_uc */
 clr d0
 call LOCK,[d2],8
 mov d0,(12,sp)                      /* saved irq mask */

 mov (4,sp),d0
 cmp 1,d0
 beq 1f
 cmp 2,d0
 bne .Lop_fail
1:
 asl 15,d0
 add 0x9bb80000,d0
 mov d0,a3                           /* VSC channel base */
 mov (0x060,a3),d1
 cmp 0,d1
 beq .Lop_fail                       /* stopped panel */
 and 0x10,d1
 beq 2f
 /* IMG2 currently enabled: verify we own it, else yield to stock */
 mov (0x394,a3),d1
 mov (DP_OV_SADR0_UC),d2
 cmp d2,d1
 beq 2f
 mov (DP_OV_SADR1_UC),d2
 cmp d2,d1
 bne .Lop_fail
2:
 /* Publish SADR tags */
 mov DP_OV_BUF0_UC,d0
 lsr 4,d0
 mov d0,(DP_OV_SADR0_UC)
 mov DP_OV_BUF1_UC,d0
 lsr 4,d0
 mov d0,(DP_OV_SADR1_UC)

 /* Switching channel while active? Restore old channel first */
 mov (DP_OV_ON_UC),d0
 cmp 0,d0
 beq 3f
 mov (DP_OV_CH_UC),d0
 mov (4,sp),d1
 cmp d1,d0
 beq 4f
 call dp_ov_restore_locked,[d2,d3,a2,a3],16
 /* Reload a3 after restore */
 mov (4,sp),d0
 asl 15,d0
 add 0x9bb80000,d0
 mov d0,a3
3:
 /* Fresh claim: snapshot 13 stock IMG2 regs + SPOS + AREA3 */
 mov dp_ov_reg_offs,a2
 mov DP_OV_SAVED_UC,a1
 mov 13,d3
31:
 mov (a2),d1
 mov a3,a0
 add d1,a0
 mov (a0),d2
 mov d2,(a1)
 inc4 a2
 inc4 a1
 add -1,d3
 bne 31b
 mov (0x3d8,a3),d1
 and 0x7f00,d1
 mov d1,(DP_OV_SAV_SPOS_UC)
 mov (0x440,a3),d1
 mov d1,(DP_OV_SAV_A3_UC)

4:
 /* Read VIDEOAREA1 (0x420) & VIDEOAREA2 (0x424) */
 mov (0x420,a3),d2
 mov d2,d3
 exthu d3                            /* pw */
 cmp 320,d3
 bcs .Lop_fail
 lsr 16,d2                           /* hstart */
 mov d2,(16,sp)
 mov d3,d0
 add -DP_OV_W,d0
 lsr 1,d0
 and -2,d0                           /* x = ((pw - 256) >> 1) & ~1 */
 mov (16,sp),d1
 add d0,d1
 asl 16,d1
 or DP_OV_W,d1
 mov d1,(20,sp)                      /* IMG2AREA1 */

 mov (0x424,a3),d2
 mov d2,d3
 exthu d3                            /* ph */
 cmp 240,d3
 bcs .Lop_fail
 lsr 16,d2                           /* vstart */
 mov (4,sp),d0
 cmp 1,d0
 beq 41f
 mov 56,d1                           /* TFT: top y = 56 */
 bra 42f
41:
 mov 96,d1                           /* EVF: top y = 96 */
42:
 mov DP_OV_H,d3                      /* h = 36 */
 mov (0x720,a3),d0
 btst 0x01000000,d0
 bne 43f
 /* Two-field EVF: halve y and height, program AREA3 inside hold */
 lsr 1,d1
 lsr 1,d3
43:
 add d1,d2                           /* vstart + y */
 mov d2,(16,sp)                      /* save for AREA3 */
 asl 16,d2
 or d3,d2
 mov d2,(24,sp)                      /* IMG2AREA2 */

 /* Program IMG2 inside ov_hold bracket */
 mov (4,sp),d0
 clr d1
 call ov_hold,[d2,d3],8

 mov (0x720,a3),d0
 btst 0x01000000,d0
 bne 44f
 mov (16,sp),d0
 mov d0,(0x440,a3)                   /* field-mode IMG2AREA3 */
44:
 mov (8,sp),d0
 lsr 4,d0
 mov d0,(0x394,a3)                   /* IMG2DMASADR */
 mov DP_OV_DMALD,d0
 mov d0,(0x3ac,a3)                   /* IMG2DMALD */
 mov DP_OV_DMABN,d0
 mov d0,(0x3c4,a3)                   /* IMG2DMABN */
 clr d0
 mov d0,(0x404,a3)                   /* IMG2FMT = 0 (YC422) */
 mov (20,sp),d0
 mov d0,(0x438,a3)                   /* IMG2AREA1 */
 mov (24,sp),d0
 mov d0,(0x43c,a3)                   /* IMG2AREA2 */
 clr d0
 mov d0,(0x504,a3)                   /* IMG2RSZ1 = 0 (1:1) */
 mov 4096,d0
 mov d0,(0x508,a3)                   /* IMG2RSZ2 = 4096 */
 clr d0
 mov d0,(0x50c,a3)                   /* IMG2RSZ3 = 0 */
 mov 4096,d0
 mov d0,(0x510,a3)                   /* IMG2RSZ4 = 4096 */
 clr d0
 mov d0,(0x514,a3)                   /* IMG2RSZ5 = 0 */
 mov d0,(0x518,a3)                   /* IMG2RSZ6 = 0 */
 mov 0x100,d0
 mov d0,(0x624,a3)                   /* IMG2PLANC = 0x100 */
 mov (0x3d8,a3),d0
 and 0xffff80ff,d0
 mov d0,(0x3d8,a3)                   /* IMG2 SPOS = 0 */
 mov (0x060,a3),d0
 or 0x10,d0
 mov d0,(0x060,a3)                   /* enable IMG2 bit 4 */

 mov (4,sp),d0
 mov 1,d1
 call ov_hold,[d2,d3],8

 mov (4,sp),d0
 mov d0,(DP_OV_CH_UC)
 mov 1,d0
 mov d0,(DP_OV_ON_UC)
 mov (12,sp),d0
 call UNLOCK,[d2],8
 mov 1,d0
 ret [d2,d3,a2,a3],32

.Lop_fail:
 mov (12,sp),d0
 call UNLOCK,[d2],8
 clr d0
 ret [d2,d3,a2,a3],32

/* =========================================================================
 * Helper: fill rect in 256x36 YUV422 macropixel buffer
 *   a0 = buf_uc, d0 = (y << 16) | x_even, d1 = (h << 16) | w_even, a1 = color_u32
 * Clobbers d0..d3, a0..a3.
 * ========================================================================= */
dp_ov_fill:
 mov d0,d2
 lsr 16,d2                           /* y */
 exthu d0                            /* x */
 mov d1,d3
 lsr 16,d3                           /* h */
 exthu d1                            /* w */
 lsr 1,d1                            /* words_per_row */
 asl 9,d2                            /* y * 512 */
 add d2,a0
 asl 1,d0                            /* x * 2 bytes */
 add d0,a0
 mov a1,d0                           /* color word */
 cmp 0,d3
 beq 9f
 cmp 0,d1
 beq 9f
1:
 mov a0,a2
 mov d1,d2
2:
 mov d0,(a2)
 inc4 a2
 add -1,d2
 bne 2b
 add DP_OV_STRIDE,a0
 add -1,d3
 bne 1b
9:
 ret [d2,d3,a2,a3],16

/* =========================================================================
 * Helper: draw 1 scaled 5x7 glyph (2x2 px per dot = 10x14 px) at (a0=dst, d0=glyph_idx, a1=color)
 * ========================================================================= */
dp_ov_glyph:
 cmp 41,d0
 bcc 9f
 mov 7,d1
 mulu d1,d0
 mov dp_font5x7,a2
 add d0,a2
 mov a1,d2                           /* color word */
 mov 7,d3                            /* 7 rows */
1:
 movbu (a2),d0                       /* 5-bit row mask (bit4=left .. bit0=right) */
 inc a2
 mov a0,a3
 add DP_OV_STRIDE,a3                 /* second scanline (2x height) */
 btst 16,d0; beq 20f; mov d2,(0,a0);  mov d2,(0,a3)
20:
 btst 8,d0;  beq 21f; mov d2,(4,a0);  mov d2,(4,a3)
21:
 btst 4,d0;  beq 22f; mov d2,(8,a0);  mov d2,(8,a3)
22:
 btst 2,d0;  beq 23f; mov d2,(12,a0); mov d2,(12,a3)
23:
 btst 1,d0;  beq 24f; mov d2,(16,a0); mov d2,(16,a3)
24:
 add DP_OV_STRIDE * 2,a0
 add -1,d3
 bne 1b
9:
 ret [d2,d3,a2,a3],16

/* =========================================================================
 * Helper: draw ASCII string (a0 = buf_uc, d0 = x_even, d1 = y, a1 = asciz)
 * ========================================================================= */
dp_ov_text:
 mov a0,(4,sp)                       /* buf_uc */
 mov d0,(8,sp)                       /* cur_x */
 mov d1,(12,sp)                      /* y */
 mov a1,(16,sp)                      /* str ptr */
.Lot_loop:
 mov (16,sp),a2
 movbu (a2),d0
 cmp 0,d0
 beq .Lot_done
 inc a2
 mov a2,(16,sp)
 call dp_char_to_idx,[],0            /* d0 = 0..40 */
 mov (4,sp),a0
 mov (12,sp),d1
 asl 9,d1                            /* y * 512 */
 add d1,a0
 mov (8,sp),d1
 asl 1,d1                            /* x * 2 B */
 add d1,a0
 mov YUV_WHITE,a1
 call dp_ov_glyph,[d2,d3,a2,a3],16
 mov (8,sp),d0
 add 12,d0                           /* 10 px glyph + 2 px gap */
 cmp 240,d0
 bcc .Lot_done
 mov d0,(8,sp)
 bra .Lot_loop
.Lot_done:
 ret [d2,d3,a2,a3],24

/* Map ASCII byte in d0 -> font index 0..40 (0=space) */
dp_char_to_idx:
 cmp 'A',d0; bcs 1f
 cmp 'Z'+1,d0; bcc 1f
 add -'A'+1,d0                       /* 1..26 */
 ret [],0
1:
 cmp '0',d0; bcs 2f
 cmp '9'+1,d0; bcc 2f
 add -'0'+27,d0                      /* 27..36 */
 ret [],0
2:
 cmp '/',d0; bne 3f; mov 37,d0; ret [],0
3:
 cmp '.',d0; bne 4f; mov 38,d0; ret [],0
4:
 cmp '%',d0; bne 5f; mov 39,d0; ret [],0
5:
 cmp '-',d0; bne 6f; mov 40,d0; ret [],0
6:
 clr d0                              /* space */
 ret [],0

/* Format "XX%" (or "100%") into dp_ov_pct_str; d0 = pct (0..100) */
dp_fmt_pct:
 cmp 100,d0
 bcs 1f
 mov dp_ov_pct100,a1
 ret [],0
1:
 mov dp_ov_pct_str,a1
 mov 10,d1
 ext d0
 div d1,d0
 mov mdr,d2
 cmp 0,d0
 bne 2f
 mov ' ',d0
 bra 3f
2:
 add '0',d0
3:
 movbu d0,(0,a1)
 add '0',d2
 movbu d2,(1,a1)
 mov '%',d0
 movbu d0,(2,a1)
 clr d0
 movbu d0,(3,a1)
 ret [],0

/* =========================================================================
 * dp_ov_render(a0 = buf_uc, d0 = state, d1 = pct): draw pill UI into buf_uc
 * ========================================================================= */
 .global dp_ov_render
 .balign 4
dp_ov_render:
 mov a0,(4,sp)                       /* buf_uc */
 mov d0,(8,sp)                       /* state */
 cmp 100,d1
 bls 1f
 mov 100,d1
1:
 mov d1,(12,sp)                      /* pct 0..100 */

 /* 1. Clear full 256x36 pill to YUV_BG */
 mov (4,sp),a0
 mov YUV_BG,d0
 mov DP_OV_WORDS,d2
2:
 mov d0,(a0)
 inc4 a0
 add -1,d2
 bne 2b

 /* 2. Crisp 1px top/bottom + 2px left/right border */
 mov (4,sp),a0; mov 0x00000000,d0; mov 0x00010100,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x00230000,d0; mov 0x00010100,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x00000000,d0; mov 0x00240002,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000000fe,d0; mov 0x00240002,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16

 /* 3. Draw dark progress bar track (x=14, y=23, w=228, h=8) */
 mov (4,sp),a0; mov 0x0017000e,d0; mov 0x000800e4,d1; mov YUV_TRACK,a1;  call dp_ov_fill,[d2,d3,a2,a3],16

 /* 4. Dispatch by state */
 mov (8,sp),d0
 cmp 1,d0; beq .Lor_warm
 cmp 2,d0; beq .Lor_rdy1
 cmp 3,d0; beq .Lor_dec1
 cmp 4,d0; beq .Lor_rdy2
 cmp 5,d0; beq .Lor_stitch
 cmp 6,d0; beq .Lor_done
 cmp 7,d0; beq .Lor_err
 bra .Lor_ret

.Lor_warm:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_warm,a1; call dp_ov_text,[d2,d3,a2,a3],24
 mov (12,sp),d0; call dp_fmt_pct,[],0
 mov (4,sp),a0; mov 134,d0; mov 5,d1; call dp_ov_text,[d2,d3,a2,a3],24
 mov YUV_AMBER,a1
 bra .Lor_bar

.Lor_rdy1:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_h1,a1; call dp_ov_text,[d2,d3,a2,a3],24
 /* Mini frame icons: [ ] [ ] at x=196..214 and x=222..240, y=5..18 */
 mov (4,sp),a0; mov 0x000500c4,d0; mov 0x000e0012,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000700c6,d0; mov 0x000a000e,d1; mov YUV_BG,a1;     call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000500de,d0; mov 0x000e0012,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000700e0,d0; mov 0x000a000e,d1; mov YUV_BG,a1;     call dp_ov_fill,[d2,d3,a2,a3],16
 /* Subtle half-neutral bar accent (left empty slot indicator) */
 mov (4,sp),a0; mov 0x0017000e,d0; mov 0x00080070,d1; mov YUV_BORDER,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 bra .Lor_ret

.Lor_dec1:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_dec1,a1; call dp_ov_text,[d2,d3,a2,a3],24
 mov (12,sp),d0; call dp_fmt_pct,[],0
 mov (4,sp),a0; mov 134,d0; mov 5,d1; call dp_ov_text,[d2,d3,a2,a3],24
 mov YUV_CYAN,a1
 bra .Lor_bar

.Lor_rdy2:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_h2,a1; call dp_ov_text,[d2,d3,a2,a3],24
 /* Mini frame icons: [#] (filled emerald) [ ] (bright outline) */
 mov (4,sp),a0; mov 0x000500c4,d0; mov 0x000e0012,d1; mov YUV_EMERALD,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000500de,d0; mov 0x000e0012,d1; mov YUV_WHITE,a1;   call dp_ov_fill,[d2,d3,a2,a3],16
 mov (4,sp),a0; mov 0x000700e0,d0; mov 0x000a000e,d1; mov YUV_BG,a1;      call dp_ov_fill,[d2,d3,a2,a3],16
 /* Left half of bar filled emerald */
 mov (4,sp),a0; mov 0x0017000e,d0; mov 0x00080070,d1; mov YUV_EMERALD,a1; call dp_ov_fill,[d2,d3,a2,a3],16
 bra .Lor_ret

.Lor_stitch:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_st,a1; call dp_ov_text,[d2,d3,a2,a3],24
 mov (12,sp),d0; call dp_fmt_pct,[],0
 mov (4,sp),a0; mov 134,d0; mov 5,d1; call dp_ov_text,[d2,d3,a2,a3],24
 mov YUV_LIME,a1
 bra .Lor_bar

.Lor_done:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_done,a1; call dp_ov_text,[d2,d3,a2,a3],24
 mov 100,d0; mov d0,(12,sp)
 mov YUV_EMERALD,a1
 bra .Lor_bar

.Lor_err:
 mov (4,sp),a0; mov 14,d0; mov 5,d1; mov dp_str_err,a1; call dp_ov_text,[d2,d3,a2,a3],24
 mov 100,d0; mov d0,(12,sp)
 mov YUV_RED,a1

.Lor_bar:
 /* Fill width = (228 * pct / 100) & ~1 */
 mov (12,sp),d0
 mov 228,d1
 mulu d1,d0
 clr d1
 mov d1,mdr
 mov 100,d1
 divu d1,d0
 and -2,d0
 cmp 2,d0
 bcs .Lor_ret
 mov 0x00080000,d1
 or d0,d1                            /* (8 << 16) | fill_w */
 mov 0x0017000e,d0                   /* (23 << 16) | 14 */
 mov (4,sp),a0
 call dp_ov_fill,[d2,d3,a2,a3],16

.Lor_ret:
 ret [d2,d3,a2,a3],24

/* =========================================================================
 * dp_ov_sync(d0 = state, d1 = pct): lazy update & publish to active VSC ch.
 * Releases overlay automatically if hidden, non-LV GUI, movie mode, or ch=0.
 * ========================================================================= */
 .global dp_ov_sync
 .balign 4
dp_ov_sync:
 mov d0,(4,sp)                       /* state */
 mov d1,(8,sp)                       /* pct */
 cmp 0,d0
 beq .Los_rel
 mov (GUI_STATE),d0
 cmp 0x0108,d0
 bne .Los_rel
 mov (CR_M44),d0
 cmp 1,d0
 beq .Los_rel
 call dp_active_ch,[],0
 cmp 0,d0
 beq .Los_rel
 mov d0,(12,sp)                      /* ch */

 /* Check if hardware is still showing our IMG2 and state/pct/ch unchanged */
 call dp_ov_is_ours,[],0
 cmp 1,d0
 bne .Los_draw
 mov (12,sp),d0
 mov (DP_OV_CH_UC),d1
 cmp d1,d0
 bne .Los_draw
 mov (4,sp),d0
 mov (DP_OV_LAST_ST_UC),d1
 cmp d1,d0
 bne .Los_draw
 mov (8,sp),d0
 mov (DP_OV_LAST_PCT_UC),d1
 cmp d1,d0
 bne .Los_draw
 bra .Los_ret

.Los_draw:
 mov (DP_OV_FLIP_UC),d0
 xor 1,d0
 mov d0,(DP_OV_FLIP_UC)
 cmp 0,d0
 beq 1f
 mov DP_OV_BUF1_UC,a0
 bra 2f
1:
 mov DP_OV_BUF0_UC,a0
2:
 mov a0,(16,sp)                      /* back buf_uc */
 mov (4,sp),d0
 mov (8,sp),d1
 call dp_ov_render,[d2,d3,a2,a3],24
 mov (12,sp),d0
 mov (16,sp),a0
 call dp_ov_publish,[d2,d3,a2,a3],32
 cmp 1,d0
 bne .Los_ret
 mov (4,sp),d0
 mov d0,(DP_OV_LAST_ST_UC)
 mov (8,sp),d0
 mov d0,(DP_OV_LAST_PCT_UC)
 bra .Los_ret

.Los_rel:
 call dp_ov_release,[d2,d3,a2,a3],16
.Los_ret:
 ret [d2,d3,a2,a3],24

/* =========================================================================
 * Tables, Font (5x7 row-major, 7 bytes/glyph), Strings & Double Buffers
 * ========================================================================= */
 .balign 4
dp_ov_reg_offs:
 .long 0x394,0x3ac,0x3c4,0x404,0x438,0x43c
 .long 0x504,0x508,0x50c,0x510,0x514,0x518,0x624

dp_ov_vars:
dp_ov_flip:     .long 0
dp_ov_last_st:  .long 0
dp_ov_last_pct: .long -1
dp_ov_sav_spos: .long 0
dp_ov_sav_a3:   .long 0
dp_ov_saved:    .space 52

 .set DP_OV_FLIP_UC,     dp_ov_flip+0x40000000
 .set DP_OV_LAST_ST_UC,  dp_ov_last_st+0x40000000
 .set DP_OV_LAST_PCT_UC, dp_ov_last_pct+0x40000000
 .set DP_OV_SAV_SPOS_UC, dp_ov_sav_spos+0x40000000
 .set DP_OV_SAV_A3_UC,   dp_ov_sav_a3+0x40000000
 .set DP_OV_SAVED_UC,    dp_ov_saved+0x40000000

dp_ov_pct_str:  .space 8
dp_ov_pct100:   .asciz "100%"
dp_str_warm:    .asciz "WARM A53 "
dp_str_h1:      .asciz "HALF 1/2"
dp_str_dec1:    .asciz "1/2 DEC  "
dp_str_h2:      .asciz "HALF 2/2"
dp_str_st:      .asciz "STITCH   "
dp_str_done:    .asciz "DONE     100%"
dp_str_err:     .asciz "ERR FAIL"

/* Compact 5x7 font: 0=space, 1..26=A..Z, 27..36=0..9, 37='/', 38='.', 39='%', 40='-' */
dp_font5x7:
 .byte 0x00,0x00,0x00,0x00,0x00,0x00,0x00 /* 0  ' ' */
 .byte 0x0e,0x11,0x11,0x1f,0x11,0x11,0x11 /* 1  'A' */
 .byte 0x1e,0x11,0x11,0x1e,0x11,0x11,0x1e /* 2  'B' */
 .byte 0x0e,0x11,0x10,0x10,0x10,0x11,0x0e /* 3  'C' */
 .byte 0x1c,0x12,0x11,0x11,0x11,0x12,0x1c /* 4  'D' */
 .byte 0x1f,0x10,0x10,0x1e,0x10,0x10,0x1f /* 5  'E' */
 .byte 0x1f,0x10,0x10,0x1e,0x10,0x10,0x10 /* 6  'F' */
 .byte 0x0e,0x11,0x10,0x17,0x11,0x11,0x0f /* 7  'G' */
 .byte 0x11,0x11,0x11,0x1f,0x11,0x11,0x11 /* 8  'H' */
 .byte 0x0e,0x04,0x04,0x04,0x04,0x04,0x0e /* 9  'I' */
 .byte 0x07,0x02,0x02,0x02,0x12,0x12,0x0c /* 10 'J' */
 .byte 0x11,0x12,0x14,0x18,0x14,0x12,0x11 /* 11 'K' */
 .byte 0x10,0x10,0x10,0x10,0x10,0x10,0x1f /* 12 'L' */
 .byte 0x11,0x1b,0x15,0x15,0x11,0x11,0x11 /* 13 'M' */
 .byte 0x11,0x11,0x19,0x15,0x13,0x11,0x11 /* 14 'N' */
 .byte 0x0e,0x11,0x11,0x11,0x11,0x11,0x0e /* 15 'O' */
 .byte 0x1e,0x11,0x11,0x1e,0x10,0x10,0x10 /* 16 'P' */
 .byte 0x0e,0x11,0x11,0x11,0x15,0x12,0x0d /* 17 'Q' */
 .byte 0x1e,0x11,0x11,0x1e,0x14,0x12,0x11 /* 18 'R' */
 .byte 0x0f,0x10,0x10,0x0e,0x01,0x01,0x1e /* 19 'S' */
 .byte 0x1f,0x04,0x04,0x04,0x04,0x04,0x04 /* 20 'T' */
 .byte 0x11,0x11,0x11,0x11,0x11,0x11,0x0e /* 21 'U' */
 .byte 0x11,0x11,0x11,0x11,0x11,0x0a,0x04 /* 22 'V' */
 .byte 0x11,0x11,0x11,0x15,0x15,0x1b,0x11 /* 23 'W' */
 .byte 0x11,0x11,0x0a,0x04,0x0a,0x11,0x11 /* 24 'X' */
 .byte 0x11,0x11,0x0a,0x04,0x04,0x04,0x04 /* 25 'Y' */
 .byte 0x1f,0x01,0x02,0x04,0x08,0x10,0x1f /* 26 'Z' */
 .byte 0x0e,0x11,0x13,0x15,0x19,0x11,0x0e /* 27 '0' */
 .byte 0x04,0x0c,0x04,0x04,0x04,0x04,0x0e /* 28 '1' */
 .byte 0x0e,0x11,0x01,0x06,0x08,0x10,0x1f /* 29 '2' */
 .byte 0x1e,0x01,0x01,0x0e,0x01,0x01,0x1e /* 30 '3' */
 .byte 0x02,0x06,0x0a,0x12,0x1f,0x02,0x02 /* 31 '4' */
 .byte 0x1f,0x10,0x10,0x1e,0x01,0x01,0x1e /* 32 '5' */
 .byte 0x06,0x08,0x10,0x1e,0x11,0x11,0x0e /* 33 '6' */
 .byte 0x1f,0x01,0x02,0x04,0x08,0x08,0x08 /* 34 '7' */
 .byte 0x0e,0x11,0x11,0x0e,0x11,0x11,0x0e /* 35 '8' */
 .byte 0x0e,0x11,0x11,0x0f,0x01,0x02,0x0c /* 36 '9' */
 .byte 0x01,0x02,0x02,0x04,0x08,0x08,0x10 /* 37 '/' */
 .byte 0x00,0x00,0x00,0x00,0x00,0x0c,0x0c /* 38 '.' */
 .byte 0x19,0x19,0x02,0x04,0x08,0x13,0x13 /* 39 '%' */
 .byte 0x00,0x00,0x00,0x1f,0x00,0x00,0x00 /* 40 '-' */

 .balign 128
 .global dp_ov_buf0
dp_ov_buf0:     .space 18432
 .balign 128
 .global dp_ov_buf1
dp_ov_buf1:     .space 18432
 .set DP_OV_BUF0_UC, dp_ov_buf0+0x40000000
 .set DP_OV_BUF1_UC, dp_ov_buf1+0x40000000
 .balign 4
