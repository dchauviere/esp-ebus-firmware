---
name: esp32-ebus-firmware
description: Charge ce skill pour créer, structurer, construire ou faire évoluer le projet firmware ESP32 (architecture logicielle, matériel d'interface bus, environnement de build, tâches FreeRTOS, intégration MQTT/HA). Charge aussi ebus-protocol et saunier-duval-pac pour les détails de protocole et de messages.
---

# Firmware ESP32 — passerelle eBUS ↔ MQTT pour PAC Saunier Duval

Ce skill décrit le processus d'adaptation du firmware. Les faits de protocole sont dans
`ebus-protocol`, les messages PAC dans `saunier-duval-pac`, le contrat MQTT/HA dans
`ebus-mqtt-homeassistant`. Le code de travail vit dans les forks `esp-ebus-firmware/`
et `ebus-lib/` (à la racine du dépôt, symlink `esp-ebus-firmware/lib/ebus ->
../../ebus-lib` en mode local) — ne jamais modifier `ebusd/` ni
`ebusd-configuration/`. Les chantiers d'adaptation prioritaires sont listés dans
`AGENTS.md` (mission).

## 1. Matériel d'interface bus (indispensable)

Le bus eBUS est à ~24 V au repos (MARK). L'UART de l'ESP32 (3,3 V) ne s'y branche
jamais directement :

- Étage d'entrée : optocoupleur ou diviseur + comparateur, adapté à 2400 bauds
  (référence d'implémentation : les adaptateurs ebusd, https://adapter.ebusd.eu/).
- Étage de sortie : transistor/open-collector tirant le bus à LOW (SPACE) — ne jamais
  forcer un niveau haut sur le bus.
- L'ESP32 est un **maître actif** : il émet, arbitre, et répond aux messages qui lui
  sont adressés ; il doit donc utiliser un UART en half-duplex sur un seul fil.
  Sur ESP32, utiliser `UART_MODE_RS485_HALF_DUPLEX` ou TX/RX reliés avec contrôle
  d'écho (le protocole repose sur la relecture de ses propres octets, voir
  `ebus-protocol` §7).

## 2. Environnement de build

Le fork utilise **PlatformIO + ESP-IDF** (framework espressif32, envs `esp32-c3`
= bridge et `esp32-c3-internal` = participant autonome). Structure réelle :

```
esp-ebus-firmware/
  platformio.ini          # envs esp32-c3 / esp32-c3-internal (+ variantes -ota)
  sdkconfig.defaults      # activer ici CONFIG_ETH_SPI_ETHERNET_W5500 pour l'Ethernet
  src/
    main.cpp              # app_main, orchestration
    api/                  # endpoints HTTP (/api/v1/...)
    app/                  # app.cpp, mqtt.cpp, mqtt_ha.cpp (découverte HA)
    bridge/               # mode bridge TCP (client.cpp)
    config/               # app_config, config_manager (NVS)
    hardware/             # uart_port, board_control, pwm, adc
    network/              # wifi_network_manager, http, sntp, dns
    system/               # device_status, logger
  include/                # miroir des en-têtes (même arborescence)
  lib/ebus -> ../../ebus-lib
  static/                 # web UI embarquée (root, config, status, ...)
  profiles/               # profils de données générés
  test_host/              # tests exécutables sur l'hôte
```

## 3. Architecture logicielle (FreeRTOS)

esp-ebus-firmware implémente déjà ces principes ; les conserver lors des adaptations :

- **Tâche eBUS** (priorité haute) : boucle serrée sur l'UART. Toute la
  machine à états de `ebus-protocol` §3-§8 y vit. Les timings (écho 10 ms, ACK 15 ms,
  arbitrage ≤10 ms) sont critiques : pas d'allocation, pas de log, pas d'accès réseau
  dans cette tâche. Utiliser des interruptions UART + ring buffer, et traiter un
  octet en quelques centaines de µs.
- **Tâche MQTT** (priorité moyenne) : client MQTT, mapping topics, JSON,
  découverte HA, LWT. Communique avec la tâche eBUS via files (requêtes de
  lecture/écriture, notifications de valeur reçue/passive).
- **Tâche gestion** : réseau (reconnexion, Ethernet), OTA, NVS (config persistante :
  adresse eBUS, préférences broker), surveillance du signal (250 ms, §8 de
  `ebus-protocol`).
- Politique de lecture : table de messages avec priorités de poll (comme `@poll(n)`
  des configs) — les messages polled sont lus cycliquement, les passifs publiés à
  chaque occurrence, publication immédiate après lecture demandée par MQTT.

## 4. Démarrage sûr (ordre obligatoire)

1. UART en écoute seule (jamais d'émission) — sniffer le bus et journaliser les
   trames ; collecter les adresses vues et l'ident des appareils (scan 0x07 0x04
   quand le signal est stable).
2. Choisir l'adresse maître libre de basse priorité (et esclave QQ+5) ; si conflit
   détecté plus tard, cesser d'émettre et le signaler (`ebusd/global/signal` +
   topic dédié d'état).
3. Publier `ebusd/global/{running,version,signal,uptime,scan}` (skill
   `ebus-mqtt-homeassistant` §4), puis les valeurs.
4. **Mode lecture seule par défaut** : les souscriptions `/set` sont ignorées tant
   que le mode écriture n'a pas été activé explicitement (topic dédié + flag
   persisté en NVS). Ne jamais exposer les messages `@auth("install"|"service")`.
