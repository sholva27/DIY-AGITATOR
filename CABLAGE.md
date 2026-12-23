# Câblage

Ce schéma correspond à `PWM_INVERTED 1` dans `stirrer_project/config.h`. Il n'a pas encore été validé sur banc : suivre la mise en service en fin de page.

## 1. Broches ESP32-S3

| Composant | GPIO | Raccordement |
| :--- | :--- | :--- |
| Liaison bioréacteur | 4 (RX), 5 (TX) | UART 3,3 V, 115200 bauds |
| Capteur Hall (option) | 6 | Alimenté en 5 V ; sortie collecteur ouvert, 10 kΩ vers **3,3 V** |
| Coupure 12 V | 7 | Étage A |
| OLED 0,96" | 8 (SDA), 9 (SCL) | 3,3 V, adresse 0x3C |
| Encodeur EC11 | 10 (CLK), 11 (DT), 12 (SW) | Commun au GND |
| Tacho ventilateur | 13 | Étage C |
| PWM ventilateur | 14 | Étage B |
| Buzzer actif | 15 | Moins de 20 mA, sinon via un transistor |
| LED RGB anode commune | 16, 17, 18 | 220 Ω par couleur, anode au 3,3 V |

La carte doit être un **ESP32-S3** dont les GPIO 4 à 18 sont libres. Sur un ESP32 classique, les GPIO 6 à 11 sont réservés à la mémoire flash.

## 2. Étage A : coupure du 12 V

| Composant | Broche | Reliée à |
| :--- | :--- | :--- |
| Q1 IRF9540N (canal P) | Source | +12 V |
| | Drain | +12 V du ventilateur (fil jaune) |
| | Grille | Nœud G |
| R1 10 kΩ | | Entre nœud G et +12 V |
| R2 1 kΩ | | Entre nœud G et collecteur de Q2 |
| Q2 2N2222 | Émetteur | GND |
| | Base | Nœud B |
| R3 4,7 kΩ | | Entre nœud B et GPIO 7 |
| R4 10 kΩ | | Entre nœud B et GND |
| D1 1N5819 | Cathode (trait) | Drain de Q1 |
| | Anode | GND |
| C1 100 µF, 25 V | + / - | +12 V / GND |

- R4 maintient Q2 bloqué quand le GPIO 7 est en haute impédance (démarrage, redémarrage) : le ventilateur reste coupé. **Ne pas l'omettre.**
- R1 et R2 donnent environ -10,9 V entre grille et source de Q1, dans sa limite de ±20 V.

## 3. Étage B : PWM

| Composant | Broche | Reliée à |
| :--- | :--- | :--- |
| Q3 2N2222 | Collecteur | PWM du ventilateur (fil bleu) |
| | Émetteur | GND |
| | Base | Nœud P |
| R5 4,7 kΩ | | Entre nœud P et GPIO 14 |
| R6 10 kΩ | | Entre nœud P et GND |

La ligne PWM d'un ventilateur 4 fils est tirée en interne vers une tension pouvant atteindre 5 V, que l'ESP32-S3 ne tolère pas. Q3 l'isole et inverse le signal, ce que le firmware compense.

**Câblage direct du GPIO 14 déjà réalisé :** mettre `PWM_INVERTED` à 0, après avoir vérifié au multimètre que la ligne PWM ne dépasse pas 3,3 V.

## 4. Étage C : tachymètre

| Composant | Raccordement |
| :--- | :--- |
| R7 10 kΩ | Entre tacho (fil vert) et 3,3 V |
| R8 1 kΩ | Entre tacho et GPIO 13 |
| C2 10 nF | Entre GPIO 13 et GND |

R8 et C2 filtrent les parasites du PWM à 25 kHz. Ne jamais tirer le tacho vers 5 V ou 12 V.

## 5. Alimentation

- Adaptateur 12 V DC régulé, isolé, 2 A.
- Convertisseur buck (LM2596) réglé à **5,0 V avant** de brancher l'ESP32, alimenté par le 12 V permanent (en amont de Q1).
- Toutes les masses reliées entre elles.

## 6. Mise en service

1. **Ventilateur débranché, 10 kΩ entre le drain de Q1 et GND :** sous 12 V, le drain doit être proche de 0 V à l'arrêt, y compris pendant un appui sur RESET.
2. **Ventilateur branché, sans flacon :** régler une consigne de 30 % et démarrer. Le ventilateur doit partir doucement.
3. **Débrancher le fil tacho en marche :** arrêt et alarme `FAN STALL` en 2 s environ.
4. **Calibrer** (voir `HARDWARE.md`), sans flacon ni barreau.
5. **Flacon d'eau et barreau :** monter progressivement jusqu'à la vitesse de décrochage, puis travailler nettement en dessous.
