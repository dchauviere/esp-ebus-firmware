# AGENTS.md — Passerelle ESP32 eBUS pour pompe à chaleur Saunier Duval

## Mission

Ce dépôt sert de base de connaissances pour piloter une **pompe à chaleur Saunier Duval**
(groupe Vaillant, dialecte eBUS Vaillant) depuis **Home Assistant via MQTT**.

**Objectif actuel : adapter le fork `esp-ebus-firmware`** (et sa bibliothèque `ebus-lib`)
**aux besoins du projet, plutôt que de repartir de zéro.** Le firmware d'origine apporte
déjà la couche réseau (WiFi, HTTP, OTA, web UI), le MQTT avec découverte Home Assistant
et une implémentation eBUS éprouvée ; le travail consiste à le porter sur le matériel et
les exigences du projet. Les adaptations identifiées :

1. **Ethernet W5500** (extension USR-ES1 du Shield v5) — driver `esp_eth_w5500`
   d'ESP-IDF, brochage officiel du Shield v5 : MISO=GPIO0, RST=GPIO1, MOSI=GPIO2,
   SCLK=GPIO3, INTN=GPIO5, CS=GPIO6, alim module=GPIO8 ; DHCP par défaut, IP statique
   optionnelle (même modèle que `WifiNetworkManager::configureStaticIpIfEnabled`).
2. **MQTT / découverte Home Assistant** : le firmware publie déjà sur sa propre
   structure (`ebus/<unique_id>/values/...`, découverte HA générée par
   `src/app/mqtt_ha.cpp`). La compatibilité stricte des topics ebusd n'est **pas**
   exigée — seul compte le pilotage de la PAC depuis HA. Le travail consiste à
   s'assurer que les commandes du dialecte Vaillant (via les CSV d'ebusd-configuration)
   sont chargées et découvertes correctement (units, min/max, flags écriture).
3. **Mapping matériel Shield v5** : eBUS sur GPIO7 (RX) / GPIO10 (TX), button GPIO9,
   LEDs GPIO20/21 (le firmware cible la carte danman : RESET_PIN=20, PWM_PIN=6, UART1).
4. **Sécurité écriture** (fact structurant n°5) : démarrage en lecture seule, activation
   explicite du mode écriture (le mode INTERNAL écrit librement en l'état).

Les deux sources de vérité restantes :

- `ebusd/` — le daemon de référence (C++). La couche protocole eBUS exacte (frames, CRC,
  échappement, arbitrage, timings) y est implémentée : `ebusd/src/lib/ebus/`. L'interface
  MQTT et la découverte Home Assistant y sont : `ebusd/src/ebusd/mqtthandler.*` et
  `ebusd/contrib/etc/ebusd/mqtt-hassio.cfg`.
- `ebusd-configuration/` — les définitions de messages par appareil au format TypeSpec
  (`.tsp` dans `src/vaillant/`), compilées en CSV servis par le CDN ebus.github.io.

Le code de travail principal :

- `esp-ebus-firmware/` — fork (`github.com/dchauviere/esp-ebus-firmware`) du firmware
  esp-ebus (danielkucera), PlatformIO + ESP-IDF, cible ESP32-C3. C'est ici que l'on
  adapte.
- `ebus-lib/` — fork (`github.com/dchauviere/ebus`) de la bibliothèque eBUS utilisée par
  le firmware (symlink `esp-ebus-firmware/lib/ebus -> ../../ebus-lib` en mode local).

## Skills du projet (charger avec le tool `skill` avant toute tâche)

| Skill | Quand le charger |
|---|---|
| `ebus-protocol` | Implémenter ou déboguer la couche bus : frames, CRC8, échappement, arbitrage, timings, machine à états |
| `saunier-duval-pac` | Définir les messages à lire/écrire sur la PAC : commandes B5 xx, registres, types, échelles, valeurs |
| `ebus-grab-analyze` | Analyser un fichier « grab result decode » d'ebusd fourni (ex. `evidences/grab*.log`) : parseur prêt à l'emploi, format vérifié, comparaison entre captures |
| `ebus-mqtt-homeassistant` | Publier/souscrire les topics MQTT compatibles ebusd et les découvertes Home Assistant |
| `esp32-ebus-firmware` | Faire évoluer `esp-ebus-firmware` et `ebus-lib` (tâches, matériel, build, réseau) |

Ces skills contiennent les faits extraits et **vérifiés ligne par ligne** dans les dépôts
sources. En cas de doute, l'agent doit re-vérifier dans le code source cité
(chemin:fichier:ligne) plutôt que d'inventer une constante.

## Documents du projet

- `esp-ebus-firmware/docs/observations-bus-pac-2025-12-10.md` — observations vérifiées issues d'une capture
  réelle du bus (2025-12-10) : topologie du bus de l'installation (HMU01 maîtresse 0x03/0x08,
  VRC 700 0x10/0x15 et 0xEC, VR_70 0x52, VWZIO 0x71/0x76 = module hydraulique, FMU00 0xE8 =
  unité extérieure), messages décodés avec leurs layouts, messages encore inconnus à
  décoder, et prochaines étapes. **À lire avant toute tâche touchant aux messages bus**, et
  à mettre à jour après chaque nouvelle capture ou décodage.
