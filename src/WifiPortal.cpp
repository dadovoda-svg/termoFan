#include "WifiPortal.h"
#include "WifiConfig.h"
#include "Mqtt.h"
#include "PortalStyle.h"
#include "Logger.h"
#include "Temperatures.h"
#include "Fans.h"
#include "Thermal.h"
#include <Arduino.h>
#include <DNSServer.h>
#include <ESP8266WebServer.h>
#include <ESP8266WiFi.h>
#include <LittleFS.h>
#include <cctype>
#include <math.h>
#include <stdlib.h>

namespace {
constexpr unsigned long connectedLedPeriodMs = 20000;
constexpr unsigned long connectedLedPulseMs = 50;
constexpr uint8_t flashButton = 0;
constexpr unsigned long trialTimeout = 30000;
ESP8266WebServer web(80);
DNSServer dns;
Logger* logOutput;
WifiConfig saved;
WifiConfig candidate;
enum class Trial { idle, queued, connecting };
Trial trial = Trial::idle;
unsigned long trialStart;
bool captive = false;
bool storageReady;
bool previouslyConnected = false;
String formToken;
String notice;

String randomToken() {
    char token[25];
    snprintf(token, sizeof(token), "%08x%08x%08x", ESP.random(), ESP.random(), ESP.random());
    return String(token);
}

String escaped(String value) {
    value.replace("&", "&amp;");
    value.replace("<", "&lt;");
    value.replace(">", "&gt;");
    value.replace("\"", "&quot;");
    return value;
}

bool authorized() {
    web.sendHeader("Cache-Control", "no-store");
    if (web.authenticate("admin", saved.adminPassword)) return true;
    web.requestAuthentication(DIGEST_AUTH, "termoFan");
    return false;
}

void startPortal() {
    if (captive) return;
    String name = "termoFan-" + String(ESP.getChipId(), HEX);
    String password = randomToken();
    const IPAddress portalIP(10, 77, 0, 1);
    const IPAddress subnetMask(255, 255, 255, 0);
    if (!WiFi.softAPConfig(portalIP, portalIP, subnetMask) ||
        !WiFi.softAP(name.c_str(), password.c_str())) {
        WiFi.enableAP(false);
        logOutput->printf(Logger::Level::ERROR, "Avvio access point fallito\r\n");
        return;
    }
    captive = true;
    dns.start(53, "*", WiFi.softAPIP());
    // The setup password is issued only on the physical serial console.
    logOutput->printf(Logger::Level::INFO, "AP %s | password temporanea %s | IP %s\r\n",
                      name.c_str(), password.c_str(), WiFi.softAPIP().toString().c_str());
}

void showPage() {
    if (!authorized()) return;
    // Invia le sezioni separatamente: non conserva l'intera dashboard in heap.
    web.setContentLength(CONTENT_LENGTH_UNKNOWN);
    web.send(200,"text/html; charset=utf-8","");
    String html = F("<!doctype html><html lang='it'><head><meta charset='utf-8'><meta name='viewport' content='width=device-width,initial-scale=1'><title>termoFan · Configurazione</title><link rel='stylesheet' href='/portal.css'></head><body><header><div class='wrap'><strong>termoFan</strong><span>Portale locale</span></div></header><main><h1>Configurazione</h1><div class='status'><div><small>Rete Wi-Fi</small><b>");
    const auto flush=[&html]() { web.sendContent(html); html=String(); };
    html += WiFi.isConnected() ? escaped(WiFi.SSID()) + " · " + WiFi.localIP().toString() : String("Scollegata");
    html += F("</b></div><div><small>Broker MQTT</small><b id='mqtt' aria-live='polite'>");
    html += Mqtt::status();
    html += F("</b></div></div>");
    if (notice.length()) html += "<p class='notice'>" + escaped(notice) + "</p>";
    if (trial != Trial::idle) html += F("<p>Verifica della nuova rete in corso.</p>");
    String hidden = "<input type='hidden' name='token' value='" + formToken + "'>";
    const auto& broker = Mqtt::config();
    html += F("<div class='grid'><section><h2>Broker MQTT</h2><form method='post' action='/mqtt'><label>Indirizzo del broker<input name='host' required maxlength='253' placeholder='Nome host o IP' value=\"");
    html += escaped(broker.host);
    html += F("\"></label><label>Porta<input type='number' name='port' min='1' max='65535' required value='");
    html += String(broker.port);
    html += F("'></label><label>Username<input name='user' maxlength='64' value=\"");
    html += escaped(broker.username);
    html += F("\"></label><label>Password<input type='password' name='pass' maxlength='128' autocomplete='new-password'></label>");
    if (broker.password[0]) html += F("<p class='hint'>Lascia vuota la password per conservare quella salvata sullo stesso broker. Svuota anche lo username per usare l’accesso anonimo.</p>");
    html += hidden + "<button>Salva broker</button></form></section>";
    html += F("<section><h2>Rete Wi-Fi</h2><form method='post' action='/wifi'><label>Nome rete (SSID)<input name='ssid' list='reti' maxlength='32' required></label><datalist id='reti'>");
    if (trial == Trial::idle) {
        int count = WiFi.scanNetworks();
        for (int i = 0; i < count; ++i) {
            html += "<option value=\"" + escaped(WiFi.SSID(i)) + "\"></option>";
        }
        WiFi.scanDelete();
    }
    html += F("</datalist><label>Password Wi-Fi<input type='password' name='pass' maxlength='64'></label><p class='hint'>Lascia vuoto per una rete aperta.</p>");
    html += hidden + "<button>Verifica e salva rete</button></form></section></div>";
    flush();
    html += F("<section><h2>Correzione temperature</h2><p>Temperatura corretta = lettura + correzione in °C. Per ogni sonda: correzione = temperatura di riferimento − lettura grezza.</p><form method='post' action='/temperatures'>");
    bool anySensor = false;
    for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
        const auto& s = Temperatures::sensor(i);
        html += "<label>Sonda " + String(i + 1);
        if (s.known) {
            anySensor = true;
            html += " · " + String(s.id);
            html += "<input type='hidden' name='rom" + String(i) + "' value='" + String(s.id) + "'>";
        } else html += F(" · non rilevata");
        html += "</label><label>Nome in Home Assistant<input name='name" + String(i) + "' maxlength='32' value=\"" + escaped(s.name) + "\"";
        html += s.known ? " required></label>" : " disabled></label>";
        html += "<label>Correzione (°C)<input type='number' name='offset" + String(i) + "' min='-20' max='20' step='0.01' value='" + String(s.offset, 2) + "'";
        html += s.known ? " required></label>" : " disabled></label>";
        if (s.known) {
            html += "<p class='hint'>";
            if (s.valid) html += "Grezza: " + String(s.rawCelsius, 2) + " °C · Corretta: " + String(s.celsius, 2) + " °C";
            else html += "Misura non disponibile: " + String(s.status);
            html += "</p>";
        }
    }
    html += hidden + "<button" + String(anySensor ? "" : " disabled") + ">Salva nomi e correzioni</button></form></section>";
    flush();
    html += F("<section><h2>Invio dati a Home Assistant</h2><form method='post' action='/telemetry'><label>Intervallo di invio (secondi)<input type='number' name='seconds' min='1' max='3600' step='1' required value='");
    html += String(Mqtt::telemetryInterval());
    html += F("'></label><p class='hint'>Temperature, PWM e RPM: ultimo valore disponibile ogni 1–3600 secondi. Letture e regolazione PI mantengono le proprie temporizzazioni. Le conferme dei comandi restano immediate.</p>");
    html += hidden + "<button>Salva intervallo</button></form></section>";
    html += F("<section><h2>Termoregolazione</h2><p>Modalità selezionabile da Home Assistant: <b>");
    html += Thermal::automatic()?"Automatica":"Manuale";
    html += "</b> · Stato: " + escaped(Thermal::status()) + "</p>";
    html += F("<p>Esterna: 28dc58d600000004 · Superiore: 289fc3d4000000e8 · Inferiore: 283fa3d4000000a5.</p><p>Curve lineari per temperatura assoluta e aumento sull'ambiente; viene usata la richiesta maggiore. Le rampe e i limiti normali sono esclusi in emergenza: entrambi i canali al 100% PWM.</p><form method='post' action='/thermal'><div class='grid'>");
    float thermalValues[Thermal::fieldCount];
    Thermal::toValues(Thermal::parameters(),thermalValues);
    for(uint8_t i=0;i<Thermal::fieldCount;++i) {
        const auto& f=Thermal::field(i);
        html += "<label>"+escaped(f.label)+"<input type='number' required name='"+String(f.key)+"' min='"+String(f.minimum,2)+"' max='"+String(f.maximum,2)+"' step='"+String(f.integer?"1":"0.01")+"' value='"+String(thermalValues[i],f.integer?0:2)+"'></label>";
    }
    html += hidden+"</div><p class='hint'>Le soglie minime devono essere inferiori alle massime. Rientro allarme inferiore alla soglia di allarme; soglia di allarme almeno pari alla temperatura di richiesta massima. Il salvataggio riavvia filtro e rampe; in Auto puo' attivare temporaneamente la massima ventilazione.</p><button>Salva termoregolazione</button></form></section>";
    flush();
    html += F("<section><h2>Standby automatico</h2><form method='post' action='/standby'><label>Standby abilitato<select name='enabled'>");
    const auto& standby=Thermal::standbyParameters();
    html += String("<option value='1'")+(standby.enabled?" selected":"")+">Sì</option>";
    html += String("<option value='0'")+(!standby.enabled?" selected":"")+">No</option></select></label>";
    const char* standbyKeys[]={"ambient","internal_hyst","ambient_hyst","delta_hyst","delay"};
    const char* standbyLabels[]={"Temperatura esterna di riavvio (°C)","Isteresi temperatura interna (°C)",
        "Isteresi temperatura esterna (°C)","Isteresi incremento sull'ambiente (°C)","Conferma prima dello spegnimento (s)"};
    const float standbyValues[]={standby.ambientWake,standby.internalHysteresis,standby.ambientHysteresis,standby.deltaHysteresis,float(standby.delaySeconds)};
    html += F("<div class='grid'>");
    for(uint8_t i=0;i<5;++i) {
        html += "<label>"+escaped(standbyLabels[i])+"<input type='number' required name='"+String(standbyKeys[i])+"' min='"+
            String(i==0?"-54":(i==4?"1":"0.01"))+"' max='"+String(i==0?"125":(i==4?"3600":"10"))+"' step='"+
            String(i==4?"1":"0.01")+"' value='"+String(standbyValues[i],i==4?0:2)+"'></label>";
    }
    const auto& thermal=Thermal::parameters();
    html += "</div><p class='hint'>Arresto: entrambe interne sotto "+String(thermal.absoluteLow-standby.internalHysteresis,2)+
        " °C, esterna sotto "+String(standby.ambientWake-standby.ambientHysteresis,2)+
        " °C e incrementi sotto "+String(thermal.deltaLow-standby.deltaHysteresis,2)+
        " °C per "+String(standby.delaySeconds)+" s. Riavvio: interna ≥ "+String(thermal.absoluteLow,2)+
        " °C, esterna ≥ "+String(standby.ambientWake,2)+" °C o incremento ≥ "+String(thermal.deltaLow,2)+
        " °C. Le soglie interne e di incremento derivano dai minimi delle curve termiche. Sonde non valide o allarmi impediscono lo standby.</p>";
    html += hidden+"<button>Salva standby</button></form></section>";
    flush();
    html += F("<section><h2>Diagnostica ventole</h2><p>Al guasto il canale interessato viene comandato al 100% PWM; in Auto anche l'altro. Rientro solo dopo RPM adeguati al massimo, confermati per il tempo impostato. Il confronto percentuale si applica al controllo PI; in percentuale manuale viene verificata la rotazione.</p><form method='post' action='/fan-health'>");
    for(uint8_t i=0;i<Fans::count;++i) {
        html += "<h3>Ventola "+String(i+1)+"</h3><p>Stato: "+escaped(Fans::healthStatus(i))+" · Allarme: "+String(Fans::alarm(i)?"attivo":"assente")+" · Causa: "+escaped(Fans::faultReason(i))+"</p><div class='grid'>";
        uint32_t values[fanHealthFieldCount];
        fanHealthToValues(Fans::healthParameters(i),values);
        for(uint8_t k=0;k<fanHealthFieldCount;++k) {
            const auto& f=fanHealthField(k);
            html += "<label>"+escaped(f.label)+"<input type='number' required name='"+String(f.key)+String(i)+"' min='"+String(f.minimum)+"' max='"+String(f.maximum)+"' step='1' value='"+String(values[k])+"'></label>";
        }
        html += "</div>";
        flush();
    }
    html += hidden+"<p class='hint'>La soglia RPM di rientro deve superare la soglia di rotazione assente. Le modifiche non cancellano allarmi attivi. Il comando manuale zero arresta il canale ma conserva l'allarme fino alla successiva verifica in marcia.</p><button>Salva diagnostica</button></form></section>";
    html += F("<section><h2>Regolatori PI ventole</h2><p>In modalità Manuale il riferimento RPM si imposta da Home Assistant; in Automatica è calcolato dalle temperature. Kp e Ki agiscono sulla percentuale di comando; impostazioni indipendenti per canale.</p><form method='post' action='/fan-pi'>");
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const auto& p = Fans::piParameters(i);
        const auto& s = Fans::state(i);
        html += "<h3>Ventola " + String(i + 1) + "</h3><p>Modalità: " + String(s.piMode ? "PI" : "manuale") + " · Riferimento: " + String(s.targetRpm) + " RPM · Misura: ";
        html += s.rpmValid ? String(s.rpm) : String("non disponibile");
        html += " RPM · Comando: " + String(s.speed) + "%</p>";
        const char* keys[] = {"kp", "ki", "limit"};
        const char* labels[] = {"Kp (%/RPM)", "Ki (%/(RPM·s))", "Limite comando PI (%)"};
        const float values[] = {p.kp, p.ki, p.maxOutput};
        for (uint8_t k = 0; k < 3; ++k) {
            html += "<label>" + String(labels[k]) + "<input type='number' name='" + String(keys[k]) + String(i) + "' required min='" + String(k == 2 ? 1 : 0) + "' max='" + String(k == 2 ? 100 : 1) + "' step='" + String(k == 2 ? "1" : "0.0001") + "' value='" + String(values[k], k == 2 ? 0 : 4) + "'></label>";
        }
    }
    html += hidden + "<p class='hint'>Almeno uno fra Kp e Ki deve essere maggiore di zero. Il salvataggio conserva i riferimenti attivi; valori iniziali da tarare al banco.</p><button>Salva parametri PI</button></form></section>";
    html += F("<section><h2>Accesso amministratore</h2><form method='post' action='/admin'><label>Nuova password per admin<input type='password' name='pass' autocomplete='new-password' minlength='8' maxlength='64' required></label>");
    html += hidden + "<button>Cambia password</button></form></section></main>";
    html += F("<script>async function refresh(){const el=document.getElementById('mqtt');try{const r=await fetch('/mqtt/status');if(!r.ok)throw Error();el.textContent=await r.text()}catch{el.textContent='Stato non disponibile'}setTimeout(refresh,5000)}setTimeout(refresh,5000)</script></body></html>");
    flush();
    web.sendContent("");
}

