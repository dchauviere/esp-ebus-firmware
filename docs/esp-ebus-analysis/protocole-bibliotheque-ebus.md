# Analyse de la bibliothèque de protocole eBUS — `ebus-lib` (yuhu-/ebus @ 1c9f4f9)

**Objet** : bibliothèque C++17 de protocole eBUS, dépendance épinglée du firmware
`esp-ebus-firmware` (vérifié : `esp-ebus-firmware/platformio.ini:58`,
`https://github.com/yuhu-/ebus.git#1c9f4f929d6bfb6bd1b23877b4bfbcd5c76f9b75`,
commit identique à celui du dépôt cloné, `git log -1` = `1c9f4f929d6bfb6bd1b23877b4bfbcd5c76f9b75`).
**Référence de comparaison** : `ebusd/src/lib/ebus/` (daemon ebusd).
Tous les chemins sont relatifs à `/home/david/src/ebus/`. `EB:` = `ebus-lib/`,
`ED:` = `ebusd/`. Aucun fichier modifié (analyse lecture seule).

---

## 1. CRC8 et échappement (byte stuffing)

### Implémentation ebus-lib

- **Table CRC générée à la compilation** : `EB:include/ebus/protocol_math.hpp:54-63`
  (`calculateCrcEntry`, polynomial `0x9b`, MSB-first) et `protocol_math.hpp:69-80`
  (`generateCrcTable` → `constexpr std::array<uint8_t,256> crc_table`).
- **Mise à jour CRC** : `crc = crc_table[crc] ^ byte`, init implicite `0x00`
  (`EB:include/ebus/protocol_math.hpp:85-87` : `calcCRC(byte, init)`), initialisée à
  `Symbols::zero` (= 0x00) dans `EB:include/ebus/sequence.hpp:414`
  (`calculateCRC`, `current_crc = Symbols::zero`).
- **Calcul sur le flux échappé** : `Sequence::calculateCRC(ByteView, bool extended=false)`
  simule le stuffing pendant le calcul : un octet `0xAA`/`0xA9` compte pour deux
  octets CRC (`0xA9` puis `0x01`/`0x00`) — `EB:include/ebus/sequence.hpp:406-424`
  (branche `calcCRC(escaped[0], …)` / `calcCRC(escaped[1], …)` lignes 420-421).
  Si `extended=true` (séquence déjà échappée), les octets sont pris tels quels.
- **Échappement** : symboles dans `EB:include/ebus/address.hpp:15-22`
  (`syn=0xAA`, `ext=0xA9`, `syn_ext=0x01`, `ext_ext=0x00`, `ack=0x00`, `nak=0xff`,
  `broad=0xfe`) ; `needsEscape` ligne 27-29, `escape` lignes 35-38
  (`0xAA → A9 01`, `0xA9 → A9 00`), `unescape` lignes 45-58. Doc de `Sequence` :
  `EB:include/ebus/sequence.hpp:169-174`.

### Comparaison avec ebusd

- Table statique CRC8 poly 0x9b : `ED:ebusd/src/lib/ebus/symbol.cpp:38-65`
  (`CRC_LOOKUP_TABLE`).
- Mise à jour identique : `*crc = CRC_LOOKUP_TABLE[*crc]^value`
  (`ED:ebusd/src/lib/ebus/symbol.cpp:103-105`).