- `esp-ebus-firmware/docs/mise-en-route-ebusd-shield-v5.md` — matériel disponible (eBUS Adapter Shield v5,
  supporté nativement par ebusd en protocole enhanced) et procédure de démarrage d'ebusd
  pour les captures : lecture seule, scan, grab, branchement MQTT/Home Assistant.
  **À lire avant toute campagne de capture ou test sur le bus réel.**
- `esp-ebus-firmware/docs/configuration-installation-pac.md` — configuration réelle de
  l'installation : les deux zones de chauffe (RAD = radiateurs sous-sol avec
  vannes thermostatiques Zigbee ; PLAFOND = plafonds chauffants rez-de-chaussée,
  probablement le circuit mixé MC2 du VR_70), paramétrage miPro (2 zones en
  réduit 22 °C), stratégie par zone, points à valider par capture.
  **À lire avant toute tâche touchant au pilotage des zones.**
- `esp-ebus-firmware/docs/reference-champs-pac.md` — référence des 30 commandes / 41 champs PAC
  configurés dans le firmware : trames, positions, types, échelles, valeurs
  possibles (enums sourcées), descriptions et valeurs observées ; sa §6 recense
  en plus le catalogue des champs définis dans les `.tsp` mais **non encore
  configurés** (avec `read_cmd` à construire et niveaux de confiance), pour
  choisir les prochains champs à récupérer. **À lire avant
  toute tâche touchant aux champs lus sur la PAC ou aux entités Home Assistant**,
  et à mettre à jour à chaque correction de mapping ou nouvelle observation.
- `esp-ebus-firmware/docs/strategie-pilotage-ha-conflits.md` — architecture cible de pilotage depuis Home
  Assistant sans ebusd (régulation via sondes Zigbee), niveaux d'écriture bus (SetMode
  direct vs consignes du contrôleur 0x15) et règles d'arbitrage avec le miPro et le
  Remote. **À lire avant toute tâche touchant au pilotage ou aux écritures.**
- `esp-ebus-firmware/docs/Vaillant_ebus.pdf` (+ extraction texte `esp-ebus-firmware/docs/Vaillant_ebus.txt`, même contenu) —
  « eBUS Specification, Application Layer, Vaillant specific extensions » **V0.6.0 (2014)**,
  document **communautaire non officiel** (cf. son disclaimer) établi sur un système
  **VRS620 + chaudière ecoVIT, génération antérieure aux HMU**. Utile pour la grammaire des
  familles B5 04/05 (blocs de données, Set Operation Data), B5 09 0D/0E (registres),
  B5 10/11 01 (Set/Status01 : le layout Status01 y correspond à `08.hmu.tsp`),
  B5 12 (pompe : 0x00=off / 0x64=on = 100) et B5 16 00/01 (broadcasts horloge/T° ext).
  **À ne jamais utiliser comme source d'une constante pour la PAC** : ses layouts B5 10
  et ses adresses esclaves (0x23/0x25/0x26/0x50/0xEC) ne correspondent pas à l'installation
  observée ; toute valeur y figurant doit être confrontée aux `.tsp` et aux observations.
- `.scratch/esp-ebus-analysis/` — analyse détaillée d'esp-ebus-firmware et d'ebus-lib
  (mode bridge, variante INTERNAL, couche protocole, synthèse des enseignements).

## Faits structurants (à ne jamais violer)

1. **Le bus eBUS physique** : 2400 bauds, 8N1, half-duplex, 2 fils, repos MARK (24 V).
   Tout passe par l'échappement 0xA9 (ESC) et le CRC8 polynomial 0x9B, init 0x00,
   calculé **sur le flux échappé** (piège n°1 de tout portage).
2. **Saunier Duval = fabricant 0xB5 (Vaillant)** (`ebusd/src/lib/ebus/data.cpp:1035`).
   Les fichiers de config applicables sont ceux de `ebusd-configuration/src/vaillant/`,
   en particulier `08.hmu.tsp` (Heat Manager Unit = contrôleur PAC) et `25.ehp.hwc.tsp`
   (circuit ECS), plus la pièce d'identité du scan pour choisir la variante.
3. **Le contrôleur PAC se pilote principalement par le message `SetMode` (B5 10 00)**
   (mode ECS/ECS, départs cibles, autorisation refroidissement) et se lit par les
   familles `B5 11 01` (Status01 : températures), `B5 1A 05 FF32/FF34` (live monitor,
   rendements, heures compresseur) et les registres `B5 09 0D/0E`.