bool allowChange() {
    if (!authorized()) return false;
    if (web.arg("token") != formToken) {
        web.send(403, "text/plain", "Ricaricare la pagina.");
        return false;
    }
    if (trial != Trial::idle || !storageReady) {
        web.send(503, "text/plain", "Configurazione momentaneamente indisponibile.");
        return false;
    }
    return true;
}

void submitStandby() {
    if(!allowChange()) return;
    if(Fans::tachTestRunning()) { web.send(409,"text/plain","Attendere la fine del collaudo ventole."); return; }
    StandbyParameters params;
    const String enabled=web.arg("enabled");
    if(enabled!="0" && enabled!="1") { web.send(400,"text/plain","Selezionare lo stato dello standby."); return; }
    params.enabled=enabled=="1";
    const char* keys[]={"ambient","internal_hyst","ambient_hyst","delta_hyst","delay"};
    float values[5];
    for(uint8_t i=0;i<5;++i) {
        String text=web.arg(keys[i]); text.trim(); text.replace(",",".");
        char* end=nullptr;
        values[i]=strtof(text.c_str(),&end);
        if(text.isEmpty() || text.length()!=strlen(text.c_str()) || !end || *end || !isfinite(values[i])) {
            web.send(400,"text/plain","Compilare tutti i parametri dello standby."); return;
        }
    }
    if(values[4]<1 || values[4]>3600 || values[4]!=floorf(values[4])) {
        web.send(400,"text/plain","Il ritardo deve essere intero, da 1 a 3600 secondi."); return;
    }
    params.ambientWake=values[0]; params.internalHysteresis=values[1];
    params.ambientHysteresis=values[2]; params.deltaHysteresis=values[3]; params.delaySeconds=values[4];
    if(!validStandbyParameters(params,Thermal::parameters())) {
        web.send(400,"text/plain","Parametri standby non validi: isteresi positive fino a 10 gradi."); return;
    }
    if(!Thermal::saveStandbyParameters(params)) {
        web.send(500,"text/plain","Salvataggio standby fallito: nessuna modifica applicata."); return;
    }
    notice=F("Parametri standby salvati e applicati.");
    web.sendHeader("Location","/"); web.send(303);
}

