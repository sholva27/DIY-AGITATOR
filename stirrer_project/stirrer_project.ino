// Agitateur magnetique ESP32-S3. Reglages : config.h. Logique : stirrer_core.h.
#include <Adafruit_GFX.h>
#include <Adafruit_SSD1306.h>
#include <Preferences.h>
#include <WiFi.h>
#include <Wire.h>
#include <esp_now.h>
#include <esp_task_wdt.h>
#include <esp_wifi.h>
#include "config.h"
#include "protocol.h"
#include "stirrer_core.h"

#if ESP_ARDUINO_VERSION_MAJOR < 3
#error "Core ESP32 Arduino 3.0 ou plus recent requis (Gestionnaire de cartes > esp32)."
#endif
#if !CONFIG_IDF_TARGET_ESP32S3
#error "Carte ESP32-S3 requise : sur un ESP32 classique, les GPIO 6 a 11 sont reserves a la flash."
#endif

#define DISPLAY_INTERVAL 200
#define TELEMETRY_INTERVAL 1000
#define SAVE_DELAY 5000

/* --- ECHANGES ENTRE TACHES ---
   ControlTask est seule a toucher a `core`. Les autres lui envoient des evenements
   et lisent une copie de l'etat. */
enum EventType : uint8_t { EV_DOWN, EV_SHORT, EV_LONG, EV_VERY_LONG, EV_KNOB, EV_REMOTE };
struct Event { EventType type; StirrerCore::Source src; uint8_t target; uint8_t command; int8_t steps; };

struct Snapshot {
  ControlMode mode; bool running, settingTimer, calPrompt, barTracked, calValid, hallUsable;
  int setpoint, localSetpoint, timerMinutes, calStep;
  float targetRpm, fanRpm, barRpm;
  uint32_t timerRem;
};

StirrerCore core;
QueueHandle_t events;
Snapshot shared = {};
Calibration calToSave;
bool calPending = false;
portMUX_TYPE stateMux = portMUX_INITIALIZER_UNLOCKED;

PulseMeter<FAN_PPR> fanMeter;
PulseMeter<HALL_PPR> barMeter;
portMUX_TYPE pulseMux = portMUX_INITIALIZER_UNLOCKED;

volatile int encoderCount = 0;
portMUX_TYPE encoderMux = portMUX_INITIALIZER_UNLOCKED;

uint8_t masterMac[6] = {0}, candidateMac[6] = {0};
bool paired = false, candidateReady = false;
uint32_t pairingStart = 0;
volatile bool pairing = false;
portMUX_TYPE macMux = portMUX_INITIALIZER_UNLOCKED;

Preferences prefs;
Adafruit_SSD1306 display(128, 64, &Wire, -1);
bool oledPresent = false;

/* --- INTERRUPTIONS --- */
void ARDUINO_ISR_ATTR onFanPulse() {
  portENTER_CRITICAL_ISR(&pulseMux);
  fanMeter.pulse(micros(), 3000);
  portEXIT_CRITICAL_ISR(&pulseMux);
}
void ARDUINO_ISR_ATTR onBarPulse() {
  portENTER_CRITICAL_ISR(&pulseMux);
  barMeter.pulse(micros(), 6000);
  portEXIT_CRITICAL_ISR(&pulseMux);
}
void ARDUINO_ISR_ATTR onEncoder() {
  static const int8_t dir[16] = {0, -1, 1, 0, 1, 0, 0, -1, -1, 0, 0, 1, 0, 1, -1, 0};
  static uint8_t last = 3;
  portENTER_CRITICAL_ISR(&encoderMux);
  uint8_t cur = (digitalRead(ENCODER_CLK) << 1) | digitalRead(ENCODER_DT);
  encoderCount = encoderCount + dir[(last << 2) | cur];
  last = cur;
  portEXIT_CRITICAL_ISR(&encoderMux);
}

