# termoFan — stato consolidato

Ultimo aggiornamento: 17 dicembre 2026.

La fase funzionale richiesta è conclusa: firmware implementato, compilato e collaudato sui percorsi descritti sotto. Non risultano ulteriori sviluppi funzionali richiesti. Il collaudo termico finale sotto carico resta legato al completamento del contenitore.

Il [README](README.md) è il riferimento operativo per build, collegamenti, portale, parametri, MQTT e procedure di collaudo. Questo documento conserva decisioni, risultati e limiti delle verifiche. La dichiarazione sull'uso dell'Intelligenza Artificiale è nel README.

## Esito delle funzioni

| Funzione | Stato consolidato |
| --- | --- |
| PlatformIO / Arduino / NodeMCU 1.0 | Build riuscita con ambiente `nodemcuv2`, piattaforma `espressif8266@4.2.1`. Scheda con modulo ESP-12F. |
| Wi-Fi, portale e MQTT | Collegamento LAN/DHCP e broker Mosquitto confermati. Portale autenticato e configurazioni persistenti implementati. |
| Home Assistant MQTT Discovery | Dispositivo, IP, RSSI, tre temperature, controlli manuali, PWM/RPM e selettore Auto/Manuale implementati; funzioni operative confermate nei collaudi riportati. |
| Due PWM e due TACH | Hardware verificato; PWM a 25 kHz, inversione NPN compensata, risposta monotona e arresto collaudati. |
| Controllo manuale | Indipendenza dei due canali e visualizzazione PWM/RPM in HA confermate. |
| Tre DS18B20 | Temperature visibili in HA e recupero dopo scollegamento confermati. Rilettura immediata dopo errore CRC verificata sui casi osservati. |
| Offset e nomi amichevoli | Funzionamento e mantenimento dopo riavvio confermati. |
| Due PI indipendenti | Taratura iniziale validata a 1500/2200 RPM con Kp 0,01, Ki 0,005, limite 100%. |
| Intervallo telemetria | Invio configurabile dal portale e mantenimento dopo riavvio confermati; letture e PI indipendenti dal periodo MQTT. |
| Termoregolazione automatica | Funzionamento base con entrambe intorno a 600 RPM confermato; verifica sotto carico rinviata al contenitore definitivo. |
| Diagnostica ventole | Allarme a TACH scollegato e recupero dopo riconnessione confermati sul caso provato. |
| Standby automatico | L'autore conferma arresto dopo 60 s e riavvio scaldando una sonda interna. |

## Hardware e associazioni definitive

| Funzione | Pin NodeMCU / GPIO |
| --- | --- |
| PWM canale 1, immissione frontale bassa | D1 / GPIO5 |
| PWM canale 2, estrazione posteriore alta | D2 / GPIO4 |
| TACH canale 1 | D5 / GPIO14 |
| TACH canale 2 | D6 / GPIO12 |
| OneWire condiviso da tre DS18B20 | D7 / GPIO13 |

Ventole ARCTIC P8 Slim PWM PST alimentate a 12 V. Interfacce PWM con NPN 2SC1815 open collector, 2,2 kΩ verso la base, pull-down 10 kΩ lato GPIO e pull-up PWM 4,7 kΩ a 5 V. TACH open collector con pull-up 4,7 kΩ a 3,3 V. DS18B20 alimentati a 3,3 V, massa comune e singolo pull-up 4,7 kΩ sul bus. Modulo switching non isolato 12→5 V per NodeMCU, con condensatori integrati.

| Ruolo | ROM | Posizione |
| --- | --- | --- |
| Esterna | `28dc58d600000004` | Ambiente in cui si trova l'armadio sturmtruppen |
| Superiore | `289fc3d4000000e8` | Soffitto dell'ultimo piano |
| Inferiore | `283fa3d4000000a5` | Parte alta centrale del primo piano |

I quattro piani, dal basso, ospitano siperciuk; ratman e cattivik; coccobill e switch 2,5 Gbps; switch 8 porte 1 Gbps. I ruoli sono legati alle ROM, indipendentemente da nomi amichevoli o ordine di enumerazione. Un eventuale rilancio PST non permette la verifica individuale delle ventole prive di TACH separato.

