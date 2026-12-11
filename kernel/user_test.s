bits 32

section .rodata.user_test align=16

global ring3_syscall_test_start
global ring3_syscall_test_end
global ring3_memory_fault_test_start
global ring3_memory_fault_test_end
global ring3_code_write_fault_test_start
global ring3_code_write_fault_test_end
global ring3_io_fault_test_start
global ring3_io_fault_test_end
global ring3_pit_preempt_a_start
global ring3_pit_preempt_a_end
global ring3_pit_preempt_b_start
global ring3_pit_preempt_b_end

ring3_syscall_test_start:
    mov eax, 3
    int 0x80
    test eax, eax
    js .failed
    mov esi, eax

    mov eax, 2
    int 0x80
    test eax, eax
    jnz .failed

    mov eax, 3
    int 0x80
    cmp eax, esi
    jb .failed

    mov eax, 1
    mov ebx, 0x00100000
    mov ecx, 1
    int 0x80
    cmp eax, -14
    jne .failed

    mov eax, 0xFFFFFFFF
    int 0x80
    cmp eax, -22
    jne .failed

    mov eax, 1
    call .pass_address
.pass_address:
    pop ebx
    add ebx, ring3_pass_message - .pass_address
    mov ecx, ring3_pass_message_end - ring3_pass_message
    int 0x80
    cmp eax, ring3_pass_message_end - ring3_pass_message
    jne .failed

    mov eax, 4
    int 0x80
    jmp $

.failed:
    mov eax, 1
    call .fail_address
.fail_address:
    pop ebx
    add ebx, ring3_fail_message - .fail_address
    mov ecx, ring3_fail_message_end - ring3_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $

ring3_pass_message:
    db "[RING3] write/ticks/yield/validation OK", 10
ring3_pass_message_end:
ring3_fail_message:
    db "[RING3] syscall test FAIL", 10
ring3_fail_message_end:
ring3_syscall_test_end:

ring3_memory_fault_test_start:
    mov eax, [0x00100000]
    mov eax, 1
    call .fail_address
.fail_address:
    pop ebx
    add ebx, ring3_memory_fail_message - .fail_address
    mov ecx, ring3_memory_fail_message_end - ring3_memory_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $
ring3_memory_fail_message:
    db "[RING3] kernel memory access was allowed", 10
ring3_memory_fail_message_end:
ring3_memory_fault_test_end:

ring3_code_write_fault_test_start:
    mov byte [0x40000000], 0
    mov eax, 1
    call .fail_address
.fail_address:
    pop ebx
    add ebx, ring3_code_write_fail_message - .fail_address
    mov ecx, ring3_code_write_fail_message_end - ring3_code_write_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $
ring3_code_write_fail_message:
    db "[RING3] user code page was writable", 10
ring3_code_write_fail_message_end:
ring3_code_write_fault_test_end:

ring3_io_fault_test_start:
    mov dx, 0x80
    in al, dx
    mov eax, 1
    call .fail_address
.fail_address:
    pop ebx
    add ebx, ring3_io_fail_message - .fail_address
    mov ecx, ring3_io_fail_message_end - ring3_io_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $
ring3_io_fail_message:
    db "[RING3] port I/O was allowed", 10
ring3_io_fail_message_end:
ring3_io_fault_test_end:

ring3_pit_preempt_a_start:
    mov esi, 0xA55A5AA5
    mov edi, 0
.task_a_loop:
    inc edi
    cmp edi, 50000000
    jb .task_a_loop
    cmp esi, 0xA55A5AA5
    jne .task_a_failed
    cmp edi, 50000000
    jne .task_a_failed

    mov eax, 1
    call .task_a_pass_address
.task_a_pass_address:
    pop ebx
    add ebx, ring3_pit_a_pass_message - .task_a_pass_address
    mov ecx, ring3_pit_a_pass_message_end - ring3_pit_a_pass_message
    int 0x80
    cmp eax, ring3_pit_a_pass_message_end - ring3_pit_a_pass_message
    jne .task_a_failed
    mov eax, 4
    int 0x80
    jmp $

.task_a_failed:
    mov eax, 1
    call .task_a_fail_address
.task_a_fail_address:
    pop ebx
    add ebx, ring3_pit_a_fail_message - .task_a_fail_address
    mov ecx, ring3_pit_a_fail_message_end - ring3_pit_a_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $

ring3_pit_a_pass_message:
    db "[RING3-SCHED] Task A PIT preemption OK", 10
ring3_pit_a_pass_message_end:
ring3_pit_a_fail_message:
    db "[RING3-SCHED] Task A PIT preemption FAIL", 10
ring3_pit_a_fail_message_end:
ring3_pit_preempt_a_end:

ring3_pit_preempt_b_start:
    mov esi, 0x5AA5A55A
    mov edi, 0
.task_b_loop:
    inc edi
    cmp edi, 50000000
    jb .task_b_loop
    cmp esi, 0x5AA5A55A
    jne .task_b_failed
    cmp edi, 50000000
    jne .task_b_failed

    mov eax, 1
    call .task_b_pass_address
.task_b_pass_address:
    pop ebx
    add ebx, ring3_pit_b_pass_message - .task_b_pass_address
    mov ecx, ring3_pit_b_pass_message_end - ring3_pit_b_pass_message
    int 0x80
    cmp eax, ring3_pit_b_pass_message_end - ring3_pit_b_pass_message
    jne .task_b_failed
    mov eax, 4
    int 0x80
    jmp $

.task_b_failed:
    mov eax, 1
    call .task_b_fail_address
.task_b_fail_address:
    pop ebx
    add ebx, ring3_pit_b_fail_message - .task_b_fail_address
    mov ecx, ring3_pit_b_fail_message_end - ring3_pit_b_fail_message
    int 0x80
    mov eax, 4
    int 0x80
    jmp $

ring3_pit_b_pass_message:
    db "[RING3-SCHED] Task B PIT preemption OK", 10
ring3_pit_b_pass_message_end:
ring3_pit_b_fail_message:
    db "[RING3-SCHED] Task B PIT preemption FAIL", 10
ring3_pit_b_fail_message_end:
ring3_pit_preempt_b_end:

section .note.GNU-stack noalloc noexec nowrite progbits
