; SpeedForce - the common body of the hooks that put a stretch of the game's code on the player's clock (pclock.cpp).
; A small stub made at run time loads RAX with the hook's entry and jumps here in place of the game's function.
; sfCtxEnter(entry, regs) says whether something has to be undone afterwards; regs: rcx rdx r8 r9 xmm0..xmm3, three spare (up to 158h).
; This code is copied to memory that stays when the plugin goes (a thread of the game can be inside a job for long), so
; nothing in it may be relative to its place: the entry holds the game's function, sfCtxEnter and sfCtxLeave.
; Up to 24 arguments on the stack are handed on (one of the game's functions takes 17), and everything a function of
; the game may return (rax, rdx, rcx, xmm0, xmm1) is kept.
.code
FRAME_BYTES equ 1A8h
REGS equ 0E0h
sfCtxBody proc frame
    sub     rsp, FRAME_BYTES
    .allocstack FRAME_BYTES
    .endprolog
    mov     [rsp+REGS], rcx
    mov     [rsp+REGS+8], rdx
    mov     [rsp+REGS+10h], r8
    mov     [rsp+REGS+18h], r9
    movaps  xmmword ptr [rsp+REGS+20h], xmm0
    movaps  xmmword ptr [rsp+REGS+30h], xmm1
    movaps  xmmword ptr [rsp+REGS+40h], xmm2
    movaps  xmmword ptr [rsp+REGS+50h], xmm3
    mov     [rsp+178h], rax
    mov     rcx, rax
    lea     rdx, [rsp+REGS]
    call    qword ptr [rax+8]
    mov     [rsp+158h], rax
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+28h]
    movups  xmmword ptr [rsp+20h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+38h]
    movups  xmmword ptr [rsp+30h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+48h]
    movups  xmmword ptr [rsp+40h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+58h]
    movups  xmmword ptr [rsp+50h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+68h]
    movups  xmmword ptr [rsp+60h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+78h]
    movups  xmmword ptr [rsp+70h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+88h]
    movups  xmmword ptr [rsp+80h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+98h]
    movups  xmmword ptr [rsp+90h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+0A8h]
    movups  xmmword ptr [rsp+0A0h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+0B8h]
    movups  xmmword ptr [rsp+0B0h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+0C8h]
    movups  xmmword ptr [rsp+0C0h], xmm0
    movups  xmm0, xmmword ptr [rsp+FRAME_BYTES+0D8h]
    movups  xmmword ptr [rsp+0D0h], xmm0
    mov     rcx, [rsp+REGS]
    mov     rdx, [rsp+REGS+8]
    mov     r8, [rsp+REGS+10h]
    mov     r9, [rsp+REGS+18h]
    movaps  xmm0, xmmword ptr [rsp+REGS+20h]
    movaps  xmm1, xmmword ptr [rsp+REGS+30h]
    movaps  xmm2, xmmword ptr [rsp+REGS+40h]
    movaps  xmm3, xmmword ptr [rsp+REGS+50h]
    mov     rax, [rsp+178h]
    call    qword ptr [rax]
    cmp     qword ptr [rsp+158h], 0
    je      done
    mov     [rsp+160h], rax
    mov     [rsp+168h], rdx
    mov     [rsp+170h], rcx
    movaps  xmmword ptr [rsp+180h], xmm0
    movaps  xmmword ptr [rsp+190h], xmm1
    mov     rcx, [rsp+178h]
    lea     rdx, [rsp+REGS]
    mov     r8, [rsp+158h]
    call    qword ptr [rcx+10h]
    mov     rax, [rsp+160h]
    mov     rdx, [rsp+168h]
    mov     rcx, [rsp+170h]
    movaps  xmm0, xmmword ptr [rsp+180h]
    movaps  xmm1, xmmword ptr [rsp+190h]
done:
    add     rsp, FRAME_BYTES
    ret
sfCtxBody endp
end
