/* E14P: one three-stage observation, flushed at the next entryEXECUTE.
 * Success and clean use no calls, I/O, allocation or writes to camera objects.
 * Exact v32 bank 0 configuration only. All offsets are bytes. */
 .set QUEUE,0x603636e4
 .set COUNT,0x603636dc
 .set MODE,0x603636e8
 .set TAKE,0x62a75c34
 .set VT,0x60e64d78
 .set POOL,0xa31f4e58
 .set BLOCK,0x01ffec00
 .set FIRST,0xb8000000+1932*8576+4096
 .set LENGTH,560

.section .hook_mes,"ax"
 jmp dp_exe_dump
 .byte 0xcb
.section .hook_success,"ax"
 jmp dp_success
 .byte 0xcb
.section .hook_clean,"ax"
 jmp dp_clean
 .byte 0xcb

.section .text,"ax"
 .macro save
 add -36,sp
 mov d0,(4,sp)
 mov d1,(8,sp)
 mov d2,(12,sp)
 mov d3,(16,sp)
 mov a0,(20,sp)
 mov a1,(24,sp)
 mov a2,(28,sp)
 mov a3,(32,sp)
 .endm
 .macro restore
 mov (4,sp),d0
 mov (8,sp),d1
 mov (12,sp),d2
 mov (16,sp),d3
 mov (20,sp),a0
 mov (24,sp),a1
 mov (28,sp),a2
 mov (32,sp),a3
 add 36,sp
 .endm

 .global dp_exe_dump,dp_success,dp_clean
 .balign 4
dp_exe_dump:
 save
 mov (state),d0
 cmp 0,d0
 beq .Lnew
 cmp 7,d0
 bhi .Lentry_return
 /* Even a missing callback must not bind a later pair to this capture. */
 mov 8,d0
 mov d0,(state)
 mov path36,a0
 mov mode36,a1
 call fileif_wfopen,[d2,d3,a2,a3],36
 cmp 0,a0
 beq .Lentry_return
 mov a0,a3
 mov a0,a1
 mov record36,a0
 mov 1,d0
 mov LENGTH,d1
 call fileif_fwrite,[d2,d3,a2,a3],24
 mov d0,d2
 mov a3,a0
 call fileif_fclose,[d2,a2,a3],16
 cmp LENGTH,d2
 bne .Lentry_return
 cmp 0,d0
 bne .Lentry_return
 mov 9,d0
 mov d0,(state)
 jmp .Lentry_return
.Lnew:
 movhu (COUNT),d0
 cmp 2,d0
 bne .Lentry_return
 mov pre,a2
 mov a0,(12,a2)
 mov (28,sp),d0
 mov d0,(88,a2)
 mov 1,d3
 jmp .Lstage

dp_success:
 save
 mov (state),d0
 cmp 1,d0
 bne .Lsuccess_return
 mov success,a2
 mov 3,d3
 mov a3,(88,a2)
 jmp .Lstage

dp_clean:
 save
 mov (state),d0
 cmp 3,d0
 bne .Lclean_return
 mov clean,a2
 mov 7,d3
 mov a3,(88,a2)

 /* Fixed slots 3,1,2 only. Values at +20 are never followed. */
 .macro slot id,off
 mov (TAKE+32*\id),d0
 mov d0,(\off,a2)
 mov (TAKE+32*\id+20),d0
 mov d0,(\off+4,a2)
 movhu (TAKE+32*\id+24),d0
 mov d0,(\off+8,a2)
 .endm
 .macro ptr size
 cmp 0x62000000,d0
 bcs .Ldone
 cmp 0x63000000-\size,d0
 bhi .Ldone
 mov d0,d1
 and 3,d1
 cmp 0,d1
 bne .Ldone
 .endm
 .macro handle off,id
 mov (\off,a2),d0
 ptr 80
 mov d0,a0
 mov (a0),d1
 cmp VT,d1
 bne .Ldone
 mov (16,a0),d1
 mov d1,(\off+12,a2)
 cmp \id,d1
 bne .Ldone
 .endm
 .macro expect loc,num
 mov (\loc,a2),d0
 cmp \num,d0
 bne .Ldone
 .endm
 .macro reason code
 mov \code,d0
 mov d0,(80,a2)
 .endm
 .macro pixels src,dst
 mov \src,a0
 mov \dst,a1
 mov 2,d2
.Lrow\@:
 mov 8,d1
