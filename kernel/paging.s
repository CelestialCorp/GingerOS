bits 32

section .text
global paging_load_directory_enable
global paging_invlpg

paging_load_directory_enable:
    mov eax, [esp + 4]
    mov cr3, eax
    mov eax, cr0
    or eax, 0x80000000
    mov cr0, eax
    ret

paging_invlpg:
    mov eax, [esp + 4]
    invlpg [eax]
    ret

section .note.GNU-stack noalloc noexec nowrite progbits
