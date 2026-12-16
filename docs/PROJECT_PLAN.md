# Piano operativo — GingerOS v0.1

Questo documento trasforma la roadmap del README in un piano di lavoro eseguibile. In questa revisione vengono modificati soltanto documentazione e strumenti di pianificazione: **nessun sorgente del kernel, driver, filesystem o workflow CI viene modificato**.

## Obiettivo

Rilasciare una prima versione sperimentale che un'altra persona possa scaricare e avviare in QEMU tramite una ISO BIOS/GRUB, interagendo con la shell e il filesystem FAT16. Non è un obiettivo di compatibilità con hardware fisico o di uso quotidiano.

## Regole di pianificazione

- **P0 — Bloccante v0.1:** necessario per poter dichiarare raggiunto l'obiettivo.
- **P1 — Importante:** aumenta affidabilità e qualità; va completato prima della release se emerge un rischio concreto.
- **P2 — Successivo:** esplicitamente fuori dal perimetro v0.1.
- Le attività si chiudono solo con evidenza: commit, test/log o documentazione aggiornata.
- Una funzionalità presente nel codice non è automaticamente completata: servono test del comportamento e dei casi di errore pertinenti.
- Ogni attività tecnica va sviluppata in un branch dedicato e integrata tramite PR con CI verde.
- Non si avviano nuove fasi quando una dipendenza P0 della fase precedente è ancora aperta, salvo lavoro indipendente chiaramente separato.

## Sequenza consigliata

| Ordine | Area | Priorità | Dipende da | Risultato verificabile |
|---|---|---|---|---|
| 0 | Baseline e governance | P0 | Nessuna | Stato del progetto, licenza decisa, regole PR/CI e requisiti v0.1 chiari |
| 1 | Stabilizzazione kernel | P0 | Baseline | ISO GRUB avviabile e percorsi di errore diagnosticabili |
| 2 | Memoria | P0 | Stabilizzazione | PMM, heap e paging verificati anche sui casi limite prioritari |
| 3 | Userspace ELF | P0 | Memoria | Eseguibile ELF32 caricato da FAT16, avviato in Ring 3 e terminato correttamente |
| 4 | Input e driver QEMU | P0 | Stabilizzazione; in parte indipendente da ELF | Profilo QEMU documentato, tastiera e disco con error handling verificato |
| 5 | Shell e filesystem | P0 | Driver/storage e userspace | Shell usabile, operazioni FAT16 verificate e avvio programmi integrato |
| 6 | Distribuzione | P0 | Fasi 1–5 | ISO scaricabile, istruzioni riproducibili e note di rilascio |
| 7 | Accettazione | P0 | Tutte le precedenti | CI completa e checklist v0.1 superata |

Le fasi 1 e 2 sono il primo blocco di lavoro. La fase 4 può procedere in parallelo su attività indipendenti, ma non deve ritardare la validazione della memoria o del loader ELF.

## Backlog dettagliato

### 0 — Baseline e governance

- [ ] **P0** Confermare il perimetro v0.1 e mantenere fuori ambito GUI, rete, UEFI, SMP, USB nativo, AHCI/DMA e audio.
- [ ] **P0** Scegliere una licenza e aggiungere il file LICENSE prima di distribuire il codice.
- [x] **P1** Rimuovere dal versionamento i metadati locali `.idea/` e `.build/` e ignorare entrambe le directory tramite `.gitignore`.
- [ ] **P1** Definire le regole di review e merge: PR obbligatoria, CI verde, nessun push diretto su master quando la protezione è disponibile.
- [ ] **P1** Stabilire una baseline ripetibile: build pulita, test kernel, filesystem e tastiera; conservare i log.

### 1 — Stabilizzazione del kernel

- [ ] **P0** Verificare l'avvio end-to-end della ISO BIOS tramite GRUB in QEMU.
- [ ] **P0** Rivedere i percorsi di inizializzazione fallita e verificare che un errore non lasci interrupt o dispositivi in uno stato incoerente.
- [ ] **P1** Unificare le implementazioni duplicate di panic() solo dopo aver verificato riferimenti e percorso di build.
- [ ] **P1** Verificare che ogni errore fatale produca un messaggio diagnostico su seriale e VGA, quando disponibili.

**Uscita:** ISO GRUB avviabile in modo ripetibile; errori di inizializzazione diagnosticabili; nessun codice duplicato rimosso senza verifica delle dipendenze.

### 2 — Memoria fisica e virtuale

- [ ] **P0** Aggiungere test PMM con memory map sintetiche: buchi, regioni sovrapposte, limiti e regioni non disponibili.
- [ ] **P0** Aggiungere test per moduli Multiboot e payload opzionali, verificando che ogni intervallo occupato resti riservato.
- [ ] **P0** Verificare che pmm_free_frame() rifiuti frame riservati, liberi o non allocati secondo il contratto API definito.
- [ ] **P0** Validare in kfree() che il puntatore corrisponda esattamente all'inizio di un blocco allocato.
- [ ] **P1** Ampliare i test paging per indirizzi limite, allocazioni parziali fallite e cleanup.
- [ ] **P1** Verificare esaurimento e recupero dei frame e dei blocchi heap.