## Decisioni operative e persistenza

- Portale captive su `10.77.0.1/24`, per evitare sovrapposizioni con la LAN `192.168.4.0/22`. Password AP temporanea sulla seriale; accesso amministrativo HTTP Digest, account iniziale `admin/default`. FLASH per 5 s a scheda avviata riapre il portale.
- Logger comune con livelli NONE, ERROR, INFO, DEBUG. Seriale 115200 baud. LED attivo basso su GPIO2: lampo di circa 50 ms ogni 20 s quando connesso, segnalazioni dedicate durante connessione/captive.
- Credenziali e configurazioni di controllo protette in LittleFS tramite ChaCha20-Poly1305. La chiave privata `.termofan/ConfigKey.h` va conservata fra le build. HTTP e MQTT restano senza TLS; la cifratura della flash non protegge il traffico.
- Nomi e correzioni DS18B20 salvati con ROM e CRC in `/temperature-settings.v2`, con lettura del precedente formato offset. Temperatura corretta = grezza + offset; errori valutati sul dato grezzo. Registro ROM separato `/ds18b20.v1`.
- Modalità, parametri termici e standby in `/thermal.v2`, con importazione del precedente `/thermal.v1`. PI in `/fan-pi.v1`, diagnostica in `/fan-health.v1`, periodo MQTT in `/telemetry.v1`. Le impostazioni diventano attive solo dopo salvataggio riuscito.
- Manuale: comando percentuale o riferimento RPM indipendente per canale. Auto: riferimenti calcolati dalle temperature e controlli diretti disabilitati. Passare Auto→Manuale arresta entrambi i canali.
- La modalità generale è persistente; comandi manuali, integrali, timer e allarmi diagnostici sono runtime. In Auto senza temperature interne valide il massimo è prioritario; in Manuale il reset lascia le ventole spente.
- Perdita Wi-Fi/MQTT: i controlli locali continuano. Temperature lette ogni 5 s, tachimetri/PI circa ogni 1 s. Il periodo di telemetria 1–3600 s (default 5 s) riguarda solo temperatura/PWM/RPM; conferme, stati e allarmi usano topic separati e notifiche immediate.
- Discovery retained; misure non retained; ripubblicazione alla riconnessione e su `homeassistant/status=online`. Scadenza misure `max(20, 3 × intervallo + 5)` secondi. Parametri PI, termici, diagnostici e standby configurabili solo dal portale.

## Collaudo tachimetrico

Test seriale `T`: 100%, 75%, 50%, 25%, 1%, 0%, 30 s per step. Primi 5 s esclusi dalle statistiche, 25 campioni a regime di circa 1 s ciascuno, RPM sul tempo effettivo e media dagli impulsi totali.

| Velocità richiesta | PWM ventola | Ventola 1 min/media/max RPM | Ventola 2 min/media/max RPM |
| ---: | ---: | ---: | ---: |
| 100% | 100% | 2934 / 2968 / 2994 | 2874 / 2899 / 2922 |
| 75% | 77% | 2293 / 2324 / 2335 | 2202 / 2225 / 2250 |
| 50% | 54% | 1666 / 1686 / 1710 | 1620 / 1644 / 1673 |
| 25% | 31% | 953 / 957 / 984 | 923 / 931 / 959 |
| 1% | 10% | 59 / 85 / 119 | 89 / 111 / 130 |
| 0% | 0% | 0 / 0 / 0 | 0 / 0 / 0 |

Validazione funzionale dei due tachimetri conclusa ai punti provati, assumendo due impulsi per giro. Non è una calibrazione con strumento esterno. Alla minima velocità la quantizzazione di circa 30 RPM per impulso rende la media più rappresentativa dei singoli campioni.

Il comando logico 1–100% è scalato linearmente nel PWM ventola 10–100%, troncato alla percentuale intera; 0% comanda realmente PWM 0%. Il GPIO applica il complemento per compensare l'inversione NPN. Non è prevista una prova separata di partenza all'1%; il PI gestisce l'avvio. Il test T passa in Manuale, sospende la forzatura diagnostica ma conserva gli allarmi precedenti, poi termina spento.