void submitFanHealth() {
    if(!allowChange()) return;
    if(Fans::tachTestRunning()) { web.send(409,"text/plain","Attendere la fine del collaudo ventole."); return; }
    FanHealthParameters params[Fans::count];
    for(uint8_t i=0;i<Fans::count;++i) {
        uint32_t values[fanHealthFieldCount];
        for(uint8_t k=0;k<fanHealthFieldCount;++k) {
            const String text=web.arg(String(fanHealthField(k).key)+String(i));
            bool valid=text.length()>0 && text.length()<=4;
            for(unsigned char c:text) if(c<'0' || c>'9') valid=false;
            if(!valid) { web.send(400,"text/plain","Usare valori interi per tutti i parametri diagnostici."); return; }
            values[k]=static_cast<uint32_t>(text.toInt());
        }
        if(!fanHealthFromValues(values,params[i])) {
            web.send(400,"text/plain","Parametri diagnostici non validi: verificare limiti e soglia di rientro."); return;
        }
    }
    if(!Fans::saveHealthConfig(params)) {
        web.send(500,"text/plain","Salvataggio diagnostica fallito: nessuna modifica applicata."); return;
    }
    notice=F("Parametri diagnostici salvati e applicati.");
    web.sendHeader("Location","/"); web.send(303);
}

