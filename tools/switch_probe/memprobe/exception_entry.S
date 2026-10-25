// libnx crt0 branches here with x0=exception type, x1=ThreadExceptionFrameA64.
// Unlike libnx's diagnostic entry, leave the kernel frame (including PC) intact.
// x0..8, LR, SP and PSTATE are restored by ReturnFromException. Preserve the
// remaining GPRs here; general-regs-only C code never changes FP/SIMD state.
.section .text.__libnx_exception_entry, "ax", %progbits
.global __libnx_exception_entry
.type __libnx_exception_entry, %function
.balign 4
__libnx_exception_entry:
    cbz x1, 1f
    adrp x2, __nx_exception_stack
    add x2, x2, :lo12:__nx_exception_stack
    adrp x3, __nx_exception_stack_size
    ldr x3, [x3, :lo12:__nx_exception_stack_size]
    add x2, x2, x3
    sub x2, x2, #176
    stp x9, x10, [x2, #0]
    stp x11, x12, [x2, #16]
    stp x13, x14, [x2, #32]
    stp x15, x16, [x2, #48]
    stp x17, x18, [x2, #64]
    stp x19, x20, [x2, #80]
    stp x21, x22, [x2, #96]
    stp x23, x24, [x2, #112]
    stp x25, x26, [x2, #128]
    stp x27, x28, [x2, #144]
    stp x29, x30, [x2, #160]
    mov sp, x2
    bl memprobe_exception_dispatch
    ldp x9, x10, [sp, #0]
    ldp x11, x12, [sp, #16]
    ldp x13, x14, [sp, #32]
    ldp x15, x16, [sp, #48]
    ldp x17, x18, [sp, #64]
    ldp x19, x20, [sp, #80]
    ldp x21, x22, [sp, #96]
    ldp x23, x24, [sp, #112]
    ldp x25, x26, [sp, #128]
    ldp x27, x28, [sp, #144]
    ldp x29, x30, [sp, #160]
    svc #0x28 // svcReturnFromException(result); zero retries original PC.
1:  svc #0x07 // svcExitProcess if no frame / ReturnFromException returned.
    b 1b
.size __libnx_exception_entry, .-__libnx_exception_entry
