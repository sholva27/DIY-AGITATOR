// Exemple de maitre ESP-NOW : verrouille l'agitateur a 50 % et affiche sa telemetrie.
// Appairage : maintenir le bouton de l'agitateur a la mise sous tension, ce maitre etant deja allume.
#include <WiFi.h>
#include <esp_now.h>
#include <esp_wifi.h>
#include "protocol.h"

#define ESPNOW_CHANNEL 1       // identique a config.h de l'agitateur
#define COMMAND_INTERVAL 1000  // l'agitateur s'arrete apres 5 s sans commande

uint8_t stirrer_mac[] = {0x32, 0xAE, 0xA4, 0x07, 0x0D, 0x66};  // affichee par l'agitateur sur le port serie au demarrage

void onTelemetry(const esp_now_recv_info_t *info, const uint8_t *data, int len) {
  stirrer_telemetry_t t;
  if (len < 0 || memcmp(info->src_addr, stirrer_mac, 6) != 0) return;
  if (!decodeFrame(data, len, TELEM_START, t)) return;
  Serial.printf("Mode %d | consigne %d %% | ventilateur %d rpm | ", t.mode, t.setpoint, t.fan_rpm);
  if (t.bar_rpm == TELEM_BAR_UNKNOWN) Serial.println("barreau inconnu");
  else Serial.printf("barreau %d rpm\n", t.bar_rpm);
}

void setup() {
  Serial.begin(115200);
  WiFi.mode(WIFI_STA);
  esp_wifi_set_channel(ESPNOW_CHANNEL, WIFI_SECOND_CHAN_NONE);
  if (esp_now_init() != ESP_OK) { Serial.println("ESP-NOW indisponible"); return; }
  esp_now_register_recv_cb(onTelemetry);

  esp_now_peer_info_t peer = {};
  memcpy(peer.peer_addr, stirrer_mac, 6);
  if (esp_now_add_peer(&peer) != ESP_OK) Serial.println("Ajout de l'agitateur impossible");
}

void loop() {
  static uint32_t last = 0;
  if (millis() - last < COMMAND_INTERVAL) return;
  last = millis();
  stirrer_command_t cmd = {CMD_START, STRUCT_VERSION, 50, CMD_ACQUIRE, 0};
  seal(cmd);
  esp_now_send(stirrer_mac, (const uint8_t *)&cmd, sizeof(cmd));
}
