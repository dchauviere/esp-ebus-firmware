# Synthèse croisée — esp-ebus-firmware (et lib ebus) face à notre mission PAC Saunier Duval

Sources : les trois rapports détaillés dans ce répertoire (voir table en fin).
Références : `esp-ebus-firmware/` @ 69c2f79 et `ebus-lib/` @ 1c9f4f9
(lecture seule). Notations : [V] vérifié dans le code, [D] déduit.

## 1. Verdict global

Le projet est de bonne qualité d'ingénierie et très pertinent. Sa couche MQTT n'imite pas
les topics ebusd, ce qui n'est plus un défaut : la compatibilité ebusd n'est plus exigée
(fact 4 assoupli — seul le pilotage de la PAC depuis HA compte, avec sa propre découverte).
Sa vraie valeur pour nous est double :

1. **Un raccourci opérationnel immédiat** : la variante BRIDGE + `ebusd -d enh:<ip>:3335`
   remplace un adaptateur du commerce (protocole enhanced binairement identique à
   `ebusd/src/lib/ebus/device_enhanced.h:33-47` [V]). Tout ebusd + ebusd-configuration
   (donc 08.hmu.tsp, SetMode, Status01) devient utilisable sur la PAC sans écrire une
   ligne de firmware.
2. **Un gabarit d'architecture** désormais retenu comme base : `esp-ebus-firmware/` est
   le firmware à adapter (câblage app/threads, config NVS + LittleFS, OTA double,
   web UI, patterns de files statiques sans heap dans le hot path) [V].

## 2. Comparaison avec les 5 faits structurants de AGENTS.md

| # | Notre exigence | esp-ebus INTERNAL | Verdict |
|---|---|---|---|
| 1 | CRC8 0x9B/ESC 0xA9 sur flux échappé | Identique à ebusd, table recalculee et confrontée ligne à ligne (lib `protocol_math.hpp:54-87`, `sequence.hpp:406-424` vs `symbol.cpp:38-65,186-197`) [V] | Conforme |
| 2 | Fabricant 0xB5, configs Vaillant | Lib générique, pas de sémantique 0xB5 ; modèle de commandes plat (1 télégramme ↔ champs à offset fixe) : pas de `class`, `r/w/u`, `@auth`, cycles, erreurs, multi-part, templates [V] | À transposer nous-mêmes |
| 3 | SetMode B5 10 00 / Status01 / registres B5 09 | Simu INTERNAL injectant déjà des trames `b509…` de PAC Vaillant (`src/app/ebus_accessor.cpp:41-48`) [V] ; mais aucune notion de registre B5 09 0D/0E en dur | Utilisable, à déclarer en commands.json |
| 4 | Topics ebusd `ebusd/<circuit>/<name>` + /get /set /list + JSON + global/* | Topics `ebus/<uid>/values/…`, pas de /get /list, pas de global/*, unités absentes des payloads, valeurs non retain [V] | **Non conforme — adaptateur/shim nécessaire** |
| 5 | Démarrage lecture seule, écritures verrouillées | **Écritures totalement ouvertes** : MQTT set/`request`, HTTP, cron, sans auth ni mode lecture seule ; seul port TCP 3334 est read-only [V] | **Non conforme — à ajouter** |

## 3. Points forts à réutiliser

- **Couche protocole (lib yuhu-/ebus, GPL-3)** : CRC/échappement prouvés identiques à
  ebusd ; FSM 15 états (maître, esclave, broadcast) ; arbitrage calibré matériellement
  (ISR IRAM + GPTimer 1 µs, fenêtre 4332–4424 µs, t_unique = 50+10×addr+5 ms) ;
  circuit-breaker TX, watchdog 250 ms ; zéro allocation hot path ; ~23 kloc, zéro
  dépendance externe, couplage ESP-IDF isolé dans `platform/` [V].
- **Mode bridge** : BusState + Arbitration ≈ 500 lignes transposables ; ADC 30 kS/s avec
  décodage UART inversé côté navigateur (outil de mise au point électrique) ; OTA
  espota UDP 3232 + upload HTTP [V].
- **Application** : persistence atomique LittleFS (`commands.json.tmp` + rename + vérif
  octets), parsing strict, autodiscovery HA idempotente et retained, migration de
  schéma, drift de config exposé via API [V].
- **Signal fort** : le projet upstream a visiblement servi à piloter une PAC Vaillant
  (trames `b509` dans la simulation) — même cas d'usage que le nôtre [V].

## 4. Limites et pièges

1. **GPL-3.0-or-later** (lib + firmware) : toute réutilisation de code impose GPL-3
   pour notre firmware. S'inspirer sans copier est possible ; copier `core/` (~4 kloc)
   l'est seulement si notre firmware est GPL-3.
2. **Matériel dédié** : carte adaptateur danman (PWM GPIO6 10 kHz duty 130, UART1
   2400 8N1 GPIO20/21, reset-usine sur la même broche que TX, ADC GPIO0-4). Un ESP32
   nu ne fonctionne pas ; ne jamais alimenter depuis le bus.
3. **Arbitrage dégradé en bridge** : build C3 avec `USE_ASYNCHRONOUS=0` — timestamp
   logiciel au `read()`, précision moindre que la lib INTERNAL (ISR+GPTimer) ;
   surveiller les compteurs `nbr_late`/`nbr_errors` [V/D].
4. **Port 3333 brut sans exclusion mutuelle** entre clients en émission : un seul
   maître via 3335, les autres en lecture sur 3334 [V].
5. **Port MQTT 1883 codé en dur**, pas d'authentification HTTP, config applicative
   restart-to-apply [V].

## 5. Décisions à prendre (propositions)

- **Court terme** : flasher une carte compatible (ou porter le brochage) en mode
  BRIDGE + ebusd distant avec les configs Vaillant → captures réelles sur la PAC,
  enrichissement de `docs/observations-bus-pac-*.md`, sans risque d'écriture
  (démarrer en `-r` / port 3334).
- **Firmware maison** : deux options — (a) réutiliser la lib GPL-3 en INTERNAL avec
  shim MQTT ebusd-compat + flag lecture seule par défaut ; (b) firmware GPL-3 ou non,
  réimplémenté depuis la spec en s'inspirant de la structure (core ≈ 4 kloc à ne pas
  copier verbatim hors GPL). Le choix dépend de la position sur la licence.
- **Couche MQTT** : plus de chantier « compat ebusd » (fact 4 assoupli) — la couche
  MQTT + découverte HA existante d'esp-ebus est réutilisée telle quelle, à valider
  sur les messages PAC (units, bornes, flags écriture).

## 6. Index des rapports

| Fichier | Contenu |
|---|---|
| `protocole-bibliotheque-ebus.md` | Lib yuhu-/ebus : CRC, timings, threads, modes, réutilisabilité |
| `variante-internal-app-mqtt.md` | INTERNAL : commandes, profiles, MQTT, HA, sécurité, config |
| `mode-bridge-materiel.md` | BRIDGE : chemins d'octets, arbitrage, matériel, réseau/OTA, tâches |
