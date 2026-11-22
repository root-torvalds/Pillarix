[bits 64]
default rel
extern main
extern _end

section .plx_hdr
    db 'P', 'L', 'X', '0'
    dd _start - $$
    dd _end - $$
    dd 0

section .text
global _start
_start:
    pop rdi            ; argc
    pop rsi            ; argv
    call main
    mov rdi, rax       ; код возврата main -> SYS_EXIT
    xor eax, eax
    int 0x80