void post(const Event &e) { xQueueSend(events, &e, 0); }

/* --- ESP-NOW --- */
void onEspNow(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  stirrer_command_t cmd;
  if (len < 0 || !decodeCommand(data, len, cmd)) return;
  portENTER_CRITICAL(&macMux);
  bool known = paired && memcmp(info->src_addr, masterMac, 6) == 0;
  if (pairing && !candidateReady) {  // l'appairage ne fait qu'enregistrer le maitre, sans rien demarrer
    memcpy(candidateMac, info->src_addr, 6);
    candidateReady = true;
    known = false;
  }
  portEXIT_CRITICAL(&macMux);
  if (known) post({EV_REMOTE, StirrerCore::SRC_ESPNOW, cmd.target_speed, cmd.command, 0});
}

void addMasterPeer() {
  if (esp_now_is_peer_exist(masterMac)) return;
  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, masterMac, 6);
  if (esp_now_add_peer(&peer) != ESP_OK) Serial.println("ESP-NOW : ajout du maitre impossible");
}

/* --- SORTIES --- */
void writeFan(float duty) {
  uint32_t d = lroundf(duty * 1023);
  ledcWrite(FAN_PWM_PIN, PWM_INVERTED ? 1023 - d : d);
}
void setLED(uint8_t r, uint8_t g, uint8_t b) {  // anode commune
  ledcWrite(LED_R, 255 - r); ledcWrite(LED_G, 255 - g); ledcWrite(LED_B, 255 - b);
}

void setup() {
  pinMode(KILL_SWITCH_PIN, OUTPUT);  // 12 V coupe avant toute autre chose
  digitalWrite(KILL_SWITCH_PIN, LOW);
  pinMode(BUZZER_PIN, OUTPUT);
  digitalWrite(BUZZER_PIN, LOW);
  Serial.begin(115200);

  bool pwmOk = ledcAttach(FAN_PWM_PIN, 25000, 10);
  writeFan(0);
  ledcAttach(LED_R, 5000, 8); ledcAttach(LED_G, 5000, 8); ledcAttach(LED_B, 5000, 8);
  if (!pwmOk) {  // sans PWM, aucune regulation possible : on reste a l'arret
    Serial.println("PWM ventilateur indisponible");
    setLED(255, 0, 0);
    while (true) delay(1000);
  }

  prefs.begin("stirrer", true);
  core.localSetpoint = constrain(prefs.getInt("sp", 0), 0, 100);
  shared.localSetpoint = core.localSetpoint;
  Calibration c;
  if (prefs.getBytesLength("cal2") == sizeof(c) && prefs.getBytes("cal2", &c, sizeof(c)) == sizeof(c)) core.cal = c;
  paired = prefs.getBytesLength("mac") == 6 && prefs.getBytes("mac", masterMac, 6) == 6;
  prefs.end();

  pinMode(ENCODER_CLK, INPUT_PULLUP);
  pinMode(ENCODER_DT, INPUT_PULLUP);
  pinMode(ENCODER_SW, INPUT_PULLUP);
  delay(10);
  if (digitalRead(ENCODER_SW) == LOW) {  // bouton maintenu a la mise sous tension
    pairing = true;
    pairingStart = millis();
  }

  Wire.begin(OLED_SDA, OLED_SCL);
  Wire.beginTransmission(SCREEN_ADDRESS);
  if (Wire.endTransmission() == 0 && display.begin(SSD1306_SWITCHCAPVCC, SCREEN_ADDRESS)) {
    oledPresent = true;
    display.setTextColor(SSD1306_WHITE);
    display.setTextWrap(false);
  }

  events = xQueueCreate(32, sizeof(Event));
  Serial1.begin(115200, SERIAL_8N1, BIO_RX, BIO_TX);
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  Serial.print("MAC agitateur : "); Serial.println(WiFi.macAddress());
  if (esp_now_init() == ESP_OK) {
    if (paired) addMasterPeer();
    esp_now_register_recv_cb(onEspNow);
  } else Serial.println("ESP-NOW indisponible");

  xTaskCreatePinnedToCore(ControlTask, "Control", 4096, NULL, 3, NULL, 1);
  xTaskCreatePinnedToCore(InterfaceTask, "Interface", 8192, NULL, 2, NULL, 0);
}

