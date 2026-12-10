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
    call task_trampoline_dispatch
    test eax, eax
    jnz .enter_user
    jmp .halt
.enter_user:
    iret
.halt:
    cli
    hlt
    jmp .halt

section .note.GNU-stack noalloc noexec nowrite progbits
