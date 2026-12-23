// Simule ventilateur + barreau et verifie la logique de stirrer_core.h.
#include <cstdio>
#include <functional>
#include "stirrer_core.h"

static int failures = 0, checks = 0;
#define CHECK(c) do { checks++; if (!(c)) { failures++; printf("  ECHEC ligne %d : %s\n", __LINE__, #c); } } while (0)

struct Sim {
  StirrerCore core;
  PulseMeter<FAN_PPR> fan; PulseMeter<HALL_PPR> bar;
  double fanMax = 2000, tau = 1.2, rpm = 0, fanPh = 0, barPh = 0;
  bool blocked = false, tachoCut = false, barPresent = true, crosstalk = false, inverted = false;
  double floorRpm = 0;
  uint64_t us; double peak = 0, maxDuty = 0;
  StirrerCore::Outputs out{false, 0};
  explicit Sim(uint32_t startMs = 1000) : us((uint64_t)startMs * 1000) {}
  uint32_t now() const { return (uint32_t)(us / 1000); }
  void run(double seconds, std::function<void()> each = nullptr) {
    for (long k = 0; k < seconds * 100; k++) {
      uint32_t u = (uint32_t)us;
      out = core.tick({now(), fan.rpm(u, 500000), bar.rpm(u, 1000000), bar.count()});
      if (out.duty > maxDuty) maxDuty = out.duty;
      for (int i = 0; i < 40; i++) {
        us += 250;
        double d = inverted ? 1 - out.duty : out.duty;
        double tgt = out.power ? fmax(fanMax * d, floorRpm) : 0;
        if (blocked) { tgt = 0; rpm = 0; }
        rpm += (tgt - rpm) * 250e-6 / tau;
        if (rpm > peak) peak = rpm;
        double o = fanPh; fanPh += rpm / 60 * 250e-6;
        if (floor(fanPh * 2) > floor(o * 2) && !tachoCut) fan.pulse((uint32_t)us, 3000);
        if ((barPresent || crosstalk) && floor(fanPh) > floor(o)) bar.pulse((uint32_t)us, 6000);
      }
      if (each) each();
    }
  }
  void shortPress() { core.buttonDown(); core.buttonShort(now()); }
  void calibrate(bool withCrosstalk = false) {
    bool b = barPresent; barPresent = false; crosstalk = withCrosstalk;
    core.buttonDown(); core.buttonVeryLong(); shortPress(); run(3); for (int i = 0; i < 150 && core.mode == CALIBRATING; i++) run(1);
    barPresent = b;
  }
};

static void title(const char *t) { printf("- %s\n", t); }