void loop() { vTaskDelete(NULL); }

/* --- COEUR 1 : REGULATION ET SECURITES (100 Hz) --- */
void ControlTask(void *) {
  // Si cette tache se bloque, redemarrage : GPIO 7 repasse en haute impedance et la resistance de rappel coupe le 12 V.
  esp_task_wdt_config_t wdt = {.timeout_ms = 3000, .idle_core_mask = 0, .trigger_panic = true};
  if (esp_task_wdt_reconfigure(&wdt) == ESP_ERR_INVALID_STATE) esp_task_wdt_init(&wdt);
  esp_task_wdt_add(NULL);

  pinMode(FAN_TACHO_PIN, INPUT_PULLUP);
  attachInterrupt(FAN_TACHO_PIN, onFanPulse, FALLING);
#if ENABLE_HALL
  pinMode(HALL_PIN, INPUT_PULLUP);
  attachInterrupt(HALL_PIN, onBarPulse, FALLING);
#endif

  TickType_t wake = xTaskGetTickCount();
  for (;;) {
    esp_task_wdt_reset();
    uint32_t now = millis();

    Event e;
    while (xQueueReceive(events, &e, 0) == pdTRUE) {
      switch (e.type) {
        case EV_DOWN: core.buttonDown(); break;
        case EV_SHORT: core.buttonShort(now); break;
        case EV_LONG: core.buttonLong(now); break;
        case EV_VERY_LONG: core.buttonVeryLong(); break;
        case EV_KNOB: core.knob(e.steps); break;
        case EV_REMOTE: core.remoteCommand(e.src, e.target, e.command, now); break;
      }
    }

    StirrerCore::Inputs in;
    in.now = now;
    portENTER_CRITICAL(&pulseMux);
    uint32_t us = micros();
    in.fanRpm = fanMeter.rpm(us, 500000);
    in.barRpm = barMeter.rpm(us, 1000000);
    in.barPulses = barMeter.count();
    portEXIT_CRITICAL(&pulseMux);

    StirrerCore::Outputs out = core.tick(in);
    writeFan(out.duty);
    digitalWrite(KILL_SWITCH_PIN, out.power ? HIGH : LOW);

    Snapshot s;
    s.mode = core.mode; s.running = core.running();
    s.settingTimer = core.settingTimer; s.calPrompt = core.calPrompt;
    s.barTracked = core.barTracked; s.calValid = core.cal.valid; s.hallUsable = core.cal.hallUsable;
    s.setpoint = core.setpoint(); s.localSetpoint = core.localSetpoint;
    s.timerMinutes = core.timerMinutes; s.calStep = core.calStep();
    s.targetRpm = core.targetRpm(); s.fanRpm = in.fanRpm; s.barRpm = in.barRpm;
    s.timerRem = core.timerRemaining(now);
    portENTER_CRITICAL(&stateMux);
    shared = s;
    if (core.calDirty) { calToSave = core.cal; calPending = true; core.calDirty = false; }
    portEXIT_CRITICAL(&stateMux);

    vTaskDelayUntil(&wake, pdMS_TO_TICKS(10));
  }
}