void submitThermal() {
    if(!allowChange()) return;
    if(Fans::tachTestRunning()) { web.send(409,"text/plain","Attendere la fine del collaudo ventole."); return; }
    float values[Thermal::fieldCount];
    for(uint8_t i=0;i<Thermal::fieldCount;++i) {
        String text=web.arg(Thermal::field(i).key);
        text.trim(); text.replace(",",".");
        char* end=nullptr;
        values[i]=strtof(text.c_str(),&end);
        if(text.isEmpty() || text.length()!=strlen(text.c_str()) || !end || *end) {
            web.send(400,"text/plain","Compilare tutti i parametri della termoregolazione."); return;
        }
    }
    ThermalParameters params;
    if(!Thermal::fromValues(values,params)) {
        web.send(400,"text/plain","Parametri termici non validi: verificare limiti e ordine delle soglie."); return;
    }
    if(!Thermal::saveParameters(params)) {
        web.send(500,"text/plain","Salvataggio termoregolazione fallito: nessuna modifica applicata."); return;
    }
    notice=F("Parametri termici salvati e applicati.");
    web.sendHeader("Location","/"); web.send(303);
}

void submitTelemetry() {
    if (!allowChange()) return;
    const String text = web.arg("seconds");
    bool valid = text.length() > 0 && text.length() <= 4;
    for (unsigned char c : text) if (c < '0' || c > '9') valid = false;
    const long seconds = valid ? text.toInt() : 0;
    if (!valid || seconds < 1 || seconds > 3600) {
        web.send(400, "text/plain", "Usare un intervallo intero da 1 a 3600 secondi.");
        return;
    }
    if (!Mqtt::saveTelemetryInterval(static_cast<uint32_t>(seconds))) {
        web.send(500, "text/plain", "Salvataggio intervallo fallito: nessuna modifica applicata.");
        return;
    }
    notice = F("Intervallo di invio salvato e applicato.");
    web.sendHeader("Location", "/");
    web.send(303);
}

