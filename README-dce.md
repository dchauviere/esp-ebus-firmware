# eBUS Saunier Duval — firmware, installation et configuration

Firmware pour **eBUS Adapter Shield v5** (ESP32-C3) avec **extension Ethernet
USR-ES1** (W5500), adapté au pilotage et à la surveillance d'une **pompe à
chaleur Saunier Duval** (groupe Vaillant, fabricant 0xB5) depuis
**Home Assistant**, via MQTT — sans ebusd dans la chaîne.

Le dépôt contient :

| Dossier | Rôle |
|---|---|
| `esp-ebus-firmware/` | Firmware (fork, branche `saunier_duval`) |
| `ebus-lib/` | Bibliothèque eBUS liée par le firmware (fork, branche `saunier_duval`) |
| `config` → `esp-ebus-firmware/config/saunier-duval/pac.json` | Les 30 commandes de lecture de la PAC |
| `esp-ebus-firmware/docs/` | Documentation détaillée (matériel, observations bus, stratégie de pilotage) |
| `ebusd/`, `ebusd-configuration/` | Références en lecture seule (ne pas modifier) |

> Sécurité : le firmware démarre **en lecture seule**. Aucune écriture sur le
> bus n'est possible tant que le mode écriture n'a pas été activé
> explicitement (voir §9). Des écritures eBUS mal formées peuvent perturber
> l'installation.

---

## 1. Matériel

- **eBUS Adapter Shield v5** (ESP32-C3, cf. adapter.ebusd.eu/v5)
- **Extension Ethernet USR-ES1** (W5500, SPI) enfichée sur le shield
- Alimentation **par USB** (connecteur Micro-B) ou par les broches du socle W2 —
  **jamais depuis les bornes eBUS** : le shield est isolé galvaniquement et ne
  tire aucune puissance du bus (source : adapter.ebusd.eu/v5, « The power is
  supplied directly via the USB connector »)

Affectation des broches en mode Ethernet (source : tableau I/O d'
adapter.ebusd.eu/v5) :

| Fonction | GPIO |
|---|---|
| eBUS RX / TX | 7 / 10 |
| W5500 MISO / MOSI / SCLK / CS | 0 / 2 / 3 / 6 |
| W5500 INT / RST | 5 / 1 |
| W5500 alimentation module | 8 (forcé haut au démarrage) |
| LED d'état (bleue, partagée avec le bouton) | 9 |

