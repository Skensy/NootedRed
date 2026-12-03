# NootedRed per Ryzen 5 4600H (Renoir) e macOS 26

Ramo `perf/renoir-4600h-tahoe`. Questa versione funziona solo con:

- iGPU `1002:1636` (Renoir, DCN 2.1, GC 9.3, VCN 2.2, SMU 12, SDMA 4.1.2). Sul Ryzen 5 4600H OpenCL espone 6 CU. Con un altro device ID, o con una
  RenoirE, il kext va in panic all'avvio: non va copiato su un'altra macchina.
- Darwin 25. `Plugin.cpp` dichiara Tahoe come versione minima, quindi su un macOS precedente Lilu non avvia il plugin.

## Percorso Metal (SubmitGuard, revisione 10)

La revisione 10 calcola la finestra di 4 KiB dalla fine dichiarata di ciascuno stream, anche quando due stream condividono memoria. Per un batch ordinato con allocazioni disgiunte verifica gli intervalli in tempo lineare. Negli altri casi conserva il controllo delle sovrapposizioni.

| Batch ordinato di buffer disgiunti da 64 byte, coda pulita | Revisione 9 | Revisione 10 |
| --- | ---: | ---: |
| 16 buffer | 0,44 µs | 0,14 µs |
| 64 buffer | 6,89 µs | 0,46 µs |
| 128 buffer | 25,11 µs | 0,94 µs |

Sono mediane per batch misurate sul payload in spazio utente. Nella stessa serie, i batch da uno e quattro buffer passano rispettivamente da 14,6 a 15,3 ns e da 74,5 a 78,3 ns. Per valutare gli FPS o la latenza dell’interfaccia occorre ripetere la stessa scena dopo l’avvio della nuova build.

### Misure storiche delle revisioni 8 e 9

Il guard controlla la coda di ogni command buffer prima dell'invio. La revisione 8 scorreva tutto lo spazio
restante; la revisione 9 si ferma a 4 KiB oltre la fine dichiarata dello stream.

| Coda pulita, benchmark sul payload reale | Revisione 8 | Revisione 9 |
| --- | ---: | ---: |
| p50 | 0,91 µs | 0,07 µs |
| p99 | 4,70 µs | 0,32 µs |

Il driver passa alla GPU la lunghezza esatta in dword di ogni stream. In 3000 invii render e 3000 compute, con
pacchetti validi scritti in tutta la coda, la coda non è mai stata eseguita. Per compute c'è solo il risultato
negativo, senza un controllo positivo.

Se comparissero artefatti o reset della GPU, `-NRedGuardFull` ripristina il controllo completo senza ricompilare
(`NRedSubmitGuardFull=1` in ioreg). La versione corrente espone `NRedSubmitGuardRevision=10`.

## Altre correzioni della revisione 10

- Il framebuffer ricava l’allineamento da un layout valido per la modalità corrente anche quando la prima richiesta ad AddrLib fallisce. Il percorso HDMI delega i widget degli altri codec alla rispettiva factory. `AMDBacklight=0` disabilita gli hook della retroilluminazione.
- Display, video e filtro dei processi riducono le allocazioni temporanee. Il resolver Metal riusa i metadati Mach-O nella singola transazione e ne ricontrolla i byte. Il filtro dei processi legge i comandi oltre la prima pagina solo quando necessario.
- Sulla cache di macOS 26.7.3 (25G342), la prova con directory calda conserva tutti e cinque gli offset e risparmia due parsing di 24 load command. Le letture passano da 1.998 a 1.996. La verifica integrale degli header trasferisce 24 byte in più su circa 7,24 MB.
- Il decoder VP9 conserva i piani per cache e isola i rifiuti nella mappa interessata. La pubblicazione delle proprietà può ritentare dopo un errore temporaneo. Il registro delle mappe video è indicizzato per indirizzo.
- L’iniettore registra le personality dopo l’accettazione da parte di IOKit. La diagnostica limita i log ripetitivi e aggiorna in IORegistry le misure cambiate.

## Cosa è stato tolto

- Firmware di Raven e Picasso: VCN 1, GC 9.1 e 9.2, DMCU di DCN 1.
- Codice per le altre GPU e per i macOS precedenti in X5000, X6000FB, HWLibs, Backlight, AGDP, GFXHDA e
  DebugEnabler. Gli offset dei driver sono ora costanti di compilazione, non più letti da oggetti globali.
- `AMDGFX9DCN1Display`, e le funzioni di flip che macOS 13 e successivi non chiamano.
- `KernelDisplayEvidence`: era diagnostica nel percorso di flip e pubblicava circa 45 proprietà a ogni cambio di
  formato o di pitch.
- `ECBacklight` (`NRedECFix`): questo portatile usa la retroilluminazione normale del pannello.
- Personality delle altre GPU.

Il kext è compilato con `-mtune=znver2` e con le istruzioni intere di Zen 2 (BMI1/2, LZCNT, POPCNT, MOVBE), più
SSE4.2. Niente AVX nel kernel.

`NRED_TAHOE_ONLY` è definito nel progetto Xcode: esclude dal binario i dati di Sonoma, di Sequoia e gran parte di
quelli delle altre APU. I dati generati restano nei sorgenti, perché i controlli in `tools/` li confrontano con le
cache di riferimento.

| Dimensione in memoria (Release) | Prima | Dopo |
| --- | ---: | ---: |
| Kext | 3.584.000 | 1.867.776 |
| `__text` | 319.488 | 224.576 |
| `__TEXT,__const` | 2.886.496 | 1.388.000 |
| `__DATA,__const` | 88.872 | 20.984 |

## Boot-arg consigliati

Da tenere: `-NRedDisplayFix -NRedVideoFix`.

Da togliere a misure finite, perché sono solo diagnostica: `-NRedPhaseTiming -NRedVCNPowerTrace`.

Da togliere comunque, perché il kext non li legge: `-NRedVP9 -NRedVP9Probe -NRedVP9Trace` (il VP9 si attiva già con
`-NRedVideoFix`).

## Installazione e ripristino

Per ottenere lo ZIP Release con lo stesso kext prodotto da Xcode, eseguire `python3 tools/package_kext.py build/Release` dopo la compilazione. Lo script estrae l’archivio e verifica i file e la firma del prodotto firmato.

1. Salvare una copia di `EFI/OC/Kexts/NootedRed.kext`.
2. Sostituirla con il kext di questo ramo e riavviare.
3. Verificare `ioreg -l | grep -E "NRedSubmitGuardRevision|NRedVCNUserRejected|NRedOpenGL"`.

Per tornare indietro basta rimettere la copia salvata. Se il sistema non arriva al desktop, aggiungere `-NRedOff` ai
boot-arg dal picker di OpenCore.
