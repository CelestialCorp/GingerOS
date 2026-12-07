# GingerOS — Piano & Roadmap Creazione Sistema Operativo

## 📑 Sommario

- 1. Stato precedente / Storico consolidato
- 2. Obiettivo del progetto
- 3. Architettura e livelli del sistema
- 4. Stack tecnologico e ambiente di sviluppo
- 5. Roadmap operativa a fasi
- 6. Rischi e criticità
- 7. Tracciamento attività in corso
- 8. Stato di implementazione (2026-12-07)

---

## 1. Stato precedente / Storico consolidato

## 2. Obiettivo del progetto

Costruire un sistema operativo (OS) da zero procedendo a strati — partendo da un ambiente *freestanding* minimale fino a un kernel con gestione della memoria, interrupt, driver, file system e *user space* — salvando qui piano, architettura, idee e feature per non perdere il filo durante lo sviluppo.

<aside>
🛡️

Regola d'oro in fase iniziale: testare sempre prima su emulatore/VM (QEMU, GDB, VirtualBox/VMware) e usare la porta seriale (COM1) per i log prima di scrivere immagini su chiavette USB o testare su hardware reale.

</aside>

## 3. Architettura e livelli del sistema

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

## 4. Stack tecnologico e ambiente di sviluppo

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

## 5. Roadmap operativa a fasi

