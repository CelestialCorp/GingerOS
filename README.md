# GingerOS

**GingerOS** è un sistema operativo sperimentale per architettura **x86 a 32 bit (i386)**, sviluppato come progetto indipendente per studiare e realizzare progressivamente i componenti fondamentali di un sistema operativo.

Il kernel è scritto principalmente in **C freestanding** e **Assembly NASM**. Il progetto utilizza GRUB/Multiboot v1 per il boot e QEMU per lo sviluppo e le verifiche. L'obiettivo è mantenere il codice del sistema separato da bootloader, toolchain e strumenti esterni: queste dipendenze di sviluppo e avvio sono dichiarate esplicitamente in questa documentazione.

> **Stato:** sviluppo sperimentale, non destinato all'uso quotidiano.
> **Architettura:** i386, 32-bit, protected mode.
> **Boot:** GRUB / Multiboot v1, BIOS/Legacy.
> **Linguaggi:** C freestanding e Assembly NASM; Python 3 e shell POSIX per gli strumenti.
> **Ambiente di verifica previsto:** QEMU.

---

## Indice

- [Panoramica](#panoramica)
- [Stato attuale](#stato-attuale)
- [Prova rapida in QEMU](#prova-rapida-in-qemu)
- [Architettura](#architettura)
- [Funzionalità e stato](#funzionalità-e-stato)
- [Requisiti](#requisiti)
- [Build ed esecuzione](#build-ed-esecuzione)
- [Test e debugging](#test-e-debugging)
- [Struttura della repository](#struttura-della-repository)
- [Roadmap](#roadmap)
- [Piano operativo v0.1](docs/PROJECT_PLAN.md)
- [Contribuire](#contribuire)
- [Licenza](#licenza)
- [Sviluppo assistito da AI](#sviluppo-assistito-da-ai)

## Panoramica

GingerOS è un kernel monolitico sperimentale. Il repository contiene il bootstrap, il kernel, alcuni driver, un Virtual File System (VFS), un'implementazione di base di FAT16, una shell in kernel space e strumenti per generare immagini di test.

Il progetto si concentra sui seguenti argomenti:

- inizializzazione della CPU, segmentazione, eccezioni e interrupt;
- gestione della memoria fisica e virtuale e allocazione dinamica;
- task, context switch, scheduling e system call;
- accesso a dispositivi IDE emulati, input da tastiera e output VGA/seriale;
- filesystem e interfaccia a riga di comando;
- test ripetibili in ambiente virtualizzato.

Il codice è in evoluzione. La presenza di un modulo non implica che ogni sua funzionalità sia completa, sicura o verificata su hardware fisico. La tabella [Funzionalità e stato](#funzionalità-e-stato) distingue implementazione e copertura dei test.

## Stato attuale

GingerOS è **avviabile e verificato in QEMU**, ma resta un progetto sperimentale. La pipeline GitHub Actions disponibile esegue:

- compilazione del kernel e generazione della ISO BIOS;
- self-test del kernel in QEMU;
- test FAT16/VFS, compresi controlli di persistenza su riavvii controllati;
- test end-to-end della tastiera PS/2 e dell'input della shell.

L'ultima verifica post-merge documentata (16 dicembre 2026) ha superato tutti questi passaggi con QEMU TCG. Questo risultato non equivale a una certificazione del kernel, non copre ogni caso limite e non dimostra il funzionamento su hardware fisico.

**Cosa puoi provare già adesso:** avvio del kernel, output VGA/seriale, shell, tastiera PS/2 emulata e operazioni FAT16 sul disco virtuale. L'esecuzione di programmi ELF generici da Ring 3 non è ancora disponibile: i test userspace utilizzano payload Assembly inclusi nel progetto.

## Prova rapida in QEMU

Se hai già installato i requisiti elencati nella sezione [Requisiti](#requisiti), puoi compilare e avviare GingerOS con:

```bash
git clone https://github.com/CelestialCorp/GingerOS.git
cd GingerOS
make clean all
make image
make run
```

Questo avvia il kernel direttamente e collega un disco FAT16 virtuale. Per provare il percorso di avvio BIOS tramite GRUB, usa invece:

```bash
make bios-iso
make run-iso
```

La ISO generata è `build/myos-bios.iso`; l'immagine disco è `build/disk.img`. Entrambe sono artefatti locali generati e non vengono aggiunti automaticamente alla repository. Per eseguire le verifiche automatiche:

```bash
make test
make test-fs
make test-keyboard
```

Per interrompere una sessione QEMU, chiudi la finestra dell'emulatore oppure interrompi il processo dal terminale da cui è stato avviato. Esegui i test soltanto sulle immagini virtuali create dagli script del progetto, non su dischi o partizioni reali.


## Architettura

Il percorso di avvio e i principali sottosistemi sono organizzati come segue:

```text
Firmware BIOS / Legacy
        |
        v
GRUB (Multiboot v1)
        |
        v
boot/boot.s  --->  linker.ld  --->  kernel_main()
                              |
                              v
              +---------------+----------------+
              | GDT / IDT / PIC / IRQ           |
              | PMM / Paging / Kernel Heap     |
              | PIT / Scheduler / System Calls |
              +---------------+----------------+
                              |
             +----------------+----------------+
             |                |                |
             v                v                v
          Drivers          VFS / FAT16        Shell
      ATA / PS/2 / VGA      storage          kernel space
      COM1 / PIT
```

### Boot e inizializzazione

`boot/boot.s` contiene l'header Multiboot v1, lo stack iniziale di 16 KiB e il simbolo `_start`. Il bootstrap passa a `kernel_main` le informazioni Multiboot ricevute da GRUB. `linker.ld` posiziona il kernel a 1 MiB. `boot/grub/grub.cfg` carica `kernel.elf` con il comando `multiboot`.

Il percorso presente è **BIOS/Legacy**. Un bootloader UEFI autonomo non è incluso.

### CPU, interrupt e memoria

- **GDT/TSS:** segmenti kernel Ring 0 e user Ring 3, più un Task State Segment per lo stack kernel al cambio di privilegio.
- **IDT:** eccezioni CPU, IRQ e gate per la system call software `int 0x80`.
- **PIC 8259:** rimappatura degli interrupt hardware sui vettori `0x20` e `0x28`.
- **PMM:** allocatore di frame fisici basato su bitmap e memory map Multiboot.
- **Paging:** page directory e page table, mappatura diretta della memoria fisica, recursive mapping e mapping separati per i test user.
- **Kernel heap:** allocazione dinamica tramite `kmalloc()`, `kzalloc()` e `kfree()`, con split e coalescing dei blocchi.

### Scheduling e system call

Lo scheduler round-robin gestisce task kernel e task Ring 3 sperimentali. Il PIT richiede la rischedulazione attraverso IRQ0; il cambio di contesto è completato dal codice Assembly in `kernel/switch.s`.

Quando IRQ0 interrompe codice in Ring 3, la CPU usa `TSS.esp0` per passare allo stack kernel del task e salva sullo stack il frame necessario al ritorno (`SS`, `ESP`, `EFLAGS`, `CS`, `EIP`). Lo stub IRQ salva inoltre registri generali e segment selector. Il dispatcher invia l'EOI, il tick PIT richiede la rischedulazione e lo scheduler, se trova un altro task pronto, salva lo stack kernel corrente, aggiorna `TSS.esp0` e carica il CR3 del task successivo. Il task sospeso riprende dallo stesso stack IRQ e ritorna al proprio contesto con `iret`. Lo stack kernel e il frame di ritorno restano quindi distinti per task; il cambio di address space non sostituisce la validazione delle pagine utente.

Il contatore globale `user_timer_preemptions` conta i cambi PIT da tutti i task Ring 3. Per le verifiche che richiedono attribuzione, il monitor registra i task per ID con `task_watch_user_timer_stats()` e legge `task_get_user_timer_stats()`: il registro statico, indipendente dagli slot dello scheduler, conserva conteggio e stato di uscita anche dopo il reaping. La statistica individuale avanza solo quando una richiesta PIT viene gestita dal percorso di scheduling da interrupt e il task osservato viene effettivamente sospeso. Il monitor rilascia i record con `task_unwatch_user_timer_stats()` dopo la verifica. La registrazione non alloca memoria dinamica e non impedisce il riuso degli slot; sono disponibili al massimo `MAX_TASKS` osservazioni simultanee.

Nel self-test vengono osservati per ID tutti e sei i task Ring 3. Il monitor verifica che Task A e Task B abbiano ciascuno almeno una preemption PIT, che tutti e sei abbiano raggiunto `SYS_EXIT` e siano stati reaped, che il totale dei sei contatori individuali coincida con il delta di `user_timer_preemptions` e che i frame PMM siano stati recuperati. I payload A/B completano il carico e stampano i marker di successo solo dopo aver verificato i registri. Questa copertura dimostra il percorso nell'emulatore, non costituisce una verifica su hardware fisico.

L'interfaccia `int 0x80` utilizza `EAX` per il numero della system call e `EBX`, `ECX` ed `EDX` per gli argomenti. Le chiamate implementate sono:

| Identificatore | Funzione |
|---|---|
| `SYS_WRITE` | Scrive testo su VGA e seriale |
| `SYS_YIELD` | Cede volontariamente la CPU |
| `SYS_GET_TICKS` | Restituisce il contatore del PIT |
| `SYS_EXIT` | Termina il task corrente |

Il supporto Ring 3 è sperimentale: i test avviano piccoli payload Assembly inclusi nel repository e la suite QEMU dimostra la preemption PIT con due task senza `SYS_YIELD`. Non è presente un loader ELF per programmi generici.

### Driver, storage e shell

- **VGA:** output testuale 80×25.
- **Seriale:** COM1 configurata a 115200 baud, 8N1.
- **Tastiera:** inizializzazione del controller i8042, abilitazione della porta PS/2, traduzione Scancode Set 1, gestione ACK/RESEND, IRQ1 e buffer non bloccante. La mappatura caratteri attuale è US QWERTY; Shift e Caps Lock sono gestiti, mentre i tasti estesi (frecce, navigazione e tastierino esteso) sono ignorati.
- **PIT:** timer programmabile, configurato a 100 Hz dall'inizializzazione del kernel.
- **ATA:** accesso PIO al dispositivo IDE primary master, con indirizzamento LBA28.
- **VFS:** apertura, lettura, scrittura, seek, truncation esplicita, elenco, creazione e rimozione. L'elenco distingue fine directory ed errore del filesystem.
- **FAT16:** lettura e scrittura di file, catene multi-cluster anche non contigue, directory annidate, unlink e nomi 8.3. Le modifiche aggiornano entrambe le copie FAT; l'allocatore controlla i limiti e rifiuta catene interrotte o cicliche.
- **Shell:** eseguita in kernel space e collegata al VFS.

Le letture e scritture FAT16 operano settore per settore e preservano i byte non interessati con read-modify-write. `vfs_seek()` permette accessi a offset; i buchi creati scrivendo oltre EOF vengono azzerati. `O_TRUNC` tronca in apertura in scrittura solo dopo aver riservato uno slot libero nella tabella VFS; uno slot riservato non viene pubblicato come descriptor finché l'apertura non è completa. Una normale sovrascrittura non riduce implicitamente il file.

`fat_unlink()` convalida la catena e i riferimenti alle directory prima di modificarla, rifiuta catene condivise con altri file e libera le entry FAT prima di marcare eliminata la directory entry. Gli aggiornamenti leggono entrambe le copie FAT e provano a ripristinare i dati precedenti se una scrittura fallisce; anche un errore di rollback viene riportato come fallimento. Errori ATA, FAT e `readdir` vengono riportati al VFS; i comandi shell di scrittura segnalano gli errori invece di ignorare i risultati. La suite QEMU `make test-fs` controlla contenuti, directory entry e catene FAT dopo tre avvii con la stessa immagine.

Queste garanzie non rendono FAT16 crash-safe: non sono implementati journaling, scritture atomiche multi-settore o recovery dopo spegnimento improvviso. La verifica di persistenza documentata riguarda riavvii controllati di QEMU.

## Funzionalità e stato

Gli stati descrivono ciò che è presente nel codice e ciò che la suite QEMU è predisposta a verificare; non costituiscono una certificazione di completezza o compatibilità hardware.

| Componente | Stato | Note |
|---|---|---|
| Bootstrap x86 / GRUB / Multiboot v1 | ✅ Implementato | Percorso BIOS/Legacy |
| GDT, TSS, IDT ed eccezioni | ✅ Implementato | Include i segmenti Ring 3 |
| PIC e dispatcher IRQ | ✅ Implementato | PIC 8259 |
| PIT | ✅ Implementato | IRQ0; frequenza iniziale 100 Hz |
| VGA e COM1 | ✅ Implementato | Output testuale e diagnostica seriale |
| Tastiera PS/2 | 🚧 Implementata (base) | Inizializzazione i8042, IRQ1, Set 1, Shift/Caps Lock e buffer; layout US, tasti estesi non gestiti |
| PMM, paging e heap | 🚧 Implementati | Test di base presenti; edge case da ampliare |
| Scheduler e context switch kernel | 🚧 Implementati | Preemption PIT kernel e Ring 3 verificata nella suite QEMU |
| Ring 3 e system call | 🚧 Sperimentale | Syscall, yield, exit, fault di protezione e preemption PIT testati; niente loader ELF generale |
| ATA PIO | 🚧 Implementato per target previsto | Primary master IDE, LBA28 |
| VFS e FAT16 | 🚧 Implementati e verificati in QEMU | Lettura/scrittura, truncation, seek, catene multi-cluster, directory annidate, unlink, volume pieno e verifiche su tre avvii; niente journaling |
| Shell | 🚧 Implementata | Kernel space, parser semplice |
| FAT32 | ⬜ Pianificato | Non presente |
| Networking | ⬜ Pianificato | Non presente |
| Interfaccia grafica | ⬜ Pianificato | Non presente |
| Boot UEFI puro | ⬜ Pianificato | Non presente |
| Supporto hardware fisico | ⬜ Da verificare | Le verifiche documentate sono orientate a QEMU |

**Limitazioni tecniche note**

- Il paging attuale è i386 non-PAE: non offre il bit NX per marcare lo stack utente come non eseguibile.
- Il codice Ring 3 è un'infrastruttura sperimentale e non include un loader ELF o un ambiente userspace generale.
- La preemption Ring 3 è verificata con payload Assembly controllati in QEMU; il test non copre hardware fisico, carichi userspace generici o tutti i possibili interleaving di interrupt e system call.
- Il driver PS/2 usa il controller i8042 legacy e la IRQ1; la mappatura caratteri è US QWERTY. Non sono ancora supportati layout configurabili (ad esempio italiano), tasti estesi come frecce e tasti multimediali, né tastiere USB senza emulazione PS/2. La suite `make test-keyboard` avvia QEMU con monitor locale, invia una riga alla shell tramite la tastiera emulata e verifica l'output seriale, includendo il controllo di Backspace. Il test copre il percorso end-to-end nell'emulatore, ma non sostituisce le prove con tastiere e controller fisici.
- Il driver ATA è limitato al percorso PIO LBA28 per il dispositivo IDE primary master previsto; non sono implementati AHCI o DMA.
- FAT16 supporta nomi 8.3; non sono presenti FAT32 e Long File Names. Le scritture non sono transazionali: rollback di errori ATA è tentato dove possibile, ma un guasto hardware, una scrittura parziale o un'interruzione durante l'aggiornamento o il rollback possono lasciare dati o metadati parzialmente aggiornati. Non è promessa la consistenza dopo un crash o un power loss.
- `fat_unlink()` rifiuta catene malformate o condivise e tenta il rollback delle entry FAT e della directory entry se una scrittura fallisce. La verifica della proprietà dei cluster richiede la scansione delle directory raggiungibili; non è un controllo di consistenza completo del volume e non sostituisce `fsck`.
- Il rollback della directory entry conserva ora una copia dell'intero settore da 512 byte prima della modifica. Poiché il driver ATA scrive settori interi, salvare soltanto i 32 byte della entry avrebbe potuto corrompere le entry adiacenti durante un ripristino.
- `vfs_open()` riserva uno slot prima di risolvere il percorso e invocare `O_TRUNC`; la tabella non espone lo slot come descriptor finché il nodo non è pronto. Il caso di esaurimento descriptor è coperto dalla suite filesystem.
- Il filesystem non implementa cache, journaling o locking per accessi concorrenti; i test controllano le operazioni sequenziali sul singolo task di test.
- La persistenza e l'esaurimento dello spazio sono verificati con un'immagine FAT16 virtuale e QEMU, non con hardware fisico o dischi host.
- La shell opera in kernel space e il parsing degli argomenti è essenziale.

## Requisiti

### Toolchain di compilazione

| Strumento | Necessità | Utilizzo |
|---|---|---|
| GNU Make | Obbligatorio | Esegue i target del `Makefile` |
| GCC con supporto `-m32` | Obbligatorio | Compilazione C freestanding per i386 |
| GNU `ld` con emulazione `elf_i386` | Obbligatorio | Linking del kernel ELF32 |
| NASM | Obbligatorio | Assemblaggio in formato ELF32 |
| Python 3 | Obbligatorio per `make image` e test | Genera l'immagine disco FAT16 |
| QEMU `qemu-system-i386` | Esecuzione e test | Emulazione della macchina x86 |
| GRUB `grub-mkrescue` | Generazione ISO | Crea la ISO BIOS con GRUB |
| `xorriso` | Normalmente richiesto da `grub-mkrescue` | Backend per la creazione dell'immagine ISO |
| `mtools` | Richiesto dall'ambiente GRUB usato dalla CI | Fornisce `mformat`, invocato da `grub-mkrescue` per preparare la ISO |
| GDB | Opzionale | Debugging remoto con QEMU |
| `timeout`, `grep`, shell POSIX | Test | Utilità utilizzate da `tools/run-tests.sh` |

Le versioni e i nomi dei pacchetti dipendono dalla distribuzione Linux. Il repository non include una toolchain precompilata né un environment containerizzato. Verificare che il proprio GCC accetti `-m32` e che `ld` supporti `elf_i386`.

### Dipendenze e indipendenza del codice

Il kernel viene compilato con `-ffreestanding` e collegato con `-nostdlib`; il `Makefile` non collega una libc o una codebase di sistema operativo esterna. Sono comunque necessarie toolchain e utility esterne per assemblare, compilare, collegare, avviare e testare il progetto.

GRUB è una dipendenza esplicita del percorso di boot attuale. QEMU è un ambiente di emulazione/test, non una dipendenza del kernel in esecuzione su una macchina compatibile.

## Build ed esecuzione

I comandi seguenti corrispondono ai target definiti nel `Makefile`. Eseguirli dalla directory principale del repository.

### 1. Clonare il repository

```bash
git clone https://github.com/CelestialCorp/GingerOS.git
cd GingerOS
```

Il branch predefinito attuale è `master`.

### 2. Compilare il kernel

```bash
make clean all
```

Output principale: `build/kernel.elf`.

Il compilatore utilizza opzioni come `-m32`, `-ffreestanding`, `-fno-pie`, `-O2`, `-Wall`, `-Wextra` e `-Werror`. NASM genera oggetti ELF32 e GNU `ld` crea il kernel con emulazione `elf_i386` e lo script `linker.ld`.

Per i sorgenti C, il Makefile abilita `-MMD -MP` e include i file `.d` generati accanto agli oggetti. Le modifiche agli header inclusi causano così la ricompilazione automatica dei sorgenti dipendenti, senza dover eseguire `make clean`.

### 3. Generare l'immagine disco FAT16

```bash
make image
```

Output: `build/disk.img`. Lo script `tools/mkdisk.py` crea un'immagine raw da 16 MiB con una struttura FAT16 e file di esempio per i test della shell.

### 4. Generare la ISO BIOS

```bash
make bios-iso
```

Output: `build/myos-bios.iso`. Il target utilizza `grub-mkrescue` e `boot/grub/grub.cfg`.

### 5. Avviare il kernel direttamente in QEMU

```bash
make run
```

Questo target avvia `build/kernel.elf` e collega `build/disk.img` come dispositivo IDE emulato, con la seriale collegata allo standard output.

### 6. Avviare tramite ISO GRUB

```bash
make run-iso
```

Questo target avvia la ISO BIOS generata e collega la stessa immagine disco come unità IDE emulata. La configurazione QEMU di questo target assegna 128 MiB di RAM.

### Pulizia

```bash
make clean
```

Rimuove la directory generata `build/`. Non elimina sorgenti o configurazioni. La directory `build/` è esclusa dal versionamento tramite `.gitignore` e viene ricreata dai target Makefile.

## Test e debugging

### CI automatica GitHub Actions

La repository include il workflow `.github/workflows/qemu-ci.yml`. A ogni push su qualsiasi branch, a ogni pull request e su avvio manuale, GitHub Actions crea un runner Ubuntu temporaneo e:

1. installa GCC multilib, NASM, Make, Python 3, QEMU, GRUB, xorriso e mtools (necessario per `mformat` durante la generazione ISO);
2. esegue `make clean`, `make all` e `make bios-iso`;
3. esegue `make test` in QEMU;
4. esegue `make test-fs` in QEMU;
5. esegue `make test-keyboard` in QEMU, inviando input alla shell tramite il monitor QEMU e verificando anche Backspace;
6. pubblica i log come artifact del workflow, anche quando un test fallisce (se i file sono stati generati).

Il workflow usa QEMU senza accelerazione hardware (emulazione TCG), quindi non richiede KVM. I risultati si consultano nella scheda **Actions** della repository, aprendo la singola esecuzione. Gli artifact dei log sono conservati per 14 giorni.

La CI verifica build e test automatici: non sostituisce la revisione del codice, non prova GingerOS su hardware fisico e non garantisce la correttezza di funzionalità prive di test.

### Test automatici QEMU


Eseguire:

```bash
make test
```

oppure, come alias:

```bash
make test-qemu
```

Il target richiama `tools/run-tests.sh`, che avvia QEMU con l'argomento Multiboot `ring3-selftest`, un timeout di 60 secondi, output grafico disabilitato, seriale su stdout e dispositivo `isa-debug-exit`.

Gli script di test non passano `-no-shutdown` a QEMU: il dispositivo `isa-debug-exit` richiede che l'evento di uscita del guest termini il processo QEMU. Con `-no-shutdown`, QEMU resta aperto anche dopo il marker `[TEST] ALL PASS` e il runner scade per timeout, segnalando erroneamente un fallimento.

Lo script controlla l'exit status atteso di QEMU (`33`), la presenza dei marker di successo e l'assenza di marker di panic/fallimento. Tra le verifiche richieste dal codice ci sono:

- allocazione e rilascio PMM e test dell'heap;
- syscall Ring 3, validazione dei buffer e ID syscall non valido;
- fault per accesso utente alla memoria kernel, scrittura sulla pagina codice utente e I/O da Ring 3;
- yield, exit e recupero dei frame dei task utente;
- due task Ring 3 distinti eseguono ciascuno 50 milioni di iterazioni Assembly senza `SYS_YIELD`, controllano una guardia in `ESI` e il contatore esatto in `EDI`, stampano marker seriali separati e terminano;
- il monitor controlla per ID i conteggi PIT dei sei task Ring 3, richiede almeno una preemption ciascuno per Task A e Task B, verifica l'uscita e il reaping di tutti e sei, la corrispondenza tra somma individuale e totale globale e il recupero dei frame;
- interrupt PIT e preemption di due task kernel che non chiamano `yield()`;
- preservazione di un valore in EBX e di una guardia sullo stack durante il context switch;
- terminazione e reaping di 12 worker kernel in tre gruppi, con controlli sulle risorse heap/PMM.

Il log viene scritto in `build/test-results.log` e non è versionato. Il runner richiede i marker di successo dei payload, `[RING3-SCHED] Task A timer preemptions verified: ...`, `[RING3-SCHED] Task B timer preemptions verified: ...` e `[SCHED] Ring 3 PIT preemption verified`, oltre ai marker preesistenti. Verifica anche l'exit status di QEMU, `[TEST] ALL PASS` e rifiuta marker di fallimento o panic.

Tre esecuzioni QEMU indipendenti di `make test` svolte nel precedente ciclo di verifica hanno terminato con exit status `33`, entrambi i marker individuali, somma dei sei contatori uguale al totale globale e `[TEST] ALL PASS`:

| Esecuzione | Task A | Task B | Totale globale |
|---|---:|---:|---:|
| `make test` 1 | `0x00000007` | `0x00000008` | `0x0000000F` |
| `make test` 2 | `0x00000006` | `0x00000007` | `0x0000000D` |
| `make test` 3 | `0x00000007` | `0x00000007` | `0x0000000E` |

Nella verifica di questa revisione, `make clean`, `make all`, `make test` e `make test-fs` sono riusciti. La compilazione si è conclusa senza warning con `-Wall -Wextra -Werror`. `make test` ha terminato QEMU con exit status `33` e `[TEST] ALL PASS`; Task A ha registrato `0x00000009` preemption PIT, Task B `0x00000006` e il totale globale è `0x0000000F`. `make test-fs` ha completato tutte e tre le fasi QEMU con exit status `33` e `[TEST] ALL PASS`. I log aggiornati sono `build/test-results.log` e `build/test-fs-results.log`. Le suite verificano i percorsi descritti in questa sezione in QEMU, non hardware fisico né ogni caso limite di paging e system call.

### Test FAT16/VFS e persistenza

Eseguire:

```bash
make test-fs
make test-keyboard
```

Il target compila il kernel, genera `build/fs-test-disk.img` una sola volta all'inizio dell'esecuzione e poi avvia tre processi QEMU distinti usando lo stesso file immagine:

1. `fat16-write-test` crea file e directory annidate, verifica dati e seek su file piccoli e multi-cluster, sovrascrive con `O_TRUNC`, verifica il rifiuto dei componenti di percorso più lunghi di `VFS_NAME_MAX - 1` e prova a troncare un file mentre tutti i `VFS_MAX_FILES` descriptor sono occupati. L'apertura deve fallire, i byte e la dimensione originali devono restare invariati e i descriptor devono poter essere riutilizzati. La fase controlla inoltre il volume pieno e il riuso esatto del primo cluster liberato, confrontando gli inode VFS prima e dopo `unlink`. Infine elimina un file dedicato, la cui directory entry e cluster vengono controllati direttamente sull'immagine.
2. Lo script salva l'immagine e modifica intenzionalmente la catena FAT di `VICTIM.BIN` per farla condividere il cluster allocato a `KEEPER.BIN`. `fat16-unlink-test` richiede il rifiuto dell'eliminazione e verifica contenuti e directory entry dei due file. Lo script confronta poi l'intera FAT con il suo stato iniziale (ammettendo solo il link corrotto iniettato), controlla che i mirror siano uguali e ripristina il link originale prima della verifica successiva.
3. `fat16-verify-test` riavvia GingerOS sull'immagine ripristinata e confronta dimensioni e byte dei file persistenti, inclusi file vuoto, file multi-cluster, file annidato, file recuperato e file usati nel test di catena condivisa.

L'immagine dedicata è una FAT16 minima valida per il test (4.152 settori, cluster da un settore) con 32 cluster inizialmente liberi; gli altri cluster sono riservati per rendere rapido e deterministico il test di volume pieno. L'immagine ordinaria di `make image` non viene usata né modificata da `make test-fs`. Il runner verifica per tutte le fasi exit status QEMU `33`, `[TEST] ALL PASS`, i marker seriali richiesti e l'assenza di marker di errore/panic. I controlli host verificano inoltre contenuti, dimensioni, directory entry, catene e coerenza delle due copie FAT. Il log combinato è `build/test-fs-results.log`; i log separati sono `build/test-fs-results.log.write.log`, `build/test-fs-results.log.unlink.log` e `build/test-fs-results.log.verify.log`.

**Limiti residui della suite:** non esegue fault injection dei guasti ATA durante le scritture o durante il rollback. Il caso con catena condivisa verifica un errore strutturale e che nessun cluster o entry venga modificato; non dimostra atomicità assoluta in caso di guasto hardware o interruzione.

**Risultati filesystem ottenuti in questa revisione:** la fase di scrittura ha emesso `[VFS] O_TRUNC descriptor exhaustion preserved contents`, `[FAT16] Volume full handled without corruption`, `[FAT16] Cluster reclamation verified` e `[TEST] ALL PASS`. Il test con catena condivisa ha emesso `[FAT16] Malformed shared chain unlink rejected safely` e `[TEST] ALL PASS`; il controllo esterno ha confermato directory entry e FAT invariate salvo il link di test, quindi ha ripristinato il link. Il boot di verifica ha emesso `[FAT16] Small file persistence OK`, `[FAT16] Multi-cluster persistence OK`, `[VFS] Nested directory persistence OK`, `[FAT16] Persistence tests passed` e `[TEST] ALL PASS`. Il controllo finale ha verificato contenuti, dimensioni, directory entry eliminata, cluster restituito e `[FAT16] FAT copies synchronized`. Tutte e tre le fasi QEMU hanno restituito `33`.

### Debugging con GDB

```bash
make debug
```

Il target avvia QEMU in attesa di un debugger (`-s -S`) e collega GDB a `localhost:1234`. Esempi di breakpoint:

```gdb
break kernel_main
break context_switch
break syscall_handler
break panic
```

Per ispezionare i registri di controllo:

```gdb
info registers cr0 cr3
```

### Verifica Multiboot opzionale

Dopo aver compilato il kernel, si può verificare il relativo header con `grub-file` (se disponibile):

```bash
grub-file --is-x86-multiboot build/kernel.elf
echo $?
```

Un exit status pari a `0` indica che il file viene riconosciuto come Multiboot.

## Struttura della repository

Albero dei file tracciati nel branch `master`. `build/` non compare perché è una directory generata e ignorata da Git.

```text
GingerOS/
├── .github/
│   └── workflows/
│       └── qemu-ci.yml
├── .gitignore
├── Makefile
├── README.md
├── boot/
│   ├── boot.s
│   ├── gdt.s
│   ├── interrupts.s
│   └── grub/
│       └── grub.cfg
├── drivers/
│   ├── ata.c
│   ├── ata.h
│   ├── keyboard.c
│   ├── pit.c
│   ├── serial.c
│   └── vga.c
├── docs/
│   └── PROJECT_PLAN.md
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
├── linker.ld
└── tools/
    ├── mkdisk.py
    ├── run-fs-tests.sh
    ├── run-tests.sh
    └── test-keyboard.py
```

### Note sulla struttura

- `boot/`: bootstrap e stub Assembly per interrupt, oltre alla configurazione GRUB.
- `kernel/`: inizializzazione, memoria, scheduling, syscall e shell.
- `drivers/`: driver ATA, tastiera, PIT, seriale e VGA.
- `fs/`: implementazioni VFS e FAT16.
- `include/`: interfacce condivise.
- `tools/`: generazione dell'immagine disco e orchestrazione dei test QEMU.
- `docs/`: roadmap e piano operativo del progetto.

### Esito dell'audit remoto (12 dicembre 2026)

La revisione del branch `master` ha confermato che la documentazione delle funzionalità FAT16/VFS e delle tre fasi di `make test-fs` corrisponde alla struttura e agli script presenti nel repository. Sono emersi anche alcuni punti di manutenzione da tenere tracciati:

- **File di panic duplicati e non inclusi nella build:** `kernel/panic.c` e `kernel/idt_panic_catch.c` contengono implementazioni quasi identiche di `panic()`; nessuno dei due compare nell'elenco degli oggetti `OBJS` del `Makefile`. Non fanno quindi parte del kernel collegato dalla build corrente. Prima di riutilizzarli, scegliere una sola implementazione e integrarla consapevolmente nel percorso attivo.
- **Metadati locali:** le directory `.idea/` e `.build/` sono state rimosse dal versionamento e aggiunte a `.gitignore` nella pulizia del 16 dicembre 2026.
- **Licenza:** non è presente un file `LICENSE`; l'assenza di una licenza è già segnalata nella sezione dedicata. La CI GitHub Actions è stata aggiunta successivamente all'audit e viene descritta nella sezione [CI automatica GitHub Actions](#ci-automatica-github-actions).

**Ambito della verifica:** questo audit è stato svolto leggendo i file, il `Makefile`, gli script di test e l'albero Git tramite GitHub. In questa revisione remota non è stata eseguita una nuova compilazione né avviata QEMU. I risultati di `make test` e `make test-fs` riportati sopra sono quelli documentati nella revisione precedente, non una nuova esecuzione del 12 dicembre 2026.

### Verifica PMM e riserve Multiboot (16 dicembre 2026)

Il PMM seleziona la bitmap cercando una regione di memoria dichiarata **available** nella memory map Multiboot che contenga per intero l'area richiesta, allineata a pagina e successiva alla fine del kernel. Se non esiste una regione contigua adeguata, l'inizializzazione fallisce invece di scrivere in un intervallo non verificato.

Dopo aver inizializzato la bitmap, il PMM riserva:
- kernel, bitmap, struttura principale `multiboot_info_t` e memory map;
- descrittori e contenuti dei moduli, comprese le relative stringhe;
- command line, nome del bootloader e tabella delle unità;
- tabelle simboli A.OUT/ELF, dati APM e strutture VBE;
- pagina associata alla configuration table e memoria framebuffer quando descritta dai flag Multiboot.

La bitmap PMM usa due mappe distinte: una registra i frame fisicamente occupati e una registra esclusivamente quelli ottenuti tramite le funzioni di allocazione del PMM. `pmm_free_frame()` accetta solo indirizzi allineati e frame attualmente allocati; non può quindi liberare la bitmap, il kernel o altre riserve. Dopo aver marcato disponibili le regioni di tipo 1, il PMM marca nuovamente come occupate tutte le regioni di tipo diverso: in caso di sovrapposizione, la regione riservata prevale. Anche la regione scelta per le due bitmap viene rifiutata se si sovrappone a una regione non disponibile.

Il self-test QEMU include una memory map sintetica: verifica due intervalli available separati da un buco, una regione riservata sovrapposta alla RAM disponibile e un payload simulato come modulo Multiboot. Verifica inoltre che un frame della bitmap non possa essere liberato, che una liberazione non allineata non modifichi il conteggio, che l'allocazione decrementi i frame liberi di uno e che una liberazione valida seguita da una seconda liberazione non alteri il conteggio.

**Verifica aggiuntiva PMM:** la ricerca delle bitmap valuta ogni candidato contro l'intera memory map. Se il primo intervallo disponibile si sovrappone a una regione non disponibile, la ricerca avanza oltre la fine della regione riservata e prova un'altra posizione nello stesso intervallo disponibile; un candidato valido già trovato in un'altra regione non viene perso se una regione successiva non contiene spazio sufficiente. L'area richiesta comprende entrambe le bitmap ed è allineata a pagina.

Il self-test costruisce strutture `multiboot_info_t` e `multiboot_mmap_entry_t` complete in memoria e passa dal parser reale `mmap_walk()`. Verifica il conteggio di due regioni available e una reserved, il rifiuto di una memory map troncata e il caso in cui il primo candidato bitmap collide con una regione reserved: il candidato selezionato deve iniziare subito dopo tale riserva. Restano distinti questi test sintetici dalla validazione di tutte le combinazioni dei flag opzionali e da test su hardware fisico.

**Ambito e limiti:** le riserve opzionali vengono applicate quando i rispettivi flag Multiboot sono presenti. La configuration table viene prudenzialmente coperta con una pagina; il firmware può descrivere dati ROM con layout specifici che non sono verificabili dal solo test QEMU. Il parser verifica dimensioni e confini delle entry della memory map, ma non costituisce una validazione completa di ogni puntatore fisico fornito da un bootloader malformato.

## Obiettivo di rilascio: GingerOS v0.1 (prima versione provabile in QEMU)

Il traguardo v0.1 è una versione sperimentale che un utente può avviare e provare in QEMU con una procedura documentata. **Non** significa un sistema operativo general-purpose, compatibile con hardware fisico o pronto per l'uso quotidiano.

La roadmap è organizzata per dipendenze. Le voci indicate come presenti descrivono codice già disponibile; non implicano che ogni caso limite sia coperto dai test.

### Fase 1 — Stabilizzazione del kernel

- [x] Bootstrap BIOS/GRUB e Multiboot v1.
- [x] GDT, IDT, PIC, eccezioni e interrupt di base.
- [x] PIT e output diagnostico VGA/seriale.
- [ ] Rivedere i percorsi di inizializzazione fallita e la gestione panic.
- [ ] Unificare le implementazioni duplicate di `panic()` e rimuovere codice non collegato al build, dopo averne verificato i riferimenti.
- [ ] Eseguire e documentare un avvio completo della ISO GRUB, non soltanto il caricamento diretto di `kernel.elf`.

**Criterio di completamento:** avvio ripetibile tramite ISO e gestione diagnosticabile degli errori di inizializzazione.

### Fase 2 — Memoria fisica e virtuale

- [x] PMM a bitmap e selezione della bitmap in una regione disponibile della memory map Multiboot.
- [x] Riserva del kernel, bitmap e principali strutture/payload Multiboot.
- [x] Test di base PMM e heap nella suite QEMU.
- [ ] Aggiungere memory map sintetiche con buchi, regioni sovrapposte e limiti.
- [ ] Aggiungere test con moduli Multiboot e payload opzionali artificiali.
- [ ] Rendere `kfree()` capace di validare che il puntatore sia esattamente l'inizio di un blocco allocato.
- [ ] Impedire che `pmm_free_frame()` liberi frame riservati o non allocati, verificando prima il contratto dell'API.
- [ ] Ampliare i test di paging: limiti degli indirizzi, fallimenti parziali e rilascio delle risorse.
- [ ] Testare esplicitamente l'esaurimento e il recupero dei frame e dei blocchi heap.

**Criterio di completamento:** test deterministici per allocazione, riserve, errori e recupero; nessun caso verificato deve poter liberare memoria riservata.

### Fase 3 — Processi e userspace

- [x] Scheduler round-robin, context switch e infrastruttura Ring 3 sperimentale.
- [x] System call di base: `SYS_WRITE`, `SYS_YIELD`, `SYS_GET_TICKS`, `SYS_EXIT`.
- [x] Test QEMU dei payload Ring 3 inclusi nel repository e della preemption PIT.
- [ ] Definire un formato eseguibile e implementare un loader ELF32 validando header, segmenti, dimensioni e indirizzi.
- [ ] Caricare un programma da un file FAT16 invece che soltanto da payload incorporati.
- [ ] Definire ABI, stack iniziale e passaggio degli argomenti (`argc/argv`).
- [ ] Aggiungere system call controllate per apertura, lettura, scrittura e chiusura file.
- [ ] Completare il ciclo di vita dei processi: attesa, codici di uscita, errori e pulizia di tutte le risorse.
- [ ] Aggiungere test per input non valido e isolamento tra processi.

**Criterio di completamento:** un piccolo eseguibile ELF memorizzato sul disco virtuale viene caricato ed eseguito in Ring 3 e termina senza lasciare risorse allocate.

### Fase 4 — Driver essenziali per QEMU

- [x] VGA testuale, COM1, PIT, tastiera PS/2 e ATA PIO LBA28 per il dispositivo IDE previsto.
- [ ] Gestire tasti estesi e frecce; separare la traduzione dei tasti dal driver e introdurre almeno il layout italiano.
- [ ] Verificare timeout ed error path del driver ATA con test controllati.
- [ ] Documentare il profilo hardware QEMU supportato e i dispositivi richiesti per l'avvio.
- [ ] Aggiungere enumerazione PCI solo se necessaria per identificare in modo robusto i dispositivi supportati.

USB nativo, AHCI, DMA e audio non sono requisiti per v0.1: possono restare attività successive.

**Criterio di completamento:** tastiera e disco virtuale funzionano nel profilo QEMU documentato e gli errori dei driver non bloccano silenziosamente il kernel.

### Fase 5 — Filesystem e shell

- [x] VFS e FAT16 con lettura/scrittura, directory annidate, seek, truncation e unlink.
- [x] Comandi shell di base per navigare e manipolare file e directory.
- [x] Test QEMU di persistenza su riavvii controllati della stessa immagine.
- [ ] Aggiungere fault injection per errori ATA e verificare i percorsi di rollback.
- [ ] Documentare chiaramente i limiti di consistenza: niente journaling o garanzia di recovery dopo spegnimento improvviso.
- [ ] Migliorare parser, messaggi di errore e gestione degli input non validi.
- [ ] Aggiungere history e completamento TAB se stabili e compatibili con l'input non bloccante.
- [ ] Integrare nella shell i comandi necessari a lanciare e monitorare i programmi userspace quando il loader sarà disponibile.

FAT32 e Long File Names non sono necessari per la prima release.

**Criterio di completamento:** operazioni filesystem ripetibili in QEMU, errori riportati chiaramente e comandi documentati.

### Fase 6 — ISO e distribuzione di prova

- [x] Target Makefile per build, immagine FAT16, ISO BIOS e avvio QEMU.
- [x] Istruzioni di build ed esecuzione di base.
- [ ] Verificare da zero la procedura documentata su un ambiente Linux pulito.
- [ ] Automatizzare un test di boot della ISO GRUB in QEMU nella CI.
- [ ] Pubblicare la ISO BIOS come artifact scaricabile della CI o come asset di una GitHub Release.
- [ ] Fornire una configurazione QEMU predefinita con RAM, disco, seriale e input coerenti con i test.
- [ ] Aggiungere uno script semplice per avviare la ISO e indicare come uscire da QEMU.
- [ ] Preparare note di rilascio v0.1 con funzionalità, requisiti e limitazioni note.

**Criterio di completamento:** scaricare la ISO e avviarla seguendo la guida, senza dover compilare o modificare il sorgente.

### Fase 7 — Verifica e criteri di accettazione

- [x] CI GitHub Actions con build, test kernel, test FAT16/VFS e test tastiera in QEMU TCG.
- [ ] Estendere la CI ai test PMM sintetici e al boot della ISO.
- [ ] Eseguire test con più configurazioni di RAM e dimensioni disco virtuale.
- [ ] Eseguire test di stabilità prolungati e controllare timeout, panic e log.
- [ ] Verificare che ogni funzionalità dichiarata nella release abbia un test o sia esplicitamente indicata come non verificata.
- [ ] Configurare protezione di `master` e richiesta di CI verde prima del merge, se disponibile per il repository.
- [ ] Verificare la licenza del progetto e aggiungere un file `LICENSE` prima di distribuire il codice.

#### Definition of Done — v0.1

La v0.1 può essere dichiarata pronta per la prova quando:

1. La ISO BIOS si avvia in QEMU tramite GRUB.
2. Il kernel inizializza CPU, interrupt e memoria senza errori.
3. PMM, heap e paging superano i test dedicati, inclusi i casi di errore prioritari.
4. Un programma ELF caricato dal disco viene eseguito in Ring 3 e può terminare correttamente.
5. La shell permette di esplorare e modificare il filesystem FAT16.
6. La tastiera emulata consente l'interazione con la shell.
7. I test CI richiesti terminano con successo e i log sono consultabili.
8. Una ISO scaricabile e istruzioni riproducibili permettono a un'altra persona di avviare GingerOS in QEMU.
9. README e note di rilascio dichiarano con precisione limitazioni e funzionalità non verificate.

#### Fuori ambito per v0.1

Interfaccia grafica, rete/TCP/IP, boot UEFI, SMP, USB nativo, AHCI/DMA, audio, FAT32 e compatibilità estesa con hardware fisico. Queste funzionalità potranno essere pianificate dopo la prima release provabile.

## Roadmap

La roadmap di riferimento è [GingerOS v0.1 — prima versione provabile in QEMU](#obiettivo-di-rilascio-gingeros-v01-prima-versione-provabile-in-qemu). È suddivisa in sette fasi, ciascuna con attività aperte e criteri di completamento. Per l'ordine operativo, le priorità P0/P1/P2, le dipendenze e il backlog verificabile, consulta il [Piano operativo v0.1](docs/PROJECT_PLAN.md). Le voci completate indicano funzionalità presenti o test già eseguiti; non implicano copertura totale.

## Contribuire

Prima di proporre modifiche:

1. Leggere i sorgenti coinvolti, gli header, il `Makefile` e i test pertinenti.
2. Verificare se la funzionalità esiste già e individuare tutte le sue dipendenze.
3. Mantenere la separazione tra `boot/`, `kernel/`, `drivers/`, `fs/`, `include/` e `tools/`.
4. Evitare di dichiarare una funzionalità completa sulla sola base della presenza di una funzione o di un header: documentare il comportamento effettivamente verificato.
5. Dopo modifiche a sorgenti o header, eseguire almeno:

   ```bash
   make clean all
   make test
   ```

6. Eseguire anche `make test-fs` per modifiche a VFS/FAT16 e `make image` / `make bios-iso` quando le modifiche coinvolgono storage o boot.
7. Controllare `build/test-results.log`, riportando i test effettivamente eseguiti e gli eventuali limiti.
8. Aggiornare questo README se cambiano architettura, comandi, test, limitazioni o stato di sviluppo.

Usare immagini disco dedicate e QEMU per i test ordinari. Non eseguire prove distruttive su dischi o partizioni dell'host.

Al momento non è presente un `CONTRIBUTING.md` separato. La pipeline GitHub Actions esegue automaticamente build, generazione ISO e test QEMU su ogni push e pull request; gli esiti e i log vanno controllati prima di considerare conclusa una modifica.

## Licenza

**Nel repository non è presente un file `LICENSE` o `COPYING`.** La licenza del progetto non è quindi specificata nei file esaminati. Prima di distribuire, riutilizzare o accettare contributi al codice, il maintainer dovrebbe scegliere e aggiungere esplicitamente una licenza.

## Sviluppo assistito da AI

La documentazione del progetto definisce regole per gli AI Agents e la cronologia recente include commit co-firmati da GitHub Copilot. Questo indica l'utilizzo di strumenti AI in parte del flusso di sviluppo; non significa che ogni file sia stato generato da AI o che la revisione tecnica possa essere omessa.

Le modifiche assistite da AI devono seguire gli stessi criteri delle altre modifiche: lettura del codice, build, test, verifica dei log e documentazione dei limiti.