/* --- COEUR 0 : INTERFACE ET COMMUNICATIONS --- */
const char *modeText(const Snapshot &s) {
  switch (s.mode) {
    case LOCAL: return "ON";
    case REMOTE_LOCKED: return s.running ? "ON  REMOTE" : "OFF REMOTE";
    case SERIAL_CTL: return s.running ? "ON  SERIAL" : "OFF SERIAL";
    case STOPPED: return "STOPPED - press";
    case FAN_STALL: return "!! FAN STALL !!";
    case DECOUPLED: return "!! DECOUPLED !!";
    case OVERSPEED: return "!! OVERSPEED !!";
    case LINK_LOST: return "!! LINK LOST !!";
    case CAL_FAILED: return "!! CAL FAILED !!";
    case TIMER_DONE: return "DONE - press";
    case CALIBRATING: return "CALIBRATING";
    default: return "OFF";
  }
}

void drawScreen(const Snapshot &s) {
  display.clearDisplay();
  display.setTextSize(1);
  display.setCursor(0, 0);
  if (pairing) {
    display.print("PAIRING ESP-NOW\n\nWaiting for master");
  } else if (s.calPrompt) {
    display.print("CALIBRATION\n\nREMOVE FLASK AND BAR\nFan goes to 100%\n\nPress: start\nTurn: cancel");
  } else if (s.settingTimer) {
    display.print("TIMER\n\n");
    display.setTextSize(2);
    if (s.timerMinutes) display.printf("%d min", s.timerMinutes); else display.print("none");
    display.setTextSize(1);
    display.setCursor(0, 54);
    display.print("Hold 1s: save");
  } else {
    display.print(modeText(s));
    display.setCursor(0, 12);
    if (s.mode == CALIBRATING) display.printf("Step %d/%d  press:stop", s.calStep, CAL_POINTS);
    else display.printf("Set %d%% = %d rpm", s.setpoint, (int)lroundf(s.targetRpm));
    display.setCursor(0, 28);
    display.setTextSize(2);
    display.printf("%d RPM", (int)lroundf(s.fanRpm));
    display.setTextSize(1);
    display.setCursor(0, 54);
    if (s.timerRem) display.printf("T-%lum%02lus ", (unsigned long)(s.timerRem / 60), (unsigned long)(s.timerRem % 60));
    else if (s.timerMinutes) display.printf("T:%dm ", s.timerMinutes);
    if (!s.calValid) display.print("NOT CALIBRATED");
    else if (!s.hallUsable) display.print("BAR: no sensor");
    else if (s.running) display.print(s.barTracked ? "BAR OK" : "BAR ?");
  }
  display.display();
}

void sendTelemetry(const Snapshot &s) {
  stirrer_telemetry_t t;
  t.start_byte = TELEM_START;
  t.version = STRUCT_VERSION;
  t.mode = s.mode;
  t.setpoint = s.setpoint;
  t.bar_rpm = s.calValid && s.hallUsable ? (int16_t)lroundf(fminf(s.barRpm, 32000)) : TELEM_BAR_UNKNOWN;
  t.fan_rpm = (int16_t)lroundf(fminf(s.fanRpm, 32000));
  t.current_ma = TELEM_NA_U16;
  t.temp_c = TELEM_NA_I16;
  t.timer_rem = s.timerRem;
  seal(t);
  if (paired) esp_now_send(masterMac, (const uint8_t *)&t, sizeof(t));
  Serial1.write((const uint8_t *)&t, sizeof(t));
}

void handlePairing(uint32_t now) {
  if (!pairing) return;
  portENTER_CRITICAL(&macMux);
  bool ready = candidateReady;
  uint8_t old[6];
  bool hadOld = paired;
  memcpy(old, masterMac, 6);
  if (ready) { memcpy(masterMac, candidateMac, 6); paired = true; pairing = false; }
  portEXIT_CRITICAL(&macMux);
  if (ready) {
    if (hadOld && memcmp(old, masterMac, 6) != 0) esp_now_del_peer(old);
    addMasterPeer();
    prefs.begin("stirrer", false);
    prefs.putBytes("mac", masterMac, 6);
    prefs.end();
    Serial.println("Maitre ESP-NOW enregistre");
  } else if (now - pairingStart > PAIRING_MS) pairing = false;
}