.Lword\@:
 mov (a0),d0
 mov d0,(a1)
 inc4 a0
 inc4 a1
 add -1,d1
 bne .Lword\@
 add 8544,a0
 add -1,d2
 bne .Lrow\@
 .endm
.Lstage:
 mov 10,d0
 mov d0,(state)
 mov (QUEUE),d0
 mov d0,(a2)
 movhu (COUNT),d0
 mov d0,(4,a2)
 movbu (MODE),d0
 mov d0,(8,a2)
 slot 3,36
 slot 1,48
 slot 2,60
 reason 1
 mov (a2),d0
 ptr 12
 mov d0,a1
 cmp 1,d3
 beq .Linputs
 mov (a1),d0
 mov d0,(12,a2)
 /* The same controller and queue must own the same output handle. */
 mov (pre+12),d1
 cmp d1,d0
 bne .Ldone
 mov (pre),d1
 mov (a2),d0
 cmp d1,d0
 bne .Ldone
 mov (pre+88),d1
 mov (88,a2),d0
 cmp d1,d0
 bne .Ldone
 cmp 7,d3
 beq .Loutput
.Linputs:
 expect 4,2
 mov (4,a1),d0
 mov d0,(16,a2)
 mov (8,a1),d0
 mov d0,(20,a2)
 cmp 1,d3
 beq .Loutput
 mov (pre+16),d1
 mov (16,a2),d0
 cmp d1,d0
 bne .Ldone
 mov (pre+20),d1
 mov (20,a2),d0
 cmp d1,d0
 bne .Ldone
.Loutput:
 reason 2
 handle 12,3
 cmp 7,d3
 beq .Lpool
 handle 16,1
 handle 20,2
.Lpool:
 reason 3
 mov (0x606c1414),d0
 cmp POOL,d0
 bne .Ldone
 mov POOL,a0
 mov (a0),d0
 cmp 0x606c1b9c,d0
 bne .Ldone
 mov (8,a0),d0
 cmp 0xb8000000,d0
 bne .Ldone
 mov (12,a0),d0
 cmp BLOCK,d0
 bne .Ldone
 movhu (24,a0),d0
 cmp 88,d0
 bne .Ldone
 movhu (386,a0),d0
 cmp 33,d0
 bne .Ldone
 mov (64,a0),d0
 mov d0,(72,a2)
 mov (96,a0),d1
 mov d1,(76,a2)
 or d1,d0
 mov d0,d2
 reason 4
 mov (36,a2),d0
 and 0xffff0005,d0
 cmp 0x30005,d0
 bne .Ldone
 cmp 1,d3
 bne .Lpost
 expect 36,0x30075
 expect 48,0x10077
 expect 60,0x20077
 and 7,d2
 cmp 7,d2
 bne .Ldone
 pixels FIRST,sample1
 pixels FIRST+BLOCK,sample2
 mov 3,d0
 jmp .Lsampled
.Lpost:
 reason 5
 mov (pre+84),d0
 cmp 3,d0
 bne .Ldone
 btst 4,d2
 beq .Ldone
 cmp 3,d3
 bne .Llate
 pixels FIRST+2*BLOCK,sample3
 bra .Lout_ok
.Llate:
 mov (success+84),d0
 cmp 4,d0
 bne .Ldone
 pixels FIRST+2*BLOCK,sample4
.Lout_ok:
 mov 4,d0
.Lsampled:
 mov d0,(84,a2)
 reason 0
.Ldone:
 mov d3,(record36+12)
 mov d3,(state)
 cmp 1,d3
 beq .Lentry_return
 cmp 3,d3
 beq .Lsuccess_return
.Lclean_return:
 restore
 mov (QUEUE),a1
 jmp clean_back
.Lsuccess_return:
 restore
 movbu (MODE),d0
 jmp success_back
.Lentry_return:
 restore
 mov (QUEUE),a1
 jmp exe_back

 .balign 4
state: .long 0
record36: .long 0x54504944,0x00240000,LENGTH,0
pre: .zero 96
success: .zero 96
clean: .zero 96
sample1: .zero 64
sample2: .zero 64
sample3: .zero 64
sample4: .zero 64
 .if (.-record36) != LENGTH
 .error "DIPT36 size"
 .endif
path36: .short 'C',':',0x5c,'D','I','P','T','3','6','.','B','I','N',0
mode36: .short 'w',0
