# GingerOS

GingerOS è un sistema operativo sperimentale sviluppato da zero per architettura **x86 a 32 bit (i386)**, utilizzando principalmente **C in modalità freestanding** e **Assembly NASM**.

Il progetto ha finalità didattiche e sperimentali: l'obiettivo è comprendere e implementare progressivamente i componenti fondamentali di un sistema operativo, dal processo di boot alla gestione della memoria, agli interrupt, al multitasking, alle system call, ai driver hardware e ai filesystem.

Lo sviluppo segue un'architettura modulare, con verifiche progressive attraverso QEMU e strumenti di debugging come GDB.

> **Stato della documentazione:** 11 dicembre 2026  
> **Architettura:** i386 / 32-bit  
> **Linguaggi:** C freestanding e Assembly NASM  
> **Bootloader:** GRUB / Multiboot v1  
> **Ambiente di test:** QEMU

---

# 1. Sommario

- [2. Introduzione](#2-introduzione)
  - [2.1 Obiettivo del progetto](#21-obiettivo-del-progetto)
  - [2.2 Architettura del sistema](#22-architettura-del-sistema)
  - [2.3 Componenti implementati](#23-componenti-implementati)
  - [2.4 Struttura del repository](#24-struttura-del-repository)
  - [2.5 File di riferimento](#25-file-di-riferimento)
  - [2.6 Stack tecnologico](#26-stack-tecnologico)
  - [2.7 Compilazione ed esecuzione](#27-compilazione-ed-esecuzione)
  - [2.8 Test e debugging](#28-test-e-debugging)
- [3. Passaggi Futuri](#3-passaggi-futuri)
  - [3.1 Stato della roadmap](#31-stato-della-roadmap)
  - [3.2 Fase 8 — Qualità e stabilità](#32-fase-8--qualità-e-stabilità)
  - [3.3 Istruzioni per gli AI Agents](#33-istruzioni-per-gli-ai-agents)
  - [3.4 Procedura obbligatoria di sviluppo](#34-procedura-obbligatoria-di-sviluppo)
- [4. Log delle Attività](#4-log-delle-attività)
- [5. Errori e Proposte](#5-errori-e-proposte)
  - [5.1 Problemi individuati](#51-problemi-individuati)
  - [5.2 Modifiche proposte](#52-modifiche-proposte)
- [6. Idee](#6-idee)

---

# 2. Introduzione

## 2.1 Obiettivo del progetto

L'obiettivo di GingerOS è costruire un sistema operativo da zero, comprendendo e sviluppando progressivamente i livelli che costituiscono un OS moderno.

Il progetto mira a gestire:

- Avvio del sistema attraverso un bootloader.
- Inizializzazione della CPU e delle strutture di sistema.
- Gestione delle eccezioni e degli interrupt.
- Gestione della memoria fisica e virtuale.
- Allocazione dinamica della memoria.
- Thread, multitasking e scheduling.
- Comunicazione tra user space e kernel space attraverso system call.
- Driver per dispositivi hardware.
- Storage e filesystem.
- Shell interattiva.
- Isolamento dei privilegi e sicurezza.

L'architettura è modulare: ogni componente deve poter essere sviluppato, verificato e successivamente integrato con gli altri.

**Regola fondamentale:** i test devono essere eseguiti inizialmente in ambienti virtualizzati. QEMU è l'ambiente di riferimento; GDB e la porta seriale COM1 sono gli strumenti principali per il debugging. Le prove su hardware reale vanno considerate soltanto dopo aver verificato stabilità e affidabilità attraverso test ripetibili.

## 2.2 Architettura del sistema

GingerOS utilizza attualmente un kernel monolitico sperimentale a 32 bit. I componenti comunicano attraverso API interne e strutture condivise.

### 1. Bootloader

GRUB carica il kernel ELF32 in memoria e trasferisce il controllo al suo entry point tramite Multiboot v1. Il percorso di avvio verificato è BIOS/Legacy.

File principali: [boot/boot.s](boot/boot.s), [boot/grub/grub.cfg](boot/grub/grub.cfg), [linker.ld](linker.ld).

### 2. GDT — Global Descriptor Table

La GDT definisce i segmenti e i livelli di privilegio. Sono presenti descrittori Kernel Code/Data (Ring 0), User Code/Data (Ring 3) e un TSS a 32 bit caricato con \`ltr\`. Il TSS fornisce lo stack Ring 0 aggiornato al cambio task e nega l'I/O diretto da Ring 3.

File principali: [kernel/gdt.c](kernel/gdt.c), [boot/gdt.s](boot/gdt.s), [include/gdt.h](include/gdt.h).

### 3. IDT — Interrupt Descriptor Table

La IDT gestisce le eccezioni CPU e gli interrupt. Il codice comprende vettori di eccezione, dispatcher IRQ, stub Assembly e ingresso delle system call tramite \`int 0x80\`. La diagnostica panic stampa informazioni su VGA e COM1.

File principali: [kernel/idt.c](kernel/idt.c), [boot/interrupts.s](boot/interrupts.s), [include/idt.h](include/idt.h), [kernel/irq.c](kernel/irq.c).

### 4. Memory Manager

La gestione della memoria è divisa in tre componenti:

- **Physical Memory Manager (PMM):** bitmap dei frame fisici e parsing della memory map Multiboot.
- **Paging:** Page Directory, Page Tables, identity map bootstrap limitata, direct map fisica in kernel space, recursive mapping e invalidazione delle traduzioni. Gli address space utente condividono le tabelle kernel con PTE supervisor e hanno frame dedicati per codice read-only e stack read/write.
- **Kernel Heap:** allocazione dinamica tramite \`kmalloc()\`, \`kzalloc()\` e \`kfree()\`, con suddivisione e coalescing dei blocchi.

File principali: [kernel/pmm.c](kernel/pmm.c), [kernel/paging.c](kernel/paging.c), [kernel/paging.s](kernel/paging.s), [kernel/heap.c](kernel/heap.c), [include/pmm.h](include/pmm.h), [include/paging.h](include/paging.h), [include/heap.h](include/heap.h).

### 5. Interrupt hardware e driver

Il sistema utilizza il PIC 8259, rimappato sui vettori IRQ \`0x20\` e \`0x28\`, e un PIT configurato a 100 Hz. Sono presenti un driver tastiera PS/2 con decodifica di base Scancode Set 1 e coda non bloccante, output VGA testuale e comunicazione seriale COM1.

File principali: [kernel/pic.c](kernel/pic.c), [kernel/irq.c](kernel/irq.c), [drivers/pit.c](drivers/pit.c), [drivers/keyboard.c](drivers/keyboard.c), [drivers/serial.c](drivers/serial.c), [drivers/vga.c](drivers/vga.c), [include/io.h](include/io.h).

### 6. Multitasking e scheduler

Il kernel dispone di multitasking sperimentale con scheduler round-robin, task kernel, task Ring 3, yield e preemption tramite PIT. Il percorso timer è IRQ0 → stub `irq_common` (salvataggio dei registri) → handler PIT (incremento tick e richiesta di rischedulazione) → scheduler all'epilogo IRQ → context switch Assembly → ripresa dello stack interrotto e `iret`. A ogni cambio vengono aggiornati lo stack kernel nel TSS e il page directory. Le statistiche distinguono context switch complessivi, preemption richieste dal timer e switch volontari.

Il self-test PIT attuale crea due task kernel che incrementano contatori in cicli continui senza chiamare `yield()`. Un monitor attende almeno cinque tick e controlla che entrambi i contatori avanzino, che aumentino i context switch e le preemption da timer e che una variabile in EBX e una guardia sullo stack mantengano il valore atteso. Il test stress crea 12 worker kernel in tre gruppi da quattro, ne verifica terminazione/reaping e controlla il recupero delle allocazioni heap e dei frame PMM. Queste prove dimostrano la preemption PIT dei task kernel; **non dimostrano ancora la preemption di un task Ring 3**, che resta da testare separatamente. I test Ring 3 esistenti verificano invece ingresso/uscita, syscall, fault di protezione, yield e recupero delle risorse.

Il supporto resta sperimentale: non è presente un loader ELF né NX per lo stack su paging i386 non-PAE.

File principali: [kernel/task.c](kernel/task.c), [kernel/switch.s](kernel/switch.s), [include/task.h](include/task.h).

### 7. System Call Interface

L'interfaccia utilizza l'interrupt software \`int 0x80\`. Il numero della chiamata viene passato in EAX e gli argomenti in EBX, ECX ed EDX.

| System Call | Funzione |
|---|---|
| \`SYS_WRITE\` | Scrittura di testo su VGA e seriale |
| \`SYS_YIELD\` | Cessione volontaria della CPU |
| \`SYS_GET_TICKS\` | Lettura del contatore PIT |
| \`SYS_EXIT\` | Terminazione del task corrente |

I buffer \`SYS_WRITE\` sono verificati sull'intero intervallo, includendo overflow, limite user/kernel e ogni pagina attraversata. Il test QEMU da Ring 3 verifica una scrittura valida, un puntatore kernel rifiutato, un ID syscall non valido, ticks, yield e exit.

File principali: [kernel/syscall.c](kernel/syscall.c), [boot/interrupts.s](boot/interrupts.s), [include/syscall.h](include/syscall.h).

### 8. Storage e Filesystem

Il sistema dispone di un driver ATA PIO e di un Virtual File System (VFS). Il filesystem attuale è FAT16 e supporta operazioni di base su settori, file, directory e cluster. I nomi sono limitati al formato FAT 8.3. L'immagine disco di test viene generata da \`tools/mkdisk.py\`.

File principali: [drivers/ata.c](drivers/ata.c), [drivers/ata.h](drivers/ata.h), [fs/vfs.c](fs/vfs.c), [fs/fat.c](fs/fat.c), [include/vfs.h](include/vfs.h), [include/fat.h](include/fat.h), [tools/mkdisk.py](tools/mkdisk.py).

### 9. Shell

GingerOS dispone di una shell interattiva eseguita attualmente in kernel space. Riceve input dalla tastiera PS/2 e utilizza il VFS per accedere al filesystem.

Comandi presenti nel codice:

| Comando | Descrizione |
|---|---|
| \`help\` | Mostra i comandi disponibili |
| \`clear\` | Pulisce lo schermo |
| \`meminfo\` | Mostra statistiche della memoria |
| \`ps\` | Elenca i task |
| \`ls\` | Elenca il contenuto di una directory |
| \`cd\` | Cambia directory corrente |
| \`pwd\` | Mostra la directory corrente |
| \`cat\` | Visualizza il contenuto di un file |
| \`touch\` | Crea un file vuoto |
| \`mkdir\` | Crea una directory |
| \`rm\` | Rimuove un file o una directory vuota |
| \`write\` | Scrive testo in un file |
| \`echo\` | Visualizza testo o lo reindirizza a un file |

Il parser supporta argomenti tra doppi apici con alcune limitazioni.

File principali: [kernel/shell.c](kernel/shell.c), [include/shell.h](include/shell.h), [drivers/keyboard.c](drivers/keyboard.c).

## 2.3 Componenti implementati

La tabella distingue il codice presente dalle funzionalità ancora da completare.

| Componente | Stato |
|---|---|
| Boot BIOS / GRUB / Multiboot v1 | Verificato su QEMU |
| Kernel ELF32 | Implementato |
| VGA e COM1 | Implementati |
| GDT | Implementata |
| IDT ed eccezioni | Implementate |
| PIC e IRQ | Implementati |
| PIT a 100 Hz | Implementato |
| Tastiera PS/2 | Implementata |
| PMM | Implementato |
| Paging | Implementato; permessi kernel/user verificati su QEMU |
| Kernel Heap | Implementato |
| Multitasking kernel | Round-robin e preemption PIT verificati su QEMU con due task senza `yield()` |
| Context switch | EBX e guardie dello stack verificati su QEMU |
| System call | Implementate; percorso Ring 3 verificato su QEMU |
| ATA PIO | Implementato per il dispositivo previsto |
| VFS | Implementato |
| FAT16 | Lettura e scrittura di base |
| Shell | Implementata in kernel space |
| Infrastruttura Ring 3 | Transizione, syscall, yield, exit e fault di protezione verificati su QEMU; preemption PIT Ring 3 ancora da testare |
| Isolamento Ring 3 | Base verificata su QEMU; supporto generale e casi limite da consolidare |
| FAT32 | Da implementare |
| Networking | Da implementare |
| Interfaccia grafica | Da implementare |
| Boot UEFI puro | Non implementato |
| Hardware fisico | Non verificato |

## 2.4 Struttura del repository

Struttura dei sorgenti e dei file di progetto:

\`\`\`text
GingerOS/
├── .build/
│   ├── Debug.build.xml
│   └── Release.build.xml
├── .idea/
│   ├── .gitignore
│   ├── editor.xml
│   ├── misc.xml
│   └── vcs.xml
├── boot/
│   ├── boot.s
│   ├── gdt.s
│   ├── interrupts.s
│   └── grub/
│       └── grub.cfg
├── build/                  # Artefatti generati e log
├── drivers/
│   ├── ata.c
│   ├── ata.h
│   ├── keyboard.c
│   ├── pit.c
│   ├── serial.c
│   └── vga.c
├── fs/
│   ├── fat.c
│   └── vfs.c
├── include/
│   ├── fat.h
│   ├── gdt.h
│   ├── heap.h
│   ├── idt.h
│   ├── io.h
│   ├── irq.h
│   ├── keyboard.h
│   ├── multiboot.h
│   ├── paging.h
│   ├── pic.h
│   ├── pit.h
│   ├── pmm.h
│   ├── serial.h
│   ├── shell.h
│   ├── syscall.h
│   ├── task.h
│   ├── vfs.h
│   └── vga.h
├── kernel/
│   ├── gdt.c
│   ├── heap.c
│   ├── idt.c
│   ├── idt_panic_catch.c
│   ├── irq.c
│   ├── kernel.c
│   ├── paging.c
│   ├── paging.s
│   ├── panic.c
│   ├── pic.c
│   ├── pmm.c
│   ├── shell.c
│   ├── switch.s
│   ├── syscall.c
│   ├── task.c
│   └── user_test.s
├── tools/
│   ├── mkdisk.py
│   └── run-tests.sh
├── linker.ld
├── Makefile
└── README.md
\`\`\`

La directory `build/` contiene artefatti generati dalla compilazione e dai test; non è codice sorgente. **Nello stato attuale del repository alcuni di questi artefatti risultano ancora tracciati da Git** (file `.o`, kernel ELF, ISO e contenuto di `iso-root`). La loro rimozione e l'introduzione di regole `.gitignore` vanno gestite in una modifica separata, verificando prima che nessun flusso di lavoro dipenda da tali file.

## 2.5 File di riferimento

| File | Responsabilità |
|---|---|
| [Makefile](Makefile) | Compilazione, linking, ISO, QEMU e test |
| [linker.ld](linker.ld) | Organizzazione della memoria e linking |
| [boot/boot.s](boot/boot.s) | Entry point Multiboot e bootstrap |
| [boot/gdt.s](boot/gdt.s) | Caricamento della GDT |
| [boot/interrupts.s](boot/interrupts.s) | Stub Assembly per eccezioni, IRQ e syscall |
| [boot/grub/grub.cfg](boot/grub/grub.cfg) | Configurazione GRUB |
| [kernel/kernel.c](kernel/kernel.c) | Inizializzazione principale |
| [kernel/gdt.c](kernel/gdt.c) | Configurazione GDT |
| [kernel/idt.c](kernel/idt.c) | IDT ed eccezioni |
| [kernel/irq.c](kernel/irq.c) | Dispatcher IRQ |
| [kernel/pmm.c](kernel/pmm.c) | Memoria fisica |
| [kernel/paging.c](kernel/paging.c) | Paging |
| [kernel/heap.c](kernel/heap.c) | Allocatore dinamico |
| [kernel/task.c](kernel/task.c) | Scheduler e gestione task |
| [kernel/switch.s](kernel/switch.s) | Context switch |
| [kernel/syscall.c](kernel/syscall.c) | Dispatcher system call |
| [kernel/shell.c](kernel/shell.c) | Shell interattiva |
| [kernel/pic.c](kernel/pic.c) | Gestione PIC |
| [drivers/ata.c](drivers/ata.c) | Driver ATA PIO |
| [drivers/keyboard.c](drivers/keyboard.c) | Driver tastiera |
| [drivers/pit.c](drivers/pit.c) | Timer PIT |
| [drivers/serial.c](drivers/serial.c) | Comunicazione COM1 |
| [drivers/vga.c](drivers/vga.c) | Output VGA |
| [fs/vfs.c](fs/vfs.c) | Virtual File System |
| [fs/fat.c](fs/fat.c) | Implementazione FAT16 |
| [tools/mkdisk.py](tools/mkdisk.py) | Generazione immagine FAT16 |
| [tools/run-tests.sh](tools/run-tests.sh) | Script di supporto ai test |

Convenzioni architetturali:

- \`boot/\`: codice Assembly e configurazione del bootloader.
- \`kernel/\`: logica interna del kernel.
- \`drivers/\`: interazione con le periferiche.
- \`fs/\`: filesystem.
- \`include/\`: API e dichiarazioni condivise.
- \`tools/\`: strumenti di sviluppo.
- \`build/\`: output generato.

## 2.6 Stack tecnologico

| Strumento | Utilizzo |
|---|---|
| C freestanding | Implementazione del kernel |
| NASM | Codice Assembly |
| GCC | Compilazione C |
| GNU LD | Linking |
| GNU Make | Build system |
| Python 3 | Script di supporto |
| GRUB | Bootloader |
| xorriso | Generazione ISO |
| QEMU | Emulazione hardware |
| GDB | Debugging |

Il progetto produce un kernel ELF32 per i386. La compilazione utilizza opzioni freestanding e controlli rigorosi, tra cui \`-m32\`, \`-ffreestanding\`, \`-fno-pie\`, \`-O2\`, \`-Wall\`, \`-Wextra\` e \`-Werror\` (fare riferimento al Makefile per i flag effettivi).

## 2.7 Compilazione ed esecuzione

Eseguire i comandi dalla directory principale del repository. I target e i nomi degli artefatti qui riportati corrispondono alla configurazione del progetto.

### Compilazione del kernel

\`\`\`bash
make clean all
\`\`\`

### Generazione dell'immagine disco

\`\`\`bash
make image
\`\`\`

L'immagine FAT16 viene generata per il dispositivo IDE emulato previsto dalla configurazione.

### Generazione ISO BIOS

\`\`\`bash
make bios-iso
\`\`\`

La ISO viene generata in \`build/myos-bios.iso\` e utilizza GRUB con Multiboot v1 in modalità BIOS/Legacy.

### Esecuzione su QEMU

\`\`\`bash
make run
\`\`\`

### Esecuzione della ISO

\`\`\`bash
make run-iso
\`\`\`

### Build completa

\`\`\`bash
make clean all image bios-iso
\`\`\`

### Pulizia

\`\`\`bash
make clean
\`\`\`

Rimuove gli artefatti generati nella directory \`build/\`.

### Verifica Multiboot

\`\`\`bash
grub-file --is-x86-multiboot build/kernel.elf
echo $?
\`\`\`

Un codice di uscita pari a \`0\` indica che il file è riconosciuto come Multiboot.

## 2.8 Test e debugging

### Test automatici

Il progetto dispone dei target:

\`\`\`bash
make test
make test-qemu
\`\`\`

Il target avvia un kernel con \`ring3-selftest\`, timeout QEMU di 60 secondi e \`isa-debug-exit\`: richiede exit status \`33\`, tutti i marcatori seriali previsti e nessun marcatore di panic/fallimento. Oltre ai test Ring 3 (syscall, protezioni, yield, exit e recupero dei frame), include:

- Due task kernel che incrementano contatori e attendono ciascuno un nuovo tick del PIT senza chiamare \`yield()\`. Il test richiede tick, progressi di entrambi e almeno uno switch effettivo causato dal timer.
- Un probe che mantiene un valore in EBX fino al tick successivo, più guardie sullo stack locale, per verificare la ripresa del contesto interrotto.
- Contatori di switch complessivi, preemption timer e switch volontari, riportati nel log seriale.
- Tre cicli di quattro worker che terminano; ogni ciclo attende il reaping e controlla che l'heap recuperi le allocazioni, che gli slot possano essere riutilizzati, che il task idle resti pronto o in esecuzione e che i frame PMM non continuino a diminuire dopo il primo eventuale ampliamento dell'heap.

Il kernel emette i marker di successo solo dopo queste verifiche. \`make test\` e \`make test-qemu\` sono stati eseguiti con esito positivo tre volte in questa verifica; il log dell'ultima esecuzione è \`build/test-results.log\`. Restano distinti e non coperti da questa suite i test di persistenza FAT16 e ulteriori casi limite di paging e lifecycle.

Lo scheduler mantiene il task idle come fallback quando non ci sono task applicativi pronti. La suite verifica che resti disponibile durante il reaping dei worker, ma non forza uno stato artificiale in cui anche il task idle sia assente o bloccato.

### Debugging con GDB

\`\`\`bash
make debug
\`\`\`

Il target avvia QEMU con il server GDB sulla porta TCP 1234. Esempi di breakpoint, da adattare ai simboli effettivamente disponibili:

\`\`\`gdb
break kernel_main
break context_switch
break syscall_handler
break panic
\`\`\`

Per esaminare i registri di controllo:

\`\`\`gdb
info registers cr0 cr3
\`\`\`

### Log seriali

COM1 è il canale principale per la diagnostica. La configurazione prevista è 115200 baud, 8 data bits, no parity, 1 stop bit (8N1). I log seriali sono particolarmente utili quando QEMU viene eseguito senza output grafico.

---

# 3. Passaggi Futuri

Questa sezione è la roadmap operativa del progetto. Deve essere utilizzata come riferimento da sviluppatori e AI Agents. Le attività vanno affrontate rispettando le dipendenze tra i componenti e distinguendo sempre codice presente, comportamento verificato e lavoro ancora necessario.

## 3.1 Stato della roadmap

### Fase 0 — Setup & Build System

**Stato: COMPLETATA**

Obiettivo: creare l'ambiente di sviluppo e la struttura iniziale del kernel.

Attività: configurazione toolchain e Makefile, linker script, bootstrap Assembly, kernel C freestanding, configurazione Multiboot, compilazione ELF e verifica dell'avvio su QEMU fino a \`kernel_main\`.

### Fase 1 — Hello World & Serial Logging

**Stato: COMPLETATA**

Obiettivo: implementare i primi sistemi di output diagnostico.

Attività: driver VGA, driver seriale COM1, configurazione seriale 115200 8N1, funzioni di output e verifica dei messaggi su QEMU.

### Fase 2 — GDT, IDT & Eccezioni

**Stato: COMPLETATA**

Obiettivo: configurare le strutture fondamentali della CPU.

Attività: GDT flat, caricamento dei segmenti, IDT, stub Assembly, dispatcher delle eccezioni, dump dei registri e gestione diagnostica delle eccezioni.

### Fase 3 — Timer & Tastiera

**Stato: COMPLETATA**

Obiettivo: implementare interrupt hardware e interazione di base.

Attività: rimappatura PIC 8259, dispatcher IRQ, EOI, PIT a 100 Hz, contatore tick, driver tastiera PS/2, decodifica Scancode Set 1 e coda input non bloccante.

### Fase 4 — Gestione della Memoria

**Stato: IMPLEMENTATA**

Obiettivo: implementare la gestione della memoria fisica e virtuale.

Attività: parsing memory map Multiboot, PMM a bitmap, allocazione e liberazione frame, Page Directory, Page Tables, paging, mappatura dinamica, heap kernel, split e coalescing dei blocchi. Le verifiche devono coprire PMM, paging, heap e comportamento della memoria dopo l'attivazione del paging.

### Fase 5 — Multitasking & Syscall

**Stato: IMPLEMENTATA, DA CONSOLIDARE**

Obiettivo: introdurre la gestione dei task e la comunicazione tramite system call.

Attività presenti: strutture task, creazione thread, thread idle, scheduler di base, context switch Assembly, preemption PIT, yield, terminazione thread e interfaccia \`int 0x80\` con \`SYS_WRITE\`, \`SYS_GET_TICKS\`, \`SYS_YIELD\` e \`SYS_EXIT\`.

Verificato su QEMU: ingresso reale in Ring 3, syscall, yield/exit e fault di protezione. Da consolidare: test dei casi limite, lifecycle degli stack, validazione degli argomenti, preemption timer dedicata e gestione di più address space.

### Fase 6 — Storage, Filesystem & Shell

**STATO: IMPLEMENTATA, DA CONSOLIDARE**

Obiettivo: utilizzare storage e filesystem.

Attività presenti: driver ATA PIO, VFS, FAT16, lettura e scrittura di base, creazione e rimozione di file e directory, gestione cluster e shell interattiva.

Verifiche da mantenere: mount FAT16, rilevamento ATA, lettura file, navigazione directory, scrittura, rimozione e persistenza dei dati su immagine disco dopo il riavvio di QEMU.

Limitazioni: nomi FAT 8.3, supporto limitato ai nomi con spazi, shell in kernel space e assenza di FAT32.

### Fase 7 — Boot ISO GRUB & Hardware Reale

**STATO: ISO BIOS VERIFICATA SU QEMU; HARDWARE REALE DA VERIFICARE**

Obiettivo: rendere disponibile un'immagine ISO avviabile autonomamente.

Attività presenti: configurazione GRUB e Multiboot v1, generazione ISO con \`grub-mkrescue\`, verifica del kernel e avvio su QEMU.

Limitazioni: percorso BIOS/Legacy; UEFI puro non implementato; hardware reale non verificato.

### Fase 8 — Qualità, Stabilità & Funzionalità Avanzate

**STATO: IN CORSO**

Obiettivo: rendere il kernel più affidabile e preparare le funzionalità avanzate.

#### 8.1 Completamento Ring 3 — Priorità critica

**Stato: PERCORSO BASE IMPLEMENTATO E VERIFICATO SU QEMU; SUPPORTO SPERIMENTALE**

- Verificare GDT e segmenti utente.
- Correggere e verificare \`task_create_user()\`.
- Implementare correttamente stack utente e stack kernel per le transizioni di privilegio.
- Verificare il frame iniziale ripristinato dal context switch e il ritorno tramite \`iret\`.
- Avviare un task Ring 3 reale.
- Verificare le syscall da user space.
- Verificare che un task utente non possa accedere alla memoria kernel. **Verificato con page fault QEMU.**
- Verificare terminazione e rilascio delle risorse. **Verificati con syscall exit e confronto dei frame liberi.**

Il percorso assembly del self-test non è un loader di programmi generale; su i386 non-PAE non è disponibile il bit NX, quindi il codice è read-only ma la pagina stack non è non-eseguibile.

#### 8.2 Hardening delle System Call — Priorità alta

Il percorso `SYS_WRITE` valida intervallo completo, overflow, limite user/kernel e permessi USER su ogni pagina; il self-test Ring 3 prova puntatore kernel e ID syscall invalido. Rimangono da aggiungere casi cross-page e ulteriori test dei limiti.

#### 8.3 Consolidamento FAT16 e VFS — Priorità alta

- Verificare allocazione e liberazione cluster.
- Verificare coerenza delle copie FAT.
- Migliorare gestione errori ATA.
- Verificare persistenza e integrità dei dati.
- Testare directory e casi limite.
- Rafforzare i controlli sull'immagine disco.

#### 8.4 Miglioramento della shell — Priorità media

- Migliorare il parser degli argomenti e le virgolette.
- Migliorare gestione errori e cursore.
- Separare parsing ed esecuzione dei comandi.
- Valutare in futuro script, pipe e redirezione.

#### 8.5 Test automatici — Priorità alta

- **Implementato:** \`make test\` e \`make test-qemu\` verificano exit status QEMU, timeout, marcatori funzionali Ring 3 e PIT e assenza di errori/panic.
- **Verificato nel log QEMU committato:** PMM alloc/free, heap, syscall, protezione paging, TSS I/O, yield, exit, preemption PIT di due task kernel senza `yield()`, controllo di EBX e di una guardia sullo stack, terminazione/reaping di 12 worker e controlli di recupero heap/PMM.
- **Non ancora verificato:** preemption PIT di task Ring 3, stress prolungato, fairness su carichi più ampi e casi limite paging/syscall.
- Il report dell'agente registra tre esecuzioni positive dei target QEMU. Il log committato è una registrazione di quelle prove, non sostituisce una nuova esecuzione dopo modifiche future.

#### 8.6 Diagnostica — Priorità media

- Migliorare dump dei registri e stack trace.
- Centralizzare la gestione panic.
- Migliorare messaggi di errore e diagnostica COM1.
- Verificare i percorsi di panic con test dedicati.

## 3.2 Fase 8 — Qualità e stabilità

Ordine operativo consigliato:

| Ordine | Attività | Priorità |
|---|---|---|
| 1 | Estendere la preemption PIT ai task Ring 3 e testare più address space | Alta |
| 2 | Hardening syscall e test dei buffer cross-page | Alta |
| 3 | Consolidamento FAT16 e VFS | Alta |
| 4 | Correzione e ampliamento test automatici | Alta |
| 5 | Miglioramento shell | Media |
| 6 | Consolidamento panic e diagnostica | Media |

Una fase è completata soltanto quando il codice è implementato, compila senza warning o errori, i test pertinenti sono stati eseguiti e verificati, le limitazioni sono documentate e il README è aggiornato.

## 3.3 Istruzioni per gli AI Agents

Le seguenti regole sono obbligatorie per gli agenti che modificano il repository.

### Regola 1 — Ispezionare prima di modificare

Prima di intervenire, leggere il codice interessato e i relativi header, verificare dipendenze e API, consultare il Makefile e individuare i test pertinenti. Non creare una seconda implementazione di una funzionalità già esistente.

### Regola 2 — Rispettare l'architettura

Mantenere la separazione tra \`boot/\`, \`kernel/\`, \`drivers/\`, \`fs/\`, \`include/\` e \`tools/\`. Non spostare file o cambiare l'organizzazione senza una motivazione tecnica concreta e senza aggiornare tutti i riferimenti.

### Regola 3 — Non inventare funzionalità

Non dichiarare una funzionalità implementata soltanto perché esistono una funzione, una struttura o un header con il nome appropriato. Verificare il comportamento effettivo. Per esempio, \`task_create_user()\` non dimostra da sola il supporto a programmi isolati in Ring 3.

### Regola 4 — Preservare il codice esistente

Evitare refactoring non necessari, non eliminare funzionalità funzionanti, non sovrascrivere file senza averli letti e non modificare API senza verificare tutti gli utilizzatori. Ogni modifica deve avere uno scopo preciso.

### Regola 5 — Compilazione obbligatoria

Dopo le modifiche eseguire:

\`\`\`bash
make clean all
\`\`\`

La build deve terminare senza errori o warning e produrre il kernel atteso. Eseguire anche \`make image\` e \`make bios-iso\` quando le modifiche coinvolgono storage o boot.

### Regola 6 — Test obbligatori

Eseguire:

\`\`\`bash
make test
\`\`\`

Poi controllare \`build/test-results.log\`. Non considerare superato un test soltanto perché il comando è terminato: verificare marcatori positivi, messaggi di errore, timeout, output seriale e comportamento osservato. Un timeout intenzionale dovuto al loop \`hlt\` non deve essere confuso automaticamente con un crash.

### Regola 7 — Sicurezza e stabilità

Non eseguire test distruttivi sull'host. Utilizzare immagini disco dedicate e QEMU; non scrivere su dischi fisici o partizioni reali durante i test ordinari. Verificare indirizzi di memoria, limiti dei buffer e transizioni di privilegio.

### Regola 8 — Documentazione obbligatoria

Quando una funzionalità cambia, aggiornare questo README, lo stato della roadmap, le API e le limitazioni interessate. Registrare errori e proposte e aggiungere una voce al Log delle Attività. La documentazione deve descrivere il codice realmente presente.

## 3.4 Procedura obbligatoria di sviluppo

Ogni agente deve seguire questa procedura:

1. **Analisi:** individuare file, funzioni, dipendenze, problemi esistenti ed effetti collaterali.
2. **Pianificazione:** definire obiettivo, file coinvolti, criteri di completamento e test.
3. **Implementazione:** modificare il codice mantenendo modularità, compatibilità, leggibilità e gestione degli errori.
4. **Compilazione:** eseguire \`make clean all\`.
5. **Verifica:** eseguire i test pertinenti su QEMU e controllare i log.
6. **Documentazione:** aggiornare roadmap, errori, limitazioni e file di riferimento.
7. **Registrazione:** aggiungere una voce al Log delle Attività anche per risultati parziali o negativi.
8. **Report finale:** indicare modifiche, file interessati, problemi risolti, test eseguiti, esiti e attività residue.

---

# 4. Log delle Attività

Questa sezione rappresenta la cronologia operativa del progetto. **Ogni AI Agent deve aggiungere una nuova voce ogni volta che conclude un processo.** Non eliminare le registrazioni precedenti e non modificare retroattivamente gli esiti senza una nuova verifica.

| Data | Ora | Agente | Processo | Esito | Note |
|---|---|---|---|---|---|
| 2026-12-10 | 20:51 | ChatGPT | Revisione finale della documentazione Ring 3 | Completato | Allineati tabella componenti e Fase 5 alla verifica QEMU pubblicata; restano esplicitate le limitazioni e i test ancora necessari. |
| 2026-12-11 | 17:11 | Copilot SDK (AI assistant) | Verifica preemption PIT e stress scheduler | Completato su QEMU secondo il report dell'agente | Aggiunte metriche scheduler e test senza `yield()` con controllo tick, progressi, EBX/stack e tre cicli di worker con reaping e riuso. Il report registra `make all`, `make image`, `make bios-iso`, `make test` e `make test-qemu` superati e tre esecuzioni QEMU positive. Il test di preemption riguarda task kernel; la preemption Ring 3 resta da verificare. Il task idle è controllato come fallback pronto/in esecuzione. |
| 2026-12-11 | 17:35 | ChatGPT | Revisione statica repository e aggiornamento README | Completato | Riesaminati scheduler, PIT, IRQ, context switch, test QEMU e documentazione. Chiarita la distinzione tra preemption kernel già testata e preemption Ring 3 ancora aperta; annotati gli artefatti `build/` ancora tracciati. Non è stata eseguita una nuova build QEMU durante questa revisione. |
| 2026-12-10 | 20:40 | ChatGPT | Ristrutturazione e aggiornamento README | Completato | Documentazione riorganizzata e aggiornata sulla base dell'ispezione del repository e del confronto con la roadmap. |
| 2026-12-10 | 19:49 | Copilot SDK (AI assistant) | Analisi e prima correzione infrastruttura Ring 3 | Parziale | Modificati GDT/TSS, frame task utente, pagine utente, syscall permission checks e scheduler timer. Build `make clean all` verificata. `make test` eseguito su QEMU ma non superato: mancavano i marcatori positivi della suite e il task Ring 3 end-to-end non è stato dichiarato completo. |
| 2026-12-10 | 20:35 | Copilot SDK (AI assistant) | Isolamento Ring 3 e test end-to-end QEMU | Completato per il percorso sperimentale | Direct map kernel separata dall'heap, tabelle kernel condivise supervisor, frame utente dedicati, TSS/I/O, syscall e teardown verificati. `make clean all`, `make image`, `make bios-iso`, `make test` e `make test-qemu` superati; log seriale con exit status QEMU 33. Restano loader generale, NX, preemption test dedicato, edge case cross-page e consolidamento panic. |

### Template per nuove registrazioni

| Data | Ora | Agente | Processo | Esito | Note |
|---|---|---|---|---|---|
| YYYY-MM-DD | HH:MM | Nome agente | Descrizione processo | Completato / Parziale / Fallito | Dettagli, file e verifiche |

Regole:

- Utilizzare data e ora locali.
- Specificare il nome dell'agente.
- Descrivere il processo in modo comprensibile.
- Indicare chiaramente l'esito.
- Riportare i test eseguiti e i relativi risultati.
- Segnalare problemi e limitazioni.
- Non dichiarare superati test non verificati.

---

# 5. Errori e Proposte

Questa sezione raccoglie i problemi tecnici individuati e le modifiche proposte. Ogni problema deve essere verificato prima di essere dichiarato risolto.

## 5.1 Problemi individuati

### 1. Implementazione Ring 3 incompleta

**Gravità: CRITICA**

File coinvolti: \`kernel/task.c\`, \`kernel/switch.s\`, \`kernel/gdt.c\`, \`include/task.h\`.

**Stato: percorso base risolto e verificato su QEMU; supporto generale ancora limitato.**

La mappatura usa frame PMM dedicati per codice e stack; le pagine kernel restano supervisor in entrambe le tabelle paging, codice utente read-only e stack read/write. QEMU ha verificato l'ingresso tramite \`iret\`, syscall/yield/exit, page fault su memoria kernel, scrittura negata sul codice, I/O negato e recupero dei frame. Non sono presenti loader ELF, NX o test approfonditi multi-processo/preemption.

### 2. Validazione delle system call

**Gravità: ALTA**

File coinvolti: \`kernel/syscall.c\`, \`include/syscall.h\`, \`kernel/paging.c\`, \`kernel/task.c\`.

**Stato: controllo di SYS_WRITE verificato nel percorso Ring 3; casi limite da ampliare.**

I controlli verificano intervallo completo, overflow, limite user/kernel e pagine user mappate. Il test QEMU respinge il puntatore kernel e un ID syscall non valido. Restano test dedicati per buffer cross-page, lunghezze ai limiti e policy di accesso per syscall future.

### 3. Test automatici non sufficientemente rigorosi

**Gravità: ALTA**

File coinvolti: \`Makefile\`, \`tools/run-tests.sh\`, \`build/test-results.log\`.

**Stato: verificato per i test Ring 3, preemption PIT e stress del lifecycle.**

Lo script controlla l'exit status di QEMU, il timeout, i marcatori funzionali e l'assenza di panic/fallimenti; il kernel emette il marker finale soltanto dopo le asserzioni Ring 3 e PIT e il controllo della reclamazione delle risorse. Il log aggiornato è \`build/test-results.log\`.

Restano da ampliare i test paging e lifecycle e verificare la persistenza FAT16.

### 4. Gestione delle routine panic

**Gravità: ALTA**

File coinvolti: \`kernel/idt.c\`, \`kernel/panic.c\`, \`kernel/idt_panic_catch.c\`, \`Makefile\`.

Sono presenti più file che contengono implementazioni o gestione della funzione \`panic()\`; occorre verificare quali siano effettivamente compilati e centralizzare la responsabilità. Nel percorso diagnostico va inoltre verificato che i registri siano controllati prima di dereferenziare il puntatore, incluso il caso \`regs == NULL\).

**Proposta:** mantenere una sola implementazione attiva, verificare le dipendenze prima di rimuovere codice e aggiungere test per i diversi percorsi panic.

### 5. Limitazioni FAT16

**Gravità: MEDIA**

File coinvolti: \`fs/fat.c\`, \`fs/vfs.c\`, \`drivers/ata.c\`, \`tools/mkdisk.py\`.

Il supporto attuale è di base e utilizza nomi FAT 8.3. Non è presente il supporto completo ai Long File Names o a FAT32. L'immagine disco è configurata per il dispositivo IDE emulato previsto.

**Proposta:** rafforzare controlli sulle directory entry, coerenza delle copie FAT, gestione cluster, errori ATA e integrità dell'immagine disco. Valutare FAT32 in una fase successiva.

### 6. Limitazioni ATA

**Gravità: MEDIA**

File coinvolti: \`drivers/ata.c\`, \`drivers/ata.h\`.

Il driver implementa ATA PIO per il dispositivo previsto dalla configurazione. Non fornisce supporto generico ad AHCI, NVMe o USB Mass Storage.

**Proposta:** mantenere stabile il driver esistente e progettare successivamente un'interfaccia comune per dispositivi a blocchi.

### 7. Limitazioni della shell

**Gravità: MEDIA**

File coinvolti: \`kernel/shell.c\`, \`include/shell.h\`.

Il parsing degli argomenti è basilare, il supporto ai nomi con spazi è limitato e la shell opera in kernel space.

**Proposta:** migliorare il parser, separare parsing ed esecuzione, migliorare gli errori e valutare la migrazione in user space quando Ring 3 sarà stabile.

### 8. Struttura e manutenzione del codice

**Gravità: BASSA**

Alcuni file storici e configurazioni richiedono una verifica periodica. Gli artefatti generati presenti in \`build/\` devono essere distinti dai sorgenti.

**Proposta:** verificare i file non utilizzati prima di rimuoverli, valutare regole \`.gitignore\` per gli artefatti e mantenere coerente la struttura.

### 9. Supporto BIOS/UEFI

**Gravità: BASSA**

L'ISO attuale è verificata con BIOS/Legacy e Multiboot v1. Non è disponibile un percorso UEFI puro.

**Proposta:** valutare un secondo percorso di boot senza compromettere quello attuale.

## 5.2 Modifiche proposte

| Modifica | Obiettivo | Priorità |
|---|---|---|
| Correzione \`task_create_user()\` | Frame iniziale e task Ring 3 reale | Verificata su QEMU |
| Gestione stack utente | Frame dedicati e lifecycle | Verificata su QEMU |
| Isolamento delle pagine | Separare kernel e user space | Verificato su QEMU |
| Hardening syscall | Migliorare la sicurezza | Base verificata; edge case aperti |
| Correzione \`make test\` | Exit status e asserzioni end-to-end | Verificata su QEMU |
| Unificazione panic | Evitare implementazioni duplicate | Alta |
| Test FAT16 | Migliorare affidabilità | Alta |
| Miglioramento shell | Migliorare parsing e usabilità | Media |
| Supporto FAT32 | Ampliare il filesystem | Media |
| Nuovi driver storage | Ampliare compatibilità hardware | Bassa |
| Boot UEFI | Ampliare il supporto firmware | Bassa |

---

# 6. Idee

Questa sezione raccoglie idee e funzionalità che potrebbero essere implementate in GingerOS. Non rappresentano funzionalità già approvate o implementate. Prima di iniziare, verificare che le fondamenta del kernel siano sufficientemente stabili.

## 6.1 Debug & Diagnostica

- Panic screen più completo.
- Stack trace più affidabile.
- Registrazione degli errori e log strutturati.
- Debugger interno.
- Comando shell per testare le eccezioni.
- Diagnostica dettagliata degli interrupt.
- Dump delle informazioni sulla memoria.

## 6.2 Shell & Utility

- Comandi \`cp\`, \`mv\`, \`find\`, \`tree\` e \`date\`.
- Supporto a script.
- Pipe e redirezione standard input/output.
- Cronologia dei comandi.
- Autocompletamento.

## 6.3 Filesystem

- Supporto FAT32 e Long File Names.
- Miglioramento della gestione degli errori.
- Buffer cache e page cache.
- Supporto a filesystem aggiuntivi.
- VFS più completo.
- Controllo dell'integrità dei dati.

## 6.4 Networking

Possibile sviluppo progressivo di uno stack di rete:

- Driver Ethernet.
- Link Layer.
- ARP.
- IPv4.
- ICMP e comando \`ping\`.
- UDP.
- TCP.
- Socket Layer.

## 6.5 Grafica

- Supporto framebuffer.
- Console grafica e font bitmap.
- Gestione colori e rendering 2D.
- Finestre.
- Window Manager.
- Compositor minimale.

La grafica va affrontata dopo aver consolidato kernel e driver fondamentali.

## 6.6 Sicurezza

- Isolamento Ring 3.
- Protezione della memoria.
- Gestione dei permessi.
- Separazione tra processi.
- Gestione sicura delle syscall.
- IPC.
- Mutex, semaphore e spinlock.
- Controllo degli accessi alle risorse.

## 6.7 Multitasking avanzato

- Scheduler con priorità.
- Processi separati dai thread.
- Sincronizzazione.
- IPC e pipe.
- Shared memory.
- Gestione dei segnali.
- Terminazione controllata dei processi.

## 6.8 User Space

Dopo aver completato e verificato Ring 3:

- Primo programma utente.
- ABI stabile.
- Runtime minimale.
- Ambiente di esecuzione.
- Shell in user space.
- Valutazione di una libc minimale.
- Processo \`init\` (PID 1).

## 6.9 Boot e compatibilità hardware

- Supporto UEFI.
- Bootloader alternativo.
- Driver AHCI.
- Supporto USB.
- Driver storage aggiuntivi.
- Miglioramento del rilevamento hardware.
- Gestione delle informazioni ACPI.

## 6.10 Qualità del codice e testing

- Unit test.
- Integration test.
- Test automatici su QEMU.
- Test di regressione.
- Verifica dei casi limite.
- Analisi statica.
- Miglioramento della gestione degli errori.
- Documentazione delle API.
- CI tramite GitHub Actions.

---

**Regola conclusiva:** GingerOS deve evolversi attraverso implementazioni progressive, verificabili e documentate. La priorità è mantenere un kernel funzionante e stabile prima di aggiungere funzionalità avanzate. Ogni AI Agent è responsabile della correttezza delle proprie modifiche e dell'aggiornamento della documentazione.