void submitFanPi() {
    if (!allowChange()) return;
    if (Fans::tachTestRunning()) {
        web.send(409, "text/plain", "Attendere la fine del collaudo ventole.");
        return;
    }
    PiParameters params[Fans::count];
    for (uint8_t i = 0; i < Fans::count; ++i) {
        const char* keys[] = {"kp", "ki", "limit"};
        float* fields[] = {&params[i].kp, &params[i].ki, &params[i].maxOutput};
        for (uint8_t k = 0; k < 3; ++k) {
            String text = web.arg(String(keys[k]) + String(i));
            text.trim();
            text.replace(",", ".");
            char* end = nullptr;
            *fields[k] = strtof(text.c_str(), &end);
            if (text.isEmpty() || text.length() != strlen(text.c_str()) || !end || *end || !isfinite(*fields[k])) {
                web.send(400, "text/plain", "Parametri PI non validi.");
                return;
            }
        }
        if (!validPiParameters(params[i]) || params[i].maxOutput != floorf(params[i].maxOutput)) {
            web.send(400, "text/plain", "Kp e Ki: 0..1, almeno uno positivo. Limite comando: intero 1..100.");
            return;
        }
    }
    if (!Fans::savePiConfig(params)) {
        web.send(500, "text/plain", "Salvataggio PI fallito: nessuna modifica applicata.");
        return;
    }
    notice = F("Parametri PI salvati e applicati.");
    web.sendHeader("Location", "/");
    web.send(303);
}

