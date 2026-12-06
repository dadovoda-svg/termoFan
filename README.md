# termoFan

Firmware per NodeMCU 1.0 (ESP8266, modulo ESP-12F) per il controllo di due canali ventola PWM con tachimetro, tre sonde DS18B20, MQTT e integrazione Home Assistant. Include portale autenticato, configurazioni persistenti, PI indipendenti, termoregolazione automatica, standby e diagnostica guasti.

**Stato consolidato al 6 dicembre 2026:** funzioni previste implementate; l'autore ha confermato connettività, controlli manuali, letture e calibrazione delle sonde, taratura iniziale PI, allarme TACH con recupero, arresto in standby dopo 60 s e riavvio scaldando una sonda interna. Il collaudo termico sotto carico resta rinviato al completamento del contenitore. Risultati e limiti delle verifiche sono raccolti in [progress.md](progress.md).

## Disclaimer — progetto generato con Intelligenza Artificiale

Il progetto termoFan è stato generato e sviluppato con il supporto di strumenti di **Intelligenza Artificiale**, inclusi il codice firmware e la documentazione, attraverso un processo iterativo guidato dall'autore. I requisiti e le scelte progettuali sono stati definiti con l'autore e i collaudi hardware riportati sono stati eseguiti dall'autore.

Il progetto è sperimentale e può contenere errori o limitazioni. La generazione tramite IA e i collaudi descritti non garantiscono l'assenza di difetti né costituiscono una certificazione di sicurezza o affidabilità. Prima dell'impiego occorre verificare codice, cablaggio, alimentazione e comportamento sul proprio hardware.

## Consultazione

