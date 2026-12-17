# Build 2457. Entry after X and Z were converted into xmm0 and xmm1 (re/notes/navigator-moveto.md).
.intel_syntax noprefix
.text
.global _start
_start:
    mov ecx, [eax+8]
    test ecx, ecx
    jz fim
    cmp DWORD PTR [eax+12], 1
    jne fim
    cmp DWORD PTR [ebp-24], 3
    jne simples
    # MoveTo(x,z,y): same XYZ vector as AutoMoveCommand, without NPC or quest.
    movss [ebp-68], xmm0
    movss [ebp-60], xmm1
    mov eax, [ebp-36]
    fld QWORD PTR [eax+0xa0]
    fstp DWORD PTR [ebp-64]
    lea ecx, [ebp-68]
    xor edx, edx
    push edx
    call 0x81aa10
    jmp fim
simples:
    # Keeps the message and coordinates of the two-argument MoveTo.
    mov eax, [ecx+0xa10]
    unpcklps xmm0, xmm1
    cvttps2dq xmm0, xmm0
    movlps [eax+0x268], xmm0
    xorps xmm2, xmm2
    movups [ebp-84], xmm2
    movups [ebp-68], xmm2
    mov WORD PTR [ebp-84], 0x14a
    movlps [ebp-68], xmm0
    mov eax, [ebx+28]
    mov ecx, [eax+104]
    test ecx, ecx
    jz fim
    inc BYTE PTR [ebp-4]
    lea eax, [ebp-84]
    add ecx, 8
    push eax
    call 0x8253d0
    dec BYTE PTR [ebp-4]
    .org 0x84e435-0x84e3ba, 0x90
fim:
