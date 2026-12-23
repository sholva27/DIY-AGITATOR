#pragma once

/* --- MATERIEL --- */
#define ENABLE_HALL 1
#define PWM_INVERTED 1        // 1 : etage NPN collecteur ouvert (schema de CABLAGE.md). 0 : GPIO relie directement.
#define FAN_PPR 2             // impulsions tacho par tour
#define HALL_PPR 1            // capteur unipolaire (A3144) : 1 par tour. Omnipolaire : 2.
#define ENCODER_STEPS 4       // transitions par cran (EC11 courant : 4 ; certains : 2)
#define SCREEN_ADDRESS 0x3C
#define ESPNOW_CHANNEL 1

/* --- BROCHES (ESP32-S3) --- */
#define BIO_RX 4
#define BIO_TX 5
#define HALL_PIN 6
#define KILL_SWITCH_PIN 7
#define OLED_SDA 8
#define OLED_SCL 9
#define ENCODER_CLK 10
#define ENCODER_DT 11
#define ENCODER_SW 12
#define FAN_TACHO_PIN 13
#define FAN_PWM_PIN 14
#define BUZZER_PIN 15
#define LED_R 16
#define LED_G 17
#define LED_B 18

/* --- VITESSE --- */
#define RPM_LIMIT 1500        // vitesse a 100 % de consigne (reduite si le ventilateur calibre ne l'atteint pas)
#define NOMINAL_FAN_RPM 2000  // utilise seulement avant calibration
#define RAMP_RPM_PER_S 150    // montee et descente
#define DEFAULT_SETPOINT 30   // %

/* --- REGULATION (rapport cyclique 0..1, erreur en fraction de RPM_LIMIT) --- */
#define REG_KP 0.4f
#define REG_KI 0.3f
#define DUTY_MIN 0.20f        // plancher Intel des ventilateurs 4 fils
#define DUTY_START 0.30f
#define DUTY_START_MAX 0.60f

/* --- SECURITES (ms) --- */
#define START_TIMEOUT_MS 3000 // aucune rotation au demarrage
#define STALL_MS 1500         // plus d'impulsion tacho en marche
#define OVERSPEED_MS 3000
#define SYNC_ARM_MS 2000      // barreau synchrone pendant ce temps : surveillance armee
#define DECOUPLE_MS 1500
#define HEARTBEAT_TIMEOUT 5000
#define PAIRING_MS 60000

/* --- CALIBRATION --- */
#define CAL_POINTS 9          // 20 % a 100 %
#define CAL_SETTLE_MS 3000
#define CAL_AVG_MS 1000
#define CAL_STEP_MAX_MS 15000