- [Compilare e caricare](#compilare-e-caricare), [primo accesso](#primo-accesso-e-recupero) e [pin](#assegnazione-dei-pin).
- [Home Assistant](#mqtt-e-home-assistant), [controllo PI](#controllo-pi-indipendente-in-rpm) e [comando manuale](#comando-percentuale-manuale).
- [Termoregolazione e standby](#termoregolazione-automatica-dellarmadio-sturmtruppen), [diagnostica](#diagnostica-delle-ventole) e [intervallo di pubblicazione](#intervallo-di-pubblicazione-verso-home-assistant).
- [Sonde, nomi e correzioni](#tre-temperature-ds18b20), [struttura e persistenza](#struttura-del-firmware-e-persistenza), [risultati dei collaudi](progress.md).

Le procedure di collaudo nelle sezioni successive servono anche a ripetere le verifiche dopo modifiche o su un nuovo esemplare: non indicano che tutte le prove siano ancora da eseguire.

## Diagnostica delle ventole

Il portale autenticato contiene **Diagnostica ventole**, con sette parametri indipendenti per ciascun canale. **Salva diagnostica** memorizza entrambi i canali in `/fan-health.v1`, usando il salvataggio autenticato con file temporaneo e verifica. Le impostazioni diventano attive solo dopo un salvataggio riuscito e vengono ricaricate al boot. Sono configurabili esclusivamente nel portale; i parametri non sono esportati su MQTT.

| Parametro | Default | Intervallo |
| --- | ---: | --- |
| Tolleranza di avviamento e rientro | 15 s | 1–300 s |
| Soglia di rotazione assente | ≤30 RPM | 0–300 RPM |
| Ritardo allarme rotazione assente | 5 s | 1–300 s |
| Velocità minima rispetto al riferimento PI | 70% | 1–100% |
| Ritardo allarme velocità insufficiente | 15 s | 1–600 s |
| RPM minimi per recupero al massimo | 2300 RPM | Maggiore della soglia di arresto, massimo 3000 |
| Conferma continua di recupero | 10 s | 1–300 s |

La valutazione usa i campioni tachimetrici locali, circa uno al secondo, senza attendere la pubblicazione verso HA. La tolleranza iniziale comincia dal primo campione con comando di marcia. Dopo questo periodo, RPM ≤ soglia per il ritardo previsto generano **Rotazione non rilevata** (`rotation_not_detected`): non si distingue un motore fermo da un filo TACH assente. I ritardi sono misurati sul tempo effettivo, non contando i campioni.

In PI viene controllata anche la velocità rispetto al riferimento: sotto `riferimento × percentuale minima / 100` per il ritardo previsto genera **Velocità insufficiente** (`insufficient_speed`). I due timer sono indipendenti: pochi impulsi intermittenti non nascondono una velocità continuamente insufficiente. I normali cambi di riferimento non azzerano continuamente la diagnostica; il ritardo deve quindi coprire i transitori del PI. Un riferimento irraggiungibile o un limite PI troppo restrittivo possono attivare questo allarme anche senza guasto meccanico.

Nel comando percentuale manuale viene verificata la sola rotazione, senza stimare gli RPM da una curva PWM non calibrata. Questo consente il funzionamento già collaudato all'1% logico (10% PWM, circa 85/111 RPM). Le soglie vanno adattate se si usano velocità molto basse rispetto alla risoluzione tachimetrica.

### Reazione e rientro

Con allarme attivo e comando di marcia, il canale guasto viene forzato al **100% PWM**. In modalità termica **Automatica** anche l'altro canale viene forzato al massimo; il canale sano mostra `support_full_speed` e non viene falsamente dichiarato guasto. In Manuale l'altro canale conserva il proprio comando. I limiti dei PI vengono bypassati dalla forzatura.

La richiesta manuale o il riferimento RPM vengono conservati separatamente dall'uscita forzata; il PI non integra mentre la diagnostica forza il canale. L'allarme si cancella solo dopo RPM almeno pari alla soglia di recupero per tutto il tempo configurato; in PI la soglia è il massimo fra RPM di recupero e percentuale minima del riferimento corrente. Un valore insufficiente interrompe il conteggio. Per esempio, con i default 800 RPM al comando massimo non bastano: servono almeno 2300 RPM per 10 s continui.

Al rientro si riprende il comando normale o il PI, con una nuova tolleranza iniziale; un eventuale guasto residuo viene rilevato di nuovo. Non sono previsti cicli automatici di arresto/riavvio o interruzione dell'alimentazione. L'emergenza termica resta prioritaria: se richiede già il massimo, il recupero diagnostico non riduce la ventilazione richiesta dalla temperatura.

Un comando esplicito zero in Manuale arresta il canale, ma conserva l'allarme (`fault_stopped`). Alla successiva richiesta di marcia viene applicato il massimo per verificare il recupero. Il cambio Auto→Manuale arresta entrambi i canali conservando gli allarmi. La configurazione è persistente; allarmi e timer sono invece di runtime e ripartono dopo reset. Salvare nuovi parametri non cancella un allarme attivo, ma riavvia le osservazioni e l'eventuale conferma del rientro.

### Home Assistant e log

Per ciascun canale sono pubblicate due nuove entità diagnostiche: **Ventola N stato** e **Ventola N allarme** (binary sensor di classe `problem`). Gli attributi includono `reason` e `forced`. Il [binary sensor MQTT](https://www.home-assistant.io/integrations/binary_sensor.mqtt/) usa il topic `termofan/<id>/fan<n>/health/state` insieme al sensore di stato:

```json
{"state":"rotation_not_detected","alarm":true,"reason":"rotation_not_detected","forced":true}
```

Stati: `off`, `starting`, `running`, `pending_rotation`, `pending_speed`, `rotation_not_detected`, `insufficient_speed`, `recovering`, `fault_stopped`, `support_full_speed`, `tach_test`. Gli allarmi vengono pubblicati al cambiamento e ripubblicati alla riconnessione/Discovery, con disponibilità del nodo. Nessun campo temperatura/PWM/RPM è aggiunto al topic diagnostico: la loro cadenza rimane quella configurata nel portale. Non c'è una scadenza fissa che renda indisponibile uno stato stabile fra due eventi.

Il log seriale `FAN HEALTH` segnala le transizioni, mentre `FAN CTRL` include `forced=0/1`. Durante il collaudo `T` non vengono rilevati nuovi guasti e la forzatura diagnostica è sospesa; eventuali allarmi precedenti restano memorizzati in RAM e visibili, con stato `tach_test`. Il test termina normalmente con i canali spenti; al successivo comando tornano applicabili controllo e rientro diagnostici. Il salvataggio della diagnostica è rifiutato durante `T`.

Viene controllato il solo TACH cablato di ciascun canale: eventuali altre ventole sul rilancio PST prive di tachimetro separato non sono verificate individualmente.

### Collaudo sulla scheda

1. Verificare che entrambe le nuove coppie stato/allarme compaiano in HA e che i parametri siano mantenuti dopo riavvio.
2. In Manuale comandare un canale in marcia e scollegare solo il suo TACH: dopo tolleranza e ritardo verificare allarme, massimo sul canale interessato e indipendenza dell'altro.
3. Ricollegare il TACH: il rientro deve avvenire solo dopo RPM adeguati mantenuti per il tempo previsto. Comandare zero durante un allarme per verificare arresto e allarme conservato.
4. Ripetere in Automatica: verificare massimo su entrambi, allarme solo sul canale interessato e ritorno alla termoregolazione dopo recupero.
5. Per provare la velocità insufficiente, usare temporaneamente un riferimento alto e un limite comando PI basso, mantenendo le ventole libere di girare; dopo la prova ripristinare limite e parametri. Il controllo diagnostico bypassa quel limite al guasto.
6. Verificare ricezione immediata degli allarmi anche impostando un lungo intervallo di telemetria e che il test `T` resti utilizzabile.

Build e test simulati riusciti. **L'autore conferma allarme scollegando il TACH e recupero dopo riconnessione**; non sono documentate tutte le combinazioni canale/modalità né ogni condizione della procedura sopra. La dashboard viene inviata per sezioni per contenere l'uso dell'heap dell'ESP8266, dato il numero di parametri.

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/native/fan_health.cpp -o .pio/fan-health-test
.pio/fan-health-test
g++ -std=c++11 -Wall -Wextra -Werror -Itests/native -Isrc tests/native/fan_health_integration.cpp src/Fans.cpp -o .pio/fan-health-integration-test
.pio/fan-health-integration-test
```

## Termoregolazione automatica dell'armadio sturmtruppen

In Home Assistant il selettore **Termoregolazione** offre `Automatica` e `Manuale`. La prima installazione è Manuale; modalità e parametri sono persistenti in `/thermal.v2`, salvati con la configurazione autenticata su LittleFS. Il formato precedente `/thermal.v1` viene importato conservando curve, rampe, soglie, limiti RPM e modalità già salvati e aggiungendo i default dello standby. Il primo salvataggio crea il formato v2. Una selezione ripetuta della modalità già attiva non riscrive la flash. Se il salvataggio fallisce, la modalità precedente resta attiva.

In Automatica il firmware calcola i due riferimenti RPM e li affida ai PI; i controlli manuali percentuale/RPM in HA sono indisponibili e i loro comandi MQTT sono rifiutati. I sensori continuano a funzionare. Passando a Manuale entrambe le ventole vengono fermate, quindi si possono usare percentuale o riferimento RPM indipendentemente come prima. Le protezioni termiche automatiche agiscono solo in Automatica. Un riavvio ripristina la modalità salvata: in Auto senza letture interne valide comanda subito il 100% PWM; in Manuale parte spento. La perdita di MQTT/Wi-Fi non ferma la regolazione automatica locale.

### Ruoli fisici delle sonde

| Ruolo | ROM fissa | Posizione e funzione |
| --- | --- | --- |
| Esterna | `28dc58d600000004` | Temperatura dell'ambiente in cui si trova l'armadio |
| Superiore | `289fc3d4000000e8` | Soffitto del piano 4, vicino all'estrazione posteriore alta (canale 2) |
| Inferiore | `283fa3d4000000a5` | Parte alta centrale del piano 1, sopra l'immissione frontale bassa (canale 1) |

I piani, dal basso, ospitano siperciuk; ratman e cattivik; coccobill e switch 2,5 Gbps; switch 8 porte 1 Gbps. I ruoli sono associati alla ROM, non all'indice di enumerazione né al nome amichevole. Rinominare una sonda non cambia la logica; sostituirla con una ROM diversa richiede un aggiornamento esplicito dell'associazione.

### Parametri dal portale

La sezione **Termoregolazione** del portale autenticato mostra modalità, stato e tutti i parametri seguenti. **Salva termoregolazione** salva l'insieme solo se tutti i valori e le relazioni fra soglie sono validi; nessun parametro termico è esportato come controllo HA.

| Parametro | Valore iniziale |
| --- | ---: |
| Temperatura interna di richiesta minima/massima | 30 / 40 °C |
| Aumento sull'ambiente di richiesta minima/massima | 8 / 18 °C |
| Coordinamento fra canali | 0,80 |
| Tempo caratteristico del filtro esponenziale | 15 s |
| Rampa crescente / decrescente | 300 / 100 RPM ogni 5 s |
| Soglia di allarme / rientro | 45 / 42 °C |
| Permanenza sotto soglia per rientro | 30 s |
| Validità dell'ultima lettura interna | 15 s |
| Canale 1 minimo / massimo normale | 600 / 2800 RPM |
| Canale 2 minimo / massimo normale | 600 / 2800 RPM |

Per ciascuna zona si calcola una richiesta fra 0 e 1, scegliendo il massimo fra due curve lineari saturate: temperatura assoluta e differenza zona–ambiente. I valori usati sono le temperature corrette dagli offset e filtrate. Richiesta canale 1 = `max(D_inferiore, coordinamento × D_superiore)`; canale 2 = `max(D_superiore, coordinamento × D_inferiore)`. Il riferimento di ogni canale è `minimo + richiesta × (massimo − minimo)`, con rampe. Il minimo è mantenuto durante la ventilazione normale; lo standby descritto sotto permette l'arresto completo in condizioni fresche.

### Standby automatico

Nel portale la sezione **Standby automatico** consente abilitazione/disabilitazione, temperatura ambiente di riavvio (default 25 °C), tre isteresi positive (interna, ambiente e incremento, default 1 °C ciascuna) e ritardo di conferma (default 60 s, configurabile 1–3600 s). **Salva standby** memorizza insieme alla configurazione termica e applica senza reboot. I minimi delle curve termiche già configurabili definiscono le soglie di riavvio interna e di incremento: variandoli si aggiornano coerentemente anche le soglie di arresto, mostrate nel form.

| Condizione | Arresto con default | Riavvio con default |
| --- | --- | --- |
| Temperature interne | Entrambe <29 °C (minimo curva 30 meno isteresi 1) | Una ≥30 °C |
| Temperatura ambiente | <24 °C (25 meno isteresi 1) | ≥25 °C |
| Incrementi delle interne rispetto all'ambiente | Entrambi <7 °C (minimo curva 8 meno isteresi 1) | Uno ≥8 °C |

L'arresto richiede tutte le condizioni di raffreddamento vere per 60 s continui, tutte e tre le sonde valide/fresche e nessun allarme ventola. Sia le temperature corrette correnti sia quelle filtrate devono confermare le condizioni di arresto; il tempo del filtro può quindi precedere quello di conferma. Un errore o una condizione non più soddisfatta azzera il conteggio. Le uguaglianze alle soglie di arresto non bastano a far partire il timer.

In standby entrambi i riferimenti PI vengono portati a 0 e gli integrali azzerati, con PWM ventola 0%. Lo stato diagnostico delle ventole è `off`: RPM nulli intenzionali non generano allarmi. Le tre sonde continuano a essere lette, la supervisione termica resta attiva e la modalità generale rimane **Automatica**.

Il riavvio avviene al primo superamento di una soglia di riavvio, usando la misura corretta non filtrata per evitare ritardi del filtro. Ripartono i normali riferimenti, almeno pari ai minimi configurati (600 RPM iniziali), con i PI e la tolleranza diagnostica di avviamento. Non ci sono impulsi di avvio aggiuntivi. Nell'intervallo fra soglia di arresto e riavvio le ventole già ferme restano ferme.

Qualunque sonda non valida o vecchia fa uscire dallo standby e annulla la conferma: per la sola Esterna si torna alla ventilazione minima/curva assoluta (`ambient_fallback`); una interna brevemente non valida riattiva la ventilazione, e al timeout scatta il massimo previsto. Sovratemperatura e allarmi ventola restano prioritari e impediscono lo standby. Il guasto TACH non è diagnosticabile mentre una ventola è intenzionalmente ferma: sarà valutato alla successiva marcia secondo le soglie già previste.

Home Assistant mostra `standby` sia negli attributi del selettore **Termoregolazione** sia nel nuovo sensore **Stato termoregolazione**. Questi cambiamenti vengono inviati subito sul topic di stato termico; temperature/PWM/RPM mantengono l'intervallo di telemetria scelto, quindi la relativa visualizzazione può aggiornarsi più tardi.

Abilitazione, soglie, isteresi e ritardo sono persistenti; il timer di conferma e lo stato di riposo sono runtime. Al riavvio in Auto si ricomincia con le protezioni di avvio e una nuova conferma. Salvare parametri termici o standby reinizializza il filtro e la conferma e può riattivare la ventilazione. Il passaggio a Manuale conserva i parametri dello standby ma lo disattiva operativamente.

**Collaudo confermato dall'autore:** le ventole si fermano dopo 60 s e ripartono scaldando una sonda interna. Per ripetere la prova, in Auto con tutte le sonde intorno a 21 °C attendere il ritardo dopo la conferma delle condizioni e verificare riferimenti/PWM zero, allarmi assenti e `standby` in HA. I risvegli per ambiente/incremento, gli errori sonde e le priorità sono coperti dai test simulati; le rispettive prove hardware e la persistenza dei nuovi parametri standby non sono state confermate separatamente.

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/native/thermal_standby.cpp -o .pio/thermal-standby-test
.pio/thermal-standby-test
```

Esempio a regime con i default: ambiente 22 °C, superiore 34 °C, inferiore 29 °C → richieste circa 0,32/0,40 → riferimenti circa 1304/1480 RPM. Non è una promessa di portata bilanciata: i due canali possono avere più ventole e resistenze aerodinamiche differenti.

Le rampe scalano con il tempo trascorso fra aggiornamenti, ma non recuperano più di un passo dopo ritardi prolungati. Filtro e richiesta vengono aggiornati con nuove misure, circa ogni 5 s; i PI mantengono il proprio periodo di circa 1 s e l'invio HA conserva l'intervallo impostato. Il salvataggio dei parametri reinizializza i filtri, conserva la richiesta corrente e un eventuale allarme attivo e riavvia il conteggio di rientro. Cambiare minimi/massimi può comunque limitare subito il riferimento al nuovo intervallo.

### Protezioni e dati non validi

Una temperatura interna valida **non filtrata** almeno pari a 45 °C attiva il 100% PWM su entrambi i canali, senza rampe e bypassando PI, limite comando PI e massimo RPM normale. Il ritorno al PI richiede entrambe le letture interne valide e sotto 42 °C per 30 s continui; un nuovo aumento o errore interrompe il conteggio. Le soglie sono configurabili e riguardano l'aria, non la temperatura dei chip.

Un errore interno breve mantiene l'ultima temperatura valida; durante questa fase le richieste possono aumentare ma non diminuire. Quando una misura interna non è mai stata disponibile o la sua età raggiunge il timeout configurato, entrambi i canali vanno al 100% PWM. Il recupero avviene quando entrambe le misure sono nuovamente fresche; dopo la massima ventilazione i riferimenti ripartono dai massimi normali e scendono con la rampa. La freschezza usa il timestamp della lettura riuscita, non quello della pubblicazione MQTT.

Se la sonda Esterna è non valida o vecchia, la regolazione continua sulle sole temperature assolute (`ambient_fallback`). Non viene usata una temperatura ambiente inventata. Queste valutazioni locali restano indipendenti dall'intervallo di telemetria.

Lo stato è visibile nel portale, negli attributi del selettore HA e nel sensore **Stato termoregolazione**: `manual`, `regulating`, `standby`, `ambient_fallback`, `internal_sensor_fault`, `overtemperature`, `tach_test`. Il log seriale `THERMAL` riporta riferimenti e attivazione del massimo; il log `FAN CTRL` resta disponibile per i PI. In emergenza i campi PI dei canali appaiono manuali e con riferimento zero perché viene comandato direttamente il PWM; il selettore generale resta Automatica e lo stato indica la causa.

MQTT: `termofan/<id>/thermal/mode/set` accetta `Automatica` o `Manuale`; `termofan/<id>/thermal/state` conferma `mode`, `status`, `test`. Discovery del selettore: `homeassistant/select/<id>/thermal_mode/config`. Nessuna temperatura/PWM/RPM è aggiunta a questo topic di conferma; restano sulle pubblicazioni temporizzate già previste. I comandi sono non retained. Il selettore usa [MQTT Select di Home Assistant](https://www.home-assistant.io/integrations/select.mqtt/).

Il test seriale `T` richiede prima il passaggio persistente a Manuale; se il salvataggio fallisce il test non parte. Durante il test sono rifiutati Auto e salvataggi termici. Alla fine resta Manuale e spento: per riprendere la termoregolazione scegliere nuovamente Automatica.

### Collaudo della termoregolazione

1. Caricare il firmware e controllare nel portale soglie, ruoli e guadagni PI già salvati (Kp 0,01, Ki 0,005).
2. Scegliere Automatica in HA: controlli diretti indisponibili; durante la ventilazione normale i riferimenti non scendono sotto 600 RPM. Con standby abilitato e condizioni fresche confermate per il tempo previsto passano a 0; disabilitare lo standby dal portale se si desidera ventilazione minima continua.
3. Scaldare gradualmente una sonda interna: verificare aumento della relativa richiesta e collaborazione dell'altro canale. Usare il log e i riferimenti negli attributi HA per osservare la risposta.
4. Verificare scollegamento della sonda esterna (fallback), di una interna (massimo dopo timeout) e successivo recupero.
5. Per provare l'allarme usare una soglia temporaneamente adatta al banco, rispettando le relazioni del form; verificare massimo immediato e tempo di rientro. Ripristinare i valori concordati.
6. Passare a Manuale e verificare arresto e comandi indipendenti; verificare persistenza di modalità/parametri dopo reset e continuità Auto quando il broker non è raggiungibile.

Build e test simulati riusciti. Sul banco sono confermati funzionamento Auto a circa 600 RPM e standby con risveglio da sonda interna. Il collaudo termico sotto carico e la verifica completa delle protezioni sul contenitore definitivo restano attività successive. Test host di curve e integrazione:

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/native/thermal_control.cpp -o .pio/thermal-control-test
.pio/thermal-control-test
g++ -std=c++11 -Wall -Wextra -Werror -Itests/native -Isrc tests/native/thermal_integration.cpp src/Thermal.cpp src/Fans.cpp -o .pio/thermal-integration-test
.pio/thermal-integration-test
```

## Assegnazione dei pin

| Funzione | Pin NodeMCU |
| --- | --- |
| PWM1, PWM2 | D1 / GPIO5, D2 / GPIO4 |
| TACH1, TACH2 | D5 / GPIO14, D6 / GPIO12 |
| Bus OneWire per tre DS18B20 | D7 / GPIO13 |

La misura dei due TACH assume due impulsi per giro. Il firmware genera PWM a 25 kHz; in Manuale parte spento, mentre in Automatica ripristina la logica termica e le protezioni. Le tre sonde condividono D7, alimentazione a 3,3 V e GND, con una sola resistenza da 4,7 kΩ fra DATA e 3,3 V. È richiesta alimentazione esterna a tre fili, non parassita.

Le ARCTIC P8 Slim PWM PST sono alimentate a 12 V. Ciascun PWM usa un NPN 2SC1815 open collector, base tramite 2,2 kΩ, pull-down da 10 kΩ sul lato GPIO e pull-up da 4,7 kΩ a 5 V sul collettore; il firmware compensa l'inversione. I TACH open collector hanno pull-up da 4,7 kΩ a 3,3 V. Massa comune fra alimentatore, step-down 12→5 V, NodeMCU, sensori e ventole. Il modulo step-down non isolato incorpora i condensatori; il suo 5 V alimenta la NodeMCU, non i motori delle ventole. Verificare il pinout reale dei transistor. Una catena PST espone solo il tachimetro cablato, non lo stato individuale di tutte le ventole.

## Controllo PI indipendente in RPM

Nel dispositivo Home Assistant compaiono anche **Ventola 1 riferimento RPM** e **Ventola 2 riferimento RPM**, numeri interi da 0 a 3000 RPM. L'invio di un riferimento attiva il PI sul relativo canale; 0 arresta immediatamente quel canale e azzera il suo integrale. L'invio di una percentuale dallo slider velocità riporta solo quel canale in manuale e azzera il riferimento RPM. È possibile usare un canale in PI e l'altro in manuale. In PI lo slider percentuale mostra il comando calcolato: modificarlo significa tornare al manuale.

Gli RPM misurati e il PWM sono pubblicati secondo l'intervallo impostato nel portale. Comando percentuale, riferimento e modalità sono confermati separatamente e subito. Il campo `mode` (`pi` o `manual`) compare negli attributi del riferimento RPM. Il comando RPM è `termofan/<id>/fan<n>/rpm/set` con payload intero 0–3000. I comandi non sono retained. Non sono pubblicati i parametri del regolatore.

Nel portale autenticato, la sezione **Regolatori PI ventole** permette di impostare indipendentemente:

| Parametro | Significato | Default | Intervallo |
| --- | --- | ---: | --- |
| Kp | Comando percentuale per RPM di errore | 0,02 | 0–1 |
| Ki | Comando percentuale per RPM di errore al secondo | 0,01 | 0–1 |
| Limite comando PI | Massimo comando percentuale logico, prima della scala PWM 10–100% | 100% | Intero 1–100% |

Almeno uno tra Kp e Ki deve essere positivo. **Salva parametri PI** memorizza entrambi i canali in `/fan-pi.v1` con la persistenza autenticata già usata per la configurazione; solo dopo il successo applica i parametri in RAM. La chiave di installazione deve essere conservata anche per poter rileggere questi dati. Il salvataggio mantiene riferimenti e modalità attivi e reinizializza l'integrale dal comando corrente; può comportare un transitorio. La pagina mostra lo stato al caricamento: ricaricarla per vedere nuove misure.

L'algoritmo usa `errore = riferimento RPM − RPM misurati` e `comando = Kp × errore + integrale`. Aggiorna il PI solo con un nuovo campione tachimetrico, circa ogni secondo. Il tempo effettivo è usato nel calcolo RPM; l'integrazione usa lo stesso intervallo, limitato a 2 s per evitare accumuli dopo un blocco prolungato del loop. L'integrale è limitato fra 0 e il limite comando; l'integrazione è sospesa quando spingerebbe ulteriormente nella direzione di saturazione (anti-windup). L'uscita è arrotondata alla percentuale intera e trasformata nel PWM ventola già collaudato. Non è previsto un impulso di avvio separato: a riferimento positivo e RPM nulli l'errore fa aumentare il comando.

I default firmware Kp 0,02 e Ki 0,01 differiscono dai **valori collaudati dall'autore: Kp 0,01, Ki 0,005, limite 100%**, validati a 1500/2200 RPM. Usare il portale per adottare questi ultimi: le impostazioni salvate hanno precedenza. Un riferimento superiore alla velocità fisicamente raggiungibile porta alla saturazione; il limite HA di 3000 RPM non è una garanzia di velocità. Alle basse velocità resta la quantizzazione di circa 30 RPM per impulso sulla finestra di 1 s. La diagnostica può forzare il massimo in caso di rotazione assente o velocità insufficiente, congelando il PI durante la forzatura.

Al reset in modalità generale Manuale entrambi i canali sono spenti; i parametri PI vengono ripristinati ma i riferimenti RPM manuali non sono persistenti. In modalità generale Automatica la termoregolazione imposta i riferimenti (o il massimo d'emergenza). Durante una perdita Wi-Fi/MQTT un PI attivo continua localmente. Il test `T` porta in Manuale, disattiva entrambi i PI, rifiuta i comandi e termina con entrambe le ventole spente. Il salvataggio dei parametri è rifiutato durante il test.

### Collaudo PI al banco

A ogni campione (circa 1 s) la seriale emette una riga `FAN CTRL` con `t_ms` dall'avvio, `dt_ms` effettivo e, per entrambi i canali, `mode`, `ref` (RPM), `measured` (RPM), `pwm` (%) e `command` (% logica). Gli RPM descrivono l'intervallo appena concluso; PWM e comando sono quelli appena aggiornati dal PI per l'intervallo successivo. In manuale `ref=0` indica l'assenza di un riferimento PI e non un comando di arresto. Il test `T` conserva il proprio formato di log.

Esempio: `FAN CTRL t_ms=12000 dt_ms=1005 | F1 mode=PI ref=1500 RPM measured=1490 RPM pwm=47% command=42% | F2 mode=PI ref=2200 RPM measured=2195 RPM pwm=76% command=74%`.

Il messaggio di ricezione del riferimento riporta anche Kp, Ki e limite correnti, per associare il log alla taratura. I guadagni non sono pubblicati in MQTT.

Taratura iniziale confermata: con Kp 0,01, Ki 0,005 e limite 100%, nel tratto a regime le medie sono 1500,3/2199,2 RPM, con PWM 48–49%/68–69% e senza oscillazioni ampie o crescenti. I risultati completi e i limiti della validazione sono in [progress.md](progress.md).

1. Caricare il firmware; per riprodurre il collaudo dell'utente impostare Kp 0,01, Ki 0,005, limite 100% su entrambi i canali e salvare.
2. Impostare da HA 1500 RPM sul canale 1, con canale 2 spento: registrare andamento di RPM e PWM fino a regime.
3. Impostare 2200 RPM sul canale 2 e verificare che il primo resti regolato a 1500 RPM.
4. Variare i riferimenti, poi impostare 0 su un canale e verificare arresto e indipendenza dell'altro.
5. Provare il ritorno al manuale tramite slider e il successivo ritorno al PI tramite riferimento RPM.
6. Salvare guadagni diversi per ciascun canale, riavviare e verificare i parametri conservati e le ventole inizialmente spente.

Build e test host sono riusciti (PI, anti-windup, indipendenza, stop, limiti, ritardi e convergenza di un impianto simulato); la taratura sul sistema reale è validata ai due punti riportati, senza estensione automatica a ogni velocità o carico. Test PI host:

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/native/pi_controller.cpp -o .pio/pi-controller-test
.pio/pi-controller-test
```

## Comando percentuale manuale

Nel dispositivo MQTT termoFan sono aggiunte sei entità:

| Canale | Comando numerico, slider 0–100% | Sensori |
| --- | --- | --- |
| 1 — D1/GPIO5, TACH D5/GPIO14 | Ventola 1 velocita | Ventola 1 PWM (%), Ventola 1 RPM |
| 2 — D2/GPIO4, TACH D6/GPIO12 | Ventola 2 velocita | Ventola 2 PWM (%), Ventola 2 RPM |

Il comando 0 spegne; 1–100 viene scalato fra PWM ventola 10–100%, con arrotondamento per difetto al punto percentuale. Il sensore PWM mostra il duty elettrico sul connettore della ventola, non quello complementare sul GPIO. La velocità richiesta è una scala di comando, non una percentuale misurata degli RPM massimi. Il sensore RPM è ricavato dal tachimetro, assumendo due impulsi per giro, e calcolato internamente circa ogni secondo sul tempo effettivo; la pubblicazione in HA segue l'intervallo configurato.

Per il canale `<n>` (1 o 2):

- comando: `termofan/<id>/fan<n>/speed/set`, payload intero ASCII da `0` a `100`;
- telemetria temporizzata: `termofan/<id>/fan<n>/state`, JSON `{"pwm":54,"rpm":1686}`;
- conferma dei controlli: `termofan/<id>/fan<n>/control/state`, JSON `{"speed":50,"target_rpm":0,"mode":"manual","automatic":false,"test":false}`;
- Discovery: `homeassistant/number/<id>/fan<n>_speed/config` e `homeassistant/sensor/<id>/fan<n>_pwm/config`, `fan<n>_rpm/config`.

I comandi HA sono non retained e non ottimistici: lo slider riceve conferma dal firmware. I payload vuoti, non numerici e fuori intervallo sono ignorati. Discovery è retained, gli stati sono non retained. PWM e RPM seguono l'intervallo di telemetria e una scadenza adattata a esso; gli RPM sono nulli fino al primo campionamento. I controlli ricevono conferma immediata e aggiornamenti su cambiamento di comando/modalità/test. Non pubblicare manualmente comandi retained: il client MQTT attuale non espone il flag retain al callback e un comando retained esterno sarebbe rieseguito alla sottoscrizione.

## Intervallo di pubblicazione verso Home Assistant

Nel portale autenticato, **Invio dati a Home Assistant → Intervallo di invio (secondi)** imposta un intervallo comune per temperature, PWM e RPM: da 1 a 3600 s, default 5 s. **Salva intervallo** lo memorizza in LittleFS (`/telemetry.v1`) usando la persistenza autenticata già prevista per le impostazioni. Solo dopo un salvataggio riuscito il nuovo valore viene applicato; al riavvio viene ricaricato, mentre configurazione assente/non valida usa 5 s. Non vengono modificati i file delle credenziali esistenti.

Le tre temperature vengono lette ogni 5 s e il tachimetro/PI continua a circa 1 s, indipendentemente dal parametro. Anche le stampe seriali di collaudo mantengono il proprio ritmo. Il nuovo scheduler MQTT pubblica gli ultimi valori disponibili allo scadere dell'intervallo, anche se invariati. Non calcola medie, non accoda tutte le letture intermedie e non invia raffiche per recuperare invii saltati. Con intervallo 1 s una temperatura può quindi essere ripubblicata uguale più volte fra due conversioni.

Le conferme dei comandi e lo stato delle modalità usano il topic separato `/control/state`, che non include PWM o RPM: restano immediati e non spostano il timer della telemetria. IP/RSSI continuano con il precedente periodo di 60 s; disponibilità del nodo, sottoscrizioni e riconnessioni conservano il proprio comportamento.

La Discovery imposta `expire_after = max(20, 3 × intervallo + 5)` secondi per temperature, PWM e RPM (ad esempio 95 s per intervallo 30 s). All'avvio/riconnessione, alla richiesta `homeassistant/status=online` e agli aggiornamenti Discovery (nomi/offset/nuove sonde/intervallo) viene inviata una fotografia immediata, da cui riparte il periodo. Sono eventi di sincronizzazione, oltre alla normale cadenza periodica. Gli errori delle sonde e il loro recupero sono valutati localmente subito, ma la relativa telemetria/disponibilità per sonda viene inviata al prossimo invio previsto.

Per il collaudo impostare 30 s, verificare la cadenza dei topic temperatura e `/fan<n>/state`, poi impartire un comando RPM: il controllo deve confermarsi subito su `/control/state`, mentre PWM/RPM attendono il successivo invio. La seriale deve continuare a mostrare il PI circa ogni secondo e temperature circa ogni 5 s. Riavviare la scheda e verificare 30 s ancora presente nel portale. Verificare inoltre che le entità restino disponibili fra gli invii e dopo riavvio HA.

Test host dello scheduler (limiti, scadenza, tentativi, ritardi e rollover):

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Isrc tests/native/telemetry_schedule.cpp -o .pio/telemetry-schedule-test
.pio/telemetry-schedule-test
```

Durante il collaudo `T` gli slider risultano indisponibili e il firmware rifiuta i comandi manuali. I sensori continuano a mostrare PWM e RPM del test. A fine test entrambi i canali restano spenti e i comandi tornano disponibili.

In modalità generale Manuale la perdita Wi-Fi/MQTT conserva il comando applicato; un riavvio lascia le ventole spente. Gli errori delle sonde non modificano il comando manuale. In Automatica intervengono invece la regolazione e le protezioni descritte sopra.

### Collaudo dei comandi

1. Caricare il firmware e verificare la presenza dei due slider e dei quattro sensori nel dispositivo MQTT.
2. Impostare ventola 1 a 100% e ventola 2 a 0%: verificare PWM 100/0 e circa 3000/0 RPM dopo l'assestamento.
3. Invertire i comandi e verificare che rispondano i canali corretti.
4. Provare 50% e 1%: PWM attesi 54% e 10%. Impostare infine entrambi a 0% e verificare l'arresto.
5. Avviare `T`: verificare indisponibilità degli slider e ripristino a fine test.
6. Verificare che un riavvio HA ripristini gli stati visualizzati e che un riavvio della scheda lasci le ventole spente.

Test host del modulo Fans con GPIO/clock simulati:

```sh
g++ -std=c++11 -Wall -Wextra -Werror -Itests/native -Isrc tests/native/fans_manual.cpp src/Fans.cpp -o .pio/fans-manual-test
.pio/fans-manual-test
```

Il test verifica indipendenza dei pin, mapping, limiti, RPM sul tempo reale, blocco dei comandi durante il test e ripresa finale. La Discovery dei comandi usa [MQTT Number di Home Assistant](https://www.home-assistant.io/integrations/number.mqtt/).

## Compilare e caricare

Aprire la cartella che contiene `platformio.ini` in VS Code con PlatformIO. Collegare la NodeMCU via USB e usare **Build**, **Upload** e **Serial Monitor**, oppure eseguire dalla stessa cartella:

```sh
pio run -e nodemcuv2
pio run -e nodemcuv2 -t upload
pio device monitor -b 115200
```

PlatformIO usa il framework Arduino e genera `.pio/build/nodemcuv2/firmware.bin`. Alla prima compilazione crea anche `.termofan/ConfigKey.h`. Conservare questa chiave privata e trasferirla se si cambia macchina di build. Una build con una chiave diversa richiede la riconfigurazione delle credenziali sulla scheda.

## Primo accesso e recupero

1. Aprire il monitor seriale a 115200 baud e riavviare la scheda. Al primo avvio collegarsi alla rete Wi-Fi `termoFan-…` usando la password temporanea stampata sulla seriale.
2. Aprire il portale captive oppure visitare `http://10.77.0.1/`. Le credenziali iniziali della pagina sono utente `admin` e password `default`. La password amministrativa si cambia dal portale.
3. Selezionare la rete domestica o digitare l’SSID, inserire la password e scegliere **Verifica e salva rete**. Quando ottiene un IP, la scheda salva la configurazione, chiude l’access point e stampa l’indirizzo LAN sulla seriale.
4. Ricollegarsi alla LAN e aprire il portale al nuovo indirizzo. Per riaprire l’access point di emergenza, tenere premuto **FLASH per 5 secondi a scheda già avviata** e leggere la nuova password Wi-Fi sulla seriale.

Il LED lampeggia rapidamente quando il portale captive è attivo. Durante la riconnessione emette brevi impulsi. Quando il Wi-Fi è collegato emette un lampo di circa 50 ms ogni 20 secondi.

## MQTT e Home Assistant

Nel portale LAN, alla voce **Broker MQTT**, inserire indirizzo, porta (predefinita `1883`) ed eventuali credenziali. Selezionare **Salva broker** e verificare che lo stato passi a **Connesso**. La scheda salva i parametri Wi-Fi, MQTT e amministrativi su LittleFS con ChaCha20-Poly1305. HTTP e MQTT viaggiano senza TLS. La chiave di cifratura è incorporata nel firmware.

Configurare l’integrazione MQTT di Home Assistant sullo stesso broker, con Discovery attivo e prefisso `homeassistant`. In **Impostazioni → Dispositivi e servizi → MQTT → Dispositivi**, cercare `termoFan <chip-id>`. La scheda comunica direttamente con il broker via Wi-Fi, anche in una rete dove Zigbee2MQTT usa lo stesso broker.

Per la diagnostica, sostituire `<id>` con `termofan_` seguito dalle sei cifre esadecimali del chip. Il client ID che compare nel log Mosquitto ha invece la forma `termoFan-<chip-id>`.

| Topic | Uso da parte del firmware |
| --- | --- |
| `homeassistant/sensor/<id>/ip/config` e `homeassistant/sensor/<id>/rssi/config` | Pubblica gli annunci Discovery con retain. |
| `termofan/<id>/state` | Pubblica IP e RSSI in dBm alla connessione e ogni 60 s. |
| `termofan/<id>/availability` | Pubblica la disponibilità. In caso di caduta della connessione il broker invia il Last Will `offline`. |
| `homeassistant/status` | Riceve `online` da Home Assistant e ripubblica annunci e stato. |

## Collaudo tachimetrico

Aprire il monitor seriale a 115200 baud e inviare il carattere `T` maiuscolo o minuscolo. Il firmware esegue automaticamente questi step:

| Step | Velocità richiesta | Durata |
| ---: | ---: | ---: |
| 1 | 100% | 30 s |
| 2 | 75% | 30 s |
| 3 | 50% | 30 s |
| 4 | 25% | 30 s |
| 5 | 1% | 30 s |
| 6 | 0% — arresto | 30 s |

Ogni step comprende 5 secondi iniziali di assestamento, esclusi dalle statistiche, seguiti da circa 25 secondi di misura. I campioni seriali sono marcati `assestamento` o `misura`. Gli RPM sono calcolati sul tempo effettivo trascorso fra i campioni, con lettura anche dell'ultima finestra alla fine dello step. La media finale è calcolata dagli impulsi totali e dal tempo totale misurato; minimo e massimo sono riferiti ai soli campioni validi. Il riepilogo riporta numero di campioni e durata effettiva della misura. Il test non blocca il portale Wi-Fi o la connessione MQTT. Alla fine le ventole vengono lasciate spente.

La sequenza resta 100%, 75%, 50%, 25%, 1%, 0%, per circa 3 minuti complessivi. Non include una prova separata di partenza da fermo all'1%; la regolazione implementata usa un PI senza termine derivativo.

Il test usa due impulsi tachimetrici per giro. Il comando velocità 1–100% viene trasformato linearmente in un PWM ventola compreso tra 10% e 100%; il valore 0% comanda invece un PWM ventola pari a 0%, per verificare l’arresto previsto dal datasheet. Il transistor open-collector inverte il valore applicato fisicamente al GPIO. Il risultato va confrontato con le specifiche delle ventole e con una misura indipendente, se disponibile.

## Tre temperature DS18B20

### Correzione individuale delle sonde

Il form comprende anche un **Nome in Home Assistant** per ogni sonda (1–32 byte UTF-8, spazi iniziali/finali rimossi). Esempi: `Ingresso aria`, `Uscita aria`, `Dissipatore`. Il pulsante **Salva nomi e correzioni** salva insieme nomi e offset; i nomi predefiniti sono `Sonda 1`, `Sonda 2`, `Sonda 3`.

La configurazione corrente è `/temperature-settings.v2`, con ROM, offset, nome e CRC; il salvataggio è verificato e applicato solo a scrittura riuscita. Il vecchio `/temperature-offsets.v1` resta leggibile per importare gli offset delle installazioni precedenti. Il primo salvataggio nel nuovo form crea il formato v2 senza perdere le correzioni.

Il nome viene pubblicato come nome dell'entità MQTT Discovery e aggiornato al salvataggio o alla riconnessione. La ROM resta visibile nel portale, ma non è più inclusa nel nome o negli attributi HA. I topic e gli unique ID tecnici continuano a usare la ROM per conservare identità e storico: gli entity ID già generati da Home Assistant non vengono rinominati automaticamente. Se il nome è già stato personalizzato manualmente in HA, tale personalizzazione può prevalere sul nome fornito dalla Discovery.

Nel portale web autenticato, la sezione **Correzione temperature** mostra tre campi, identificati dall'indirizzo ROM, con lettura grezza e temperatura corretta quando disponibili. Impostare per ogni sonda un offset positivo o negativo in °C (da -20 a +20, passo 0,01) e premere **Salva nomi e correzioni**. Un campo relativo a una sonda mai registrata è disabilitato; una sonda registrata ma temporaneamente scollegata conserva il proprio offset e può essere calibrata.

La formula è `temperatura corretta = temperatura grezza + offset`. Ad esempio, se la sonda legge 21,30 °C e il riferimento misura 21,00 °C, impostare -0,30 °C. Salvare tutti e tre i campi con il pulsante; modificare un valore nel browser senza salvare non modifica il firmware.

Gli offset vengono salvati insieme ai nomi in LittleFS, associati alle ROM e protetti da CRC. Il salvataggio scrive un file temporaneo, ne verifica il contenuto e lo rinomina; solo dopo il successo applica le correzioni in RAM. Assenza di configurazione o dati non validi comportano offset zero. Non vengono effettuate scritture periodiche su flash.

La correzione è applicata alle sole letture valide, dopo i controlli sul dato grezzo. Home Assistant riceve la temperatura corretta nella stessa entità esistente, con attributi aggiuntivi `raw_temperature` e `offset`. Anche il log seriale mostra grezza e offset. Il salvataggio aggiorna immediatamente una misura già valida e avvia la pubblicazione al successivo ciclo MQTT; un sensore in errore resta indisponibile.

Correzioni, nomi amichevoli e mantenimento dopo riavvio sono confermati dall'autore. Per ripetere la verifica confrontare temperatura grezza e corretta, salvare e riavviare; il salvataggio normalmente non richiede reboot.

`Temperatures.cpp` usa OneWire 2.3.8 su D7/GPIO13. All'avvio ricerca gli indirizzi ROM a 64 bit con family code `28` e CRC valido; ripete la ricerca ogni 30 s per rilevare sonde aggiunte. Memorizza fino a tre indirizzi in `/ds18b20.v1` su LittleFS con salvataggio tramite file temporaneo. Le identità già registrate non sono riassegnate quando una sonda manca, nemmeno dopo un riavvio. I nomi visualizzati sono configurabili dal portale web; la ROM è il riferimento tecnico stabile.

Le conversioni simultanee iniziano ogni 5 s; il loop torna immediatamente al servizio di ventole, portale e MQTT. Dopo almeno 750 ms controlla la fine della conversione e legge gli scratchpad. Le brevi transazioni OneWire restano sincrone; non c'è un'attesa bloccante della conversione. Risoluzione e bit non significativi sono ricavati dallo scratchpad, supportando 9–12 bit.

Ogni temperatura pubblica:

- Discovery retained: `homeassistant/sensor/<id>/temp_<rom>/config`;
- stato non retained: `termofan/<id>/temperature/<rom>/state`;
- attributi `raw_temperature`, `offset`, `valid`, `status`, `errors` (contatore dall'avvio).

Esempio di stato: `{"temperature":23.6250,"raw_temperature":23.8750,"offset":-0.25,"valid":true,"status":"ok","errors":0}`.

Una misura fallita pubblica `temperature: null` e `valid: false`, rendendo indisponibile la sola sonda interessata. Gli errori distinguono `bus_absent`, `sensor_absent`, `crc_error`, `scratchpad_error`, `conversion_timeout`, `out_of_range` e `power_on_85`. Il valore di power-on 85 °C richiede conferma in una conversione successiva; 85 °C non è escluso definitivamente come temperatura reale. Una lettura valida successiva ripristina automaticamente la disponibilità.

La disponibilità combina quella del nodo con la validità della singola lettura ricevuta. La scadenza si adatta all'intervallo di pubblicazione (`max(20, 3 × intervallo + 5)` secondi), evitando indisponibilità fra invii regolari. Gli annunci sono ripubblicati alla riconnessione MQTT, su `homeassistant/status = online` e quando vengono registrate nuove sonde.

Il registro ha tre posti riservati alle ROM originarie: la sostituzione fisica con una ROM nuova a registro pieno richiede una futura procedura esplicita di gestione del registro; non si sostituiscono automaticamente le identità mancanti.

### Collaudo sulla scheda

1. Caricare il firmware e aprire la seriale a 115200 baud: verificare tre messaggi `DS18B20 rilevato: <rom>` alla prima registrazione e tre letture circa ogni 5 s.
2. In Home Assistant aprire il dispositivo MQTT `termoFan <chip-id>`: verificare le tre temperature con i nomi salvati dal portale (default `Sonda 1/2/3`), insieme a IP e RSSI.
3. Scaldare una sonda alla volta per identificarla e impostarne il nome nel portale; le associazioni termiche restano legate alle ROM.
4. Scollegare una sonda: verificare errore seriale e indisponibilità della relativa entità; ricollegarla e verificare il recupero automatico.
5. Riavviare la scheda con una sonda assente: verificarne l'identità invariata e lo stato non disponibile, poi ricollegarla.
6. Riavviare Home Assistant o il broker e verificare il ritorno delle tre misure. Eseguire anche il test ventole `T` per verificare la convivenza dei servizi.

Le letture e il recupero dopo scollegamento sono confermati sul bus reale; le altre prove elencate permettono di estendere il collaudo a nuovi scenari o esemplari. Riferimenti: [datasheet DS18B20](https://www.analog.com/media/en/technical-documentation/data-sheets/DS18B20.pdf), [OneWire](https://www.pjrc.com/teensy/td_libs_OneWire.html), [sensori MQTT Home Assistant](https://www.home-assistant.io/integrations/sensor.mqtt/).

## Struttura del firmware e persistenza

| File o gruppo | Responsabilità |
| --- | --- |
| `platformio.ini` | Ambiente NodeMCU, Arduino, LittleFS, librerie PubSubClient 2.8 e OneWire 2.3.8 |
| `scripts/config_key.py` | Generazione locale della chiave di installazione prima della build |
| `src/main.cpp` | Avvio e servizio cooperativo dei moduli; comando seriale T |
| `src/Logger.h` | Logger condiviso con livelli NONE, ERROR, INFO e DEBUG |
| `src/WifiPortal.*`, `src/PortalStyle.h` | Wi-Fi, captive portal, autenticazione, form di configurazione e stile locale |
| `src/WifiConfig.*` | Persistenza autenticata delle configurazioni e migrazione termica v1→v2 |
| `src/Mqtt.*`, `src/TelemetrySchedule.h` | MQTT, Discovery, comandi, disponibilità e periodo di pubblicazione |
| `src/Temperatures.*` | Enumerazione ROM, conversioni non bloccanti, errori, nomi e correzioni DS18B20 |
| `src/Fans.*`, `src/PiController.h` | PWM, TACH, controllo manuale, PI e arbitraggio delle forzature diagnostiche |
| `src/FanHealth.h` | Diagnostica indipendente dei due canali e conferma del recupero |
| `src/Thermal.*`, `src/ThermalControl.h` | Modalità generale, ruoli ROM, curve termiche, rampe, protezioni e standby |
| `tests/native/` | Prove host con clock, GPIO, sonde e salvataggi simulati |

La configurazione del portale è validata prima di essere applicata; un salvataggio fallito conserva la configurazione precedente. Le modifiche richiedono autenticazione e token del form. La pagina è inviata per sezioni per contenere l'uso dell'heap; salvo il riepilogo MQTT aggiornato periodicamente, ricaricarla per vedere nuove misure e stati.

| File su LittleFS | Contenuto | Protezione |
| --- | --- | --- |
| `/wifi.v1` | Rete e password amministrativa | ChaCha20-Poly1305 |
| `/mqtt.v1` | Broker e credenziali | ChaCha20-Poly1305 |
| `/fan-pi.v1` | Kp, Ki e limite comando per canale | ChaCha20-Poly1305 |
| `/fan-health.v1` | Soglie e ritardi diagnostici per canale | ChaCha20-Poly1305 |
| `/telemetry.v1` | Intervallo di pubblicazione | ChaCha20-Poly1305 |
| `/thermal.v2` | Modalità, parametri termici e standby | ChaCha20-Poly1305; importazione v1 |
| `/ds18b20.v1` | Registro di tre ROM | Controllo ROM/CRC |
| `/temperature-settings.v2` | ROM, nomi e offset | CRC; importazione vecchi offset v1 |

I file temporanei sono interni alla procedura di salvataggio. Conservare la chiave `.termofan/ConfigKey.h`: senza di essa una nuova build non può rileggere i record autenticati esistenti. Non pubblicare né committare la chiave, credenziali, contenuti della flash o binari contenenti segreti di installazione.

Gli otto test host coprono controllo manuale, PI, scheduler MQTT, curve termiche, integrazione termica, diagnostica, integrazione diagnostica e standby. I relativi comandi sono nelle sezioni operative. Non richiedono una scheda connessa e non equivalgono a verifiche elettriche o termiche sul contenitore reale. Il [registro consolidato](progress.md) distingue risultati simulati, conferme dell'autore e verifiche rinviate.