## Taratura dei due PI

Guadagni adottati nel collaudo: **Kp 0,01, Ki 0,005, limite comando 100%**, distinti dai default firmware 0,02/0,01. Gli integrali sono indipendenti, limitati e protetti da anti-windup; l'integrazione usa il tempo effettivo, limitato a 2 s dopo ritardi prolungati.

Risultati degli ultimi circa 40 s del log completo (38 campioni, timestamp 72731–112192 ms), media ponderata sul tempo:

| Misura | Ventola 1 | Ventola 2 |
| --- | ---: | ---: |
| Riferimento | 1500 RPM | 2200 RPM |
| RPM medi | 1500,3 | 2199,2 |
| Errore medio relativo | +0,02% | −0,03% |
| Minimo–massimo | 1465–1528 RPM | 2172–2220 RPM |
| PWM a regime | 48–49% | 68–69% |
| Sovraelongazione massima | 1,9% | 0,9% |
| Ingresso stabile in fascia ±5%, dal primo campione PI | circa 21 s | circa 23 s |

Taratura iniziale validata ai due punti operativi: risposta ben smorzata, errore medio praticamente nullo, nessuna oscillazione ampia o crescente né saturazione nel tratto provato. Nessuna modifica ulteriore dei guadagni richiesta. La validazione non si estende automaticamente a tutti i riferimenti e carichi.

Un errore CRC DS18B20 isolato nel log è stato seguito da recupero alla lettura successiva e non ha disturbato i PI.

## Rilettura dopo errore CRC dei DS18B20

Al primo errore CRC il firmware incrementa il contatore della sonda, registra `crc_error (rilettura immediata)` a livello `ERROR` e rilegge una volta lo scratchpad dello stesso ROM, usando la conversione già eseguita. Se la rilettura supera le verifiche, la misura resta disponibile. Se fallisce, il firmware registra anche il secondo errore, marca la misura come non valida e applica le protezioni esistenti. Il ciclo delle conversioni resta di circa 5 s.

Nel log seriale di circa un'ora sono comparsi **10 errori al primo tentativo**, tutti sulla sonda **Superiore** (`289fc3d4000000e8`), pari a circa **1,4%** delle sue letture. Il log riportato non contiene errori al secondo tentativo, quindi tutti e dieci gli episodi registrati risultano recuperati dalla rilettura. Nei giorni precedenti l'autore aveva osservato errori occasionali anche sulle altre due sonde.

La Superiore ha il cavo più lungo, vicino alle linee di alimentazione di ratman e cattivik. Per verificare se il percorso contribuisce agli errori, l'autore prevede di allontanare il cavo della sonda da quelle linee e confrontare il numero di errori per ora in condizioni di carico simili, usando i **10 errori/ora** osservati come riferimento iniziale.

## Termoregolazione e standby

Valori iniziali configurabili:

| Parametro | Valore |
| --- | --- |
| Curva temperatura interna | Minimo 30 °C, massimo 40 °C |
| Curva incremento sull'ambiente | Minimo 8 °C, massimo 18 °C |
| Coordinamento canali | 80% |
| Filtro esponenziale | 15 s |
| Rampe crescente / decrescente | 300 / 100 RPM per 5 s |
| Riferimenti minimi / massimi normali | 600 / 2800 RPM per canale |
| Allarme / rientro termico | 45 / 42 °C, rientro dopo 30 s continui |
| Validità ultima lettura interna | 15 s |
| Standby | Abilitato, conferma 60 s |
| Ambiente di riavvio e isteresi | 25 °C e 1 °C |
| Isteresi interna e incremento | 1 °C ciascuna |

Per ogni zona si usa la richiesta maggiore fra curva assoluta e incremento sull'ambiente. Canale 1: `max(Dinf, 0,8 × Dsup)`; canale 2: `max(Dsup, 0,8 × Dinf)`. La richiesta produce riferimenti RPM per i PI, con filtro e rampe.