4. **MQTT vu de Home Assistant** : pas d'exigence de compatibilité avec les topics
   ebusd (`ebusd/<circuit>/<name>` — cf. `ebusd/src/ebusd/mqtthandler.cpp:69,493`).
   Le firmware utilise sa propre structure de topics et sa propre découverte HA ;
   ce qui compte : entités découvertes avec unités et bornes correctes (config de
   découverte publiée avec retain, LWT d'indisponibilité), valeurs sur
   `<root>values/<commande>` en JSON plat **sans retain** (les valeurs ne
   survivent pas à un redémarrage du broker — assumé), écritures possibles depuis
   HA dans la limite du fact n°5. La source de vérité pour les payloads est le
   code du firmware (`esp-ebus-firmware/src/app/mqtt.cpp`, `mqtt_ha.cpp`,
   `command.cpp:320-327`), pas `mqtt-hassio.cfg`.
5. **Sécurité** : les écritures eBUS sur une PAC peuvent perturber, voire endommager
   l'installation (avertissement explicite dans `ebusd-configuration/README.md`).
   Le firmware doit démarrer **en lecture seule**, n'exposer par défaut aucun message
   `@auth("install"|"service")`, et requérir une activation explicite du mode écriture.

## Règles de travail dans ce dépôt

- `ebusd/` et `ebusd-configuration/` restent des **références en lecture seule** :
  ne jamais les modifier pour « faire fonctionner » le firmware. S'inspirer, extraire,
  citer — ne pas patcher.
- Le code se modifie dans `esp-ebus-firmware/` et `ebus-lib/` (les forks) — ce sont des
  dépôts git autonomes pointant sur GitHub ; y travailler en respectant l'historique
  upstream (commits propres, pas d'écrasement).
- Toute constante (timing, CRC, valeur de registre, échelle) doit être sourcée depuis le
  code ou un `.tsp` cité, pas retrouvée de mémoire ni copiée d'un projet tiers.
- Toute retouche de la couche protocole dans `ebus-lib/` se vérifie contre la source de
  vérité ebusd : table CRC8 à `ebusd/src/lib/ebus/symbol.cpp:38-65`, échappement à
  `symbol.cpp:120-145` et `protocol_direct.cpp:263-268`, types à `datatype.cpp`, et les
  exemples `@example` des `.tsp` de `ebusd-configuration/` comme fixtures de décodage.
- Langue : documents et commentaires en français, identifiants de code en anglais.

## Mise à jour du firmware sur le device (procédure vérifiée)

Device : `esp-ebus.local` (192.168.168.235), env PlatformIO `esp32-c3-shieldv5-internal-ota`.

1. **Compilation : toujours via mise** (le shim `pio` seul échoue, « No version is set ») :
   `/home/david/.local/bin/mise x python@3.15.2 -- pio run -e esp32-c3-shieldv5-internal-ota`.
2. **L'OTA (`pio run -t upload`, protocole espota UDP) ne fonctionne pas** depuis cette
   machine : le device devrait ouvrir une connexion TCP **retour** vers la machine qui
   flash (sous-réseaux différents, filtrage pare-feu/routeur) → « No response from
   device ». Ne pas réessayer OTA.
3. **Uploader le firmware via l'API HTTP du device** (initiée par la machine, donc
   fonctionnelle) :
   `curl -X POST -H "Content-Type: application/octet-stream" \
     --data-binary @.pio/build/esp32-c3-shieldv5-internal-ota/firmware.bin \
     http://esp-ebus.local/api/v1/upgrade/upload`
   (endpoints enregistrés dans `esp-ebus-firmware/src/system/upgrade_manager.cpp` :
   `/api/v1/upgrade/upload`, `/api/v1/upgrade/http` — le device tire le .bin d'une URL —
   et `GET /api/v1/upgrade/status`.)
4. **`commands.json` (config des commandes) s'injecte séparément**, sans reflash :
   `curl -X POST -H "Content-Type: application/json" \
     --data-binary @esp-ebus-firmware/config/saunier-duval/pac.json \
     http://esp-ebus.local/api/v1/app/commands/upload`
   (sauvegarde préalable via `GET /api/v1/app/commands` ; l'upload republie la
   découverte HA).
5. Les jobs de compilation/upload longs doivent être lancés **détachés du shell**
   (`setsid nohup ... < /dev/null & disown`) : un timeout de commande shell tue sinon
   le build en cours de groupe.

## Conventions de vérification

- Un résultat n'est pas "vérifié" tant qu'il n'a pas été confronté à une exécution
  (test unitaire, simulation de trame, ou trace réelle du bus).
- Pour toute trace eBUS réelle (dump hex), décoder d'abord avec le skill
  `ebus-protocol` (structure + CRC + échappement), puis interpréter avec
  `saunier-duval-pac` (signification des champs).