**Uscita:** test deterministici per allocazione, riserve, errori e recupero; nessun test consente di liberare memoria riservata o un puntatore non valido.

### 3 — Processi e userspace ELF

- [ ] **P0** Definire il sottoinsieme ELF32 supportato e documentare le regole di caricamento.
- [ ] **P0** Implementare un loader che validi magic, classe, endianess, architettura, header, segmenti, dimensioni, overflow e indirizzi.
- [ ] **P0** Caricare il file eseguibile da FAT16 e mappare i segmenti ammessi in Ring 3.
- [ ] **P0** Definire stack iniziale e ABI minima, inclusi argc e argv.
- [ ] **P0** Aggiungere test per ELF malformati, segmenti fuori limite, permessi non validi e fallimenti di allocazione.
- [ ] **P0** Completare il ciclo di vita: attesa del processo, codice di uscita e rilascio di stack, pagine e strutture.
- [ ] **P1** Aggiungere syscall controllate per apertura, lettura, scrittura e chiusura file, dopo aver definito il modello dei descriptor utente.

**Uscita:** un ELF32 di test memorizzato sul disco viene avviato in Ring 3, usa l'ABI documentata e termina senza perdite di risorse.

### 4 — Driver essenziali per QEMU

- [ ] **P0** Documentare il profilo QEMU supportato: macchina, RAM, controller disco, device IDE e input.
- [ ] **P0** Verificare timeout, status/error register e percorsi di errore ATA con test controllati.
- [ ] **P1** Gestire tasti estesi e frecce nel driver PS/2.
- [ ] **P1** Separare scancode e traduzione caratteri; aggiungere layout italiano come configurazione.
- [ ] **P2** Valutare enumerazione PCI solo se necessaria per identificare dispositivi oltre il profilo fisso QEMU.

**Uscita:** tastiera e disco funzionano nel profilo documentato; gli errori non causano blocchi silenziosi. USB nativo, AHCI, DMA e audio restano fuori v0.1.

### 5 — Filesystem e shell

- [ ] **P0** Migliorare i messaggi di errore e la validazione degli input della shell.
- [ ] **P0** Verificare che i comandi documentati corrispondano al comportamento effettivo e aggiornare la guida.
- [ ] **P0** Integrare un comando per caricare e avviare un ELF dal disco quando il loader è disponibile.
- [ ] **P1** Aggiungere fault injection ATA e testare rollback e stato del volume dopo errori simulati.
- [ ] **P1** Aggiungere history e completamento TAB se l'input non bloccante lo consente senza regressioni.
- [ ] **P1** Documentare in modo visibile che FAT16 non offre journaling né recovery garantito dopo crash o perdita di alimentazione.

**Uscita:** operazioni filesystem ripetibili; errori espliciti; un programma userspace di test può essere avviato dalla shell.

### 6 — ISO e distribuzione

- [ ] **P0** Provare da zero la guida su un ambiente Linux pulito e annotare i pacchetti richiesti.
- [ ] **P0** Aggiungere alla CI un vero boot test della ISO GRUB in QEMU, distinto dal test -kernel.
- [ ] **P0** Pubblicare la ISO BIOS come artifact CI o asset di una GitHub Release.
- [ ] **P0** Documentare RAM, disco e periferiche QEMU richiesti, oltre a come uscire dall'emulatore.
- [ ] **P1** Aggiungere uno script di avvio QEMU con configurazione predefinita.
- [ ] **P0** Preparare note di rilascio con requisiti, funzionalità testate, limitazioni e hash dell'artefatto.

**Uscita:** una persona può scaricare la ISO e avviarla seguendo le istruzioni, senza compilare il sorgente.

### 7 — Accettazione v0.1

- [ ] **P0** CI verde su build pulita, test kernel, PMM, filesystem, tastiera e boot ISO.
- [ ] **P0** Test su almeno due configurazioni RAM QEMU e più dimensioni del disco virtuale.
- [ ] **P0** Test di stabilità prolungato con log controllati per timeout, panic e blocchi.
- [ ] **P0** Ogni funzionalità dichiarata nella release ha un test associato oppure è marcata esplicitamente come non verificata.
- [ ] **P0** README, guida QEMU e release notes coerenti con il codice e con i risultati CI.
- [ ] **P0** Licenza presente e verificata prima della pubblicazione.

**Uscita:** tutti i punti P0 della Definition of Done nel README sono soddisfatti e le prove sono consultabili.

## Cosa non fare prima della v0.1

Non iniziare GUI, TCP/IP, UEFI, SMP, USB nativo, AHCI/DMA, audio, FAT32 o compatibilità hardware ampia. Non aggiungere funzionalità nuove solo perché interessanti: prima completare il percorso minimo scarica → avvia → usa shell → accedi ai file → avvia un programma → termina in modo controllato.

## Prossimo incremento consigliato

Con il piano operativo già integrato in `master`, il prossimo incremento tecnico è un audit mirato delle fasi 1 e 2. L'issue [#9 — Hardening di paging e heap](https://github.com/CelestialCorp/GingerOS/issues/9) mantiene tracciate le verifiche preliminari di memoria. Il primo incremento dovrebbe completare la matrice di test PMM sintetici e la verifica del boot ISO, senza introdurre ancora il loader ELF.
