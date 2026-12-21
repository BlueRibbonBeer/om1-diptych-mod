/* E14P v0.34: one pre-submit observation per boot, bounded input reads only.
 * At this site queue[0] has NOT been written yet: output is in a0.
 * The 0x62 window is deliberately restrictive, not a general RAM map.
 */
 .set QUEUE,      0x603636e4
 .set COUNT,      0x603636dc
 .set DISPLAY,    0x603636e0
 .set TAKE_VT,    0x60e64d78
 .set TAKE_TABLE, 0x62a75c34
 .set BANK0,      0xa31f4e58
 .set POOL_VT,    0x606c1b9c
 .set HEADER_LEN, 424
 .set RECORD_LEN, HEADER_LEN + 2*48*160
 .if RECORD_LEN > 0x4000
 .error "sample exceeds heap allocation"
 .endif

.section .hook_mes,"ax"
 jmp dp_exe_dump
 .byte 0xcb

/* d0 = candidate, clobbers d1. Compare the last permissible start,
 * not ptr + size, so an overflowing range cannot pass. */
.macro check_ptr size, skip
 cmp 0x62000000,d0
 bcs \skip
 cmp 0x63000000-\size,d0
 bhi \skip
 mov d0,d1
 and 3,d1
 cmp 0,d1
 bne \skip
.endm

/* a2 = header, d3 = valid mask. Never follow a pointer inside a handle.
 * CapBuf_TakeBuff::set_handle_type stores just a byte at +0x14. */
.macro snapshot field, dest, bit, slot, bayer
 mov (\field,a2),d0
 check_ptr 80, .Lskip\@
 mov d0,a0
 mov (a0),d1
 cmp TAKE_VT,d1
 bne .Lskip\@
 mov \dest,a1
 add a2,a1
 mov 20,d2
.Lcopy\@:
 mov (a0),d1
 mov d1,(a1)
 inc4 a0
 inc4 a1
 add -1,d2
 bne .Lcopy\@
 add \bit,d3
 /* Cross-check the ID as a candidate TAKE index, using the exact bounds
  * and bit test at 0x603d0d1a. The record pointer itself is never read through. */
 mov (\dest+16,a2),d0
 cmp 1,d0
 bcs .Lskip\@
 cmp 233,d0
 bcc .Lskip\@
 asl 5,d0
 mov d0,a0
 add TAKE_TABLE,a0
 movhu (a0),d1
 mov d1,(\slot,a2)
 /* TAKE lookup 0x603d0aaa: bit 0 gates the halfword, independent of bit 2. */
 btst 1,d1
 beq .Lrecord\@
 movhu (2,a0),d0
 mov d0,(\bayer,a2)
.Lrecord\@:
 btst 4,d1
 beq .Lskip\@
 mov (20,a0),d1
 mov d1,(\slot+4,a2)
.Lskip\@:
.endm

.section .text,"ax"
 .global dp_exe_dump
 .balign 4
dp_exe_dump:
 /* CALL stores the return PC at (0,sp); keep it clear. */
 add -36,sp
 mov d0,(4,sp)
 mov d1,(8,sp)
 mov d2,(12,sp)
 mov d3,(16,sp)
 mov a0,(20,sp)
 mov a1,(24,sp)
 mov a2,(28,sp)
 mov a3,(32,sp)
 mov (dp_once),d0
 cmp 0,d0
 bne .Lreturn
 movhu (COUNT),d0
 cmp 2,d0
 bne .Lreturn
 mov 1,d1
 mov d1,(dp_once)
 mov dp_record,a2
 mov a0,(16,a2)
 mov d0,(24,a2)
 mov (DISPLAY),d0
 mov d0,(36,a2)
 mov (QUEUE),d0
 mov d0,(20,a2)
 check_ptr 12, .Lwrite
 mov d0,a1
 mov (4,a1),d0
 mov d0,(28,a2)
 mov (8,a1),d0
 mov d0,(32,a2)
 mov 1,d3
 snapshot 16,48,2,288,312
 snapshot 28,128,4,296,316
 snapshot 32,208,8,304,320
 mov d3,(12,a2)

 /* Bank 0 only. Gate fixed pool reads on both the bank table and its
  * concrete class. No indirect calls or follows of dynamic addresses. */
 mov (0x606c1414),d0
 cmp BANK0,d0
 bne .Lwrite
 mov BANK0,a0
 mov (a0),d0
 mov d0,(324,a2)
 cmp POOL_VT,d0
 bne .Lwrite
 mov (8,a0),d0
 mov d0,(328,a2)
 mov (12,a0),d0
 mov d0,(332,a2)
 movhu (24,a0),d0
 mov d0,(336,a2)
 movhu (386,a0),d0
 mov d0,(340,a2)
 mov (388,a0),d0
 mov d0,(344,a2)
 movhu (392,a0),d0
 mov d0,(348,a2)
 mov (396,a0),d0
 mov d0,(352,a2)
 /* Two 256-bit allocation maps used by 0x6053560a. */
 add 64,a0
 mov 356,a1
 add a2,a1
 mov 16,d2