5. Découverte HA publiée en dernier, réactive à `homeassistant/status`=`online`.

## 5. Table des messages PAC

Encodée d'après `saunier-duval-pac` : chaque entrée = (ZZ, PB, SB, octets d'ID,
direction, champs typés avec échelle, priorité de poll, topic circuit/name).
Cas d'usage minimal :

- Poll : `Status01` (B5 11 01), `State` (B5 11 07), `FlowTemp`/`TargetFlowTemp`
  (B5 1A 05 FF32 20/1F), `CurrentConsumedPower`/`CurrentYieldPower` (…23/24),
  `CurrentCompressorUtil` (…25).
- Écriture : `SetMode` (B5 10 00) — assembler le payload complet de 8 champs ;
  `StatusCirPump` (B5 12 00).
- Passif : `B5 09 29` (mises à jour registre), broadcast `B5 16 01` (T° extérieure).

Vérifier chaque entrée dans `ebusd-configuration/src/vaillant/08.hmu.tsp` et ses
includes (`hcmode_inc.tsp`, `hwcmode_inc.tsp`) — y compris les `@example` (trames
requête/réponse de référence) avant d'ajouter un message.

## 6. Tests et vérification

- Test unitaire CRC8 : table `ebusd/src/lib/ebus/symbol.cpp:38-65` copiée telle
  quelle + cas limites (0xA9, 0xAA dans les données et dans le CRC).
- Test d'échappement/dé-échappement aller-retour.
- Décodage de trames réelles : utiliser les `@example` des `.tsp` comme fixtures.
- Simulation : un script qui joue l'esclave HMU (réponses pré-écrites) sur une
  seconde UART permet de tester la machine à états sans PAC.
- Sur le bus réel : commencer par des lectures seules, vérifier les valeurs contre
  le contrôleur de la PAC, et seulement ensuite activer les écritures.

## 7. Pièges connus (extraits de l'analyse d'ebusd)

- CRC calculé sur le flux **échappé**, CRC lui-même échappé à l'émission.
- Ne pas ajouter la compensation de latence hôte (10 ms d'ebusd) aux timeouts.
- Ne jamais émettre hors de la fenêtre post-SYN ; toujours vérifier l'écho octet
  par octet ; NAK ⇒ une seule répétition de la partie.
- SYN reçu à tout autre moment = abandon du transfert en cours.
- La relecture RX de ses propres TX est la base de l'arbitrage : ne pas la filtrer
  prématurément côté UART.