void submitTemperatures() {
    if (!allowChange()) return;
    float offsets[Temperatures::capacity];
    char names[Temperatures::capacity][Temperatures::nameSize] = {};
    bool anySensor = false;
    for (uint8_t i = 0; i < Temperatures::capacity; ++i) {
        const auto& s = Temperatures::sensor(i);
        offsets[i] = s.offset;
        memcpy(names[i], s.name, sizeof(names[i]));
        if (!s.known) continue;
        anySensor = true;
        String name = web.arg("name" + String(i));
        name.trim();
        bool validName = name.length() > 0 && name.length() < Temperatures::nameSize &&
            name.length() == strlen(name.c_str());
        for (unsigned char c : name) if (c < 32 || c == 127) validName = false;
        if (!validName) {
            web.send(400, "text/plain; charset=utf-8", "Usare un nome da 1 a 32 byte senza caratteri di controllo.");
            return;
        }
        name.toCharArray(names[i], sizeof(names[i]));
        String text = web.arg("offset" + String(i));
        text.trim();
        text.replace(",", ".");
        char* end = nullptr;
        const float value = strtof(text.c_str(), &end);
        if (web.arg("rom" + String(i)) != s.id || text.isEmpty() ||
            text.length() != strlen(text.c_str()) || !end || *end ||
            !isfinite(value) || value < -20 || value > 20) {
            web.send(400, "text/plain; charset=utf-8", "Correzione non valida: usare valori fra -20 e +20 °C. Ricaricare la pagina se le sonde sono cambiate.");
            return;
        }
        offsets[i] = roundf(value * 100.0f) / 100.0f;
    }
    if (!anySensor || !Temperatures::saveSettings(offsets, names)) {
        web.send(500, "text/plain; charset=utf-8", "Salvataggio correzioni fallito: nessuna modifica applicata.");
        return;
    }
    notice = F("Nomi e correzioni delle sonde salvati e applicati.");
    web.sendHeader("Location", "/");
    web.send(303);
}