int main() {
  title("precision et depassement, ventilateurs differents");
  for (double mx : {1200.0, 2000.0, 3000.0}) for (double tau : {0.5, 1.2, 3.0}) for (bool c : {false, true}) {
    Sim s; s.fanMax = mx; s.tau = tau;
    if (c) { s.calibrate(); CHECK(s.core.cal.valid); CHECK(s.core.mode == IDLE); s.run(10); }
    for (int sp : {30, 60}) {
      s.core.localSetpoint = sp; s.peak = 0; s.shortPress(); s.run(40);
      double t = fmax(s.core.targetRpm(), mx * DUTY_MIN), lo = 1e9, hi = 0;
      s.run(5, [&] { lo = fmin(lo, s.rpm); hi = fmax(hi, s.rpm); });
      printf("  max %4.0f tau %.1f cal %d | cible %4.0f, reel %4.0f a %4.0f, pic %4.0f\n", mx, tau, c, t, lo, hi, s.peak);
      CHECK(lo > t * 0.98 && hi < t * 1.02);
      CHECK(s.peak < t * 1.15 + 30);
      s.shortPress(); s.run(20);
    }
  }

  title("demarrage progressif");
  { Sim s; s.core.localSetpoint = 60; s.shortPress(); s.run(0.4); CHECK(s.maxDuty <= DUTY_START + 0.01); CHECK(s.rpm < 300); }

  title("ventilateur bloque ou tacho coupe, a toute consigne");
  for (int sp : {5, 20, 25, 26, 80}) {
    { Sim s; s.blocked = true; s.core.localSetpoint = sp; s.shortPress(); s.run(5); CHECK(s.core.mode == FAN_STALL); CHECK(!s.out.power); CHECK(s.maxDuty <= 0.61); }
    { Sim s; s.core.localSetpoint = sp; s.shortPress(); s.run(20); double before = s.peak; s.tachoCut = true; s.run(3); CHECK(s.core.mode == FAN_STALL); CHECK(!s.out.power); CHECK(s.peak < before + 60); }
  }

  title("acquittement puis redemarrage propre");
  { Sim s; s.blocked = true; s.core.localSetpoint = 30; s.shortPress(); s.run(5); s.blocked = false;
    s.core.knob(1); s.run(1); CHECK(s.core.mode == FAN_STALL && !s.out.power);
    s.shortPress(); s.run(1); CHECK(s.core.mode == IDLE && !s.out.power);
    s.shortPress(); s.run(10); CHECK(s.core.mode == LOCAL && s.out.power); }

  title("la molette ne demarre jamais le moteur");
  { Sim s; s.core.localSetpoint = 50; s.core.knob(-1); s.run(2); CHECK(!s.out.power); CHECK(s.core.localSetpoint == 49); }

  title("minuterie");
  { Sim s; s.core.localSetpoint = 30; s.shortPress(); s.run(10);
    s.core.buttonDown(); s.core.buttonLong(s.now()); s.core.knob(1); s.run(5); CHECK(s.out.power);
    s.core.buttonDown(); s.core.buttonLong(s.now()); s.run(299); CHECK(s.out.power); s.run(2); CHECK(!s.out.power && s.core.mode == TIMER_DONE);
    s.shortPress(); CHECK(s.core.mode == IDLE);
    s.shortPress(); s.run(5); CHECK(s.out.power); CHECK(s.core.timerRemaining(s.now()) == 295); }

  title("calibration : confirmation, arret immediat, valeurs, PWM inverse");
  { Sim s; s.core.buttonDown(); s.core.buttonVeryLong(); s.run(3); CHECK(!s.out.power); s.core.knob(1); CHECK(!s.core.calPrompt); }
  { Sim s; s.core.buttonVeryLong(); s.shortPress(); s.run(10); CHECK(s.out.power); s.core.buttonDown(); s.run(0.01); CHECK(!s.out.power); s.core.buttonShort(s.now()); s.run(1); CHECK(s.core.mode == IDLE && !s.out.power && !s.core.cal.valid); }
  { Sim s; s.calibrate(); for (int i = 0; i < CAL_POINTS; i++) CHECK(fabs(s.core.cal.rpm[i] - 2000 * calDuty(i)) < 40); CHECK(s.core.calDirty); }
  { Sim s; s.inverted = true; s.calibrate(); CHECK(s.core.mode == CAL_FAILED && !s.core.cal.valid); }
  { Sim s; s.fanMax = 1000; s.calibrate(); CHECK(s.core.fullScale() <= 1000 && s.core.fullScale() > 900); }

  title("survitesse");
  { Sim s; s.floorRpm = 1700; s.core.localSetpoint = 20; s.shortPress(); s.run(20); CHECK(s.core.mode == OVERSPEED && !s.out.power); }

  title("barreau : couple, decroche, diaphonie, absent");
  { Sim s; s.calibrate(); s.run(10); s.core.localSetpoint = 40; s.shortPress(); s.run(60); CHECK(s.core.mode == LOCAL && s.core.barTracked);
    s.core.knob(40); s.run(30); s.core.knob(-60); s.run(30); CHECK(s.core.mode == LOCAL);
    s.barPresent = false; s.run(4); CHECK(s.core.mode == DECOUPLED && !s.out.power); }
  { Sim s; s.calibrate(true); CHECK(s.core.cal.valid && !s.core.cal.hallUsable); s.shortPress(); s.run(20); CHECK(!s.core.barTracked && s.core.mode == LOCAL); }
  { Sim s; s.barPresent = false; s.calibrate(); s.shortPress(); s.run(30); CHECK(s.core.mode == LOCAL && !s.core.barTracked); }

  title("commande distante");
  auto E = StirrerCore::SRC_ESPNOW; auto U = StirrerCore::SRC_SERIAL;
  for (auto src : {E, U}) { Sim s; s.core.localSetpoint = 12; for (int i = 0; i < 20; i++) { s.core.remoteCommand(src, 50, CMD_ACQUIRE, s.now()); s.run(1); CHECK(s.out.power); }
    s.run(4.9); CHECK(!s.out.power && s.core.mode == LINK_LOST); CHECK(s.core.localSetpoint == 12);
    s.core.remoteCommand(src, 50, CMD_ACQUIRE, s.now()); s.run(1); CHECK(s.out.power); }
  { Sim s; s.core.remoteCommand(E, 50, CMD_RELEASE, s.now()); s.run(1); CHECK(!s.out.power); }
  { Sim s; s.core.remoteCommand(E, 50, CMD_ACQUIRE, s.now()); s.run(2); s.core.remoteCommand(U, 0, CMD_ACQUIRE, s.now()); s.run(0.1); CHECK(s.out.power);
    s.core.buttonDown(); s.run(0.01); CHECK(!s.out.power && s.core.mode == STOPPED); s.core.buttonShort(s.now());
    s.core.remoteCommand(E, 50, CMD_ACQUIRE, s.now()); s.core.remoteCommand(E, 0, CMD_ACQUIRE, s.now()); s.run(1); CHECK(!s.out.power && s.core.mode == STOPPED);
    s.shortPress(); s.core.remoteCommand(E, 50, CMD_ACQUIRE, s.now()); s.run(1); CHECK(s.out.power); }
  { Sim s; s.blocked = true; for (int i = 0; i < 6; i++) { s.core.remoteCommand(E, 50, CMD_ACQUIRE, s.now()); s.run(1); } CHECK(s.core.mode == FAN_STALL && !s.out.power);
    s.core.remoteCommand(E, 50, CMD_ACQUIRE, s.now()); CHECK(s.core.mode == FAN_STALL); s.core.remoteCommand(E, 0, CMD_ACQUIRE, s.now()); CHECK(s.core.mode == IDLE); }
  { Sim s; s.core.remoteCommand(E, 40, CMD_ACQUIRE, s.now()); s.run(3); s.core.remoteCommand(E, 40, CMD_RELEASE, s.now()); s.run(10); CHECK(s.core.mode == LOCAL && s.out.power && s.core.localSetpoint == 40); }

  title("trames");
  { stirrer_command_t c = {CMD_START, STRUCT_VERSION, 50, CMD_ACQUIRE, 0}, o; seal(c); auto *b = (uint8_t *)&c; CHECK(decodeCommand(b, 5, o));
    for (int i = 0; i < 40; i++) { b[i / 8] ^= 1 << (i % 8); CHECK(!decodeCommand(b, 5, o)); b[i / 8] ^= 1 << (i % 8); }
    c.target_speed = 101; seal(c); CHECK(!decodeCommand(b, 5, o)); c.target_speed = 50; seal(c);
    CommandParser p; int n = 0; for (uint8_t x : {0xAA, 0x02, 0xAA, 0x13}) n += p.push(x, o); for (int r = 0; r < 3; r++) for (int i = 0; i < 5; i++) n += p.push(b[i], o); CHECK(n == 3); }

  title("passage a zero de millis() et micros()");
  { Sim s(4294967296ULL - 8000); s.core.localSetpoint = 40; s.shortPress(); s.run(30); CHECK(s.core.mode == LOCAL && s.out.power); CHECK(fabs(s.rpm - s.core.targetRpm()) < 20); }
  { Sim s(4294967 - 15000); s.core.localSetpoint = 40; s.shortPress(); s.run(30); CHECK(s.core.mode == LOCAL && fabs(s.rpm - s.core.targetRpm()) < 20); }

  printf("%d verifications, %d echec(s)\n", checks, failures);
  return failures != 0;
}
