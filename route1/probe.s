/* E14P v0.31: one pre-submit observation per boot, no pixel access.
 * At this site queue[0] has NOT been written yet: output is in a0.
 * The 0x62 window is deliberately restrictive, not a general RAM map.
 */
 .set QUEUE,      0x603636e4
 .set COUNT,      0x603636dc
 .set DISPLAY,    0x603636e0
 .set TAKE_VT,    0x60e64d78
 .set TAKE_TABLE, 0x62a75c34
 .set RECORD_LEN, 312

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
.macro snapshot field, dest, bit, slot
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
 snapshot 16,48,2,288
 snapshot 28,128,4,296
 snapshot 32,208,8,304
 mov d3,(12,a2)

.Lwrite:
 mov dp_path,a0
 mov dp_mode,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq .Lreturn
 mov a0,a3
 mov a0,a1
 mov dp_record,a0
 mov 1,d0
 mov RECORD_LEN,d1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov d0,d2
 mov a3,a0
 call fileif_fclose,[d2,a2,a3],16
 cmp RECORD_LEN,d2
 bne .Lreturn
 cmp 0,d0
 bne .Lreturn
 mov 2,d0
 mov d0,(dp_once)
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
dp_record:
 .long 0x54504944,0x001f0000,RECORD_LEN,0
 .long 0,0,0,0,0,0,0x60c9dfef,0
 .zero 3*80
 .zero 3*8
 .if (.-dp_record) != RECORD_LEN
 .error "DIPT31 layout mismatch"
 .endif
dp_path:
 .short 'C',':',0x5c,'D','I','P','T','3','1','.','B','I','N',0
dp_mode:
 .short 'w',0