.Lmaps:
 mov (a0),d0
 mov d0,(a1)
 inc4 a0
 inc4 a1
 add -1,d2
 bne .Lmaps

 /* Only the exact two-input configuration observed in DIPT32. No dynamic
  * pixel pointers: reject all other assignments, including a swapped output. */
 .macro expect_word offset, expected
 mov (\offset,a2),d0
 cmp \expected,d0
 bne .Lwrite
 .endm
 mov 1,d0
 mov d0,(420,a2)
 expect_word 12,15
 expect_word 64,3
 expect_word 144,1
 expect_word 224,2
 expect_word 288,0x75
 expect_word 296,0x77
 expect_word 304,0x77
 expect_word 312,3
 expect_word 316,1
 expect_word 320,2
 mov 2,d0
 mov d0,(420,a2)
 expect_word 328,0xb8000000
 expect_word 332,0x01ffec00
 expect_word 336,88
 expect_word 340,33
 mov 3,d0
 mov d0,(420,a2)
 mov (356,a2),d0
 mov (388,a2),d1
 or d1,d0
 and 7,d0
 cmp 7,d0
 bne .Lwrite

 /* 48 rows of 80 pixels plus two groups straddling byte 8352.
  * The fixed header alone is written on skip, including allocation failure. */
 mov 5,d0
 mov d0,(420,a2)
 mov 0x4000,d0
 call om_malloc,[],4
 cmp 0,a0
 beq .Lwrite
 mov a0,(dp_heap)
 mov a0,a1
 mov dp_record,a0
 mov HEADER_LEN/4,d2
.Lheader:
 mov (a0),d0
 mov d0,(a1)
 inc4 a0
 inc4 a1
 add -1,d2
 bne .Lheader
 mov 0xb8000000+1932*8576+4096,a3
 mov 2,d3
.Lframe:
 mov 48,d1
 mov a3,a0
.Lrow:
 mov 32,d2
.Lcenter:
 mov (a0),d0
 mov d0,(a1)
 inc4 a0
 inc4 a1
 add -1,d2
 bne .Lcenter
 add 8336-4096-128,a0
 mov 8,d2
.Ledge:
 mov (a0),d0
 mov d0,(a1)
 inc4 a0
 inc4 a1
 add -1,d2
 bne .Ledge
 add 8576-8368+4096,a0
 add -1,d1
 bne .Lrow
 add 0x01ffec00,a3
 add -1,d3
 bne .Lframe
 mov (dp_heap),a2
 mov RECORD_LEN,d0
 mov d0,(8,a2)
 mov 4,d0
 mov d0,(420,a2)
.Lwrite:
 mov dp_record,a2
 mov (dp_heap),d0
 cmp 0,d0
 beq .Lopen
 mov d0,a2
.Lopen:
 mov dp_path,a0
 mov dp_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq .Lrelease
 mov a0,a3
 mov a0,a1
 mov a2,a0
 mov 1,d0
 mov (8,a2),d1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov d0,d2
 mov a3,a0
 call fileif_fclose,[d2,a2,a3],16
 mov (8,a2),d1
 cmp d1,d2
 bne .Lrelease
 cmp 0,d0
 bne .Lrelease
 mov 2,d0
 mov d0,(dp_once)
.Lrelease:
 mov (dp_heap),a0
 cmp 0,a0
 beq .Lreturn
 call om_free,[],4
 clr d0
 mov d0,(dp_heap)
.Lreturn:
 mov (4,sp),d0
 mov (8,sp),d1
 mov (12,sp),d2
 mov (16,sp),d3
 mov (20,sp),a0
 mov (24,sp),a1
 mov (28,sp),a2
 mov (32,sp),a3
 add 36,sp
 mov (QUEUE),a1
 jmp exe_back

 .balign 4
dp_once:
 .long 0
dp_heap:
 .long 0
dp_record:
 .long 0x54504944,0x00220000,HEADER_LEN,0
 .long 0,0,0,0,0,0,0x60c9dfef,0
 .zero 3*80
 .zero 3*8
 .zero 3*4 + 4 + 7*4 + 64
 .long 0  /* status: 0=no pool, 1=IDs, 2=geometry, 3=bitmap, 4=sampled, 5=no heap */
 .if (.-dp_record) != HEADER_LEN
 .error "DIPT34 layout mismatch"
 .endif
dp_path:
 .short 'C',':',0x5c,'D','I','P','T','3','4','.','B','I','N',0
dp_mode:
 .short 'w',0