void handleButton(uint32_t now) {
  static bool stable = false, raw = false, ignore = digitalRead(ENCODER_SW) == LOW;
  static uint32_t changed = 0, pressed = 0;
  bool r = digitalRead(ENCODER_SW) == LOW;
  if (r != raw) { raw = r; changed = now; }
  if (raw == stable || now - changed < 30) return;
  stable = raw;
  if (stable) {
    pressed = now;
    if (!ignore) post({EV_DOWN});
  } else if (ignore) ignore = false;  // appui commence avant le demarrage (appairage)
  else {
    uint32_t d = now - pressed;
    post({d >= 3000 ? EV_VERY_LONG : d >= 1000 ? EV_LONG : EV_SHORT});
  }
}

void handleKnob() {
  portENTER_CRITICAL(&encoderMux);
  int steps = encoderCount / ENCODER_STEPS;
  encoderCount = encoderCount - steps * ENCODER_STEPS;
  portEXIT_CRITICAL(&encoderMux);
  if (steps) post({EV_KNOB, StirrerCore::SRC_SERIAL, 0, 0, (int8_t)constrain(steps, -100, 100)});
}

void showStatus(const Snapshot &s, uint32_t now) {
  bool alarm = false, slow = false;
  switch (s.mode) {
    case FAN_STALL: case DECOUPLED: case OVERSPEED: case LINK_LOST: case CAL_FAILED:
      setLED(255, 0, 0); alarm = true; break;
    case TIMER_DONE: setLED(255, 255, 0); alarm = slow = true; break;
    case STOPPED: setLED(255, 0, 0); break;
    case CALIBRATING: setLED(255, 0, 255); break;
    case REMOTE_LOCKED: case SERIAL_CTL: setLED(0, 0, 255); break;
    default: if (s.running) setLED(0, 255, 0); else setLED(20, 20, 20);
  }
  digitalWrite(BUZZER_PIN, alarm && (now / (slow ? 1000 : 500)) % 2);
}

void InterfaceTask(void *) {
  attachInterrupt(ENCODER_CLK, onEncoder, CHANGE);
  attachInterrupt(ENCODER_DT, onEncoder, CHANGE);

  portENTER_CRITICAL(&stateMux);
  int savedSp = shared.localSetpoint, seenSp = savedSp;
  portEXIT_CRITICAL(&stateMux);
  uint32_t lastDisp = 0, lastTelem = 0, spChanged = 0;
  CommandParser parser;

  for (;;) {
    uint32_t now = millis();
    handleButton(now);
    handleKnob();
    handlePairing(now);
    while (Serial1.available()) {
      stirrer_command_t cmd;
      if (parser.push(Serial1.read(), cmd)) post({EV_REMOTE, StirrerCore::SRC_SERIAL, cmd.target_speed, cmd.command, 0});
    }

    Snapshot s;
    Calibration c;
    portENTER_CRITICAL(&stateMux);
    s = shared;
    c = calToSave;
    bool saveCal = calPending;
    calPending = false;
    portEXIT_CRITICAL(&stateMux);

    if (s.localSetpoint != seenSp) { seenSp = s.localSetpoint; spChanged = now; }
    bool saveSp = seenSp != savedSp && now - spChanged > SAVE_DELAY;
    if (saveCal || saveSp) {
      prefs.begin("stirrer", false);
      if (saveCal) prefs.putBytes("cal2", &c, sizeof(c));
      if (saveSp) { prefs.putInt("sp", seenSp); savedSp = seenSp; }
      prefs.end();
    }

    if (now - lastTelem >= TELEMETRY_INTERVAL) { lastTelem = now; sendTelemetry(s); }
    if (oledPresent && now - lastDisp >= DISPLAY_INTERVAL) { lastDisp = now; drawScreen(s); }
    showStatus(s, now);
    vTaskDelay(pdMS_TO_TICKS(10));
  }
}
