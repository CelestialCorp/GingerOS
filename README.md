# GingerOS

GingerOS è un sistema operativo sperimentale x86 a 32 bit (i386), sviluppato da zero principalmente in C freestanding e Assembly. Il progetto ha finalità didattiche: esplora boot, gestione della memoria, interrupt, multitasking, syscall, storage e filesystem.

> **Stato documentazione:** 10 dicembre 2026. Le verifiche descritte si riferiscono all'ambiente QEMU, salvo dove indicato diversamente.

## Stato attuale

| Componente | Stato |
| --- | --- |
| Boot BIOS tramite GRUB e Multiboot v1 | Verificato su QEMU |
| Output VGA e log seriali COM1 | Implementato |
| GDT, IDT, eccezioni e PIC | Implementati |
| PIT a 100 Hz e tastiera PS/2 | Implementati |
| PMM, paging e heap kernel | Implementati e testati su QEMU |
| Scheduler e context switch | Implementati |
| System call tramite `int 0x80` | Implementate; controlli sugli argomenti presenti |
| Driver ATA PIO | Implementato per il dispositivo IDE previsto dalla configurazione |
| VFS e FAT16 | Lettura e scrittura di base implementate |
| Shell interattiva | Disponibile in kernel space |
| Esecuzione effettiva di programmi in ring 3 | Da completare |
| Avvio su hardware fisico | Non ancora verificato |

## Funzionalità

### Kernel e architettura

- Kernel ELF32 per architettura i386, compilato in modalità freestanding.
- Boot tramite GRUB con protocollo Multiboot v1.
- GDT con segmenti kernel e descrittori predisposti per il livello utente.
- IDT, gestione delle eccezioni CPU e interrupt hardware.
- Routine `panic()` con informazioni diagnostiche, registri e stack trace su VGA e COM1.
- PIC 8259 rimappato e PIT configurato a 100 Hz.
- Driver tastiera PS/2 con gestione degli scancode.

### Memoria e multitasking

- Parsing della memory map Multiboot.
- Physical Memory Manager (PMM) basato su bitmap.
- Paging e mappatura dinamica delle pagine.
- Heap kernel con gestione delle allocazioni e coalescing.
- Scheduler con thread kernel, preemption tramite PIT e cessione cooperativa.
- Context switch implementato in Assembly.

### System call e protezioni

L'interfaccia syscall usa l'interrupt software `int 0x80`. Sono presenti le chiamate:

- `SYS_WRITE`
- `SYS_GET_TICKS`
- `SYS_YIELD`
- `SYS_EXIT`

Il dispatcher include controlli sugli indirizzi e sugli intervalli dei buffer, sui limiti dello spazio utente e su alcuni casi non validi.

La GDT contiene descrittori user e l'API `task_create_user()` prepara un frame di ritorno tramite `iret`. **Questo non significa che GingerOS esegua già programmi utente isolati:** l'attivazione e la verifica completa di un task in ring 3 restano attività da completare.

### Storage, filesystem e shell

- Driver ATA PIO.
- VFS con filesystem FAT16.
- Supporto di base alla lettura e alla scrittura, creazione di file e directory e rimozione.
- Allocazione e liberazione dei cluster e aggiornamento delle directory entry.
- Immagine disco di test FAT16 generata dagli strumenti del progetto.

La shell è eseguita in kernel space. Tra i comandi disponibili sono documentati:

`help`, `clear`, `meminfo`, `ps`, `ls`, `cd`, `pwd`, `cat`, `touch`, `mkdir`, `rm`, `write` ed `echo`.

Il supporto ai nomi FAT è attualmente limitato al formato 8.3; non è disponibile il supporto completo ai Long File Names.

## Struttura del repository

La struttura principale del progetto è organizzata alla radice:

```text
.
├── boot/       # Bootstrap e codice di avvio
├── drivers/    # Driver hardware
├── fs/         # VFS, FAT e shell
├── include/    # Header condivisi
├── kernel/     # Kernel, memoria, task, interrupt e syscall
├── tools/      # Script di supporto e test
├── Makefile
└── linker.ld
```

Gli artefatti di compilazione e le immagini generate sono collocati nella directory `build/`.

## Requisiti

Ambiente di sviluppo previsto:

- GCC con supporto alla compilazione x86 a 32 bit.
- NASM.
- GNU binutils (`ld`).
- GNU Make.
- QEMU per l'esecuzione e i test.
- GRUB e `xorriso` per generare l'ISO BIOS.

I nomi dei pacchetti e la procedura di installazione dipendono dalla distribuzione Linux utilizzata.

## Compilazione ed esecuzione

Dalla directory principale del repository:

```bash
# Compila il kernel
make clean all

# Genera l'immagine disco FAT16
make image

# Genera l'ISO avviabile BIOS
make bios-iso

# Esegue il kernel su QEMU
make run

# Esegue l'ISO su QEMU
make run-iso

# Esegue i test
make test

# Avvia la configurazione di debug
make debug

# Rimuove gli artefatti generati
make clean
```

Per eseguire in sequenza una build completa e generare entrambi gli artefatti:

```bash
make clean all image bios-iso
```

Per controllare che il kernel sia riconosciuto come Multiboot:

```bash
grub-file --is-x86-multiboot build/kernel.elf
```

## Test e debug

Il progetto include test e verifiche su QEMU per i componenti principali, tra cui memoria, paging, heap, scheduler, syscall, filesystem e avvio dell'ISO.

`make test` utilizza lo script `tools/run-tests.sh` e controlla marcatori nell'output seriale. È uno **smoke/integration test**, non una suite completa di unit test né una dimostrazione formale dell'assenza di bug.

Per il debug a basso livello è possibile utilizzare QEMU con GDB, verificando registri CPU, stack, paging e percorsi come il context switch e il dispatcher delle syscall. I log seriali su COM1 sono il riferimento principale per le verifiche automatizzate.

## Limiti conosciuti

- Target attuale: x86 a 32 bit (i386).
- Avvio ISO verificato in modalità BIOS/Legacy con GRUB e Multiboot v1; UEFI puro non è supportato.
- Storage basato sul percorso ATA PIO previsto dal progetto; non sono implementati driver generici AHCI, NVMe o USB mass storage.
- L'immagine FAT16 di test è configurata per il dispositivo IDE emulato in QEMU; non equivale al supporto di dischi o partizioni fisiche generiche.
- La shell opera in kernel space.
- L'infrastruttura ring 3 è parziale: l'esecuzione isolata di programmi utente deve ancora essere completata e testata.
- L'avvio su hardware reale non è ancora stato verificato.

## Roadmap

1. **Completare ring 3:** avviare un task utente reale e verificare il passaggio controllato alle syscall.
2. **Rafforzare l'isolamento:** verificare le mappature delle pagine utente, i confini di memoria e il ciclo di vita degli stack.
3. **Ampliare i test:** aggiungere casi per errori, eccezioni, syscall e persistenza FAT16.
4. **Consolidare filesystem e shell:** migliorare la gestione degli errori, i casi limite e il supporto ai nomi.
5. **Ampliare il supporto hardware:** valutare nuovi controller e dispositivi dopo aver stabilizzato la base.
6. **Esplorare rete e grafica:** introdurre gradualmente driver e servizi aggiuntivi.

## Contributi

Per contribuire, apri una issue o una pull request nel repository [CelestialCorp/GingerOS](https://github.com/CelestialCorp/GingerOS). Per modifiche al kernel, includi quando possibile i passaggi di build e le verifiche eseguite su QEMU.
