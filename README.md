## Obiettivo del progetto

Costruire un sistema operativo (OS) da zero procedendo a strati — partendo da un ambiente *freestanding* minimale fino a un kernel con gestione della memoria, interrupt, driver, file system e *user space* — salvando qui piano, architettura, idee e feature per non perdere il filo durante lo sviluppo.

<aside>
🛡️

Regola d'oro in fase iniziale: testare sempre prima su emulatore/VM (QEMU, GDB, VirtualBox/VMware) e usare la porta seriale (COM1) per i log prima di scrivere immagini su chiavette USB o testare su hardware reale.

</aside>

---

## 1. Architettura e livelli del sistema

- **Bootloader:** avvia il sistema dal firmware (BIOS/UEFI), carica il kernel in memoria e fornisce informazioni iniziali come memory map e framebuffer (es. Limine o GRUB).
- **HAL (Hardware Abstraction Layer):** isola il core del kernel dai dettagli specifici dell'architettura (es. x86_64 o ARM) e del chipset.
- **Interrupt & Exception Handler:** gestisce eccezioni sincrone della CPU (divisione per zero, *page fault*, *general protection fault*) e interrupt hardware asincroni.
- **Memory Manager:** gestore della memoria fisica, paginazione / memoria virtuale, isolamento degli spazi di indirizzamento e allocatore interno del kernel (*heap*/*slab*).
- **Process, Thread & Scheduler:** creazione/terminazione di processi e thread, salvataggio dei registri nei *context switch* e politiche di scheduling.
- **Sincronizzazione & IPC:** *spinlock*, *mutex*, *semaphore*, variabili di condizione e canali di comunicazione tra processi (*pipe*, *shared memory*, *message passing*).
- **System Call Interface:** confine controllato tra *user space* e *kernel space*.
- **Driver & Device Manager:** rilevamento dispositivi e driver per display/framebuffer, tastiera, timer, storage a blocchi e rete.
- **Storage & File System:** *Virtual File System (VFS)*, implementazioni di file system (es. FAT32), *block layer* e *page/buffer cache*.
- **Networking Stack:** *link layer*, protocolli TCP/IP (IPv4/IPv6, ARP, ICMP, TCP, UDP) e *socket layer*.
- **Sicurezza & User Space:** separazione dei privilegi (*ring 0* / *ring 3*), permessi, *init* (PID 1), *libc*/runtime, shell e (in futuro) grafica.

---

## 2. Stack tecnologico e ambiente di sviluppo

- **Linguaggi del kernel:** Assembly (NASM/GAS) per bootstrap, registri, interrupt e *context switch*; **C** o **Rust** in modalità *freestanding* / `no_std` (senza dipendere dalla `libc` dell'host).
- **Toolchain:** *cross-compiler* dedicato (es. `x86_64-elf` o `i686-elf`) oppure toolchain Rust `no_std`, *linker* (`ld` o `lld`) con **linker script** (`.ld`) e *build system* (`Makefile` / `CMake` / script).
- **Repository GitHub:** CelestialCorp/GingerOS per codice sorgente, *build system*, *script* e cronologia commit del sistema operativo.
- **Test e debug:** **QEMU** per esecuzione rapida e log su porta seriale (`COM1`), **GDB** collegato a QEMU (`-s -S`) per breakpoint e ispezione registri/memoria, **Bochs** per log CPU dettagliati, **VirtualBox/VMware** per test su hypervisor.
- **Struttura repository suggerita:**
    - `boot/` — codice di avvio / configurazione bootloader
    - `kernel/` — core del kernel, interrupt, memoria, processi, syscall
    - `drivers/` — timer, tastiera, framebuffer/VGA, storage
    - `fs/` — VFS e file system
    - `include/` — header e definizioni condivise
    - `linker.ld` e `Makefile`

---

## 3. Roadmap operativa a fasi

- [x]  **Fase 0 — Setup & Build System:** configurare *cross-compiler*/toolchain, *linker script*, *Makefile* e test di avvio pulito su QEMU. *(Completata: aggiunti kernel C, linker script e Makefile in `myos/`, aggiornato boot Assembly, cartella `include/` presente, `make -C myos clean all` senza warning con generazione di `kernel.elf`; verificato avvio Multiboot su QEMU e ingresso in `kernel_main` + scrittura VGA tramite GDB).*
- [x]  **Fase 1 — Hello World & Serial Logging:** stampare testo su schermo (VGA/framebuffer) e inviare log diagnostici su porta seriale `COM1`. *(Completata: aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e COM1. Verificato `make -C myos clean all`, superato `-Wall -Wextra -Werror` su entrambi i driver e ricevuti i messaggi seriali su QEMU; il test termina con timeout perché il kernel resta intenzionalmente in loop di* `hlt`*).*
- [x]  **Fase 2 — GDT, IDT & Eccezioni:** configurare GDT e IDT, intercettare le eccezioni della CPU ed evitare *triple fault* silenziosi. *(Completata: aggiunti GDT flat e flush dei segmenti in* `gdt.c` *e* `gdt.s`*, oltre a IDT e stub per i vettori 0–31 in* `idt.c` *e* `interrupts.s`*; aggiornati* `gdt.h`*,* `idt.h`*,* `kernel.c` *e* `Makefile`*. Verificato* `make -C myos clean all` *con* `-Wall -Wextra -Werror` *e su QEMU l'eccezione Breakpoint vettore 3 con error code 0, dump dei registri e arresto sicuro interrotto da timeout).*
- [x]  **Fase 3 — Timer & Tastiera:** agganciare il timer di sistema (PIT/APIC) e il driver di tastiera tramite interrupt. *(Completata: rimappati i PIC 8259 su `0x20/0x28` con mascheramento iniziale completo e EOI al master e, per IRQ 8–15, anche allo slave in `pic.c`; estesa la IDT ai vettori 32–47 e aggiunti dispatcher IRQ e callback in `irq.c`, `idt.c` e `interrupts.s`; configurato il PIT a 100 Hz con contatore `ticks` `volatile` e lettura atomica tramite salvataggio/ripristino di `EFLAGS` in `pit_get_ticks()` in `pit.c`; aggiunto driver PS/2 in `keyboard.c` con svuotamento fino a 32 byte in `keyboard_init()`, controllo del bit `OBF` nell'handler, decodifica Scancode Set 1 base e output su VGA e seriale; smascherati solo IRQ0 e IRQ1 con IRQ2–15 mascherati, log espliciti in `kernel.c` e attivazione interrupt dopo la registrazione dei driver; aggiornati header in `include/` e `Makefile`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless l'iniezione `sendkey a` con output `a` su seriale e continuità dei tick del PIT, percorso `vga_write()` attivo).*
- [x]  **Fase 4 — Gestione della Memoria:** leggere la memory map, costruire il gestore della memoria fisica, attivare la paginazione e implementare un *heap* del kernel. *(Completata: aggiunti parsing Multiboot e simboli del kernel in* `multiboot.h`*,* `boot.s` *e* `linker.ld`*; PMM a bitmap in* `pmm.h` *e* `pmm.c`*; paging e mappatura dinamica in* `paging.h`*,* `paging.c` *e* `paging.s`*; heap con split e coalescing in* `heap.h` *e* `heap.c`*; aggiornati* `kernel.c` *e* `Makefile`*. Verificato* `make -C myos clean all` *con* `-Wall -Wextra -Werror`*; su QEMU memory map, conteggi PMM, test alloc/free, paging, heap — inclusi azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine — e tick PIT attivi; con GDB confermati* `CR0.PG` *attivo,* `CR3` *allineato e buffer VGA leggibile dopo l'attivazione del paging; verificato che* `sendkey a` *su QEMU raggiunge* `COM1` *anche con paginazione attiva).*
- [x]  **Fase 5 — Multitasking & Syscall:** implementare thread/processi, *context switch*, scheduler base e interfaccia di *system call*. *(Completata: implementati* `task.c`*,* `switch.s` *e* `syscall.c` *con API in* `task.h` *e* `syscall.h`*; creati thread* `idle` *e tre thread di test con preemption tramite PIT, cessione cooperativa via* `SYS_YIELD`*, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di un eventuale switch; aggiunto* `int 0x80` *con gate* `DPL 3` *in* `idt.c` *e stub in* `interrupts.s`*; dispatcher con* `SYS_WRITE`*,* `SYS_GET_TICKS`*,* `SYS_YIELD` *e* `SYS_EXIT` *e validazione di indirizzo e lunghezza sulle scritture; aggiornati* `kernel.c`*,* `irq.c`*,* `pit.c`*,* `serial.c` *e* `Makefile`*. Verificata build pulita con* `-Wall -Wextra -Werror`*; su QEMU thread alternati, test syscall superati, tick PIT continui,* `sendkey q` *ricevuto durante il multitasking e arresto tramite timeout con kernel attivo; in GDB raggiunti breakpoint in* `context_switch` *e* `syscall_handler` *con stack distinti tra gli switch e frame syscall con* `EAX=1` *e vettore* `0x80`*).*
- [x]  **Fase 6 — Storage, File System & Shell:** aggiungere un driver a blocchi, VFS + file system semplice (es. FAT32) e una shell interattiva in *user space*. *(Completata: integrati driver ATA PIO in* `ata.c`*, VFS in* `vfs.c`*, FAT16 in* `fat.c` *e shell interattiva in* `shell.c`*; immagine di test FAT16 generata da* `mkdisk.py` *e usata dal target* `run` *del* `Makefile`*; input da tastiera su coda non bloccante; comandi* `help`*,* `clear`*,* `meminfo`*,* `ps`*,* `ls`*,* `cat` *ed* `echo`*. Verificato* `make -C myos clean all image` *con* `-Wall -Wextra -Werror`*; su QEMU confermati rilevamento ATA e firma* `0xAA55`*, mount FAT16, esecuzione di* `help`*,* `ls`*,* `cat /HELLO.TXT`*, lettura di un file in sottocartella,* `meminfo`*,* `ps` *e avanzamento dei tick PIT).*
- [ ]  **Fase 7 — Hardware Reale (Opzionale/Avanzato):** testare l'immagine avviabile (USB/UEFI o BIOS) verificando compatibilità firmware, driver reali e massima cautela sulle partizioni.
- [ ]  **Fase 8 — Qualità, Stabilità & Funzionalità Avanzate:** rafforzare affidabilità del kernel, supporto file system più completo (es. scrittura file / FAT32), isolamento user-space avanzato e primi esperimenti di rete o grafica.

---

## 4. Backlog idee e feature future

- **Debug & Diagnostica:** comando `panic` leggibile con dump dei registri, *stack trace* e log su seriale + schermo; predisposizione in `idt.c` di un ramo non fatale con ritorno tramite `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03` in futuro.
- **Shell & Utility:** comandi interni (`help`, `clear`, `meminfo`, `ps`, `ls`, `cat`, `echo`) e supporto base a script o pipe.
- **Networking:** driver di rete base e stack minimale (ARP, ICMP/`ping`, UDP/TCP).
- **Grafica:** console testuale su framebuffer grafico, font bitmap e (più avanti) *windowing* o *compositor* minimale.
- **Sicurezza & Isolamento:** separazione netta *kernel space* / *user space*, gestione permessi e mitigazioni di base.
- **Qualità del Codice & Test:** suite di test automatizzati (unit/integration su QEMU e host), gestione strutturata degli errori/codici di ritorno, refactoring modulare e documentazione tecnica aggiornata.

---

## 5. Note rapide e appunti di sessione

> 
> 
> - **2026-12-06 — Ispezione tecnica e audit coerenza roadmap:** riscontrate incongruenze tra la descrizione della Fase 6 (che cita FAT32 e shell in *user space*, mentre l'implementazione attuale usa FAT16 e shell in kernel), lo stato della Fase 7 (avviata con `grub.cfg` e target ISO, ma segnata come non spuntata) e la necessità di separare il *context switch* su un modulo dedicato (es. `task.s`) e chiarire la posizione di `ata.h`/`shell.h`. Allineate le voci e pianificati i prossimi interventi tecnici.
> - **2026-12-06 — Ispezione tecnica e audit coerenza roadmap:** riscontrate incongruenze tra la descrizione della Fase 6 (che cita FAT32 e shell in *user space*, mentre l'implementazione attuale usa FAT16 e shell in kernel), lo stato della Fase 7 (avviata con `grub.cfg` e target ISO, ma segnata come non spuntata) e la necessità di separare il *context switch* su un modulo dedicato (es. `task.s`) e chiarire la posizione di `ata.h`/`shell.h`. Allineate le voci e pianificati i prossimi interventi tecnici.
> - **2026-12-06 — Archivio `codespaces-blank-main.zip` analizzato:** ispezionata la struttura dell'archivio (81 voci, ~17,0 MB non compressi) con directory `myos/` completa di sorgenti in `boot/`, `drivers/`, `fs/`, `include/`, `kernel/`, `tools/`, `Makefile`, `linker.ld` e artefatti compilati in `build/` (inclusi `kernel.elf` da 47.656 byte e `disk.img` da 16.777.216 byte); nota tecnica: nell'archivio `ata.h` e `shell.h` risultano in `drivers/` e `include/` e mancano file `task.s` o cartelle `user/` dedicate, mentre i contenuti interni dei singoli file non sono visibili dalla sola intestazione del pacchetto.
> - **2026-12-06 — Nuovo piano di miglioramento aggiunto:** definita la **Fase 8** nella roadmap per consolidare stabilità, funzionalità file system/user-space e moduli avanzati, integrato il backlog con qualità del codice/test automatizzati e aggiunto un piano d'azione per i prossimi step (1. completare e testare l'avvio ISO/GRUB; 2. estendere VFS/FAT con scrittura file e navigazione directory; 3. rafforzare isolamento user-space e syscall; 4. introdurre test automatici su QEMU).
> - **2026-12-06 — Fase 6 completata:** integrati driver ATA PIO (`ata.c`), VFS (`vfs.c`), FAT16 (`fat.c`) e shell interattiva (`shell.c`); generata immagine di test FAT16 tramite `mkdisk.py` e collegata al target `run` del `Makefile`; input da tastiera gestito tramite coda non bloccante; implementati i comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA con firma `0xAA55`, mount FAT16, comandi `help`, `ls`, `cat /HELLO.TXT`, lettura file in sottocartella, `meminfo`, `ps` e continuità dei tick PIT.
> - **2026-12-06 — Fase 5 completata:** implementati `task.c`, `switch.s` e `syscall.c` con le relative API in `task.h` e `syscall.h`; il kernel crea il thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa tramite `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di poter causare uno switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; il dispatcher supporta `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` con validazione di indirizzo e lunghezza per le scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU osservati thread alternati, test syscall superati, tick PIT continui, ricezione di `sendkey q` durante il multitasking e terminazione QEMU per timeout a kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack differenti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`.
> - **2026-12-06 — Fase 4 completata:** aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU mostrati memory map, conteggi PMM e test alloc/free con paging, heap (azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine) e tick PIT funzionanti; in GDB verificati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo il paging; confermato che `sendkey a` su QEMU raggiunge `COM1` dopo l'attivazione della paginazione.
> - **2026-12-06 — Fase 3 completata:** implementati `pic.c`, `irq.c`, `pit.c` e `keyboard.c` con relativi header in `include/`, aggiornando `interrupts.s`, `idt.c`, `kernel.c` e `Makefile`. PIC rimappati a `0x20/0x28` e inizialmente mascherati; IRQ0 e IRQ1 smascherati rispettivamente da PIT (100 Hz) e tastiera PS/2, IRQ2–15 mascherati e loggati in `kernel.c` prima dell'attivazione degli interrupt; `keyboard_init()` svuota fino a 32 byte, controlla il bit `OBF` nell'handler e invia i caratteri decodificati (*Scancode Set 1* base) a VGA e seriale; `ticks` `volatile` e `pit_get_ticks()` protetto salvando/ripristinando `EFLAGS`; annotata per il futuro in `idt.c` l'opzione di ramo non fatale con `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless `sendkey a` su seriale insieme ai tick del PIT.
> - **2026-12-06 — Fase 2 completata:** aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. `make -C myos clean all` superato con `-Wall -Wextra -Werror`; su QEMU verificata l'eccezione Breakpoint (vettore 3, error code 0) con dump dei registri su seriale e VGA e arresto sicuro (test terminato da timeout).
> - **2026-12-06 — Fase 1 completata:** aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e `COM1`. `make -C myos clean all` completato, entrambi i driver superano `-Wall -Wextra -Werror` e QEMU ha mostrato i log seriali attesi (test terminato con timeout per via dell'halt loop finale).
> - **2026-12-06 — Fase 0 completata:** in `myos/` sono presenti boot Assembly aggiornato, kernel C, `linker.ld`, `Makefile` e cartella `include/`. `make -C myos clean all` compila senza warning generando `kernel.elf`. Verificato su QEMU (ELF Multiboot accettato e sistema in esecuzione) e tramite GDB (raggiunto `kernel_main` e verificato testo scritto nella memoria VGA).

> Spazio per annotare idee al volo, bug incontrati su QEMU/GDB, decisioni di design (es. scelta tra C e Rust o bootloader Limine vs GRUB) e progressi per fase.
> 

## 6. Checklist dettagliata per modulo (Priorità e Milestone)

| Modulo / Area | Priorità | Milestone target | Attività chiave |
| --- | --- | --- | --- |
| **Boot & ISO GRUB (Fase 7)** | **P1 — Alta** | **M1: ISO BIOS/Legacy avviabile su QEMU** |   • [ ] Verificare presenza e funzionalità di `grub-mkrescue`, `grub-file` e `xorriso` nell'ambiente di build
  • [ ] Generare l'ISO tramite target `bios-iso` e testare l'avvio con `run-iso` su QEMU mantenendo il disco FAT16 su primary master
  • [ ] Documentare limiti noti (IDE legacy primary-master, assenza AHCI/USB diretto e UEFI puro) e definire criteri per test su chiavetta/hardware reale |
| **Storage, VFS & FAT (Fase 8)** | **P1 — Alta** | **M2: Lettura/scrittura file e navigazione directory su FAT** |   • [ ] Estendere il VFS con operazioni di scrittura, creazione/rimozione file e navigazione gerarchica delle directory (`cd`, `mkdir`, `rm`, `touch` o equivalenti)
  • [ ] Implementare scrittura e allocazione cluster in `fat.c` con aggiornamento coerente della FAT e delle directory entry
  • [ ] Aggiornare `mkdisk.py` e testare persistenza e coerenza dei dati su QEMU dopo riavvio |
| **User Space, Ring 3 & Syscall** | **P1 — Alta** | **M3: Isolamento Ring 0 / Ring 3 e syscall sicure** |   • [ ] Separare nettamente spazi di indirizzamento e privilegi tra *kernel space* e *user space* (*ring 0* / *ring 3*)
  • [ ] Rafforzare la validazione di puntatori, lunghezze e permessi sulle *system call* (inclusa `int 0x80` / `SYS_*`) per impedire accessi arbitrari alla memoria del kernel
  • [ ] Gestire in modo controllato violazioni d'accesso e terminazione sicura dei task/processi in *user space* |
| **Test Automatizzati & Diagnostica** | **P2 — Media** | **M4: Suite di test ripetibili su QEMU + `panic` leggibile** |   • [ ] Introdurre script/target di test automatici su QEMU (boot, eccezioni, memoria/heap, scheduler/syscall, VFS/FAT, shell) con esito deterministico
  • [ ] Aggiungere `panic` leggibile con dump registri, *stack trace* e log su seriale (`COM1`) + VGA
  • [ ] Integrare i test nella routine di build (`Makefile`) per intercettare regressioni prima del commit |
| **Reti & Grafica (Fase 8 / Futuro)** | **P3 — Bassa** | **M5: Prototipo base di rete o console framebuffer** |   • [ ] Valutare e prototipare uno stack/driver di rete minimale (es. ARP/ICMP/UDP/TCP) oppure console testuale su framebuffer con font bitmap
  • [ ] Verificare stabilità e assenza di regressioni sulle funzionalità core del kernel |
