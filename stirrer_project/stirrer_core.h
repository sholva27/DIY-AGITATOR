// Logique de l'agitateur, sans dependance Arduino : compilee et testee sur PC (test/).
#pragma once
#include <math.h>
#include <stdint.h>
#include "config.h"
#include "protocol.h"

/* --- MESURE DE VITESSE ---
   Moyenne sur deux tours complets : les fronts du tacho ne sont pas equidistants dans un tour. */
template <uint8_t PPR> class PulseMeter {
  static const uint8_t N = 2 * PPR + 1;
  uint32_t t[N];
  uint8_t head = 0, n = 0;
  uint32_t total = 0;
public:
  inline __attribute__((always_inline)) void pulse(uint32_t us, uint32_t minGapUs) {
    if (n && us - t[head] < minGapUs) return;  // parasite
    head = (head + 1) % N;
    t[head] = us;
    if (n < N) n++;
    total++;
  }
  float rpm(uint32_t us, uint32_t timeoutUs) {
    if (n && us - t[head] > timeoutUs) n = 0;
    if (n < 2) return 0;
    uint32_t span = t[head] - t[(head + N - (n - 1)) % N];
    return span ? 60e6f * (n - 1) / ((float)span * PPR) : 0;
  }
  uint32_t count() const { return total; }
};

struct Calibration {
  bool valid = false;
  bool hallUsable = false;  // vrai si le Hall ne voit PAS les aimants d'entrainement
  uint16_t rpm[CAL_POINTS] = {0};
};

inline float calDuty(int i) { return DUTY_MIN + (1.0f - DUTY_MIN) * i / (CAL_POINTS - 1); }

class StirrerCore {
public:
  enum Source : uint8_t { SRC_ESPNOW, SRC_SERIAL };
  struct Inputs { uint32_t now; float fanRpm; float barRpm; uint32_t barPulses; };
  struct Outputs { bool power; float duty; };

  ControlMode mode = IDLE;
  Calibration cal;
  bool calDirty = false;      // nouvelle calibration a enregistrer
  int localSetpoint = 0;      // %
  int timerMinutes = 0;
  bool settingTimer = false;
  bool calPrompt = false;
  bool barTracked = false;    // barreau vu en synchronisme pendant cette marche
  float ramped = 0;           // consigne instantanee (RPM)

  bool running() const { return phase != OFF; }
  bool remote() const { return mode == REMOTE_LOCKED || mode == SERIAL_CTL; }
  bool alarm() const {
    return mode == FAN_STALL || mode == DECOUPLED || mode == OVERSPEED || mode == LINK_LOST || mode == CAL_FAILED;
  }
  int setpoint() const { return remote() ? remoteSetpoint : localSetpoint; }
  int calStep() const { return calIdx + 1; }

  float fullScale() const {
    if (!cal.valid) return RPM_LIMIT;
    float top = cal.rpm[CAL_POINTS - 1] * 0.95f;
    return top < RPM_LIMIT ? floorf(top / 10) * 10 : RPM_LIMIT;
  }
  float targetRpm() const {
    int sp = setpoint();
    if (sp <= 0) return 0;
    float r = sp * fullScale() / 100;
    if (cal.valid) {
      float lo = 0;
      for (int i = 0; i < CAL_POINTS && lo == 0; i++) lo = cal.rpm[i];
      if (r < lo) r = lo;  // le ventilateur ne tourne pas plus lentement
    }
    return r;
  }
  uint32_t timerRemaining(uint32_t now) const {  // s
    if (!timerActive) return 0;
    uint32_t e = now - timerStart;
    return e >= timerMs ? 0 : (timerMs - e + 999) / 1000;
  }

  /* --- COMMANDES LOCALES --- */
  void buttonDown() {  // arret immediat, sans attendre le relachement
    if (phase == CAL) { stop(IDLE); swallow = true; }
    else if (remote()) { stop(STOPPED); swallow = true; }
  }
  void buttonShort(uint32_t now) {
    if (swallow) { swallow = false; return; }
    if (running()) { settingTimer = false; stop(IDLE); return; }
    if (latched()) { mode = IDLE; return; }  // acquittement, sans redemarrage
    if (calPrompt) { calPrompt = false; startCalibration(now); return; }
    if (settingTimer) { settingTimer = false; return; }
    if (localSetpoint <= 0) localSetpoint = DEFAULT_SETPOINT;
    mode = LOCAL;
    start(now);
    armTimer(now);
  }
  void buttonLong(uint32_t now) {
    if (swallow) { swallow = false; return; }
    if (latched()) { mode = IDLE; return; }
    calPrompt = false;
    settingTimer = !settingTimer;
    if (!settingTimer && running()) armTimer(now);
  }
  void buttonVeryLong() {
    if (swallow) { swallow = false; return; }
    if (latched()) { mode = IDLE; return; }
    if (!running()) { settingTimer = false; calPrompt = true; }
  }
  void knob(int steps) {  // ne demarre jamais le moteur
    if (!steps || phase == CAL) return;
    if (calPrompt) { calPrompt = false; return; }
    if (settingTimer) { timerMinutes = clampi(timerMinutes + 5 * steps, 0, 1440); return; }
    if (remote()) return;
    localSetpoint = clampi(localSetpoint + steps, 0, 100);
    if (running() && localSetpoint == 0) stop(IDLE);
  }

