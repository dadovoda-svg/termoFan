# termoFan — avanzamento firmware

Ultimo aggiornamento: 23 novembre 2026. Aggiornare questo file su richiesta. Per compilazione e configurazione consultare il [README](README.md).

## Stato delle fasi

| Fase | Obiettivo | Stato |
| --- | --- | --- |
| 1 | Progetto PlatformIO e verifica della compilazione | Completata per NodeMCU 1.0 (ESP-12E), framework Arduino in VS Code. |
| 2 | Wi-Fi e connessione al broker MQTT | Configurazione dal portale e connessione Wi-Fi/DHCP provate sulla scheda. Mosquitto ha confermato autenticazione e connessione. |
| 3 | Riconoscimento del dispositivo in Home Assistant | MQTT Discovery verificato in Home Assistant. Visibili il dispositivo, l’IP e il segnale Wi-Fi. |
| 4 | Due canali PWM e due ingressi TACH | Conteggio tachimetrico su due canali implementato e compilato, da verificare al banco. PWM, PID e monitoraggio da Home Assistant da implementare. |
| 5 | Tre sensori di temperatura DS18B20 | Da integrare su bus OneWire comune. Resta da definire come combinare le temperature per regolare le ventole. |

## Decisioni e comportamento del firmware

- **Build e diagnostica.** Ambiente PlatformIO `nodemcuv2`, piattaforma `espressif8266@4.2.1`, monitor seriale a 115200 baud. Il logger supporta le stampe in stile `printf` con soglia modificabile a runtime. I livelli sono `NONE`, `ERROR`, `INFO` e `DEBUG`. La soglia iniziale è `INFO`.
- **Primo avvio.** La scheda crea la rete `termoFan-…` e stampa la password temporanea dell’access point sulla seriale. Il portale captive è raggiungibile anche da `http://10.77.0.1/`. Consente di selezionare una rete rilevata o digitare un SSID nascosto.
- **Cambio rete.** Il firmware prova le credenziali per un massimo di 30 secondi e le salva dopo aver ottenuto un IP. Se la prova fallisce, conserva la configurazione precedente. Dopo il successo spegne l’access point e rende disponibile il portale all’indirizzo LAN indicato sulla seriale.
- **Amministrazione.** Il portale richiede autenticazione HTTP Digest. L’unico utente è `admin`, con password iniziale `default` modificabile dal portale. Il trasporto HTTP è privo di TLS.
- **Recupero e LED.** Tenere premuto FLASH (GPIO0) per 5 secondi a scheda già avviata riapre il portale. Il firmware usa il LED attivo basso su GPIO2: lampeggio rapido in modalità captive, breve impulso periodico durante la riconnessione, lampo di circa 50 ms ogni 20 s a connessione stabilita.
- **Credenziali su flash.** SSID e password Wi-Fi e amministrativa sono protetti in LittleFS con ChaCha20-Poly1305. La persistenza Wi-Fi dell’SDK è disabilitata. La chiave di build è generata localmente in `.termofan/ConfigKey.h` ed esclusa da Git. Va conservata per rileggere la configurazione dopo gli aggiornamenti. Chi dispone del binario può estrarre la chiave.

## Verifiche e punto di ripresa

- Build Discovery compilata per NodeMCU. Il portale configura anche host, porta, utente e password MQTT, salvati con ChaCha20-Poly1305. Il client riprova la connessione e pubblica disponibilità e diagnostica.
- Il broker ha registrato il client `termoFan-594de7` su porta 1883. L’utente ha verificato IP e segnale Wi-Fi nel dispositivo MQTT di Home Assistant. Il firmware aggiorna le misure ogni 60 s.
- Restano da verificare sul banco il recupero con FLASH, il ripristino dopo credenziali Wi-Fi errate e il cambio password amministrativa.

## Fase 4 — collegamenti proposti

La piedinatura dei due canali e del futuro bus condiviso dai tre DS18B20 è nel [README](README.md#assegnazione-dei-pin). D1 e D2 comandano due stadi 2SC1815 indipendenti, con 2,2 kΩ verso la base e 10 kΩ verso massa sul lato GPIO. I collettori vanno ai pin 4 delle ventole, gli emettitori a massa comune. Alimentare ciascuna ARCTIC P8 Slim PWM PST a 12 V sul pin 2, con massa sul pin 1. [Scheda tecnica ARCTIC](https://www.arctic.de/media/c7/68/77/1717150129/Spec_Sheet_P8_Slim_PWM_PST_EN.pdf)

Collegare il pin 3 di ciascuna ventola al proprio ingresso TACH. Si assume un’uscita a collettore aperto. Nello schema corretto R9 deve collegare Tach1 a 3,3 V e R8 deve fare lo stesso per Tach2, ciascuna da 4,7 kΩ. Verificare il livello prima del collegamento ai GPIO.

Il firmware rilascia le due linee PWM all’avvio e conta i fronti di discesa dei due tachimetri. Stampa gli RPM su seriale ogni 5 s assumendo due impulsi per giro. Il prossimo collaudo al banco verifica questa ipotesi una ventola per volta. La generazione PWM a 25 kHz, i PID e la lettura delle tre sonde su D7 sono sviluppi successivi.

Se si monta anche la terza ventola, può seguire il secondo canale tramite il rilancio PST. In quel caso si misura solo il tachimetro della ventola principale di quel canale.
