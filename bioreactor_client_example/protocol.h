// Protocole agitateur <-> maitre. Copie identique dans bioreactor_client_example/
// (l'IDE Arduino n'inclut pas de fichier hors du dossier du sketch ; test/run_tests.sh verifie l'egalite).
#pragma once
#include <stdint.h>
#include <string.h>

#define STRUCT_VERSION 0x02
#define CMD_START 0xAA
#define TELEM_START 0xBB
#define CMD_RELEASE 0
#define CMD_ACQUIRE 1
#define TELEM_NA_I16 INT16_MIN    // temp_c : capteur absent
#define TELEM_NA_U16 0xFFFF       // current_ma : capteur absent
#define TELEM_BAR_UNKNOWN (-1)    // bar_rpm : capteur Hall non exploitable

enum ControlMode : uint8_t {
  IDLE = 0, LOCAL = 1, REMOTE_LOCKED = 2, STOPPED = 3, FAN_STALL = 4, DECOUPLED = 5,
  TIMER_DONE = 6, SERIAL_CTL = 7, OVERSPEED = 8, CALIBRATING = 9, LINK_LOST = 10, CAL_FAILED = 11
};

#pragma pack(push, 1)
struct stirrer_command_t {
  uint8_t start_byte;    // 0xAA
  uint8_t version;       // 0x02
  uint8_t target_speed;  // 0-100 %
  uint8_t command;       // 1 : prendre la main, 0 : rendre la main
  uint8_t crc8;
};
struct stirrer_telemetry_t {
  uint8_t start_byte;    // 0xBB
  uint8_t version;       // 0x02
  uint8_t mode;          // ControlMode
  uint8_t setpoint;      // %
  int16_t bar_rpm;       // -1 si inconnu
  int16_t fan_rpm;
  uint16_t current_ma;   // 0xFFFF si absent
  int16_t temp_c;        // 0,1 C ; INT16_MIN si absent
  uint32_t timer_rem;    // s
  uint8_t crc8;
};
#pragma pack(pop)
static_assert(sizeof(stirrer_command_t) == 5, "taille commande");
static_assert(sizeof(stirrer_telemetry_t) == 17, "taille telemetrie");

inline uint8_t calc_crc8(const uint8_t *data, size_t len) {  // Dallas/Maxim
  uint8_t crc = 0;
  while (len--) {
    uint8_t b = *data++;
    for (uint8_t i = 0; i < 8; i++) {
      uint8_t mix = (crc ^ b) & 1;
      crc >>= 1;
      if (mix) crc ^= 0x8C;
      b >>= 1;
    }
  }
  return crc;
}

template <typename T> void seal(T &p) { p.crc8 = calc_crc8((const uint8_t *)&p, sizeof(T) - 1); }

// Valide en-tete, version et CRC avant de copier.
template <typename T> bool decodeFrame(const uint8_t *buf, size_t len, uint8_t start, T &out) {
  if (len != sizeof(T) || buf[0] != start || buf[1] != STRUCT_VERSION) return false;
  if (calc_crc8(buf, sizeof(T) - 1) != buf[sizeof(T) - 1]) return false;
  memcpy(&out, buf, sizeof(T));
  return true;
}
inline bool decodeCommand(const uint8_t *buf, size_t len, stirrer_command_t &out) {
  return decodeFrame(buf, len, CMD_START, out) && out.target_speed <= 100 && out.command <= CMD_ACQUIRE;
}

// Fenetre glissante : se resynchronise seule apres un octet perdu ou parasite.
class CommandParser {
  uint8_t w[sizeof(stirrer_command_t)] = {0};
public:
  bool push(uint8_t b, stirrer_command_t &out) {
    memmove(w, w + 1, sizeof(w) - 1);
    w[sizeof(w) - 1] = b;
    if (!decodeCommand(w, sizeof(w), out)) return false;
    memset(w, 0, sizeof(w));
    return true;
  }
};