void submitWifi() {
    if (!allowChange()) return;
    String ssid = web.arg("ssid");
    String pass = web.arg("pass");
    bool validKey = pass.isEmpty() || (pass.length() >= 8 && pass.length() <= 63);
    if (pass.length() == 64) {
        validKey = true;
        for (char c : pass) validKey &= isxdigit(static_cast<unsigned char>(c)) != 0;
    }
    if (ssid.isEmpty() || ssid.length() > 32 || strlen(ssid.c_str()) != ssid.length()
        || strlen(pass.c_str()) != pass.length() || !validKey) {
        web.send(400, "text/plain", "SSID o password Wi-Fi non validi.");
        return;
    }
    candidate = saved;
    ssid.toCharArray(candidate.ssid, sizeof(candidate.ssid));
    pass.toCharArray(candidate.password, sizeof(candidate.password));
    trial = Trial::queued;
    trialStart = millis();
    web.send(202, "text/plain; charset=utf-8", "Verifica avviata. Se riesce, aprire il nuovo IP indicato sul monitor seriale. In caso di errore riaprire il portale precedente dopo 30 secondi.");
}

void submitMqtt() {
    if (!allowChange()) return;
    String host = web.arg("host");
    host.trim();
    const String port = web.arg("port");
    const String user = web.arg("user");
    const String pass = web.arg("pass");
    MqttConfig next;
    bool validHost = host.length() && host.length() < sizeof(next.host);
    for (unsigned char c : host) {
        if (!isalnum(c) && c != '-' && c != '.') validHost = false;
    }
    bool validPort = port.length() && port.length() <= 5;
    for (unsigned char c : port) {
        if (!isdigit(c)) validPort = false;
    }
    long number = port.toInt();
    if (!validHost || !validPort || number < 1 || number > 65535 ||
        user.length() >= sizeof(next.username) || pass.length() >= sizeof(next.password) ||
        user.length() != strlen(user.c_str()) || pass.length() != strlen(pass.c_str()) ||
        (user.isEmpty() && pass.length())) {
        web.send(400, "text/plain", "Verificare indirizzo, porta e credenziali MQTT.");
        return;
    }
    next.port = number;
    host.toCharArray(next.host, sizeof(next.host));
    user.toCharArray(next.username, sizeof(next.username));
    const auto& old = Mqtt::config();
    if (user.length() && pass.isEmpty() && old.password[0]) {
        if (!host.equalsIgnoreCase(old.host) || number != old.port || user != old.username) {
            web.send(400, "text/plain", "Reinserire la password per il nuovo broker o utente.");
            return;
        }
        memcpy(next.password, old.password, sizeof(next.password));
    } else {
        pass.toCharArray(next.password, sizeof(next.password));
    }
    if (!saveMqttConfig(next)) {
        web.send(500, "text/plain", "Salvataggio del broker fallito.");
        return;
    }
    Mqtt::configure(next);
    notice = F("Configurazione MQTT salvata.");
    web.sendHeader("Location", "/");
    web.send(303);
}

void submitAdmin() {
    if (!allowChange()) return;
    String pass = web.arg("pass");
    if (pass.length() < 8 || pass.length() > 64 || pass.length() != strlen(pass.c_str())) {
        web.send(400, "text/plain", "Usare da 8 a 64 byte.");
        return;
    }
    WifiConfig next = saved;
    memset(next.adminPassword, 0, sizeof(next.adminPassword));
    pass.toCharArray(next.adminPassword, sizeof(next.adminPassword));
    if (!saveWifiConfig(next)) {
        web.send(500, "text/plain", "Salvataggio fallito.");
        return;
    }
    saved = next;
    formToken = randomToken();
    web.send(200, "text/plain", "Password aggiornata. Riaprire il portale.");
}

