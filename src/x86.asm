.686p
.xmm
.model flat, C
option casemap:none

StretchDIBits PROTO STDCALL :DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD,:DWORD

.code
; Ray intersection with three slabs. Ignore the fourth SIMD lane.
fa_slab PROC origin:PTR DWORD, inverse:PTR DWORD, box:PTR DWORD, entry:PTR DWORD, leaveAt:PTR DWORD
    mov     eax, origin
    mov     ecx, inverse
    mov     edx, box
    movups  xmm0, xmmword ptr [edx]
    movups  xmm1, xmmword ptr [edx+16]
    movups  xmm2, xmmword ptr [eax]
    movups  xmm3, xmmword ptr [ecx]
    subps   xmm0, xmm2
    subps   xmm1, xmm2
    mulps   xmm0, xmm3
    mulps   xmm1, xmm3
    movaps  xmm2, xmm0
    minps   xmm0, xmm1
    maxps   xmm2, xmm1
    movaps  xmm1, xmm0
    shufps  xmm1, xmm1, 055h
    maxss   xmm0, xmm1
    shufps  xmm1, xmm1, 000h
    movhlps xmm1, xmm2
    movhlps xmm3, xmm0
    maxss   xmm0, xmm3
    movaps  xmm3, xmm2
    shufps  xmm3, xmm3, 055h
    minss   xmm2, xmm3
    minss   xmm2, xmm1
    xor     eax, eax
    comiss  xmm2, xmm0
    jb      miss
    mov     ecx, entry
    mov     edx, leaveAt
    movss   real4 ptr [ecx], xmm0
    movss   real4 ptr [edx], xmm2
    inc     eax
miss:
    ret
fa_slab ENDP

; A top-down 32-bit DIB is produced by the renderer and stretched to the client.
fa_present PROC dc:DWORD, dstW:DWORD, dstH:DWORD, srcW:DWORD, srcH:DWORD, bits:DWORD, info:DWORD
    push    00CC0020h
    push    0
    push    info
    push    bits
    push    srcH
    push    srcW
    push    0
    push    0
    push    dstH
    push    dstW
    push    0
    push    0
    push    dc
    call    StretchDIBits
    ret
fa_present ENDP
END