> Niveaux UART **inversés (TX et RX)** : le Shield v5 isole le bus par un
> ADuM5211 suivi d'un étage BC817. **Mesuré sur le pad (2026-12-13, champ
> `rx_pad_idle` de `/api/v1/health`)** : la broche RX (GPIO7) est **basse au
> repos** bus (MARK) et bascule pendant le trafic — l'inversion RX est donc
> requise (réception validée : bus entièrement décodé, build 16:08 du
> 2026-12-13). Le design ebus-c6-iso n'inverse pas son RX car son étage
> comparateur sort **haut** au repos : la polarité RX dépend du front-end.
>
> **Piège 1 — `uart_set_line_inverse` REMPLACE le champ d'inversion** (voir
> `uart_ll_inverse_signal`, qui réécrit chaque bit `conf0` d'inversion) :
> appliquer TX puis RX en **deux appels** efface silencieusement l'inversion
> TX → bus maintenu dominant → la PAC passe en erreur. Les deux inversions
> doivent passer en **un seul appel** (`TXD_INV | RXD_INV`), cf.
> `bus_esp.cpp` (`configureUart`).
>
> **Piège 2 — polarité des fronts du SYN** : l'ISR qui horodate les fronts
> pour le validateur de SYN (`syn::Edges`, motif 0xAA = espacements
> 1250/833/834 µs) doit suivre la polarité du pad. Sur le v5 le pad est
> l'inverse du bus : ce sont les fronts **montants** du pad qui correspondent
> aux fronts descendants du bus. En `NEGEDGE`, le validateur mesure des
> espacements uniformes ~833 µs, aucun stamp ne valide jamais et le latch
> `recovering_` jette **tous** les octets après le premier recovery
> (symptôme : « aucune activité sur le bus » alors que le pad bascule).
> Corrigé par `GPIO_INTR_POSEDGE` quand `EBUS_UART_RX_INVERT` est actif.
>
> **Piège 3 — fenêtre de boot** : pendant la ROM, le bootloader et un flash
> USB/OTA, le pad TX n'est pas configuré et peut maintenir le bus dominant ;
> la PAC, qui teste le bus à sa mise sous tension, passe alors en erreur. Le
> pull-down logiciel dans `app_main` ne couvre pas la ROM. Corrections :
> (a) procédure — **débrancher l'eBUS avant tout flash/reboot de
> l'adaptateur** et ne le rebrancher qu'à chaud, PAC démarrée ; (b) à terme,
> un **pull-down 10k matériel sur TX** (équivalent R14 du design c6-iso),
> seul moyen de couvrir la ROM.
>
> Diagnostic : `rx_pad_idle` (pad RX bas = bus MARK présent ; haut = bus
> absent ou côté isolé non alimenté), `rx_pad_transitions_20ms` (bus vivant
> vs débranché), compteurs `uart_*` (événements UART, stamps SYN, octets
> jetés par le latch recovery) et capture brute sur `/api/v1/app/tap`
> (builds avec `-DEBUS_BUS_TAP=1`).
>
> Note : la source initiale `TX=10(inv) RX=7(inv)` (`john30/ebusd-esp32`
> issue #49) concerne un generic C3 branché sur un **eBUS Adapter 2**, pas le
> Shield v5 — l'attribution était fausse.

### Brochage de l'extension W5500 (J5, module USR-ES1, 2×6 pas 2.54 mm)

Le module se branche sur l'empreinte `J5` (pads THT Ø1.7, foret 1.0) ajoutée
dans `ebus-adapter-hardware` (schéma + PCB). Pin 1 en bas à gauche du module,
rangée 1 = broches 1-6, rangée 2 = broches 7-12 :

| Pin | Signal | GPIO | | Pin | Signal | GPIO |
|---|---|---|---|---|---|---|
| 1 | GND | — | | 7 | GND | — |
| 2 | +3V3 | — | | 8 | +3V3 | — |
| 3 | MOSI | 2 | | 9 | +3V3 | — |
| 4 | SCLK | 3 | | 10 | NC | — |
| 5 | CS | 6 | | 11 | RST | 1 |
| 6 | INT | 5 | | 12 | MISO | 0 |

Les nets correspondants sont renommés `W5500_MISO/MOSI/SCLK/CS/INT/RST` dans
le PCB (anciens nets `unconnected-(U3-GPIO*)`), le routage reste à faire sous
KiCad.

## 2. Environnement de build

```sh
# mise + Python 3.12 (Python >= 3.15 casse le venv ESP-IDF)
mise x python@3.12 -- python -m pip install platformio
```

Le firmware référence la bibliothèque via le symlink
`esp-ebus-firmware/lib/ebus -> ../../ebus-lib` : toujours travailler depuis
`esp-ebus-firmware/` avec les deux dépôts sur la branche `saunier_duval`.

## 3. Environnements PlatformIO

| Environnement | Mode | Sortie réseau |
|---|---|---|
| `esp32-c3-shieldv5` | Bridge | Ethernet |
| `esp32-c3-shieldv5-ota` | Bridge | Ethernet (flash OTA) |
| `esp32-c3-shieldv5-internal` | **INTERNAL (recommandé)** | Ethernet |
| `esp32-c3-shieldv5-internal-ota` | INTERNAL | Ethernet (flash OTA) |
| `esp32-c3`, `esp32-c3-internal` | danman, WiFi | WiFi |

Le mode **INTERNAL** est autonome : interrogations du bus, commandes, MQTT et
découverte Home Assistant tournent sur l'adaptateur, aucun ebusd externe.
Le mode **bridge** se contente de relayer le bus vers un client TCP.

En mode INTERNAL + Shield v5, la lecture des commandes se fait par poll actif
(et trames passives) ; les listeners TCP 3334 (lecture seule) et 3335
(enhanced) restent disponibles pour ebusd en capture, mais pas 3333
(écriture) tant que le mode écriture est désactivé.

## 4. Build et flash

```sh
cd esp-ebus-firmware

# build
mise x python@3.12 -- pio run -e esp32-c3-shieldv5-internal

# flash via USB (adapter le port ; sur Linux : /dev/ttyACM0 ou /dev/ttyUSB0)
mise x python@3.12 -- pio run -e esp32-c3-shieldv5-internal --target upload \
  --upload-port /dev/ttyACM0

# console série pour les logs
mise x python@3.12 -- pio device monitor -e esp32-c3-shieldv5-internal
```

Les mises à jour ultérieures peuvent passer par **OTA** (env
`esp32-c3-shieldv5-internal-ota`, cible `esp-ebus.local` par défaut — le nom
mDNS réel dépend de `thingName`, cf. §6).

## 5. Première mise en route

1. Flasher puis brancher le shield sur le bus : le module W5500 est alimenté
   par GPIO8, le link Ethernet doit s'allumer.
2. Le firmware demande une adresse **en DHCP** par défaut. Repérer l'IP dans
   le bail DHCP de la box, ou résoudre le nom mDNS (défaut `esp-eBus.local`,
   dérivé de `thingName`).
3. Ouvrir l'interface web : `http://<ip>/` (portail `/config` pour la
   configuration).

> En build Ethernet, il n'y a **pas de repli WiFi/AP** : si le DHCP échoue,
> configurer une IP statique depuis l'interface web (§6) une fois l'IP DHCP
> connue, ou intervenir sur le serveur DHCP.

La LED d'état (GPIO9) : clignote lentement tant que le link/IP ne sont pas
acquis, fixe une fois l'adresse obtenue.

## 6. Configuration

Tout passe par l'interface web (`http://<ip>/config`) ou l'API équivalente :

```sh
curl -f -X POST -H 'Content-Type: application/json' \
  -d '{"mqttServer":"192.168.1.10","mqttEnabled":"true"}' \
  "http://<ip>/api/v1/config"
```

