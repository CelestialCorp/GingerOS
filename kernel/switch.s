bits 32

section .text
global context_switch
global task_trampoline
extern task_start_current
extern task_exit
extern task_trampoline_dispatch

context_switch:
    mov eax, [esp + 4]
    mov edx, [esp + 8]

    pushfd
    push ebp
    push edi
    push esi
    push ebx
    mov [eax], esp

    mov esp, edx
    pop ebx
    pop esi
    pop edi
    pop ebp
    popfd
    ret

task_trampoline:
    ; Check if current task is user mode; if so, enter via iret
    call task_trampoline_dispatch
    jmp .halt
.halt:
    cli
    hlt
    jmp .halt

section .note.GNU-stack noalloc noexec nowrite progbits