  /* --- COMMANDES DISTANTES (trame deja validee) --- */
  void remoteCommand(Source src, uint8_t target, uint8_t command, uint32_t now) {
    if (phase == CAL || target > 100) return;
    if (remote() && src != owner) return;  // un seul maitre a la fois
    if (mode == STOPPED) return;           // arret local : acquittement au bouton seulement
    if (latched() && mode != LINK_LOST) {  // defaut : le maitre l'acquitte en envoyant 0 %
      if (target == 0) mode = IDLE;
      return;
    }
    if (command == CMD_RELEASE) {
      if (!remote()) return;
      if (target > 0 && running()) { localSetpoint = target; mode = LOCAL; }
      else stop(IDLE);
      return;
    }
    settingTimer = calPrompt = timerActive = false;
    owner = src;
    lastRemote = now;
    remoteSetpoint = target;
    mode = src == SRC_SERIAL ? SERIAL_CTL : REMOTE_LOCKED;
    if (target == 0) phase = OFF;
    else if (!running()) start(now);
  }

  /* --- BOUCLE DE CONTROLE --- */
  Outputs tick(const Inputs &in) {
    float dt = first ? 0 : (in.now - lastTick) / 1000.0f;
    if (dt > 0.1f) dt = 0.1f;
    first = false;
    lastTick = in.now;

    if (remote() && in.now - lastRemote > HEARTBEAT_TIMEOUT) stop(LINK_LOST);
    if (timerActive && in.now - timerStart >= timerMs) stop(TIMER_DONE);

    if (phase == START) tickStart(in);
    else if (phase == RUN) tickRun(in, dt);
    else if (phase == CAL) tickCal(in);
    if (phase == OFF) { duty = 0; ramped = 0; }
    return { phase != OFF, duty };
  }

private:
  enum Phase : uint8_t { OFF, START, RUN, CAL };
  Phase phase = OFF;
  Source owner = SRC_ESPNOW;
  bool first = true, swallow = false, timerActive = false;
  int remoteSetpoint = 0, calIdx = 0;
  uint32_t lastTick = 0, phaseStart = 0, lastRemote = 0, timerStart = 0, timerMs = 0;
  uint32_t lastTurning = 0, lastSpeedOk = 0, lastOutOfSync = 0, lastInSync = 0;
  float duty = 0, integral = 0;
  Calibration pending;
  double calSum = 0;
  uint32_t calN = 0, calPulses0 = 0, calWindow = 0;
  float calPrev = 0;

  static int clampi(int v, int lo, int hi) { return v < lo ? lo : v > hi ? hi : v; }
  static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
  bool latched() const { return alarm() || mode == STOPPED || mode == TIMER_DONE; }

  void stop(ControlMode m) { phase = OFF; mode = m; timerActive = false; }
  void start(uint32_t now) { phase = START; phaseStart = now; integral = 0; ramped = 0; barTracked = false; }
  void armTimer(uint32_t now) {
    timerActive = timerMinutes > 0 && mode == LOCAL;
    timerStart = now;
    timerMs = (uint32_t)timerMinutes * 60000UL;
  }

  float feedForward(float rpm) const {
    if (!cal.valid) return rpm / NOMINAL_FAN_RPM;
    if (rpm <= cal.rpm[0]) return DUTY_MIN;
    for (int i = 1; i < CAL_POINTS; i++)
      if (rpm <= cal.rpm[i]) {
        float d = cal.rpm[i] - cal.rpm[i - 1];
        float f = d > 0 ? (rpm - cal.rpm[i - 1]) / d : 1;
        return calDuty(i - 1) + f * (calDuty(i) - calDuty(i - 1));
      }
    return 1;
  }

  void tickStart(const Inputs &in) {  // juste assez de couple pour decoller, jamais 100 %
    uint32_t e = in.now - phaseStart;
    if (in.fanRpm > 0) {
      phase = RUN;
      float t = targetRpm();
      ramped = in.fanRpm < t ? in.fanRpm : t;
      lastTurning = lastSpeedOk = lastOutOfSync = lastInSync = in.now;
      return;
    }
    if (e > START_TIMEOUT_MS) { stop(FAN_STALL); return; }
    duty = e < 1000 ? DUTY_START : clampf(DUTY_START + 0.2f * (e - 1000) / 1000, DUTY_START, DUTY_START_MAX);
  }