Les modifications sont **appliquées au redémarrage** (redémarrer l'adaptateur
après un changement). Clés principales :

| Clé | Rôle | Défaut |
|---|---|---|
| `mqttEnabled`, `mqttServer`, `mqttUser`, `mqttPass` | Broker MQTT | désactivé |
| `rootTopic` | Racine des topics MQTT | `ebus/<id-6-hex>/` |
| `mqttPayload` | Format des payloads | JSON multi-champs |
| `haEnabled`, `thingName` | Découverte Home Assistant + nom mDNS | désactivé, `esp-eBus` |
| `ebusAddress` | Adresse maître de l'adaptateur sur le bus | `ff` |
| `busWindow`, `systemInquiry`, `systemResponse`, `scanOnStartup` | Réglages bus | cf. web UI |
| `staticIPEnabled`, `ipAddress`, `netmask`, `gateway`, `dns1`, `dns2` | IP statique Ethernet/WiFi | DHCP |
| `busWriteEnabled` | **Activation explicite de l'écriture** | `false` |

État en temps réel : `http://<ip>/api/v1/status` (dont `bus_write_enabled`).

## 7. Chargement des commandes de la PAC

```sh
curl -f -X POST -H 'Content-Type: application/json' \
  --data-binary @esp-ebus-firmware/config/saunier-duval/pac.json \
  "http://<ip>/api/v1/app/commands/upload"
```

`pac.json` décrit 30 commandes de lecture (HMU, miPro, VR_70, FMU — détail et
sources de chaque message dans
`esp-ebus-firmware/config/saunier-duval/README.md`). Les limites connues
(registres miPro jamais capturés, préfixe `FF34`/`e534` des compteurs
compresseur) y sont documentées : **à valider sur le bus réel en lecture
seule** avant d'aller plus loin.

## 8. Home Assistant

Avec `haEnabled: true`, les entités sont découvertes automatiquement
(découverte MQTT publiée avec retain) :

- **Découverte** : `homeassistant/<composant>/<identifiant>/<object_id>/config`
- **Valeurs** : `<root>values/<nom-de-commande>` en JSON plat
  (`<root>` = `rootTopic`, défaut `ebus/<id>/`)
- Un champ unique est publié sous la clé `value`

Le pilote HA de référence du dépôt est `homeassistant/pac_saunier_duval.yaml`
(automatisations, tableaux de bord) — à adapter aux object_id réels après
découverte.

## 9. Activer l'écriture (passer du mode lecture seule au mode pilotage)

Par défaut **aucune écriture** n'est possible, sur aucune voie. Pour
autoriser les écritures (consignes miPro, etc.) :

```sh
curl -f -X POST -H 'Content-Type: application/json' \
  -d '{"busWriteEnabled":"true"}' "http://<ip>/api/v1/config"
# puis redémarrer l'adaptateur
```

Une fois activé, trois voies existent :

| Voie | Usage |
|---|---|
| MQTT `<root>set/<clé>` | écriture directe d'une commande (payload = valeur) |
| MQTT `<root>request` | `{"id":"write","key":"...","value":...}` |
| Règles cron du firmware | écritures programmées |

En mode lecture seule, ces voies répondent/consignent un refus, et le listener
TCP 3333 (write-capable) n'est pas démarré.

> Avant d'activer : lire `esp-ebus-firmware/docs/strategie-pilotage-ha-conflits.md` (voie B :
> écrire à l'adresse 0x15 en laissant le miPro seul émetteur de SetMode) et
> vérifier d'abord en lecture seule les positions/types des registres
> concernés.

## 10. Dépannage

- **Pas de link Ethernet** : vérifier l'USR-ES1 (GPIO8 = alim module), les
  logs série au boot (`esp_eth_driver_install`, `esp_eth_start`), essayer le
  mode polling du driver W5500 en repli.
- **IP introuvable** : bail DHCP de la box, ou mDNS `esp-eBus.local`.
- **MQTT ne connecte pas** : `mqttEnabled`, IP/identifiants du broker, voir
  `/api/v1/status` et les logs (`/config` → logs).
- **Commandes sans réponse** : cf. limites documentées dans
  `esp-ebus-firmware/config/saunier-duval/README.md` (préfixe `FF34`/`e534`,
  registres miPro jamais capturés). Comparer aux trames réelles avec ebusd en
  mode capture sur le port TCP 3334 (`ebusd -d ip:<ip>:3334 -r`).
- **Retour en lecture seule** : `busWriteEnabled` à `false` + redémarrage.

## 11. Documentation détaillée

- `esp-ebus-firmware/docs/mise-en-route-ebusd-shield-v5.md` — matériel et topologie du bus
- `esp-ebus-firmware/docs/observations-bus-pac-2025-12-10.md` — captures eBUS de référence
- `esp-ebus-firmware/docs/configuration-installation-pac.md` — installation réelle (2 zones)
- `esp-ebus-firmware/docs/strategie-pilotage-ha-conflits.md` — stratégie d'écriture depuis HA
- `esp-ebus-firmware/config/saunier-duval/README.md` — commandes de la PAC
- `AGENTS.md` — conventions et faits structurants du dépôt