- [x]  **Fase 0 — Setup & Build System:** configurare *cross-compiler*/toolchain, *linker script*, *Makefile* e test di avvio pulito su QEMU. *(Completata: aggiunti kernel C, linker script e Makefile in `myos/`, aggiornato boot Assembly, cartella `include/` presente, `make -C myos clean all` senza warning con generazione di `kernel.elf`; verificato avvio Multiboot su QEMU e ingresso in `kernel_main` + scrittura VGA tramite GDB).*
- [x]  **Fase 1 — Hello World & Serial Logging:** stampare testo su schermo (VGA/framebuffer) e inviare log diagnostici su porta seriale `COM1`. *(Completata: aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e COM1. Verificato `make -C myos clean all`, superato `-Wall -Wextra -Werror` su entrambi i driver e ricevuti i messaggi seriali su QEMU; il test termina con timeout perché il kernel resta intenzionalmente in loop di `hlt`).*
- [x]  **Fase 2 — GDT, IDT & Eccezioni:** configurare GDT e IDT, intercettare le eccezioni della CPU ed evitare *triple fault* silenziosi. *(Completata: aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror` e su QEMU l'eccezione Breakpoint vettore 3 con error code 0, dump dei registri e arresto sicuro interrotto da timeout).*
- [x]  **Fase 3 — Timer & Tastiera:** agganciare il timer di sistema (PIT/APIC) e il driver di tastiera tramite interrupt. *(Completata: rimappati i PIC 8259 su `0x20/0x28` con mascheramento iniziale completo e EOI al master e, per IRQ 8–15, anche allo slave in `pic.c`; estesa la IDT ai vettori 32–47 e aggiunti dispatcher IRQ e callback in `irq.c`, `idt.c` e `interrupts.s`; configurato il PIT a 100 Hz con contatore `ticks` `volatile` e lettura atomica tramite salvataggio/ripristino di `EFLAGS` in `pit_get_ticks()` in `pit.c`; aggiunto driver PS/2 in `keyboard.c` con svuotamento fino a 32 byte in `keyboard_init()`, controllo del bit `OBF` nell'handler, decodifica Scancode Set 1 base e output su VGA e seriale; smascherati solo IRQ0 e IRQ1 con IRQ2–15 mascherati, log espliciti in `kernel.c` e attivazione interrupt dopo la registrazione dei driver; aggiornati header in `include/` e `Makefile`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless l'iniezione `sendkey a` con output `a` su seriale e continuità dei tick del PIT, percorso `vga_write()` attivo).*
- [x]  **Fase 4 — Gestione della Memoria:** leggere la memory map, costruire il gestore della memoria fisica, attivare la paginazione e implementare un *heap* del kernel. *(Completata: aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU memory map, conteggi PMM, test alloc/free, paging, heap — inclusi azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine — e tick PIT attivi; con GDB confermati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo l'attivazione del paging; verificato che `sendkey a` su QEMU raggiunge `COM1` anche con paginazione attiva).*
- [x]  **Fase 5 — Multitasking & Syscall:** implementare thread/processi, *context switch*, scheduler base e interfaccia di *system call*. *(Completata: implementati `task.c`, `switch.s` e `syscall.c` con API in `task.h` e `syscall.h`; creati thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa via `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di un eventuale switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; dispatcher con `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` e validazione di indirizzo e lunghezza sulle scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU thread alternati, test syscall superati, tick PIT continui, `sendkey q` ricevuto durante il multitasking e arresto tramite timeout con kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack distinti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`).*
- [x]  **Fase 6 — Storage, File System & Shell:** aggiungere un driver a blocchi, VFS + file system semplice (FAT16 in sola lettura come baseline attuale; FAT32 in evoluzione futura) e una shell interattiva in *kernel space* (con futura migrazione verso *user space*). *(Completata: integrati driver ATA PIO in `ata.c`, VFS in `vfs.c`, FAT16 in `fat.c` e shell interattiva in `shell.c`; immagine di test FAT16 generata da `mkdisk.py` e usata dal target `run` del `Makefile`; input da tastiera su coda non bloccante; comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA e firma `0xAA55`, mount FAT16, esecuzione di `help`, `ls`, `cat /HELLO.TXT`, lettura di un file in sottocartella, `meminfo`, `ps` e avanzamento dei tick PIT).*
- [x]  **Fase 7 — Boot ISO GRUB & Hardware Reale (In corso / ISO BIOS verificata su QEMU):** generare e testare l'ISO avviabile (GRUB/BIOS o UEFI) su QEMU e, in seguito, su hardware reale verificando compatibilità firmware, driver reali e massima cautela sulle partizioni. *(Milestone M11 verificata con esito positivo: installati e presenti `grub-pc-bin`, `grub-common`, `xorriso`, `nasm`, `qemu-system-x86`, `grub-mkrescue`, `grub-file`, `gcc`, `ld`, `python3`, `qemu-system-i386`; build pulita con `make clean all image bios-iso`, `grub-file --is-x86-multiboot build/kernel.elf` valido (esito 0), ELF32 i386, `disk.img` FAT16 da 16 MiB, `build/myos-bios.iso` generata e avviata su QEMU tramite `make run-iso` headless con terminazione intenzionale tramite `timeout` dopo 10s; verificati avvio kernel, GDT/IDT/syscall/PMM/paging/heap, ATA primary master, mount FAT16, shell pronta, task e PIT a 100 Hz. Restano da verificare eventuali test su hardware reale/USB con supporti dedicati e senza partizioni rischiose).*
- [ ]  **Fase 8 — Qualità, Stabilità & Funzionalità Avanzate:** rafforzare affidabilità del kernel (FAT16 scrivibile già avviata con `create`/`mkdir`/`unlink`, allocazione/liberazione cluster, aggiornamento FAT e directory entry; ulteriori estensioni file system / FAT32), isolamento user-space avanzato e primi esperimenti di rete o grafica.

### 4. Backlog idee e feature future

- **Debug & Diagnostica:** comando `panic` leggibile con dump dei registri, *stack trace* e log su seriale + schermo; predisposizione in `idt.c` di un ramo non fatale con ritorno tramite `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03` in futuro.
- **Shell & Utility:** comandi interni (`help`, `clear`, `meminfo`, `ps`, `ls`, `cat`, `echo`) e supporto base a script o pipe.
- **Networking:** driver di rete base e stack minimale (ARP, ICMP/`ping`, UDP/TCP).
- **Grafica:** console testuale su framebuffer grafico, font bitmap e (più avanti) *windowing* o *compositor* minimale.
- **Sicurezza & Isolamento:** separazione netta *kernel space* / *user space*, gestione permessi e mitigazioni di base.
- **Qualità del Codice & Test:** suite di test automatizzati (unit/integration su QEMU e host), gestione strutturata degli errori/codici di ritorno, refactoring modulare e documentazione tecnica aggiornata.

### 5. Note rapide e appunti di sessione

> 
> 
> - **2026-12-06 — Filesystem FAT16 scrivibile e estensioni shell implementati:** estese le API VFS in `include/vfs.h` e `fs/vfs.c` con `create`, `mkdir` e `unlink`; implementata in `fs/fat.c` la scrittura FAT16, allocazione/liberazione cluster, aggiornamento FAT e directory entry; aggiunti nella shell i comandi `cd`, `pwd`, `mkdir`, `touch`, `rm`, `write <path> <text>`, `echo <text> [> file]` e il supporto agli argomenti tra doppi apici; aggiornato `tools/mkdisk.py` con `PERSIST.TXT` (`Persistent FAT16 test data`). Verificata build pulita con `-Wall -Wextra -Werror`, ISO BIOS/Multiboot ricostruita, sequenza su QEMU con `mkdir`, `cd`, `touch`, `write`, `cat`, `ls`, `rm`, scrittura verificata con `persistent data`, persistenza su `disk.img` confermata dopo riavvio QEMU e contenuto di `PERSIST.TXT` verificato. Limiti noti: nomi FAT ancora limitati al formato 8.3 e spazi nei nomi file non ancora supportati; il parser shell gestisce gli argomenti racchiusi tra virgolette. confermata la presenza dei pacchetti e tool (`grub-pc-bin`, `grub-common`, `xorriso`, `nasm`, `qemu-system-x86`, `grub-mkrescue`, `grub-file`, `gcc`, `ld`, `python3`, `qemu-system-i386`), completata la build con `make clean all image bios-iso` e verificata la validità Multiboot di `build/kernel.elf` (esito 0, ELF32 i386), `disk.img` (FAT16 16 MiB) e `build/myos-bios.iso` (ISO 9660 avviabile BIOS). Avviato con successo tramite `make run-iso` in modalità headless con arresto intenzionale via `timeout` a 10 secondi e verifica di avvio kernel, GDT/IDT/syscall/PMM/paging/heap, ATA primary master, mount FAT16, shell pronta, task e PIT a 100 Hz. Registrati i vincoli attuali (solo BIOS/Legacy e Multiboot v1 senza UEFI puro, `disk.img` FAT16 diretto su IDE primary master senza MBR, nessun supporto AHCI/SATA moderno o USB diretto) e i prerequisiti per eventuale test su USB/hardware reale (zero warning con `-Wall -Wextra -Werror`, test ripetibile con `make run-iso`, assenza di dati sensibili o partizioni rischiose sull'host, uso iniziale esclusivo di supporti dedicati e verificati).
> - **2026-12-06 — Prossimi passi pianificati (Fase 7 e Fase 8):** 1) verificare e testare la generazione e l'avvio dell'ISO GRUB (`grub-mkrescue`, `grub-file`, `xorriso` e target `bios-iso`/`run-iso` su QEMU con disco FAT16 su primary master), documentando limiti noti e criteri per eventuale test su hardware reale; 2) estendere VFS e `fat.c` con scrittura, creazione/rimozione file e navigazione directory (`cd`, `mkdir`, `rm`, `touch` o equivalenti) aggiornando `mkdisk.py`; 3) rafforzare l'isolamento *ring 0* / *ring 3*, validazione puntatori/lunghezze sulle system call e gestione sicura dei task/processi in *user space*; 4) introdurre test automatici ripetibili su QEMU, `panic` leggibile con dump registri/stack trace e verifiche su reti/framebuffer.
> - **2026-12-06 — Ispezione tecnica e audit coerenza roadmap:** riscontrate incongruenze tra la descrizione della Fase 6 (che cita FAT32 e shell in *user space*, mentre l'implementazione attuale usa FAT16 e shell in kernel), lo stato della Fase 7 (avviata con `grub.cfg` e target ISO, ma segnata come non spuntata) e la necessità di separare il *context switch* su un modulo dedicato (es. `task.s`) e chiarire la posizione di `ata.h`/`shell.h`. Allineate le voci e pianificati i prossimi interventi tecnici.
> - **2026-12-06 — Archivio `codespaces-blank-main.zip` analizzato:** ispezionata la struttura dell'archivio (81 voci, \~17,0 MB non compressi) con directory `myos/` completa di sorgenti in `boot/`, `drivers/`, `fs/`, `include/`, `kernel/`, `tools/`, `Makefile`, `linker.ld` e artefatti compilati in `build/` (inclusi `kernel.elf` da 47.656 byte e `disk.img` da 16.777.216 byte); nota tecnica: nell'archivio `ata.h` e `shell.h` risultano in `drivers/` e `include/` e mancano file `task.s` o cartelle `user/` dedicate, mentre i contenuti interni dei singoli file non sono visibili dalla sola intestazione del pacchetto.
> - **2026-12-06 — Nuovo piano di miglioramento aggiunto:** definita la **Fase 8** nella roadmap per consolidare stabilità, funzionalità file system/user-space e moduli avanzati, integrato il backlog con qualità del codice/test automatizzati e aggiunto un piano d'azione per i prossimi step (1. completare e testare l'avvio ISO/GRUB; 2. estendere VFS/FAT con scrittura file e navigazione directory; 3. rafforzare isolamento user-space e syscall; 4. introdurre test automatici su QEMU).
> - **2026-12-06 — Fase 6 completata:** integrati driver ATA PIO (`ata.c`), VFS (`vfs.c`), FAT16 (`fat.c`) e shell interattiva (`shell.c`); generata immagine di test FAT16 tramite `mkdisk.py` e collegata al target `run` del `Makefile`; input da tastiera gestito tramite coda non bloccante; implementati i comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA con firma `0xAA55`, mount FAT16, comandi `help`, `ls`, `cat /HELLO.TXT`, lettura file in sottocartella, `meminfo`, `ps` e continuità dei tick PIT.
> - **2026-12-06 — Fase 5 completata:** implementati `task.c`, `switch.s` e `syscall.c` con le relative API in `task.h` e `syscall.h`; il kernel crea il thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa tramite `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di poter causare uno switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; il dispatcher supporta `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` con validazione di indirizzo e lunghezza per le scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU osservati thread alternati, test syscall superati, tick PIT continui, ricezione di `sendkey q` durante il multitasking e terminazione QEMU per timeout a kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack differenti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`.
> - **2026-12-06 — Fase 4 completata:** aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU mostrati memory map, conteggi PMM e test alloc/free con paging, heap (azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine) e tick PIT funzionanti; in GDB verificati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo il paging; confermato che `sendkey a` su QEMU raggiunge `COM1` dopo l'attivazione della paginazione.
> - **2026-12-06 — Fase 3 completata:** implementati `pic.c`, `irq.c`, `pit.c` e `keyboard.c` con relativi header in `include/`, aggiornando `interrupts.s`, `idt.c`, `kernel.c` e `Makefile`. PIC rimappati a `0x20/0x28` e inizialmente mascherati; IRQ0 e IRQ1 smascherati rispettivamente da PIT (100 Hz) e tastiera PS/2, IRQ2–15 mascherati e loggati in `kernel.c` prima dell'attivazione degli interrupt; `keyboard_init()` svuota fino a 32 byte, controlla il bit `OBF` nell'handler e invia i caratteri decodificati (*Scancode Set 1* base) a VGA e seriale; `ticks` `volatile` e `pit_get_ticks()` protetto salvando/ripristinando `EFLAGS`; annotata per il futuro in `idt.c` l'opzione di ramo non fatale con `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless `sendkey a` su seriale insieme ai tick del PIT.
> - **2026-12-06 — Fase 2 completata:** aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. `make -C myos clean all` superato con `-Wall -Wextra -Werror`; su QEMU verificata l'eccezione Breakpoint (vettore 3, error code 0) con dump dei registri su seriale e VGA e arresto sicuro (test terminato da timeout).
> - **2026-12-06 — Fase 1 completata:** aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e `COM1`. `make -C myos clean all` completato, entrambi i driver superano `-Wall -Wextra -Werror` e QEMU ha mostrato i log seriali attesi (test terminato con timeout per via dell'halt loop finale).
> - **2026-12-06 — Verifica sorgenti `kernel.c` e `grub.cfg`:** confermato in `kernel.c` il banner `[FASE 6] Kernel avviato`, l'inizializzazione sequenziale di COM1 (115200 8N1), GDT, IDT, `syscall_init()` (`int 0x80`), PMM + `pmm_self_test()`, paging + `paging_is_enabled()`, heap + `heap_self_test()`, ATA PIO + lettura settore 0 (firma `0xAA55`), VFS + `fat_mount()`/`vfs_mount_root()`, PIC remap (`0x20/0x28`), PIT (100 Hz), PS/2 keyboard, creazione dei thread `idle`, `worker_a`, `worker_b`, `syscall_tester` e `shell_main` (stack 8192 byte) e loop principale con log `[PIT] 100 ticks` e `sti; hlt`; verificato `grub.cfg` con `timeout=3` e voce `MyOS (BIOS / Multiboot)` che carica `/boot/kernel.elf`.
> - **2026-12-06 — Fase 0 completata:** in `myos/` sono presenti boot Assembly aggiornato, kernel C, `linker.ld`, `Makefile` e cartella `include/`. `make -C myos clean all` compila senza warning generando `kernel.elf`. Verificato su QEMU (ELF Multiboot accettato e sistema in esecuzione) e tramite GDB (raggiunto `kernel_main` e verificato testo scritto nella memoria VGA).

> Spazio per annotare idee al volo, bug incontrati su QEMU/GDB, decisioni di design (es. scelta tra C e Rust o bootloader Limine vs GRUB) e progressi per fase.
> 

> 
> 
> - **2026-12-06 — Filesystem FAT16 scrivibile e estensioni shell implementati:** estese le API VFS in `include/vfs.h` e `fs/vfs.c` con `create`, `mkdir` e `unlink`; implementata in `fs/fat.c` la scrittura FAT16, allocazione/liberazione cluster, aggiornamento FAT e directory entry; aggiunti nella shell i comandi `cd`, `pwd`, `mkdir`, `touch`, `rm`, `write <path> <text>`, `echo <text> [> file]` e il supporto agli argomenti tra doppi apici; aggiornato `tools/mkdisk.py` con `PERSIST.TXT` (`Persistent FAT16 test data`). Verificata build pulita con `-Wall -Wextra -Werror`, ISO BIOS/Multiboot ricostruita, sequenza su QEMU con `mkdir`, `cd`, `touch`, `write`, `cat`, `ls`, `rm`, scrittura verificata con `persistent data`, persistenza su `disk.img` confermata dopo riavvio QEMU e contenuto di `PERSIST.TXT` verificato. Limiti noti: nomi FAT ancora limitati al formato 8.3 e spazi nei nomi file non ancora supportati; il parser shell gestisce gli argomenti racchiusi tra virgolette. confermata la presenza dei pacchetti e tool (`grub-pc-bin`, `grub-common`, `xorriso`, `nasm`, `qemu-system-x86`, `grub-mkrescue`, `grub-file`, `gcc`, `ld`, `python3`, `qemu-system-i386`), completata la build con `make clean all image bios-iso` e verificata la validità Multiboot di `build/kernel.elf` (esito 0, ELF32 i386), `disk.img` (FAT16 16 MiB) e `build/myos-bios.iso` (ISO 9660 avviabile BIOS). Avviato con successo tramite `make run-iso` in modalità headless con arresto intenzionale via `timeout` a 10 secondi e verifica di avvio kernel, GDT/IDT/syscall/PMM/paging/heap, ATA primary master, mount FAT16, shell pronta, task e PIT a 100 Hz. Registrati i vincoli attuali (solo BIOS/Legacy e Multiboot v1 senza UEFI puro, `disk.img` FAT16 diretto su IDE primary master senza MBR, nessun supporto AHCI/SATA moderno o USB diretto) e i prerequisiti per eventuale test su USB/hardware reale (zero warning con `-Wall -Wextra -Werror`, test ripetibile con `make run-iso`, assenza di dati sensibili o partizioni rischiose sull'host, uso iniziale esclusivo di supporti dedicati e verificati).
> - **2026-12-06 — Prossimi passi pianificati (Fase 7 e Fase 8):** 1) verificare e testare la generazione e l'avvio dell'ISO GRUB (`grub-mkrescue`, `grub-file`, `xorriso` e target `bios-iso`/`run-iso` su QEMU con disco FAT16 su primary master), documentando limiti noti e criteri per eventuale test su hardware reale; 2) estendere VFS e `fat.c` con scrittura, creazione/rimozione file e navigazione directory (`cd`, `mkdir`, `rm`, `touch` o equivalenti) aggiornando `mkdisk.py`; 3) rafforzare l'isolamento *ring 0* / *ring 3*, validazione puntatori/lunghezze sulle system call e gestione sicura dei task/processi in *user space*; 4) introdurre test automatici ripetibili su QEMU, `panic` leggibile con dump registri/stack trace e verifiche su reti/framebuffer.
> - **2026-12-06 — Ispezione tecnica e audit coerenza roadmap:** riscontrate incongruenze tra la descrizione della Fase 6 (che cita FAT32 e shell in *user space*, mentre l'implementazione attuale usa FAT16 e shell in kernel), lo stato della Fase 7 (avviata con `grub.cfg` e target ISO, ma segnata come non spuntata) e la necessità di separare il *context switch* su un modulo dedicato (es. `task.s`) e chiarire la posizione di `ata.h`/`shell.h`. Allineate le voci e pianificati i prossimi interventi tecnici.
> - **2026-12-06 — Archivio `codespaces-blank-main.zip` analizzato:** ispezionata la struttura dell'archivio (81 voci, \~17,0 MB non compressi) con directory `myos/` completa di sorgenti in `boot/`, `drivers/`, `fs/`, `include/`, `kernel/`, `tools/`, `Makefile`, `linker.ld` e artefatti compilati in `build/` (inclusi `kernel.elf` da 47.656 byte e `disk.img` da 16.777.216 byte); nota tecnica: nell'archivio `ata.h` e `shell.h` risultano in `drivers/` e `include/` e mancano file `task.s` o cartelle `user/` dedicate, mentre i contenuti interni dei singoli file non sono visibili dalla sola intestazione del pacchetto.
> - **2026-12-06 — Nuovo piano di miglioramento aggiunto:** definita la **Fase 8** nella roadmap per consolidare stabilità, funzionalità file system/user-space e moduli avanzati, integrato il backlog con qualità del codice/test automatizzati e aggiunto un piano d'azione per i prossimi step (1. completare e testare l'avvio ISO/GRUB; 2. estendere VFS/FAT con scrittura file e navigazione directory; 3. rafforzare isolamento user-space e syscall; 4. introdurre test automatici su QEMU).
> - **2026-12-06 — Fase 6 completata:** integrati driver ATA PIO (`ata.c`), VFS (`vfs.c`), FAT16 (`fat.c`) e shell interattiva (`shell.c`); generata immagine di test FAT16 tramite `mkdisk.py` e collegata al target `run` del `Makefile`; input da tastiera gestito tramite coda non bloccante; implementati i comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA con firma `0xAA55`, mount FAT16, comandi `help`, `ls`, `cat /HELLO.TXT`, lettura file in sottocartella, `meminfo`, `ps` e continuità dei tick PIT.
> - **2026-12-06 — Fase 5 completata:** implementati `task.c`, `switch.s` e `syscall.c` con le relative API in `task.h` e `syscall.h`; il kernel crea il thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa tramite `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di poter causare uno switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; il dispatcher supporta `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` con validazione di indirizzo e lunghezza per le scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU osservati thread alternati, test syscall superati, tick PIT continui, ricezione di `sendkey q` durante il multitasking e terminazione QEMU per timeout a kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack differenti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`.
> - **2026-12-06 — Fase 4 completata:** aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU mostrati memory map, conteggi PMM e test alloc/free con paging, heap (azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine) e tick PIT funzionanti; in GDB verificati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo il paging; confermato che `sendkey a` su QEMU raggiunge `COM1` dopo l'attivazione della paginazione.
> - **2026-12-06 — Fase 3 completata:** implementati `pic.c`, `irq.c`, `pit.c` e `keyboard.c` con relativi header in `include/`, aggiornando `interrupts.s`, `idt.c`, `kernel.c` e `Makefile`. PIC rimappati a `0x20/0x28` e inizialmente mascherati; IRQ0 e IRQ1 smascherati rispettivamente da PIT (100 Hz) e tastiera PS/2, IRQ2–15 mascherati e loggati in `kernel.c` prima dell'attivazione degli interrupt; `keyboard_init()` svuota fino a 32 byte, controlla il bit `OBF` nell'handler e invia i caratteri decodificati (*Scancode Set 1* base) a VGA e seriale; `ticks` `volatile` e `pit_get_ticks()` protetto salvando/ripristinando `EFLAGS`; annotata per il futuro in `idt.c` l'opzione di ramo non fatale con `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless `sendkey a` su seriale insieme ai tick del PIT.
> - **2026-12-06 — Fase 2 completata:** aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. `make -C myos clean all` superato con `-Wall -Wextra -Werror`; su QEMU verificata l'eccezione Breakpoint (vettore 3, error code 0) con dump dei registri su seriale e VGA e arresto sicuro (test terminato da timeout).
> - **2026-12-06 — Fase 1 completata:** aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e `COM1`. `make -C myos clean all` completato, entrambi i driver superano `-Wall -Wextra -Werror` e QEMU ha mostrato i log seriali attesi (test terminato con timeout per via dell'halt loop finale).
> - **2026-12-06 — Verifica sorgenti `kernel.c` e `grub.cfg`:** confermato in `kernel.c` il banner `[FASE 6] Kernel avviato`, l'inizializzazione sequenziale di COM1 (115200 8N1), GDT, IDT, `syscall_init()` (`int 0x80`), PMM + `pmm_self_test()`, paging + `paging_is_enabled()`, heap + `heap_self_test()`, ATA PIO + lettura settore 0 (firma `0xAA55`), VFS + `fat_mount()`/`vfs_mount_root()`, PIC remap (`0x20/0x28`), PIT (100 Hz), PS/2 keyboard, creazione dei thread `idle`, `worker_a`, `worker_b`, `syscall_tester` e `shell_main` (stack 8192 byte) e loop principale con log `[PIT] 100 ticks` e `sti; hlt`; verificato `grub.cfg` con `timeout=3` e voce `MyOS (BIOS / Multiboot)` che carica `/boot/kernel.elf`.
> - **2026-12-06 — Fase 0 completata:** in `myos/` sono presenti boot Assembly aggiornato, kernel C, `linker.ld`, `Makefile` e cartella `include/`. `make -C myos clean all` compila senza warning generando `kernel.elf`. Verificato su QEMU (ELF Multiboot accettato e sistema in esecuzione) e tramite GDB (raggiunto `kernel_main` e verificato testo scritto nella memoria VGA).

> Spazio per annotare idee al volo, bug incontrati su QEMU/GDB, decisioni di design (es. scelta tra C e Rust o bootloader Limine vs GRUB) e progressi per fase.
> 

---

## 2. Stato attuale e aggiornamento implementazione (2026-12-07)

### Riepilogo per fase e moduli

- **Fasi 0–6 (Setup/Build, VGA/COM1, GDT/IDT/Eccezioni, PIC/PIT/PS2, PMM/Paging/Heap, Multitasking/Syscall, ATA PIO/VFS/FAT16/Shell):** completate e verificate con build pulita (`-Wall -Wextra -Werror`) e test su QEMU / GDB; estensioni FAT16 scrivibile (`create`/`mkdir`/`unlink`, cluster, directory entry, `PERSIST.TXT` in `tools/mkdisk.py`) e comandi shell (`cd`, `pwd`, `mkdir`, `touch`, `rm`, `write`, `echo` con `>` e doppi apici) documentati al `2026-12-06`.
- **Fase 7 (Boot ISO GRUB & Hardware Reale):** ISO BIOS avviabile (`build/myos-bios.iso`) generata e verificata su QEMU headless (`make run-iso`); test su hardware reale / USB non ancora eseguiti (da effettuare solo con supporti dedicati e senza partizioni rischiose).
- **Fase 8 (Qualità, Stabilità & Funzionalità Avanzate):** in corso — scrittura FAT16 avviata; `panic()` implementato con dump registri e stack trace su COM1 e VGA e hardening syscall applicato su `kernel/syscall.c` (`2026-12-07`); restano da completare isolamento `ring 3`, test automatici su QEMU e moduli avanzati (FAT32 / rete / grafica).

### Aggiornamento implementazione (2026-12-07)

#### ✅ Completato

1. **Routine `panic()`** — integrata in `kernel/idt.c`, chiamata da `isr_handler` con dump registri e stack trace su COM1 e VGA. Build pulita con `-Wall -Wextra -Werror`. Boot verificato su QEMU (ISO BIOS `build/myos-bios.iso`).
2. **Hardening syscall** — `kernel/syscall.c` aggiornato con:
    - `USER_ADDRESS_LIMIT` (0xC0000000) per rifiuto indirizzi kernel-space
    - Controllo pagine mappate su tutto il range del buffer
    - Rifiuto indirizzi nulli, zero-length, wrap-around 32-bit
    - Codici errore POSIX: `-EFAULT` (14), `-EINVAL` (22), `-EPERM` (1)
    - Fix fall-through `SYS_EXIT` con `__builtin_unreachable()`

#### 🔄 In corso / Da fare

- Isolamento `ring 3` / user space
- Target di test automatici ripetibili su QEMU nel `Makefile`
- Test di boot su hardware reale (solo supporti dedicati)
- Moduli avanzati (FAT32, rete, grafica)

### Decisioni tecniche consolidate

- Sviluppo in C *freestanding* e Assembly x86 con target 32-bit Multiboot (`i386` / `kernel.elf`), build verificata con `-Wall -Wextra -Werror`.
- Test prioritari su QEMU (con log su `COM1` e ispezione tramite GDB) prima di qualsiasi prova su supporto rimovibile o hardware reale.
- Disco di test FAT16 diretto su IDE primary master per il ciclo di sviluppo e verifica persistenza dopo riavvio.

### Task attivi e prossimi passi

- [ ]  Eseguire un controllo diretto su `CelestialCorp/GingerOS` (commit recenti, issue aperte, TODO nei file sorgente e log di build/test) tramite ambiente locale o strumento GitHub dedicato e riversare i risultati nella **Sezione 3**.
- [ ]  Consolidare la gestione errori e i casi limite del filesystem FAT16 scrivibile (`myos/fs/fat.c`, `myos/fs/vfs.c`, `myos/tools/mkdisk.py`) e della shell (`myos/fs/shell.c`).
- [ ]  Rafforzare la validazione di puntatori e lunghezze nelle system call (`myos/kernel/syscall.c`) e preparare il passaggio verso l'isolamento `ring 3` / `user space`.
- [x]  Implementare una routine di `panic` leggibile con dump dei registri e *stack trace* su `COM1` e VGA *(Completata: routine integrata in `kernel/idt.c`, chiamata da `isr_handler` con dump registri + stack trace su COM1/VGA; build pulita con `-Wall -Wextra -Werror`, boot verificato su QEMU — ISO BIOS avviabile `build/myos-bios.iso` generata e funzionante).*
- [ ]  Definire e verificare in sicurezza (solo su supporti dedicati) i criteri per eventuali test di boot su hardware reale.

### Checklist per modulo e milestone

| Modulo / Area | Priorità | Milestone target | Attività chiave |
| --- | --- | --- | --- |
| **Boot & ISO GRUB (Fase 7)** | **P1 — Alta** | **M1 / M11: ISO BIOS/Legacy avviabile su QEMU (Verificata)** |   • \[ \] Verificare presenza e funzionalità di `grub-mkrescue`, `grub-file` e `xorriso` nell'ambiente di build
  • \[ \] Generare l'ISO tramite target `bios-iso` e testare l'avvio con `run-iso` su QEMU mantenendo il disco FAT16 su primary master
  • \[ \] Documentare limiti noti (IDE legacy primary-master, assenza AHCI/USB diretto e UEFI puro) e definire criteri per test su chiavetta/hardware reale |
| **Storage, VFS & FAT (Fase 8)** | **P1 — Alta** | **M2: Lettura/scrittura file e navigazione directory su FAT** |   • \[ \] Estendere il VFS con operazioni di scrittura, creazione/rimozione file e navigazione gerarchica delle directory (`cd`, `mkdir`, `rm`, `touch` o equivalenti)
  • \[ \] Implementare scrittura e allocazione cluster in `fat.c` con aggiornamento coerente della FAT e delle directory entry
  • \[ \] Aggiornare `mkdisk.py` e testare persistenza e coerenza dei dati su QEMU dopo riavvio |
| **User Space, Ring 3 & Syscall** | **P1 — Alta** | **M3: Isolamento Ring 0 / Ring 3 e syscall sicure** |   • \[ \] Separare nettamente spazi di indirizzamento e privilegi tra *kernel space* e *user space* (*ring 0* / *ring 3*)
  • \[ \] Rafforzare la validazione di puntatori, lunghezze e permessi sulle *system call* (inclusa `int 0x80` / `SYS_*`) per impedire accessi arbitrari alla memoria del kernel
  • \[ \] Gestire in modo controllato violazioni d'accesso e terminazione sicura dei task/processi in *user space* |
| **Test Automatizzati & Diagnostica** | **P2 — Media** | **M4: Suite di test ripetibili su QEMU + `panic` leggibile** |   • \[ \] Introdurre script/target di test automatici su QEMU (boot, eccezioni, memoria/heap, scheduler/syscall, VFS/FAT, shell) con esito deterministico
  • \[ \] Aggiungere `panic` leggibile con dump registri, *stack trace* e log su seriale (`COM1`) + VGA
  • \[ \] Integrare i test nella routine di build (`Makefile`) per intercettare regressioni prima del commit |
| **Reti & Grafica (Fase 8 / Futuro)** | **P3 — Bassa** | **M5: Prototipo base di rete o console framebuffer** |   • \[ \] Valutare e prototipare uno stack/driver di rete minimale (es. ARP/ICMP/UDP/TCP) oppure console testuale su framebuffer con font bitmap
  • \[ \] Verificare stabilità e assenza di regressioni sulle funzionalità core del kernel |

---

## 3. Errori, analisi tecnica e miglioramenti

<aside>
⚠️

Limiti di osservabilità in questo ciclo: non è stato possibile interrogare direttamente le issue aperte, i commit recenti o il contenuto integrale file per file di CelestialCorp/GingerOS perché non è presente uno strumento dedicato a GitHub o un accesso consentito al sito GitHub in questo contesto. Le issue aperte live su GitHub e i TODO non ancora documentati nei sorgenti risultano quindi non verificabili direttamente da qui e non vengono ipotizzati.

</aside>

### Analisi architetturale e stato attuale

- **Kernel & avvio (Fasi 0–6):** base solida con build pulita (`-Wall -Wextra -Werror`), GDT/IDT, rimappatura PIC (`0x20/0x28`), PIT a 100 Hz, tastiera PS/2 (Scancode Set 1), PMM a bitmap, paginazione, heap con split/coalescing, multitasking preemptive/cooperativo, `int 0x80` e driver ATA PIO + VFS + FAT16 in sola lettura.
- **Bootloader & ISO (Fase 7):** `grub.cfg` e target `bios-iso`/`run-iso` presenti, ma la verifica completa con `grub-mkrescue`, `grub-file` e `xorriso` su QEMU e hardware reale non è ancora completata.
- **Limiti strutturali attuali:** shell in *kernel space* con comandi estesi (`cd`, `pwd`, `mkdir`, `touch`, `rm`, `write`, `echo` con redirezione opzionale `>`, argomenti tra doppi apici e comandi base esistenti), FAT16 scrivibile con formato 8.3 senza supporto ai nomi con spazi, volume FAT16 diretto senza MBR e validazione syscall ancora da consolidare prima dell'isolamento *ring 3* completo.

### Errori, bug potenziali e incongruenze riscontrate

1. **Incongruenze nella documentazione della roadmap:** la Fase 6 menziona FAT32 e shell in *user space*, mentre l'implementazione reale usa FAT16 in sola lettura e una shell in *kernel space* (`shell.c`); inoltre la Fase 7 è avviata parzialmente ma non spuntata, e nella sezione note compaiono voci duplicate.
2. **Gestione comandi e input in `shell.c`:**
    - Il parsing degli argomenti usa separatori fissi (`' '` e `'\\\\t'`) senza supporto a virgolette/escape per percorsi con spazi.
    - `clear` invia sequenze ANSI (`\\\\x1B[2J\\\\x1B[H`) sulla seriale e richiama `vga_clear(0x07)`, ma non reimposta o riallinea esplicitamente il cursore hardware/software o il prompt successivo se vi sono righe residue su buffer/terminale.
    - `command_meminfo()` converte `size_t` a `uint32_t` per la stampa (`(uint32_t)heap_allocated`), accettabile su 32-bit ma da mantenere esplicito per evitare troncamenti futuri su architetture a 64 bit.
3. **Generazione immagine disco in `mkdisk.py`:**
    - Le entry directory `b\\\"HELLO TXT\\\"` e `b\\\"NESTED TXT\\\"` usano nomi 8.3 senza punto (corretto per formato FAT 8.3 su disco), ma `b\\\".          \\\"` e `b\\\"..         \\\"` sono costruite tramite `directory_entry(...)` con `size=0` e cluster `3`/`0`, senza verifica esplicita di limiti su `TOTAL_SECTORS` e `FAT_SECTORS` al variare dei parametri.
    - Non viene generato un MBR di partizione né un file system scrivibile, rendendo il disco una baseline di test minimale.
4. **Sicurezza e stabilità del kernel:**
    - Le *system call* (`int 0x80` con `DPL 3`) devono validare rigorosamente puntatori e lunghezze provenienti da *user space* per prevenire letture/scritture fuori mappa o verso indirizzi del kernel.
    - Mancanza di un modulo separato dedicato al *context switch* (`task.s`) e di un meccanismo di `panic` strutturato con dump registri e *stack trace*.

### Problemi rilevati per area nel repository

- **Disallineamento tra struttura suggerita e struttura effettiva in `myos/`**
    - **Posizione nel repo:** `myos/` (`myos/Makefile`, `myos/linker.ld`, `myos/boot/`, `myos/kernel/`, `myos/drivers/`, `myos/fs/`, `myos/include/`, `myos/tools/`) rispetto alla struttura suggerita alla radice (`boot/`, `kernel/`, `drivers/`, `fs/`, `include/`, `linker.ld`, `Makefile`), oltre a `ata.h` e `shell.h` presenti tra `drivers/` e `include/` e all'assenza di un modulo `task.s` dedicato o cartelle `user/`.
    - **Gravità:** Media — Può generare confusione sui percorsi di inclusione o sulla separazione dei moduli durante le modifiche.
- **Limiti del parsing argomenti e gestione cursore/stampa nella shell**
    - **Posizione nel repo:** `myos/fs/shell.c` (o modulo shell collegato in `myos/`).
    - **Gravità:** Media — Nel precedente audit risultavano gestione separatori spazi/tab senza escape/virgolette in alcuni percorsi (mentre le note più recenti indicano supporto agli argomenti tra doppi apici ma ancora assenza di supporto a nomi file con spazi / formato 8.3), `clear` con sequenza ANSI su seriale + `vga_clear(0x07)` senza riallineamento esplicito di cursore/prompt su buffer residui, e cast esplicito `(uint32_t)heap_allocated` in `command_meminfo()` da tenere sotto controllo per future portabilità.
- **Vincoli di formato, partizionamento e controlli parametrici nella generazione disco**
    - **Posizione nel repo:** `myos/tools/mkdisk.py`, `myos/fs/fat.c`, `myos/fs/vfs.c`.
    - **Gravità:** Media — Nomi di file vincolati al formato FAT 8.3 senza supporto a nomi con spazi, assenza di MBR di partizione (volume FAT16 diretto su IDE primary master), costruzione delle entry `.` e `..` con `size=0` e cluster `3`/`0` senza verifica esplicita dei limiti su `TOTAL_SECTORS` e `FAT_SECTORS` al variare dei parametri.
- 
    
    ## 6. Rischi e criticità
    

Validazione puntatori/lunghezze syscall e assenza di ***\*`panic()`** strutturato**

- **Posizione nel repo:** `myos/kernel/syscall.c`, `myos/kernel/idt.c`, `myos/kernel/task.c` / `myos/kernel/switch.s`.
- **Gravità:** Alta — L'interfaccia syscall (`int 0x80` con `DPL 3`) richiede validazione rigorosa di indirizzi, lunghezze e permessi per evitare letture/scritture arbitrarie o fuori mappa. Routine di `panic` con dump registri e `stack trace` su `COM1` + VGA implementata in `kernel/idt.c` e chiamata da `isr_handler` (Completata: 2026-12-07).
- **Vincoli di boot e hardware del target attuale**
    - **Posizione nel repo:** `myos/grub.cfg`, `myos/Makefile`, `myos/drivers/ata.c`.
    - **Gravità:** Bassa — Supporto limitato a BIOS/Legacy e Multiboot v1 (senza UEFI puro) e storage IDE legacy primary master (senza AHCI/SATA moderno o accesso USB diretto), con necessità di cautela prima di eventuali test su hardware reale.
- **Incongruenze storiche e duplicazioni nella documentazione precedente**
    - **Posizione nel repo:** documentazione della roadmap/note storiche (riferimenti pregressi a FAT32 e shell in *user space* nella descrizione della Fase 6, Fase 7 precedentemente non spuntata e voci di log duplicate).
    - **Gravità:** Bassa — Non impatta la compilazione del kernel ma rende meno immediata la lettura dello stato reale del progetto.

### Proposte concrete di miglioramento

- **Allineamento roadmap & pulizia note:** aggiornare la dicitura della Fase 6 per riflettere accuratamente FAT16 + shell in *kernel space* (rimandando FAT32 e shell in *user space* alle fasi successive), spuntare lo stato parziale della Fase 7 e ripulire i duplicati nella sezione note.
- **Completamento ISO GRUB e test QEMU (Milestone M1):** installare/verificare `grub-mkrescue`, `grub-file` e `xorriso`, validare `kernel.elf` come Multiboot v1 valido e testare `bios-iso`/`run-iso` su QEMU con disco FAT16 collegato su primary master.
- **Evoluzione VFS, FAT16 scrivibile e shell (Milestone M2):** aggiungere `write`/creazione/rimozione file e navigazione directory (`cd`, `mkdir`, `rm`, `touch`) in `vfs.c`/`fat.c`, aggiornare `mkdisk.py` con test di persistenza dopo riavvio e migliorare la shell con gestione errori chiara e cronologia/editing base.
- **Hardening syscall, ring 3 e diagnostica (Milestone M3 & M4):** rinforzare il controllo dei buffer utente nelle syscall, separare `task.s`, implementare `panic()` con dump registri/stack trace su `COM1` + VGA e creare una suite di test automatici su QEMU integrata nel `Makefile`.

---

## 4. Istruzioni operative

<aside>
🧭

Nota di disponibilità dati: in questo ambiente non è disponibile l'accesso diretto a GitHub (commit recenti, issue aperte o lettura remota in tempo reale di file su CelestialCorp/GingerOS); i comandi e i percorsi riportati derivano dalla documentazione consolidata nella pagina e dalla struttura nota del progetto in `myos/`.

</aside>

### Build del kernel e generazione artefatti

```bash
make -C myos clean all
make -C myos clean all image
make -C myos clean all image bios-iso
```

### Verifica Multiboot ed esecuzione su QEMU

```bash
grub-file --is-x86-multiboot myos/build/kernel.elf
echo $?
make -C myos run-iso
```

- Per test headless automatizzati su QEMU senza bloccare il ciclo di esecuzione sul loop `hlt` / shell, eseguire il target o il comando QEMU sotto controllo `timeout` (es. `timeout 10s ...`) e ispezionare l'output su porta seriale `COM1` e schermo VGA.
- Per debug a basso livello, avviare QEMU con `-s -S` e collegare `gdb` per ispezionare registri, paginazione (`CR0.PG`, `CR3`), `context_switch` e `syscall_handler` (`int 0x80`).

### Procedura operativa di aggiornamento a ogni ciclo

- [ ]  Verificare lo stato del codice e dei file sorgente in `myos/` (inclusi `boot/`, `kernel/`, `drivers/`, `fs/`, `include/`, `tools/`, `Makefile` e `linker.ld`).
- [ ]  Compilare con flag stretti (`-Wall -Wextra -Werror`) verificando assenza di warning o errori.
- [ ]  Eseguire i test su QEMU (kernel/immagine disco/ISO BIOS) e verificare la persistenza dei dati su `disk.img` dopo riavvio quando si tocca VFS/FAT16.
- [ ]  Aggiornare le sezioni **2**, **3** e **4** di questa pagina Notion mantenendo intatta la **Sezione 1**.

---

## 8. Stato di implementazione (2026-12-07)

### ✅ Completato

1. **Routine `panic()`** — integrata in `kernel/idt.c`, chiamata da `isr_handler` con dump registri e stack trace su COM1 e VGA. Build pulita con `-Wall -Wextra -Werror`. Boot verificato su QEMU (ISO BIOS `build/myos-bios.iso`).
2. **Hardening syscall** — `kernel/syscall.c` aggiornato con:
    - `USER_ADDRESS_LIMIT` (0xC0000000) per rifiuto indirizzi kernel-space
    - Controllo pagine mappate su tutto il range del buffer
    - Rifiuto indirizzi nulli, zero-length, wrap-around 32-bit
    - Codici errore POSIX: `-EFAULT` (14), `-EINVAL` (22), `-EPERM` (1)
    - Fix fall-through `SYS_EXIT` con `__builtin_unreachable()`
3. **Test automatici su QEMU** — `make test` aggiunto al `Makefile`:
    - Target `test` e `test-qemu` che costruiscono kernel e disco, avviano QEMU con `-kernel` e `-nographic`
    - Script `tools/run-tests.sh` per invio comandi via seriale
    - Verifica marcatori di boot: `[SYSCALL] WRITE/GET_TICKS/YIELD OK` + `myos shell ready`
    - Risultato: **TUTTI I TEST SUPERATI**

### 🔄 In corso / Da fare

- Isolamento `ring 3` / user space
- Test di boot su hardware reale (solo supporti dedicati — richiede accesso fisico)
- Moduli avanzati (FAT32, rete, grafica)

---

## 8. Stato di implementazione (2026-12-07)

### ✅ Completato

1. **Routine `panic()`** — `kernel/idt.c`, dump registri + stack trace su COM1/VGA. Build `-Wall -Wextra -Werror`. Boot QEMU OK.
2. **Hardening syscall** — `kernel/syscall.c`: `USER_ADDRESS_LIMIT` (0xC0000000), controllo pagine mappate, rifiuto null/zero-length/wrap-around, codici POSIX (`-EFAULT`/`-EINVAL`/`-EPERM`).
3. **Test automatici QEMU** — `make test` + `tools/run-tests.sh`. Verifica `[SYSCALL] WRITE/GET_TICKS/YIELD OK` + `myos shell ready`. **TUTTI I TEST SUPERATI**.
4. **Isolamento ring 3 / user space** — Infrastruttura implementata:
    - `kernel/gdt.c`: segmenti utente (GDT index 3 = codice ring 3, index 4 = dati ring 3)
    - `include/gdt.h`: costanti `SEG_USER_CODE` (0x1B), `SEG_USER_DATA` (0x23)
    - `kernel/task.c`: `task_create_user()` con stack iret-frame (SS, ESP, EFLAGS, CS, EIP), `task_trampoline_dispatch()` con `iret` per ingresso ring 3, `task_is_user_mode()`
    - `kernel/task.h`: campo `user_mode` in `task_t`, `task_create_user()`, `task_is_user_mode()`
    - `kernel/switch.s`: `task_trampoline` chiama `task_trampoline_dispatch`
    
    *Nota: l'infrastruttura ring 3 è pronta ma nessun task utente è ancora creato/attivato.*
    

### 🔄 Da fare (richiede lavoro aggiuntivo)

- **Test boot su hardware reale** — Non eseguibile in ambiente virtualizzato; richiede accesso fisico a macchina con supporto USB dedicato e ISO BIOS (`build/myos-bios.iso`).
- **Moduli avanzati (FAT32, rete, grafica)** — Da implementare come estensioni future del kernel.
- **Creazione task utente attiva** — Chiamare `task_create_user()` da `kernel.c` per verificare l'ingresso in ring 3.

---

## 1. Stato precedente / Storico consolidato

## 2. Obiettivo del progetto

Costruire un sistema operativo (OS) da zero procedendo a strati — partendo da un ambiente *freestanding* minimale fino a un kernel con gestione della memoria, interrupt, driver, file system e *user space* — salvando qui piano, architettura, idee e feature per non perdere il filo durante lo sviluppo.

<aside>
🛡️

Regola d'oro in fase iniziale: testare sempre prima su emulatore/VM (QEMU, GDB, VirtualBox/VMware) e usare la porta seriale (COM1) per i log prima di scrivere immagini su chiavette USB o testare su hardware reale.

</aside>

## 3. Architettura e livelli del sistema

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

## 4. Stack tecnologico e ambiente di sviluppo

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

## 5. Roadmap operativa a fasi

- [x]  **Fase 0 — Setup & Build System:** configurare *cross-compiler*/toolchain, *linker script*, *Makefile* e test di avvio pulito su QEMU. *(Completata: aggiunti kernel C, linker script e Makefile in `myos/`, aggiornato boot Assembly, cartella `include/` presente, `make -C myos clean all` senza warning con generazione di `kernel.elf`; verificato avvio Multiboot su QEMU e ingresso in `kernel_main` + scrittura VGA tramite GDB).*
- [x]  **Fase 1 — Hello World & Serial Logging:** stampare testo su schermo (VGA/framebuffer) e inviare log diagnostici su porta seriale `COM1`. *(Completata: aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e COM1. Verificato `make -C myos clean all`, superato `-Wall -Wextra -Werror` su entrambi i driver e ricevuti i messaggi seriali su QEMU; il test termina con timeout perché il kernel resta intenzionalmente in loop di `hlt`).*
- [x]  **Fase 2 — GDT, IDT & Eccezioni:** configurare GDT e IDT, intercettare le eccezioni della CPU ed evitare *triple fault* silenziosi. *(Completata: aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror` e su QEMU l'eccezione Breakpoint vettore 3 con error code 0, dump dei registri e arresto sicuro interrotto da timeout).*
- [x]  **Fase 3 — Timer & Tastiera:** agganciare il timer di sistema (PIT/APIC) e il driver di tastiera tramite interrupt. *(Completata: rimappati i PIC 8259 su `0x20/0x28` con mascheramento iniziale completo e EOI al master e, per IRQ 8–15, anche allo slave in `pic.c`; estesa la IDT ai vettori 32–47 e aggiunti dispatcher IRQ e callback in `irq.c`, `idt.c` e `interrupts.s`; configurato il PIT a 100 Hz con contatore `ticks` `volatile` e lettura atomica tramite salvataggio/ripristino di `EFLAGS` in `pit_get_ticks()` in `pit.c`; aggiunto driver PS/2 in `keyboard.c` con svuotamento fino a 32 byte in `keyboard_init()`, controllo del bit `OBF` nell'handler, decodifica Scancode Set 1 base e output su VGA e seriale; smascherati solo IRQ0 e IRQ1 con IRQ2–15 mascherati, log espliciti in `kernel.c` e attivazione interrupt dopo la registrazione dei driver; aggiornati header in `include/` e `Makefile`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless l'iniezione `sendkey a` con output `a` su seriale e continuità dei tick del PIT, percorso `vga_write()` attivo).*
- [x]  **Fase 4 — Gestione della Memoria:** leggere la memory map, costruire il gestore della memoria fisica, attivare la paginazione e implementare un *heap* del kernel. *(Completata: aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU memory map, conteggi PMM, test alloc/free, paging, heap — inclusi azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine — e tick PIT attivi; con GDB confermati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo il paging; verificato che `sendkey a` su QEMU raggiunge `COM1` anche con paginazione attiva).*
- [x]  **Fase 5 — Multitasking & Syscall:** implementare thread/processi, *context switch*, scheduler base e interfaccia di *system call*. *(Completata: implementati `task.c`, `switch.s` e `syscall.c` con API in `task.h` e `syscall.h`; creati thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa via `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di un eventuale switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; dispatcher con `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` e validazione di indirizzo e lunghezza sulle scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU thread alternati, test syscall superati, tick PIT continui, `sendkey q` ricevuto durante il multitasking e arresto tramite timeout con kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack distinti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`).*
- [x]  **Fase 6 — Storage, File System & Shell:** aggiungere un driver a blocchi, VFS + file system semplice (FAT16 in sola lettura come baseline attuale; FAT32 in evoluzione futura) e una shell interattiva in *kernel space* (con futura migrazione verso *user space*). *(Completata: integrati driver ATA PIO in `ata.c`, VFS in `vfs.c`, FAT16 in `fat.c` e shell interattiva in `shell.c`; immagine di test FAT16 generata da `mkdisk.py` e usata dal target `run` del `Makefile`; input da tastiera su coda non bloccante; comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA e firma `0xAA55`, mount FAT16, esecuzione di `help`, `ls`, `cat /HELLO.TXT`, lettura di un file in sottocartella, `meminfo`, `ps` e avanzamento dei tick PIT).*
- [x]  **Fase 7 — Boot ISO GRUB & Hardware Reale (In corso / ISO BIOS verificata su QEMU):** generare e testare l'ISO avviabile (GRUB/BIOS o UEFI) su QEMU e, in seguito, su hardware reale verificando compatibilità firmware, driver reali e massima cautela sulle partizioni. *(Milestone M11 verificata con esito positivo: installati e presenti `grub-pc-bin`, `grub-common`, `xorriso`, `nasm`, `qemu-system-x86`, `grub-mkrescue`, `grub-file`, `gcc`, `ld`, `python3`, `qemu-system-i386`; build pulita con `make clean all image bios-iso`, `grub-file --is-x86-multiboot build/kernel.elf` valido (esito 0), ELF32 i386, `disk.img` FAT16 da 16 MiB, `build/myos-bios.iso` generata e avviata su QEMU tramite `make run-iso` headless con terminazione intenzionale tramite `timeout` dopo 10s; verificati avvio kernel, GDT/IDT/syscall/PMM/paging/heap, ATA primary master, mount FAT16, shell pronta, task e PIT a 100 Hz. Restano da verificare eventuali test su hardware reale/USB con supporti dedicati e senza partizioni rischiose).*
- [ ]  **Fase 8 — Qualità, Stabilità & Funzionalità Avanzate:** rafforzare affidabilità del kernel (FAT16 scrivibile già avviata con `create`/`mkdir`/`unlink`, allocazione/liberazione cluster, aggiornamento FAT e directory entry; ulteriori estensioni file system / FAT32), isolamento user-space avanzato e primi esperimenti di rete o grafica.

### 4. Backlog idee e feature future

- **Debug & Diagnostica:** comando `panic` leggibile con dump dei registri, *stack trace* e log su seriale + schermo; predisposizione in `idt.c` di un ramo non fatale con ritorno tramite `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03` in futuro.
- **Shell & Utility:** comandi interni (`help`, `clear`, `meminfo`, `ps`, `ls`, `cat`, `echo`) e supporto base a script o pipe.
- **Networking:** driver di rete base e stack minimale (ARP, ICMP/`ping`, UDP/TCP).
- **Grafica:** console testuale su framebuffer grafico, font bitmap e (più avanti) *windowing* o *compositor* minimale.
- **Sicurezza & Isolamento:** separazione netta *kernel space* / *user space*, gestione permessi e mitigazioni di base.
- **Qualità del Codice & Test:** suite di test automatizzati (unit/integration su QEMU e host), gestione strutturata degli errori/codici di ritorno, refactoring modulare e documentazione tecnica aggiornata.

### 5. Note rapide e appunti di sessione

> 
> 
> - **2026-12-06 — Filesystem FAT16 scrivibile e estensioni shell implementati:** estese le API VFS in `include/vfs.h` e `fs/vfs.c` con `create`, `mkdir` e `unlink`; implementata in `fs/fat.c` la scrittura FAT16, allocazione/liberazione cluster, aggiornamento FAT e directory entry; aggiunti nella shell i comandi `cd`, `pwd`, `mkdir`, `touch`, `rm`, `write <path> <text>`, `echo <text> [> file]` e il supporto agli argomenti tra doppi apici; aggiornato `tools/mkdisk.py` con `PERSIST.TXT` (`Persistent FAT16 test data`). Verificata build pulita con `-Wall -Wextra -Werror`, ISO BIOS/Multiboot ricostruita, sequenza su QEMU con `mkdir`, `cd`, `touch`, `write`, `cat`, `ls`, `rm`, scrittura verificata con `persistent data`, persistenza su `disk.img` confermata dopo riavvio QEMU e contenuto di `PERSIST.TXT` verificato. Limiti noti: nomi FAT ancora limitati al formato 8.3 e spazi nei nomi file non ancora supportati; il parser shell gestisce gli argomenti racchiusi tra virgolette. confermata la presenza dei pacchetti e tool (`grub-pc-bin`, `grub-common`, `xorriso`, `nasm`, `qemu-system-x86`, `grub-mkrescue`, `grub-file`, `gcc`, `ld`, `python3`, `qemu-system-i386`), completata la build con `make clean all image bios-iso` e verificata la validità Multiboot di `build/kernel.elf` (esito 0, ELF32 i386), `disk.img` (FAT16 16 MiB) e `build/myos-bios.iso` (ISO 9660 avviabile BIOS). Avviato con successo tramite `make run-iso` in modalità headless con arresto intenzionale via `timeout` a 10 secondi e verifica di avvio kernel, GDT/IDT/syscall/PMM/paging/heap, ATA primary master, mount FAT16, shell pronta, task e PIT a 100 Hz. Registrati i vincoli attuali (solo BIOS/Legacy e Multiboot v1 senza UEFI puro, `disk.img` FAT16 diretto su IDE primary master senza MBR, nessun supporto AHCI/SATA moderno o USB diretto) e i prerequisiti per eventuale test su USB/hardware reale (zero warning con `-Wall -Wextra -Werror`, test ripetibile con `make run-iso`, assenza di dati sensibili o partizioni rischiose sull'host, uso iniziale esclusivo di supporti dedicati e verificati).
> - **2026-12-06 — Prossimi passi pianificati (Fase 7 e Fase 8):** 1) verificare e testare la generazione e l'avvio dell'ISO GRUB (`grub-mkrescue`, `grub-file`, `xorriso` e target `bios-iso`/`run-iso` su QEMU con disco FAT16 su primary master), documentando limiti noti e criteri per eventuale test su hardware reale; 2) estendere VFS e `fat.c` con scrittura, creazione/rimozione file e navigazione directory (`cd`, `mkdir`, `rm`, `touch` o equivalenti) aggiornando `mkdisk.py`; 3) rafforzare l'isolamento *ring 0* / *ring 3*, validazione puntatori/lunghezze sulle system call e gestione sicura dei task/processi in *user space*; 4) introdurre test automatici ripetibili su QEMU, `panic` leggibile con dump registri/stack trace e verifiche su reti/framebuffer.
> - **2026-12-06 — Ispezione tecnica e audit coerenza roadmap:** riscontrate incongruenze tra la descrizione della Fase 6 (che cita FAT32 e shell in *user space*, mentre l'implementazione attuale usa FAT16 e shell in kernel), lo stato della Fase 7 (avviata con `grub.cfg` e target ISO, ma segnata come non spuntata) e la necessità di separare il *context switch* su un modulo dedicato (es. `task.s`) e chiarire la posizione di `ata.h`/`shell.h`. Allineate le voci e pianificati i prossimi interventi tecnici.
> - **2026-12-06 — Archivio `codespaces-blank-main.zip` analizzato:** ispezionata la struttura dell'archivio (81 voci, \~17,0 MB non compressi) con directory `myos/` completa di sorgenti in `boot/`, `drivers/`, `fs/`, `include/`, `kernel/`, `tools/`, `Makefile`, `linker.ld` e artefatti compilati in `build/` (inclusi `kernel.elf` da 47.656 byte e `disk.img` da 16.777.216 byte); nota tecnica: nell'archivio `ata.h` e `shell.h` risultano in `drivers/` e `include/` e mancano file `task.s` o cartelle `user/` dedicate, mentre i contenuti interni dei singoli file non sono visibili dalla sola intestazione del pacchetto.
> - **2026-12-06 — Nuovo piano di miglioramento aggiunto:** definita la **Fase 8** nella roadmap per consolidare stabilità, funzionalità file system/user-space e moduli avanzati, integrato il backlog con qualità del codice/test automatizzati e aggiunto un piano d'azione per i prossimi step (1. completare e testare l'avvio ISO/GRUB; 2. estendere VFS/FAT con scrittura file e navigazione directory; 3. rafforzare isolamento user-space e syscall; 4. introdurre test automatici su QEMU).
> - **2026-12-06 — Fase 6 completata:** integrati driver ATA PIO (`ata.c`), VFS (`vfs.c`), FAT16 (`fat.c`) e shell interattiva (`shell.c`); generata immagine di test FAT16 tramite `mkdisk.py` e collegata al target `run` del `Makefile`; input da tastiera gestito tramite coda non bloccante; implementati i comandi `help`, `clear`, `meminfo`, `ps`, `ls`, `cat` ed `echo`. Verificato `make -C myos clean all image` con `-Wall -Wextra -Werror`; su QEMU confermati rilevamento ATA con firma `0xAA55`, mount FAT16, comandi `help`, `ls`, `cat /HELLO.TXT`, lettura file in sottocartella, `meminfo`, `ps` e continuità dei tick PIT.
> - **2026-12-06 — Fase 5 completata:** implementati `task.c`, `switch.s` e `syscall.c` con le relative API in `task.h` e `syscall.h`; il kernel crea il thread `idle` e tre thread di test con preemption tramite PIT, cessione cooperativa tramite `SYS_YIELD`, liberazione sicura degli stack dei thread terminati ed invio dell'EOI nell'IRQ prima di poter causare uno switch; aggiunto `int 0x80` con gate `DPL 3` in `idt.c` e stub in `interrupts.s`; il dispatcher supporta `SYS_WRITE`, `SYS_GET_TICKS`, `SYS_YIELD` e `SYS_EXIT` con validazione di indirizzo e lunghezza per le scritture; aggiornati `kernel.c`, `irq.c`, `pit.c`, `serial.c` e `Makefile`. Verificata build pulita con `-Wall -Wextra -Werror`; su QEMU osservati thread alternati, test syscall superati, tick PIT continui, ricezione di `sendkey q` durante il multitasking e terminazione QEMU per timeout a kernel attivo; in GDB raggiunti breakpoint in `context_switch` e `syscall_handler` con stack differenti tra gli switch e frame syscall con `EAX=1` e vettore `0x80`.
> - **2026-12-06 — Fase 4 completata:** aggiunti parsing Multiboot e simboli del kernel in `multiboot.h`, `boot.s` e `linker.ld`; PMM a bitmap in `pmm.h` e `pmm.c`; paging e mappatura dinamica in `paging.h`, `paging.c` e `paging.s`; heap con split e coalescing in `heap.h` e `heap.c`; aggiornati `kernel.c` e `Makefile`. Verificato `make -C myos clean all` con `-Wall -Wextra -Werror`; su QEMU mostrati memory map, conteggi PMM e test alloc/free con paging, heap (azzeramento, non sovrapposizione, coalescing e allocazione da 5000 byte su più pagine) e tick PIT funzionanti; in GDB verificati `CR0.PG` attivo, `CR3` allineato e buffer VGA leggibile dopo il paging; confermato che `sendkey a` su QEMU raggiunge `COM1` dopo l'attivazione della paginazione.
> - **2026-12-06 — Fase 3 completata:** implementati `pic.c`, `irq.c`, `pit.c` e `keyboard.c` con relativi header in `include/`, aggiornando `interrupts.s`, `idt.c`, `kernel.c` e `Makefile`. PIC rimappati a `0x20/0x28` e inizialmente mascherati; IRQ0 e IRQ1 smascherati rispettivamente da PIT (100 Hz) e tastiera PS/2, IRQ2–15 mascherati e loggati in `kernel.c` prima dell'attivazione degli interrupt; `keyboard_init()` svuota fino a 32 byte, controlla il bit `OBF` nell'handler e invia i caratteri decodificati (*Scancode Set 1* base) a VGA e seriale; `ticks` `volatile` e `pit_get_ticks()` protetto salvando/ripristinando `EFLAGS`; annotata per il futuro in `idt.c` l'opzione di ramo non fatale con `iret` senza decrementare `EIP` per rendere recuperabile `int $0x03`. Verificato `make -C myos clean all` con `-Werror` e su QEMU headless `sendkey a` su seriale insieme ai tick del PIT.
> - **2026-12-06 — Fase 2 completata:** aggiunti GDT flat e flush dei segmenti in `gdt.c` e `gdt.s`, oltre a IDT e stub per i vettori 0–31 in `idt.c` e `interrupts.s`; aggiornati `gdt.h`, `idt.h`, `kernel.c` e `Makefile`. `make -C myos clean all` superato con `-Wall -Wextra -Werror`; su QEMU verificata l'eccezione Breakpoint (vettore 3, error code 0) con dump dei registri su seriale e VGA e arresto sicuro (test terminato da timeout).
> - **2026-12-06 — Fase 1 completata:** aggiunti header `io.h`, `serial.h`, `vga.h` e driver `serial.c`, `vga.c`; aggiornati `kernel.c` e `Makefile` per inviare messaggi a VGA e `COM1`. `make -C myos clean all` completato, entrambi i driver superano `-Wall -Wextra -Werror` e QEMU ha mostrato i log seriali attesi (test terminato con timeout per via dell'halt loop finale).
> - **2026-12-06 — Verifica sorgenti `kernel.c` e `grub.cfg`:** confermato in `kernel.c` il banner `[FASE 6] Kernel avviato`, l'inizializzazione sequenziale di COM1 (115200 8N1), GDT, IDT, `syscall_init()` (`int 0x80`), PMM + `pmm_self_test()`, paging + `paging_is_enabled()`, heap + `heap_self_test()`, ATA PIO + lettura settore 0 (firma `0xAA55`), VFS + `fat_mount()`/`vfs_mount_root()`, PIC remap (`0x20/0x28`), PIT (100 Hz), PS/2 keyboard, creazione dei thread `idle`, `worker_a`, `worker_b`, `syscall_tester` e `shell_main` (stack 8192 byte) e loop principale con log `[PIT] 100 ticks` e `sti; hlt`; verificato `grub.cfg` con `timeout=3` e voce `MyOS (BIOS / Multiboot)` che carica `/boot/kernel.elf`.
> - **2026-12-06 — Fase 0 completata:** in `myos/` sono presenti boot Assembly aggiornato, kernel C, `linker.ld`, `Makefile` e cartella `include/`. `make -C myos clean all` compila senza warning generando `kernel.elf`. Verificato su QEMU (ELF Multiboot accettato e sistema in esecuzione) e tramite GDB (raggiunto `kernel_main` e verificato testo scritto nella memoria VGA).

> Spazio per annotare idee al volo, bug incontrati su QEMU/GDB, decisioni di design (es. scelta tra C e Rust o bootloader Limine vs GRUB) e progressi per fase.
> 

---

## 2. Istruzioni operative

<aside>
🧭

Nota di osservabilità del repository: in questo ambiente non è disponibile un accesso diretto in tempo reale a `https://github.com/CelestialCorp/GingerOS` (issue aperte live, cronologia commit remota e lettura file per file da GitHub non sono accessibili). I comandi e i percorsi riportati derivano dalla documentazione storica e dagli aggiornamenti consolidati del progetto in `myos/`.

</aside>

### Build del kernel, immagine disco e ISO BIOS

```bash
make -C myos clean all
make -C myos clean all image
make -C myos clean all image bios-iso
```

### Verifica Multiboot, test automatici ed esecuzione su QEMU

```bash
grub-file --is-x86-multiboot myos/build/kernel.elf
echo $?
make -C myos test
make -C myos run-iso
```

- Per test headless automatizzati su QEMU senza bloccare il loop `hlt` o la shell, eseguire i comandi sotto `timeout` (es. `timeout 10s ...`) e ispezionare l'output su porta seriale `COM1` e buffer/schermo VGA.
- Per debug a basso livello, avviare QEMU con `-s -S` e collegare `gdb` per ispezionare registri, paginazione (`CR0.PG`, `CR3`), `context_switch`, `task_trampoline_dispatch` e `syscall_handler` (`int 0x80`).

### Procedura operativa di aggiornamento a ogni ciclo

- [ ]  Verificare i file sorgente e gli script in `myos/` (`boot/`, `kernel/`, `drivers/`, `fs/`, `include/`, `tools/`, `Makefile`, `linker.ld`).
- [ ]  Compilare con `-Wall -Wextra -Werror` verificando zero warning ed zero errori.
- [ ]  Eseguire test su QEMU (`make test` / `make run-iso`) e verificare la persistenza su `disk.img` dopo riavvio per le modifiche a VFS/FAT16.
- [ ]  Aggiornare le sezioni **2**, **3** e **4** di questa pagina Notion mantenendo intatta la **Sezione 1**.

---

## 3. Errori e problemi rilevati

<aside>
⚠️

Limiti di verifica in questo ciclo: non è stato possibile ispezionare direttamente le issue aperte su GitHub, i commit recenti del repository `CelestialCorp/GingerOS` o il contenuto sorgente aggiornato file per file perché l'accesso diretto a GitHub non è disponibile in questo ambiente. Le issue aperte live su GitHub, i TODO non documentati nei sorgenti e gli eventuali log di build/test non presenti in pagina non vengono ipotizzati.

</aside>

### Tabella problemi rilevati

| Problema | Descrizione | Posizione nel repo | Gravità |
| --- | --- | --- | --- |
| **Attivazione task utente in ring 3 non ancora cablata** | L'infrastruttura per *ring 3* / *user space* è stata predisposta (segmenti utente GDT index 3–4, costanti `SEG_USER_CODE` `0x1B` e `SEG_USER_DATA` `0x23`, `task_create_user()` con frame `iret`, `task_trampoline_dispatch()`, `task_is_user_mode()` e campo `user_mode`), ma non risulta ancora creato o attivato un task utente reale da `kernel.c`. | `myos/kernel/gdt.c`, `myos/include/gdt.h`, `myos/kernel/task.c`, `myos/kernel/task.h`, `myos/kernel/switch.s`, `myos/kernel/kernel.c` | **Alta** |
| **Validazione indirizzi e buffer nelle system call** | L'interfaccia `int 0x80` (`DPL 3`) richiede controlli rigorosi su puntatori, lunghezze e mappatura delle pagine utente per prevenire accessi fuori mappa o verso indirizzi kernel. L'hardening è stato avviato (`USER_ADDRESS_LIMIT` `0xC0000000`, controllo pagine su range buffer, rifiuto null/zero-length/wrap-around 32-bit, codici `-EFAULT`/`-EINVAL`/`-EPERM`, `__builtin_unreachable()` in `SYS_EXIT`), ma va verificato in modo continuativo al crescere dei task/syscall. | `myos/kernel/syscall.c`, `myos/include/syscall.h`, `myos/kernel/idt.c` | **Alta** |
| **Limiti formato 8.3, assenza MBR e controlli immagine disco** | I nomi file FAT16 restano limitati al formato 8.3 senza supporto ai nomi con spazi; l'immagine disco (`disk.img`, FAT16 16 MiB) usa un volume diretto su IDE primary master senza MBR né supporto AHCI/SATA/USB, e nella generazione del disco le voci `.` e `..` risultano impostate con `size=0` e cluster `3`/`0` senza verifica esplicita dei limiti su `TOTAL_SECTORS` e `FAT_SECTORS` al variare dei parametri. | `myos/tools/mkdisk.py`, `myos/fs/fat.c`, `myos/fs/vfs.c`, `myos/drivers/ata.c` | **Media** |
| **Parsing argomenti, cursore e portabilità nella shell** | Nella shell interattiva risultano annotati vincoli sul parsing degli argomenti (separatori spazi/tab vs gestione doppi apici e nomi file con spazi non supportati), su `clear` (sequenza ANSI `\x1B[2J\x1B[H` su seriale + `vga_clear(0x07)` senza riallineamento esplicito di cursore/prompt su buffer residui) e sul cast `(uint32_t)heap_allocated` in `command_meminfo()`. | `myos/fs/shell.c` | **Media** |
| **Disallineamento struttura moduli e percorso `myos/`** | I sorgenti, `Makefile`, `linker.ld`, `grub.cfg` e `tools/` risiedono sotto `myos/` anziché direttamente alla radice suggerita; inoltre `ata.h` e `shell.h` compaiono tra `drivers/` e `include/`, e non esiste un file `task.s` separato (il trampoline/switch è in `switch.s`/`task.c`). | `myos/Makefile`, `myos/linker.ld`, `myos/drivers/`, `myos/include/`, `myos/kernel/switch.s` | **Bassa** |
| **Vincolo BIOS/Legacy + Multiboot v1 e test su hardware reale** | L'ISO generata (`build/myos-bios.iso`) supporta BIOS/Legacy con Multiboot v1 senza UEFI puro, e i test di boot su hardware reale / USB non sono ancora stati eseguiti (richiedono supporto fisico dedicato e massima cautela sulle partizioni). | `myos/grub.cfg`, `myos/Makefile`, `myos/boot/` | **Bassa** |
| **Incongruenze storiche e blocchi duplicati nella pagina precedente** | La documentazione storica conteneva riferimenti pregressi a FAT32 / shell in *user space* nella Fase 6, fasi non allineate e blocchi di aggiornamento duplicati in coda alla pagina. | Documentazione / roadmap storica della pagina Notion | **Bassa** |

---

## 7. Tracciamento attività in corso

### Stato di avanzamento per fase

- **Fasi 0–6:** completate e verificate su QEMU/GDB con build pulita (`-Wall -Wextra -Werror`), inclusa la scrittura FAT16 (`create`/`mkdir`/`unlink`, allocazione/liberazione cluster, aggiornamento FAT e directory entry, `PERSIST.TXT`) e i comandi shell (`cd`, `pwd`, `mkdir`, `touch`, `rm`, `write`, `echo` con `>` e doppi apici).
- **Fase 7 (Boot ISO GRUB & Hardware Reale):** milestone M11 verificata su QEMU headless (`make run-iso` con `build/myos-bios.iso` e `disk.img` FAT16 da 16 MiB); prove su hardware reale/USB ancora da svolgere con supporti dedicati.
- **Fase 8 (Qualità, Stabilità & Funzionalità Avanzate):** in corso — completati routine `panic()` con dump registri e stack trace su COM1/VGA (`kernel/idt.c`), hardening delle system call (`kernel/syscall.c`), test automatici su QEMU (`make test` / `tools/run-tests.sh`) e infrastruttura base per *ring 3* / *user space*.

### Task attivi

- [ ]  Verificare direttamente su `CelestialCorp/GingerOS` commit recenti, issue aperte, TODO nel codice e log di build/test tramite strumento o ambiente locale con accesso GitHub, aggiornando la **Sezione 3**.
- [ ]  Creare e attivare un task utente reale tramite `task_create_user()` da `myos/kernel/kernel.c` per verificare l'ingresso e l'esecuzione effettiva in *ring 3*.
- [ ]  Consolidare la gestione degli errori e i casi limite su FAT16 scrivibile (`myos/fs/fat.c`, `myos/fs/vfs.c`, `myos/tools/mkdisk.py`) e sulla shell (`myos/fs/shell.c`).
- [ ]  Valutare l'estensione della suite `make test` / `tools/run-tests.sh` per coprire ulteriori casi di test (es. eccezioni/panic, persistenza FAT16, syscall).
- [ ]  Definire e verificare in sicurezza (solo su supporti USB/macchina dedicati, senza partizioni rischiose) eventuali test di avvio su hardware reale.

### Decisioni prese

- Mantenere l'architettura 32-bit (`i386` / `kernel.elf`) in C *freestanding* e Assembly con compilazione stretta (`-Wall -Wextra -Werror`) e validazione Multiboot.
- Privilegiare test ripetibili su QEMU (con log su `COM1` e ispezione GDB) prima di qualsiasi prova su hardware reale.
- Conservare l'infrastruttura *ring 3* predisposta nei moduli GDT/task/switch in attesa dell'attivazione del primo task utente e della verifica dei confini di sicurezza.

### Prossimi passi

1. Attivare un task utente di prova tramite `task_create_user()` e testare su QEMU l'interazione con `int 0x80` e l'isolamento dei privilegi.
2. Completare la verifica dei casi limite di lettura/scrittura e persistenza su FAT16 e raffinare i comandi/parser della shell in `myos/fs/shell.c`.
3. Eseguire un controllo diretto su `CelestialCorp/GingerOS` quando disponibile l'accesso al repository per allineare commit, issue aperte e TODO.