- Calcul sur flux échappé : `SymbolString::calcCrc()` ajoute `ESC,0x00` / `ESC,0x01`
  au CRC pour les octets échappés (`ED:ebusd/src/lib/ebus/symbol.cpp:186-197`),
  init 0 (constructeur/`updateCrc` avec crc initialisé à 0 côté appelant —
  vérifié dans symbol.cpp:197 le premier update part d'un `crc` à 0 passé par valeur).

**Conclusion (vérifié)** : les deux implémentations sont **identiques** — même
polynôme 0x9b, même table, même init 0x00, même calcul sur le flux échappé
(échappement inclus dans le CRC). J'ai de plus recalculé la table par l'algorithme
`calculateCrcEntry` de ebus-lib et confronté ligne par ligne à la table statique
d'ebusd (ligne 0 et ligne 240-255 + vérification globale) : correspondance exacte.

---

## 2. Timings du bus (SYN, arbitration, timeouts)

### Constantes ebus-lib — `EB:include/ebus/detail/protocol_limits.hpp`

| Constante | Valeur | Ligne | Signification |
|---|---|---|---|
| `Physical::baud_rate` | 2400 | :21 | 8N1, 10 bits/octet (1 start + 8 data + 1 stop), :22 |
| `bit_time_us` | ≈416.67 µs (1250/3) | :23-25 | |
| `BusLimits::t_z_min_us` | 4300 µs | :152 | début de fenêtre d'arbitrage après front descendant du SYN (Spec 12 §10.8) |
| `BusLimits::t_z_max_us` | 4456 µs | :153 | borne conformance Spec_Test_1 (±4 µs) |
| `BusLimits::guard_us` | 32 µs | :157 | marge d'ingénierie (latence ISR/GPIO) |
| `BusLimits::arm_margin_us` | 15 µs | :159 | avance minimale d'armement du GPTimer |
| `BusLimits::edge_tolerance_us` | 100 µs | :161 | tolérance sur l'espacement des fronts du motif 0xAA |
| `window_min_us / window_max_us` | 4332 / 4424 µs | :163-166 | bande de validité de la fenêtre d'arbitrage |
| `window_us` par défaut | 4350 µs | `EB:include/ebus/config.hpp:33` | recommandation ≤ ~4360 µs (commentaire :149-151) |
| `BusLimits::Syn::base_ms` | 50 ms | :174 | base du temps unique de génération SYN |
| `BusLimits::Syn::address_factor_ms` | 10 ms | :176 | t_unique = 50 ms + adresse × 10 ms + tolérance 5 ms (usage vérifié : `EB:src/ebus/platform/esp/bus_esp.cpp:168-173`, `EB:src/ebus/platform/posix/bus_posix.cpp:75-80`) |
| `BusLimits::Syn::tolerance_ms` | 5 ms | :175 | |
| `BusLimits::Syn::qq_blackout_us` | 5000 µs | :188 | blackout post-écriture QQ (> 1 temps d'octet 4166 µs) |
| `RequestLimits::lock_counter_max` | 25 | :112 | plafond du compteur de verrouillage (Spec 6.4), défaut 3 (`EB:include/ebus/config.hpp:28`) |
| `RequestLimits::collision_byte_count` | 1 | :113 | 1 octet (l'adresse) entre deux SYN = collision |
| `RuntimeConfig::bus.watchdog_timeout_ms` | 250 ms | `EB:include/ebus/config.hpp:34` | watchdog d'inactivité du handler |
| `Scheduler::fsm_timeout_ms` / `total_timeout_ms` | 1000 / 2000 ms | `EB:include/ebus/config.hpp:62-63` | timeouts applicatifs d'une transaction |
| `SchedulerLimits::controller_tick_ms` | 20 ms | :338 | période de tick orchestration |
| `SchedulerLimits::breaker_*` | seuil 5 échecs, cooldown 20 s → 120 s | :346-348 | circuit-breaker TX global |

Mécanisme d'arbitrage (vérifié) :
- Validation du motif 0xAA par 4 fronts descendants espacés de **1250 / 833 / 834 µs**
  (0xAA envoyé LSB-first : fronts aux temps de bit 0, 3, 5, 7) —
  `EB:src/ebus/core/syn_timing.hpp:56-72` (`Edges::stamp`) et commentaire :46-53.
- Fenêtre d'arbitrage validée dans la bande [4332, 4424] µs
  (`syn_timing.hpp:80-83` `windowValid`), tir à `stamp.start + window`
  (`syn_timing.hpp:94-101` `deadline`), tir refusé hors bande ou si TX occupé
  (`syn_timing.hpp:110-119` `canFire`).
- Arbitrage proprement dit : FSM à 4 états `observe/first/retry/second`
  (`EB:src/ebus/core/request.cpp:23-34`), logique wire-AND : lecture écho de
  l'adresse, perte si un maître d'adresse plus basse a émis ;
  **re-tente autorisé au prochain AUTO-SYN si même classe de priorité** (bits 0-3)
  (`request.cpp:167-187`), nouvelle-venus barrés après collision (Spec 6.2.2.2)
  (`request.cpp:130-141, 172-186`), décrément du lock-counter à chaque SYN sauf
  collision (`request.cpp:124-138`).
- Côté ESP : ISR GPIO niveau 3 en IRAM capture les fronts (`EB:src/ebus/platform/esp/bus_esp.cpp:345-354`,
  `:701-713`), GPTimer 1 µs pour l'armement (`protocol_limits.hpp:200-204`,
  `bus_esp.cpp:387-399`), écriture QQ directe en FIFO UART dans une fenêtre
  critique avec garde d'activité ≤ 6000 µs (`bus_esp.cpp:248-275`).

### Comparaison ebusd — `ED:ebusd/src/lib/ebus/`

| ebusd | Valeur | Ligne | Rapport avec ebus-lib |
|---|---|---|---|
| `SYMBOL_DURATION_MICROS` | 4700 µs (durée max d'un symbole à 2400 Bd − 2×1.2%) | `protocol.h:48` | ebus-lib n'a pas d'équivalent direct ; la garde 6000 µs de `writeByte` (bus_esp.cpp:269) joue un rôle analogue |
| `SYN_TIMEOUT` | 51 ms | `protocol.h:42` | ≈ `t_z_max_us`(4456 µs) + marge d'attente SYN côté ebus-lib (syn_timing.hpp:65 `t_z_max_us − guard`) |
| `SYN_INTERVAL` | 40 ms (cible génération AUTO-SYN une fois générateur) | `protocol.h:39` | ebus-lib n'a pas de cible 40 ms : sa périodicité de générateur est `t_unique = 50 ms + addr×10 ms + 5 ms` (`protocol_limits.hpp:174-176`) ; ebusd démarre à `10×masterNumber + SYN_TIMEOUT` ms (`protocol_direct.h:73`, `getMasterNumber` `symbol.cpp:256+`) puis retombe à 40 ms (`protocol_direct.cpp:299-305`). Philosophie identique (créneau unique par maître), valeurs différentes |
| `SIGNAL_TIMEOUT` | 250 ms | `protocol.h:45` | identique à `watchdog_timeout_ms` par défaut d'ebus-lib (250 ms, config.hpp:34) — coïncidence, mais même ordre de grandeur |
| `SLAVE_RECV_TIMEOUT` | 15 ms | `protocol.h:36` | **pas d'équivalent** : ebus-lib est piloté par événement octet, sans recv bloquant ; le slave timeout est absorbé par le watchdog 250 ms et `fsm_timeout_ms` 1000 ms (voir §4). Différence notable |
| `SEND_TIMEOUT` | 2×4700 µs ≈ 10 ms | `protocol.h:54` | pas d'équivalent (modèle événementiel) |
| `busAcquireTimeout` | configurable | `protocol.h:64` | équivalent fonctionnel : fenêtre d'arbitrage fixe chez ebus-lib |
| `lockCount` (défaut min 3, auto = nb maîtres vus) | | `protocol_direct.h:71-72`, `protocol_direct.cpp:780-782` | équivalent `lock_counter` (défaut 3, max 25) : même spec 6.4 |
| Arbitrage | envoi de l'adresse juste après réception du SYN, latence mesurée 0–10000 µs (`protocol_direct.cpp:466-470`, `device_trans.cpp:40-46, 107-114`) | | ebus-lib tire à un instant **programmé** (4350 µs par défaut) depuis le front du SYN — plus précis et déterministe, mais exige un timestamping ISR matériel |

**Conclusion (vérifié + déduit)** : valeurs de spec (4300/4456 µs) cohérentes avec
la fenêtre d'arbitrage eBUS ; ebusd est plus tolérant (réaction logicielle après
SYN, timeout 51 ms) tandis qu'ebus-lib impose un timing matériel strict. Les
règles d'arbitrage (classe de priorité, re-try AUTO-SYN, lock counter) sont
équivalentes dans les deux implémentations.

---

## 3. Architecture de threads et priorités

Trois/quatre fils d'exécution (vérifié, tous créés via `platform::ServiceThread`,
`EB:src/ebus/platform/service_thread.hpp:38-86` : FreeRTOS `xTaskCreatePinnedToCore`
sur ESP, `std::thread` sur POSIX) :

| Thread | Rôle | Priorité (défaut) | Stack | Création |
|---|---|---|---|---|
| `ebus_bus` | Lecture UART/événements + exécution FSM core (Request + Handler) | **15** (`bus_priority`) | 2048 | `EB:src/ebus/platform/esp/bus_esp.cpp:79-82` ; POSIX `bus_posix.cpp:60-65` ; simulation `bus_simulation.cpp:41-44` |
| `ebus_bus_syn` | Génération AUTO-SYN (POSIX/simulation uniquement ; sur ESP c'est un GPTimer + ISR) | **3** (`bus_syn_priority`) | 2048 | `EB:src/ebus/platform/posix/bus_posix.cpp:79-84, 169-174` ; `bus_simulation.cpp:48-51, 116-119` |
| `ebus_reactor` | Boucle d'événements unique : Scheduler, PollManager, DeviceScanner, DeviceManager, BusHandler | **5** (`reactor_priority`) | 4096 | `EB:src/ebus/app/reactor.cpp:44-48` (commentaire d'architecture `reactor.hpp:34-39` : « ClientManager runs on its own thread ») |
| `ebus_clients` (ClientManager) | Ponts TCP : ports 3333 regular / 3334 read-only / 3335 enhanced / 3336 telegram | **12** (`client_manager_priority`) | 4096 | `EB:src/ebus/app/client_manager.cpp:126-130` ; ports `EB:include/ebus/config.hpp:40-43` |

Priorités ajustables par `EBUS_*_PRIORITY` / `EBUS_*_STACK_SIZE` (préprocesseur,
`protocol_limits.hpp:58-103`) — le firmware les positionne toutes à stack 4096
(`esp-ebus-firmware/platformio.ini:86-91`).

Flux de données (vérifié) : octet RX → `BusHandler::onBusEvent` (thread bus :
`Request::run` + `Handler::run`, `EB:src/ebus/core/bus_handler.cpp:39-60`) →
callbacks vers ClientManager et Reactor → files découplées (`ReactorSignal`,
`protocol_queue_`, `bus_queue_`, `reactor.hpp:56-58, 70-72`) → Scheduler
(`Scheduler::tick`, `EB:src/ebus/app/scheduler.cpp:342-411` : pop du prochain
message dû, remise au Handler, timeout total + circuit-breaker).
Priorités applicatives d'envoi : `fullscan=1 < scan=2 < schedule=3 < send=4 <
internal=5` (`EB:include/ebus/priority.hpp:15-20`).

---

## 4. Modes d'usage supportés

1. **Participant actif (poll/commandes)** — vérifié :
   `Controller::enqueue(priority, message)` et `addPollItem(priority, message,
   interval_ms)` (`EB:include/ebus/controller.hpp:180-218`), Scheduler avec
   tentatives/backoff (`max_attempts=3`, `base_backoff_ms=100`,
   config.hpp:60-61) et circuit-breaker TX (`scheduler.cpp:369-372`,
   `protocol_limits.hpp:341-348`) ; FSM active complète (arbitrage → QQ…CRC →
   ACK maître → réponse esclave → ACK esclave), états 8-14
   (`EB:src/ebus/core/handler.cpp:60-81`).
2. **Esclave virtuel (sur bus réel)** — vérifié : le Handler répond aux télégrammes
   adressés à son adresse esclave (`target_address_ = slaveOf(source_address_)`,
   `handler.cpp:111-116`) : ACK/NAK maître puis réponse esclave fournie par
   l'application via `setReactiveCallback` (`controller.hpp:168-170`,
   `handler.cpp:322-336` appel `callOnReactive` puis envoi ACK + partie esclave) ;
   « Sign of Life » sur Inquiry of Existence (`setSystemResponse`,
   `controller.hpp:118-121`, `reactor.hpp:50-51`). À noter : **la classe
   `ebus::VirtualBus` n'est PAS ce mode** — elle n'existe qu'en build
   `EBUS_SIMULATION` et simule un bus avec réactions scriptées (mock esclave :
   `addSlaveReaction`, `addAckReaction`…, `EB:include/ebus/virtual_bus.hpp:11, 67-206`).
3. **Tap passif** — vérifié : les états passifs de la FSM reçoivent tous les
   télégrammes et émettent `ProtocolInfo` sans émettre sur le bus
   (`passive_receive_master`… `handler.cpp:254-345`, callback `setProtocolCallback`,
   `controller.hpp:174-176`) ; clients TCP `ClientType::read_only` sur port 3334
   (`EB:include/ebus/types.hpp:184`, `EB:src/ebus/app/client.cpp:133, 531`) ;
   interface « full-telegram » TCP port 3336 où le client envoie `ZZ PB SB NN
   [Data]` sans QQ ni CRC (`EB:README.md:62-71`). **Déduit** : il n'y a pas de
   drapeau « bus read-only » global à la ebusd (`ED:protocol.h:57-58
   readOnly`) — le tap est obtenu par défaut (aucun `enqueue`, `syn_gen=false`,
   adresse 0xFF par défaut, config.hpp:27-36) + écoute passive ; la capacité
   d'émission reste compilée.
4. **Simulation** (bonus) : build `EBUS_SIMULATION` — bus virtuel en mémoire,
   timings simulés au niveau octet (`EB:README.md:26-45`,
   `EB:src/ebus/platform/simulation/bus_simulation.cpp`), VirtualBus + BusSimulator,
   exemples `EB:examples/example_virtual_bus_*.cpp`.
5. **Scan / découverte** : `DeviceScanner` en 3 modes Manual > Full > Startup
   (`EB:src/ebus/app/device_scanner.hpp:32-36`), ~320 lignes, intégré au Reactor.
6. **Compat ebusd** : protocole binaire « enhanced » d'ebusd implémenté pour le
   pont TCP (`EB:src/ebus/app/enhanced_protocol.hpp:10-29`, ports 3335) — permet
   de brancher un client ebusd `enh:` sur la bibliothèque.

---

## 5. Réutilisation pour un firmware maison : apports et coûts

### Ce que ça apporte (vérifié)
- **Conformité protocole prouvée** : CRC/stuffing identiques à ebusd (§1), règles
  d'arbitrage Spec 6.2.2.2/6.4 complètes (request.cpp), FSM 15 états couvrant
  MS/MM/broadcast + rôle esclave (handler.cpp:36-81).
- **Timing matériel sérieux sur ESP32** : ISR IRAM + GPTimer 1 µs, validation des
  fronts du SYN, fenêtre d'arbitrage calibrée (§2) — c'est la partie la plus
  difficile à refaire et elle est déjà debuggée (nombreux commentaires de cas
  limites : bus_esp.cpp:248-275, syn_timing.hpp:46-72).
- **Robustesse opérationnelle** : circuit-breaker TX, watchdog, stale-win guard
  (`qq_stale_threshold_us_`, handler.hpp:55-59), plausibility filtering des
  télégrammes (handler.cpp:258-292), métriques (BusMonitor : utilisation, jitter,
  collisions — `EB:README.md:24-29`).
- **Outillage** : build simulation + suite Catch2 (~25 fichiers de tests,
  `EB:tests/`), outils hôte (`ebusread`, `ebusproxy`, `telegram_client.py`),
  exemples. Décodage de ~70 types de données eBUS (`EB:include/ebus/data_types.hpp:28-127`,
  `EB:src/ebus/models/data_types.cpp`, 1424 lignes) — chevauche largement
  `ED:ebusd/src/lib/ebus/datatype.cpp` mais en version embarquée sans heap.
- **Zéro allocation dans le hot path** (SBO `SequenceImpl`, `static_vector`,
  `EB:include/ebus/sequence.hpp`, `include/ebus/static_vector.hpp`; consigne
  `EB:AGENTS.md:23`).

### Coûts et risques
- **Licence GPL-3.0-or-later** (`EB:LICENSE:1`, `EB:library.json` « license:
  GPL-3.0 », en-têtes SPDX des fichiers). Le firmware esp-ebus-firmware est
  lui-même GPL-3 (`esp-ebus-firmware/LICENSE:1`), ebusd aussi
  (`ED:ebusd/src/lib/ebus/symbol.cpp:3-6`). **Conséquence (déduit)** : un
  firmware « maison » linkant cette bibliothèque doit être distribué en GPL-3
  avec sources — acceptable pour un projet perso/MQTT, rédhibitoire si l'on
  voulait du closed-source. Il est **interdit de copier du code de ebus-lib ou
  d'ebusd dans un firmware sous licence différente**.
- **Taille** : ~23 100 lignes C++ (src+include, hors tests ; mesure `wc -l`).
  Configurable à la baisse : `EBUS_MINIMAL_DIAGNOSTICS=ON` (supprime les
  historiques circulaires, RAM), history size = 1, `EBUS_BUILD_TOOLS=OFF`
  (`EB:README.md:47-59`, `platformio.ini:81-95` du firmware). **Déduit** : le
  firmware upstream le compile déjà sur ESP32 avec ces réductions, donc le
  footprint est viable sur un ESP32 classique (S3/C3), mais la bibliothèque
  embarque beaucoup de fonctionnalités sans rapport avec un simple pilote PAC
  (ponts TCP 4 ports, scanner, métriques JSON, ClientManager ~ threads 4 ko).
- **Dépendances externes** : aucune hors stdlib C++17 / FreeRTOS / ESP-IDF
  (vérifié : includes uniquement `esp_*`, `driver/*`, `freertos/*` dans
  `src/ebus/platform/esp/`, `hal/*` pour le GPTimer ; JSON maison
  `detail/json_*.hpp`). Tests : Catch2 (host uniquement).
- **Couplage ESP-IDF fort** dans `src/ebus/platform/esp/bus_esp.cpp` (UART LL,
  GPIO ISR, GPTimer, `timg_dev_t` MMIO :26-35, 300-400) — le portage vers autre
  chose qu'ESP-IDF passerait par `platform::Bus` (bus_base.hpp). Le couplage est
  **isolé** dans la couche platform : le core (handler/request/telegram) et
  l'app (reactor/scheduler) sont portables (prouvé par le build POSIX + tests).
- **Complexité de l'API** : `Controller` est une façade très large
  (`controller.hpp`, 385 lignes, ~60 méthodes) avec config JSON, télémétrie
  multi-canaux — surface à appréhender pour un usage « simple poll MQTT ».
- **Pas de bloc hauteur message Vaillant** : la bibliothèque est générique eBUS ;
  l'interprétation Vaillant/Saunier Duval (0xB5) reste à faire côté application
  (c'est le rôle de ebusd-configuration/TypeSpec dans ce dépôt).

### Verdict (déduit)
Réutilisable en l'état si (a) la licence GPL-3 du firmware est acceptable et
(b) on assume les 2 threads supplémentaires et la surface API. Pour un firmware
minimal, les seuls morceaux réellement indispensables — CRC/stuffing
(`protocol_math.hpp`, `address.hpp`, `sequence.hpp`), FSM Request/Handler
(`core/`) et timings SYN (`syn_timing.hpp`) — sont petits (~4 000 lignes core)
mais **sous GPL-3**, donc non copiables verbatim dans un projet non-GPL : dans
ce cas, s'en inspirer en réimplémentant depuis la spec (les algorithmes CRC/echo
arbitration sont triviaux et documentés dans ebusd), ou adopter la GPL-3 comme
le fait esp-ebus-firmware.

---

## Annexe : ce qui a été vérifié vs déduit

**Vérifié dans le code** : table CRC + poly + init + flux échappé (§1, recalcule
programmatique inclus) ; constantes de timing et leurs lignes (§2) ; création des
4 threads + priorités + stacks (§3) ; modes actif/esclave/tap/simulation (§4) ;
licence GPL-3 (LICENSE, library.json, en-têtes SPDX) ; absence de dépendances
externes ; épinglage du commit par le firmware.

**Déduit** : équivalences fonctionnelles ebusd↔ebus-lib sur les timeouts (pas de
`SLAVE_RECV_TIMEOUT` côté ebus-lib) ; estimation d'empreinte flash/RAM (aucune
mesure de binaire effectuée) ; conclusions de verdict §5 ; l'absence de drapeau
read-only global (négation, difficile à prouver exhaustivement — je n'ai trouvé
aucun `readOnly` dans la config d'ebus-lib, contrairement à ebusd).