  void tickRun(const Inputs &in, float dt) {
    float step = RAMP_RPM_PER_S * dt, t = targetRpm();
    ramped = t > ramped ? fminf(ramped + step, t) : fmaxf(ramped - step, t);

    if (in.fanRpm > 0) lastTurning = in.now;
    else {  // tacho muet : on fige la puissance au lieu de pousser a fond
      if (in.now - lastTurning > STALL_MS) stop(FAN_STALL);
      return;
    }

    float err = (ramped - in.fanRpm) / RPM_LIMIT;
    float raw = feedForward(ramped) + REG_KP * err + integral;
    // Pendant la rampe, le retard normal n'est pas integre (sinon depassement a l'arrivee) ;
    // seule une vitesse en avance sur la rampe l'est. Rien n'est integre en saturation.
    bool saturated = (raw >= 1 && err > 0) || (raw <= DUTY_MIN && err < 0);
    bool ahead = (t > ramped && err < 0) || (t < ramped && err > 0);
    if ((ramped == t || ahead) && !saturated) integral += REG_KI * err * dt;
    duty = clampf(raw, DUTY_MIN, 1);

    if (in.fanRpm < fmaxf(ramped, 600) * 1.5f + 300) lastSpeedOk = in.now;
    else if (in.now - lastSpeedOk > OVERSPEED_MS) { stop(OVERSPEED); return; }

    // Couplage magnetique synchrone : un barreau bien entraine tourne A LA vitesse du ventilateur.
    if (!cal.valid || !cal.hallUsable) return;
    float gap = fabsf(in.barRpm - in.fanRpm) / in.fanRpm;
    if (gap > 0.15f) lastOutOfSync = in.now;
    if (gap < 0.25f) lastInSync = in.now;
    if (in.now - lastOutOfSync > SYNC_ARM_MS) barTracked = true;
    if (barTracked && in.now - lastInSync > DECOUPLE_MS) stop(DECOUPLED);
  }

  void startCalibration(uint32_t now) {
    phase = CAL; mode = CALIBRATING;
    calIdx = -1; phaseStart = now; calSum = 0; calN = 0;
    timerActive = false;
    pending = Calibration();
  }

  void tickCal(const Inputs &in) {
    uint32_t e = in.now - phaseStart;
    if (calIdx < 0) {  // lancement
      duty = 0.4f;
      if (e < 1500) return;
      if (in.fanRpm <= 0) { stop(FAN_STALL); return; }
      calIdx = 0; phaseStart = calWindow = in.now; calPrev = 0; calPulses0 = in.barPulses;
      return;
    }
    duty = calDuty(calIdx);
    if (in.fanRpm > 0 || calIdx < 2) lastTurning = in.now;
    else if (in.now - lastTurning > STALL_MS) {  // tournait a 20 % puis s'arrete : PWM_INVERTED faux ?
      stop(pending.rpm[0] > 0 ? CAL_FAILED : FAN_STALL);
      return;
    }
    // Moyennes successives d'une seconde ; le palier est valide quand deux moyennes concordent.
    calSum += in.fanRpm; calN++;
    if (in.now - calWindow < CAL_AVG_MS) return;
    float avg = calSum / calN;
    bool steady = fabsf(avg - calPrev) < 3 + avg * 0.004f;
    calPrev = avg; calSum = 0; calN = 0; calWindow = in.now;
    if (e < CAL_SETTLE_MS || (!steady && e < CAL_STEP_MAX_MS)) return;

    pending.rpm[calIdx] = (uint16_t)clampf(avg + 0.5f, 0, 65535);
    phaseStart = in.now;
    if (++calIdx < CAL_POINTS) return;

    calIdx = CAL_POINTS - 1;
    bool ok = pending.rpm[CAL_POINTS - 1] > pending.rpm[0] * 1.3f && pending.rpm[CAL_POINTS - 1] > 300;
    for (int i = 1; i < CAL_POINTS; i++) {
      if (pending.rpm[i] + 30 < pending.rpm[i - 1]) ok = false;  // decroissant : PWM_INVERTED faux ?
      if (pending.rpm[i] < pending.rpm[i - 1]) pending.rpm[i] = pending.rpm[i - 1];
    }
    if (!ok) { stop(CAL_FAILED); return; }
    pending.valid = true;
    pending.hallUsable = in.barPulses - calPulses0 < 5;  // calibration faite SANS barreau
    cal = pending;
    calDirty = true;
    stop(IDLE);
  }
};