void updateTrial() {
    if (trial == Trial::idle) return;
    if (trial == Trial::queued) {
        if (millis() - trialStart < 500) return;
        WiFi.disconnect();
        WiFi.begin(candidate.ssid, candidate.password);
        trial = Trial::connecting;
        trialStart = millis();
        return;
    }
    bool connected = WiFi.isConnected() && WiFi.SSID() == candidate.ssid
        && WiFi.localIP() != IPAddress(0, 0, 0, 0);
    if (!connected && millis() - trialStart < trialTimeout) return;
    if (connected && saveWifiConfig(candidate)) {
        saved = candidate;
        notice = F("Rete verificata e salvata.");
        if (captive) {
            if (WiFi.enableAP(false)) {
                dns.stop();
                captive = false;
            } else {
                // The verified configuration is already durable. Boot into STA mode.
                ESP.restart();
            }
        }
        previouslyConnected = false;
    } else {
        notice = connected ? F("Salvataggio fallito.") : F("Connessione fallita. Controllare rete e password.");
        logOutput->printf(Logger::Level::ERROR, "%s\r\n", notice.c_str());
        WiFi.disconnect();
        if (saved.ssid[0]) WiFi.begin(saved.ssid, saved.password);
    }
    candidate = WifiConfig{};
    trial = Trial::idle;
}

void updateButton() {
    static unsigned long pressedAt;
    static bool pressed;
    static bool handled;
    if (digitalRead(flashButton) == HIGH) {
        pressed = handled = false;
        return;
    }
    if (!pressed) {
        pressedAt = millis();
        pressed = true;
    }
    if (!handled && millis() - pressedAt >= 5000) {
        startPortal();
        handled = true;
    }
}
}

void WifiPortal::begin(Logger& logger) {
    logOutput = &logger;
    pinMode(LED_BUILTIN, OUTPUT);
    digitalWrite(LED_BUILTIN, HIGH);
    pinMode(flashButton, INPUT_PULLUP);
    WiFi.persistent(false);
    WiFi.mode(WIFI_STA);
    WiFi.setAutoReconnect(true);
    formToken = randomToken();
    storageReady = LittleFS.begin();
    if (storageReady) Mqtt::loadTelemetrySettings();
    if (storageReady && loadWifiConfig(saved) && saved.ssid[0]) {
        WiFi.begin(saved.ssid, saved.password);
    } else {
        if (!storageReady) notice = F("Memoria configurazione indisponibile.");
        startPortal();
    }
    MqttConfig broker;
    if (storageReady && loadMqttConfig(broker)) Mqtt::configure(broker);
    web.on("/portal.css", HTTP_GET, [] {
        if (authorized()) web.send_P(200, "text/css", portalStyle);
    });
    web.on("/mqtt/status", HTTP_GET, [] {
        if (authorized()) web.send(200, "text/plain; charset=utf-8", Mqtt::status());
    });
    web.on("/mqtt", HTTP_POST, submitMqtt);
    web.on("/temperatures", HTTP_POST, submitTemperatures);
    web.on("/fan-pi", HTTP_POST, submitFanPi);
    web.on("/telemetry", HTTP_POST, submitTelemetry);
    web.on("/thermal", HTTP_POST, submitThermal);
    web.on("/fan-health", HTTP_POST, submitFanHealth);
    web.on("/standby", HTTP_POST, submitStandby);
    web.on("/", HTTP_GET, showPage);
    web.on("/wifi", HTTP_POST, submitWifi);
    web.on("/admin", HTTP_POST, submitAdmin);
    web.onNotFound([] {
        if (captive && web.client().localIP() == WiFi.softAPIP() && web.method() == HTTP_GET) {
            web.sendHeader("Location", "http://" + WiFi.softAPIP().toString() + "/");
            web.send(302, "text/plain", "");
        } else if (authorized()) {
            web.send(404, "text/plain", "Pagina sconosciuta.");
        }
    });
    web.begin();
}

void WifiPortal::update() {
    updateButton();
    if (captive) dns.processNextRequest();
    web.handleClient();
    updateTrial();
    if (trial == Trial::idle) Mqtt::update();
    bool connected = WiFi.isConnected();
    if (connected && !previouslyConnected) {
        logOutput->printf(Logger::Level::INFO, "Wi-Fi connesso | IP %s\r\n", WiFi.localIP().toString().c_str());
    }
    previouslyConnected = connected;
    const unsigned long now = millis();
    bool ledOn;
    if (captive) {
        ledOn = now % 500 < 250;
    } else if (connected) {
        ledOn = now % connectedLedPeriodMs < connectedLedPulseMs;
    } else {
        ledOn = now % 1500 < 150;
    }
    digitalWrite(LED_BUILTIN, ledOn ? LOW : HIGH);
}