Il massimo PWM immediato per entrambi ha priorità in sovratemperatura o in assenza prolungata di una lettura interna. Con la sola Esterna non valida si usano le temperature assolute. Non si introduce un valore ambientale fittizio.

Standby: entrambe interne <29 °C, ambiente <24 °C e incrementi <7 °C per 60 s continui, tutte le sonde valide/fresche e nessun allarme. Sono richiesti valori corretti correnti e filtrati sotto soglia. Riferimenti PI e PWM passano a zero, le letture continuano e non si generano falsi allarmi di ventola ferma.

Risveglio: un'interna ≥30 °C, ambiente ≥25 °C, un incremento ≥8 °C, una sonda non valida o un allarme. Le condizioni termiche di risveglio usano il dato corretto non filtrato. In HA resta Automatica e compare `standby` negli attributi del selettore e nel sensore Stato termoregolazione.

**Collaudo confermato dall'autore:** regolazione base intorno a 600 RPM, arresto dopo 60 s e riavvio scaldando una sonda interna. Non sono stati forniti risultati separati per tutte le condizioni di risveglio, priorità o persistenza dei nuovi parametri standby.

## Diagnostica e recupero

Default per canale: tolleranza 15 s; rotazione assente ≤30 RPM per 5 s; in PI velocità sotto il 70% del riferimento per 15 s; recupero almeno 2300 RPM per 10 s continui. La soglia di recupero è almeno anche la percentuale minima del riferimento PI. I due timer di guasto sono indipendenti; in comando percentuale manuale si verifica la sola rotazione.

Guasto attivo con richiesta di marcia: canale al 100% PWM, in Auto anche l'altro. Il canale sano può mostrare `support_full_speed` senza allarme proprio. Il PI non integra durante la forzatura e conserva il riferimento; la ripresa richiede velocità adeguata e stabile, senza cicli di spegnimento/riavvio.

Il comando manuale zero arresta il canale conservando l'allarme (`fault_stopped`). Al successivo avvio viene verificato il recupero sotto comando massimo. Le notifiche di stato/allarme sono indipendenti dall'intervallo di telemetria.

**Collaudo confermato dall'autore:** TACH scollegato → allarme; TACH ricollegato → recupero corretto. Canale e modalità della prova non sono stati specificati: non si dichiara verificata sul banco ogni combinazione o la distinta condizione di velocità insufficiente.

## Verifiche svolte e punto di consegna

- Test host già superati per PWM/manuale, PI e anti-windup, tempo effettivo e rollover, diagnostica e recupero, integrazione Auto/Manuale, curve termiche, filtro/rampe, priorità e isteresi, standby e risveglio, gestione sonde, configurazioni simulate e scheduler MQTT.
- Build con rilettura CRC e log globale a livello `ERROR` riuscita: RAM **46668/81920 byte (57,0%)**, flash **409803/1044464 byte (39,2%)**.
- Il README contiene struttura dei moduli, file persistenti, istruzioni operative e procedure per ripetere i collaudi.

Il lavoro può fermarsi allo stato attuale. Le seguenti sono verifiche di estensione/qualifica, non nuovi sviluppi funzionali richiesti né prove già dichiarate completate:

1. Collaudo termico sotto carico e taratura finale sul contenitore completato.
2. Verifica hardware estesa di sovratemperatura, sonde assenti, tutti i risvegli standby e priorità fra protezioni.
3. Diagnostica in entrambe le modalità/canali, velocità insufficiente e persistenza dei relativi parametri e dello standby.
4. Gradini PI verso il basso, riferimenti estremi, riavvio con sonda assente, interruzioni Wi-Fi/MQTT e ripristino HA.
5. Recupero con FLASH, credenziali Wi-Fi errate e cambio password amministrativa, finora non confermati separatamente.

## Chiusura della sessione — 6 dicembre 2026

L'autore conferma il collaudo dello standby e non richiede ulteriori attività funzionali. Documentazione consolidata, rimosse indicazioni obsolete di funzioni ancora da implementare, preservati i risultati di misura e aggiunto al README il disclaimer sul progetto generato con Intelligenza Artificiale. Nessuna modifica a codice, parametri salvati o configurazioni hardware.
