# Analyse esp-ebus-firmware — Mode BRIDGE et couche matériel/réseau

- **Cible** : `/home/david/src/ebus/esp-ebus-firmware` (esp-ebus/esp-ebus-firmware, commit `69c2f79` « feat(profiles): expand datatype and HA profile inventory (#467) »)
- **Dépôt analysé en lecture seule.** Références croisées : `ebusd` (daemon de référence) et `ebusd-configuration`.
- **Conventions** : « Vérifié » = lu dans le code du commit indiqué (référence `chemin:ligne`) ; « Déduit » = conclusion logique non explicitement écrite dans le code.

---

## 0. Vue d'ensemble : deux variantes de firmware

`platformio.ini` définit deux familles d'environnements :

| Environnement | Mode | Défini par |
|---|---|---|
| `esp32-c3` (défaut), `-ota` | **BRIDGE** | pas de `-DEBUS_INTERNAL` (platformio.ini:39-56) |
| `esp32-c3-internal`, `-simulation`, `-ota`, `-remote` | **INTERNAL** | `-DEBUS_INTERNAL=1` (platformio.ini:80) |

Tous ciblent `esp32-c3-devkitm-1`, framework `espidf`, plateforme `espressif32@7.1.3` (platformio.ini:13,40,42). La bibliothèque eBUS d'INTERNAL est tirée de `https://github.com/yuhu-/ebus.git#1c9f4f92…` via `lib_deps` (platformio.ini:50-55) ; `lib/` ne contient qu'un README (répertoire vide dans ce clone).

Sélection des composants au démarrage, **vérifiée** :

- `src/main.cpp:43-59` : en INTERNAL, le logger est branché sur `ebus::Controller::setLogSink()` ; ce bloc n'existe qu'avec `-DEBUS_INTERNAL`.
- `src/app/app.cpp:46-50` : les includes divergent — INTERNAL inclut `app/command_manager.hpp`, `app/mqtt.hpp`, `app/cron.hpp`… ; sinon (BRIDGE) `bridge/bus_type.hpp` et `bridge/client.hpp`.
- `src/app/app.cpp:78` : `bus.begin()` (démarrage UART bus) exécuté **uniquement en BRIDGE** (`#if !defined(EBUS_INTERNAL)`) ; en INTERNAL c'est la lib eBUS qui pilote l'UART via `ebus::BusConfig{uart_port=UART_NUM_1, rx_pin=UART_RX, tx_pin=UART_TX}` (app.cpp:259-263).
- `src/app/app.cpp:114-260` : MQTT/MQTT-HA, SNTP, cron, CommandManager, SystemMonitor ne sont compilés qu'en INTERNAL.
- `src/app/app.cpp:500-505` : `startTasks()` — BRIDGE démarre `startClientRuntime()` (les 3 serveurs TCP) ; INTERNAL démarre `mqtt_.startTask()`.
- Commun aux deux : WiFi APSTA + captive DNS + mDNS (app.cpp:117-120), serveur HTTP port 80 (app.cpp:135), OTA si `EBUS_ENABLE_OTA` (app.cpp:175, défini platformio.ini:47), PWM (app.cpp:84,114).

---

## 1. Mode BRIDGE : chemin complet d'un octet

### 1.1 Sockets TCP exposés (vérifié)

Trois serveurs TCP écoutent sur toutes les interfaces (`src/bridge/client.cpp:37-39,74-78,196-201`) :

| Port | Rôle | Sens |
|---|---|---|
| 3333 (`port_default`) | flux eBUS brut bidirectionnel | RX+TX |
| 3334 (`port_read_only`) | écoute seule | RX uniquement |
| 3335 (`port_enhanced`) | protocole « enhanced » ebusd (encodage 2 octets, arbitrage délégué) | RX+TX+contrôle |

Jusqu'à `MAX_WIFI_CLIENTS = 4` clients par port (`include/main.hpp:14`, tableaux `client.cpp:29-35`) ; au-delà, le client reçoit `busy\r\n` et est fermé (`client.cpp:215-221`).

### 1.2 Émission TCP → bus

Deux chemins distincts :

**a) Port 3333 (brut) — vérifié** `src/bridge/client.cpp:246-254` (`handleClient`) :
la boucle `data_loop` lit octet par octet le socket (`socketReadByte`) et appelle `bus.write(byte)` → `UartPort::write` → `uart_write_bytes()` sur UART1 (2400 8N1). **Aucun arbitrage, aucun encodage** : l'octet TCP est écrit tel quel sur le bus. C'est exactement le comportement d'un adaptateur série transparent.

**b) Port 3335 (enhanced) — vérifié** `src/bridge/client.cpp:287-335` :
- décodage : octets `< 0x80` = donnée directe (`cmd_send`, octet brut) ; paires `0b11xxxxxx` + `0b10xxxxxx` décodées par `decode()` (`client.cpp:19-20,266-274`) ;
- commandes : `cmd_init=0` (répond `resetted`), `cmd_send=1` (écrit l'octet sur le bus via `bus.write`), `cmd_start=2` (déclare le client comme « client d'arbitrage » avec son adresse maître), `cmd_info=3` (`client.cpp:15-18,300-335`).

La génération matérielle du signal passe par l'UART1 TX (GPIO20) ; le circuit d'adaptation (voir §3) met en forme le niveau eBUS.

### 1.3 Réception bus → TCP

**Vérifié** `src/bridge/bus_type.cpp:222-229` et `330-359` : chaque octet reçu sur l'UART est passé à `BusType::receive(symbol, start_bit_time)` qui :
1. met à jour `BusState` (machine à états SYN/adresse, `include/bridge/bus_state.hpp:24-96`),
2. met à jour l'arbitrage en cours (`arbitration_.data(...)`),
3. pousse un `Data{enhanced, c, d, client_fd, log_to_client_fd}` dans une `std::queue<Data>` (mode synchrone par défaut : `USE_ASYNCHRONOUS 0`, `include/main.hpp:19-20`).

La tâche `data_loop` (`client.cpp:98-132`) consomme la file et distribue :
- octet non-enhanced : à **tous** les clients 3333 et 3334, et aux clients 3335 (encodé 2 octets) sauf au client en cours d'arbitrage pendant l'arbitrage (`client.cpp:113-127`) ;
- événements enhanced (`started`/`failed`/`error_ebus`) : uniquement au client arbitrant (`bus_type.cpp:340-356`).

**Niveau de décodage du firmware bridge — vérifié (négatif)** : le code de `src/bridge/` ne contient **aucun** calcul de CRC8 (poly 0x9B), **aucun** traitement de l'échappement 0xA9, **aucun** décodage de message (QQ/ZZ/PB/SB/NN). La seule « connaissance » du protocole est le symbole SYN `0xAA` (`include/bridge/bus_state.hpp:8`, `bus_type.cpp` `syn_byte = 0xAA`) pour détecter les fenêtres d'arbitrage. Le bridge est donc **transparent au niveau octet** ; toute la sémantique (CRC, échappement, sessions) reste dans ebusd sur l'hôte distant. En INTERNAL, au contraire, la lib yuhu-/ebus décode le protocole (dévénements `ProtocolInfo`, réponses actives à `07h 04h` avec l'ID constructeur 0xD9 « danman.eu », app.cpp:366-395).

### 1.4 Arbitrage eBUS côté bridge (port enhanced)

**Vérifié** `src/bridge/arbitration.cpp` :
- `start()` (l.24-66) : l'arbitrage ne démarre que si l'état bus est `received_first_syn` (un SYN vient d'être vu) et si l'échéance de fenêtre n'est pas dépassée : abandon si `time_since_start_bit > 4456 µs` ou si des octets sont déjà en attente (l.44-53). Constantes tirées de la spec eBUS citée en commentaire (l.8-13) : « distance entre le start bit du SYN et la permission de bus : 4300–4456,24 µs ».
- En `USE_ASYNCHRONOUS`, un délai calé est appliqué : `delay = 4300 - time_since_start_bit - 700` (marge UART ~700 µs sur ESP32-C3, l.57-65) — mais **dans le build C3 bridge par défaut, `USE_ASYNCHRONOUS=0` et `USE_SOFTWARE_SERIAL=0`** (`include/main.hpp:19-20`) : le timestamp du start bit est alors `esp_timer_get_time()` pris au moment du `read()` (bus_type.cpp:236-238), donc moins précis.
- `data()` (l.72-176) : implémente les 2 tours d'arbitrage eBUS (priorité `won1`/`lost1`, classe d'adresse `won2`/`lost2` avec `participate_second_` si les 4 bits bas correspondent, l.94-101), plus relances (`restart1/2`, max ~3, l.61-66) et compteur d'erreurs exposés via les atomiques `nbr_*` (`include/bridge/bus_type.hpp:75-84`).

### 1.5 Arbitrage entre clients TCP (question 2)

**Vérifié** :
- Un seul client TCP peut arbitrer à la fois : `setArbitrationClient()` protégé par mutex ne positionne le couple (fd, adresse) que si `arbitration_client < 0` (`bus_type.cpp:63-79`) ; en cas de conflit, le second client reçoit `error_host / err_framing` (`client.cpp:316-323`). Libération par `arbitrationDone()` après `won`/`lost`/`error` (bus_type.cpp:340-356) ou réception `cmd_start` avec `d == 0xAA` (client.cpp:303-307).
- **Attention (déduit, important)** : sur le port 3333 brut, **il n'existe aucune exclusion mutuelle entre clients en émission**. Quatre clients connectés peuvent écrire des octets simultanément sur l'UART (`handleClient` boucle sur les 4 slots, `client.cpp:100-104`), donc créer des collisions sur le bus si plusieurs maîtres émettent. Le cloisonnement correct pour plusieurs clients est : un seul « maître » via 3335 (enhanced), les autres en lecture sur 3334 — c'est exactement l'usage auquel ebusd prépare (`enh:` + `readonly`).

### 1.6 Bilan question 1 (chemins)

- **Émission (3333 brut)** : TCP socket → `handleClient` → `socketReadByte` → `bus.write` → `uart_write_bytes` (UART1, GPIO20) → circuit d'adaptation → eBUS. Transparent.
- **Émission (3335 enhanced)** : TCP → `readCmd`/`decode` → `cmd_start` (arbitrage) puis `cmd_send` → `bus.write` → UART1 → eBUS.
- **Réception** : eBUS → circuit d'adaptation → UART1 RX (GPIO21) → `BusType::receive` (BusState + Arbitration) → file `Data` → `data_loop` → `send()` vers chaque socket (brut 1 octet ; enhanced 2 octets encodés `encode()`).
- Déduction : pour l'écho de ses propres octets (nécessaire à l'arbitrage « plain » d'ebusd sur 3333), il faut que le matériel boucle le niveau bus sur RX (comparateur) — cohérent avec l'architecture PWM/comparateur, mais non vérifiable dans ce dépôt (côté hardware).

---

## 2. Couche matérielle (question 3)

### 2.1 Valeurs exactes (vérifié)

| Élément | Valeur | Référence |
|---|---|---|
| UART bus | `UART_NUM_1`, **2400 bauds**, 8 bits, parity off, 1 stop bit (8N1) | `src/bridge/bus_type.cpp:204`, `src/hardware/uart_port.cpp:24-28` |
| Broches UART | `UART_TX = GPIO20`, `UART_RX = GPIO21` | `include/main.hpp:16-17` |
| `RESET_PIN` | **GPIO20** (bouton reset usine, input pullup, maintenu bas ≥ `RESET_MS=1000` ms au boot → `ConfigManager::resetConfig()` + `restart()`) | `platformio.ini:45,70`, `src/hardware/board_control.cpp:11,48-55` |
| `PWM_PIN` | **GPIO6**, LEDC canal 0, timer 0, low-speed | `platformio.ini:46,71`, `src/hardware/pwm.cpp:7-9,19-39` |
| PWM | 10 kHz, 8 bits (duty 0-255) ; valeur config par défaut **130**, bornée 1-255 (`app::limits::Pwm::min/max`) | `src/hardware/pwm.cpp:8-9`, `src/config/app_config.cpp:21`, `include/app/app_limits.hpp:33-37` |
| Debug série | UART0, 115200 | `src/main.cpp:24`, `src/hardware/uart_port.cpp:15` |
| TX_DISABLE | `disableTX/enableTX` existent mais `TX_DISABLE_PIN` **n'est défini dans aucun environnement** → no-op dans ces builds | `src/hardware/board_control.cpp:24-40`, grep platformio.ini |
| ADC | ADC continu, 30 kS/s par défaut, canaux GPIO0..4 (masque 0x1F, défaut 0x03 = GPIO0+1), buffers DMA 4 Ko | `src/hardware/adc.cpp:14-16,26-28,54-90`, `include/hardware/adc.hpp` |
| LED statut | GPIO3 si hw < v7.0, GPIO5 sinon (version hw lue en eFuse) | `src/app/app.cpp:68-74` |

**Point d'attention (vérifié, surprenant)** : `RESET_PIN` (platformio.ini:45) et `UART_TX` (`include/main.hpp:16`) valent **tous deux GPIO20**. Au boot, `checkReset()` configure GPIO20 en entrée pull-up (board_control.cpp:49) avant que `bus.begin()` (app.cpp:78) ne le réaffecte en TX UART1. Déduit : le bouton d'usine est câblé sur la même broche que le TX eBUS sur la carte adaptateur ; appuyer ce bouton après le boot tire le TX eBUS à 0 (dominée) — inoffensif sur un bus câblé-OR mais à connaître. Un appui ≥ 1 s **au démarrage** réinitialise la configuration NVS.

### 2.2 Hypothèses matérielles implicites (vérifié/déduit)

- Le README pose le contrat matériel : « Proper eBUS level shifting and electrical protection », « Safe bus power handling », « Signal conditioning (PWM / comparator circuitry) », et interdit formellement d'alimenter l'adaptateur depuis les bornes eBUS (« you will burn the transmit circuit », README.md:7-9,106-113). Le firmware ne gère donc **ni l'inversion de signal, ni l'alimentation** : tout est délégué à la carte (adaptateur « EBUS to WiFi Adapter Module » de danman.eu, README.md:13).
- La génération TX n'utilise **pas** une sortie UART directe sur le bus : l'UART produit GPIO20, et le PWM (duty réglable via l'UI, `static/config.html:94-95`) ajuste le point de fonctionnement du circuit d'émission (déduit : seuil du comparateur / courant d'éjection sur le bus — non vérifiable dans ce dépôt, seule la carte le documente).
- Sens eBUS : l'interface ADC + la page `static/adc.html:273,344-345` décodent de l'UART 8N1 2400 bauds **avec tentative de décodage inversé** (`invert`) sur les échantillons bruts — déduction : le niveau brut échantillonné est l'image inversée du signal UART (logique eBUS dominée à l'état bas).
- Brochage à retenir pour un portage : eBUS TX = GPIO20, eBUS RX = GPIO21, PWM = GPIO6, reset-usine = GPIO20, LED = GPIO3/5, ADC bus = GPIO0-4. Déduit : GPIO20/21 sont aussi les broches par défaut d'UART0 sur ESP32-C3, d'où le croisement TX/RX apparent avec le port USB (le TX eBUS sort sur la broche « RX » du connecteur USB).

### 2.3 Comparaison avec ce que documente ebusd

**Vérifié** dans `/home/david/src/ebus/ebusd` :
- `README.md:24-29` : ebusd supporte les connexions « serial (USB ou UART intégré), TCP, UDP » et le « enhanced ebusd protocol allowing arbitration to be done directly by the hardware » pour : eBUS Adapter Shields C6, Stick, v5, adapter v3.1/v3.0, ebusd-esp firmware.
- `src/ebusd/main_args.cpp:139-143` : option `-d DEV` avec préfixes `mdns:` (auto-découverte, « only for eBUS Adapter Shield »), `ens:` (enhanced high speed), `enh:` (enhanced), sinon device plain, suffixe `IP[:PORT]` pour réseau.
- **Compatibilité binaire du protocole enhanced — vérifié** : les identifiants d'`ebusd/src/lib/ebus/device_enhanced.h:33-47` (`ENH_REQ_INIT/SEND/START/INFO = 0..3`, `ENH_RES_RESETTED/RECEIVED/STARTED/INFO/FAILED/ERROR_EBUS/ERROR_HOST = 0,1,2,3,0xa,0xb,0xc`, `ENH_ERR_FRAMING/OVERRUN = 0/1`, encodage `0xC0|cmd<<2|d>>6` / `0x80|d&0x3f`) sont **identiques octet pour octet** aux enums `Requests`/`Responses`/`Errors` et aux fonctions `encode()/decode()` du firmware (`src/bridge/client.cpp:15-20,266-274`, `include/bridge/bus_type.hpp:17-26`). Le bridge est donc directement consommable par `ebusd -d enh:<ip>:3335`.
- `contrib/` (alpine, archlinux, debian, docker, etc., gentoo, html, munin, scripts, updatecheck) ne contient **aucun** code spécifique d'adaptateur : chez ebusd, la couche adaptateur est entièrement dans le device `enh:`/`ens:` de `lib/ebus` — le pont avec le hardware se fait via les projets cités (Adapter Shield, ebusd-esp, et ici esp-ebus).
- `contrib/html/README.md` et `contrib/etc/ebusd/mqtt-hassio.cfg` : rien d'adaptateur-spécifique non plus (grep « adapter » négatif hors README principal).

Différence conceptuelle (déduit) : l'Adapter Shield d'ebusd fait l'arbitrage **dans le hardware/microcontrôleur de l'adaptateur** avec un timing verrouillé ; le bridge esp-ebus le fait en logiciel, avec précision dégradée quand `USE_ASYNCHRONOUS=0` (voir §1.4) — d'où les compteurs `nbr_late`/`nbr_errors` prévus pour surveiller ce point.

---

## 3. Couche réseau et OTA (vérifié)

- **WiFi** : mode `WIFI_MODE_APSTA` systématique (`src/network/wifi_network_manager.cpp:118`), hostname/mDNS `esp-eBus…local` avec service `_http._tcp` (l.129-138), reconnect automatique avec compteur (`reconnect_count_`, l.45,220), callback d'attribution d'IP STA (utilisé par HA en INTERNAL, app.cpp:126-136).
- **Captive DNS** : serveur DNS port 53 répondant `192.168.4.1` pour toutes les requêtes (`src/network/captive_dns.cpp:14-16,27-38`, moteur `src/network/dns_server.cpp` avec tâche dédiée, garde-fou anti-overflow documenté l.102-108).
- **HTTP** : serveur esp_http_server port 80, stack tâche 8192, `max_open_sockets=2`, `max_uri_handlers=64`, LRU purge (`src/network/http.cpp:102-113`). Endpoints communs : `/`, `/upgrade`, `/restart`, assets embarqués, APIs config/status/ADC ; les APIs commands/cron/values/devices/metrics/network/system/logs n'existent qu'en INTERNAL (`http.cpp:121-167`).
- **Interface web** (`static/`, survol) : SPA HTML/JS vanilla, 13 fichiers embarqués dans le firmware via `board_build.embed_txtfiles` (`platformio.ini:19-32`) : root, config, status, upgrade, adc (oscilloscope/decodeur UART sur l'ADC), commands, cron, devices, logs, metrics, values, common.css/js.
- **OTA n°1 (espota)** : `EspOtaManager::begin(port=3232)` écoute en **UDP** 3232, reçoit la commande flash, ouvre un TCP vers l'hôte, `esp_ota_begin/write/end` + `esp_ota_set_boot_partition` ; tâche `espota` créée à la demande (`src/system/esp_ota_manager.cpp:41-76,166-300` ; défaut 3232 : `include/system/esp_ota_manager.hpp:19`). Utilisé par `pio run -e …-ota --target upload` (upload_protocol `espota`, platformio.ini:59-63,117-120).
- **OTA n°2 (HTTP)** : `upgrade_manager` expose `/api/v1/upgrade/status`, `/api/v1/upgrade/http` (fetch d'un binaire), `/api/v1/upgrade/upload` (POST flux, Content-Length requis, budget anti-stall 120 s, progression 10 %) (`src/system/upgrade_manager.cpp:54-56,83-221`) + tâche `http_upgrade` 8192 (l.442). Avant chaque upgrade, le hook `setPreUpgradeHook` arrête proprement les services (`app.cpp:434-439`).
- **SNTP** : uniquement INTERNAL (`#if defined(EBUS_INTERNAL)`, `src/network/sntp.cpp:5`), serveur par défaut `pool.ntp.org`, synchro horaire 1 h, timezone `TZ` configurable.
- mDNS : composant `espressif/mdns` (`src/idf_component.yml`, dépendances littlefs/mdns/mqtt).

---

## 4. Tâches FreeRTOS et mémoire (question 4)

### 4.1 Tâches du build BRIDGE (`esp32-c3`)

| Tâche | Stack | Prio | Création |
|---|---|---|---|
| `data_loop` (cœur du bridge) | **10 000** | 1 | `client.cpp:175-179` + `include/app/app_limits.hpp:17-19` |
| `client_accept` (accept non bloquant sur 3 sockets, poll à chaque tick) | 4 096 | 1 | `client.cpp:183-188`, `client.cpp:85-93` |
| `dns` (captive) | 4 096 | 1 | `dns_server.cpp:49-50` |
| `status_led` | 1 024 | 1 | `wifi_network_manager.cpp:472-475` |
| `logger` (impression asynchrone) | 3 072 | 1 | `logger.cpp:24-26` |
| `espota` (UDP 3232, si `EBUS_ENABLE_OTA`) | 8 192 | 1 | `esp_ota_manager.cpp:75-76` |
| `http_upgrade` (à la demande) | 8 192 | 5 | `upgrade_manager.cpp:442` |
| `httpd` (esp_http_server) | 8 192 | — | `http.cpp:106` |
| tâche principale `app_main` → `App::loop()` boucle `vTaskDelay(1000)` (ne jamais retourner, commentaire use-after-free) | 10 216 | — | `sdkconfig.defaults:5` (`CONFIG_ESP_MAIN_TASK_STACK_SIZE`), `app.cpp:508-517` |

Total stacks statiques ≈ 49 Ko (hors tâches WiFi/lwIP système). Les tâches `client_accept` et `data_loop` tournent en polling avec `vTaskDelay(1)` (granularité 1 ms, `CONFIG_FREERTOS_HZ=1000`, `sdkconfig.defaults:10`).

### 4.2 Files et buffers

- File `BusType::Data` : `QUEUE_SIZE 480` entrées × 16 o ; **non allouée dans le build C3 par défaut** (mode synchrone, `std::queue` STL sur le heap, `bus_type.cpp:29-30,209,241-247,309-312`). La variante `USE_ASYNCHRONOUS` (non compilée ici) créerait une `xQueueCreate(480)` + tâche `_serialEventQueue` stack 2 048, prio `configMAX_PRIORITIES-1` (bus_type.cpp:34-35,208-215).
- RX UART bus : `RX_BUFFER_SIZE 512` (bus_type.cpp:203) — la valeur par défaut du driver est 1024 + **TX buffer 256** pour éviter les blocages `uart_write_bytes` (`uart_port.cpp:38-42`).
- ADC : buffer DMA 4 Ko + buffers pré-alloués 1024/4096 o (anti-fragmentation, `include/hardware/adc.hpp:25-33`).
- lwIP : `CONFIG_LWIP_MAX_SOCKETS=16`, TCP MSS/snd/wnd 536/2440/2440 (petits buffers = empreinte réduite), `sdkconfig.defaults:18-24`.
- Diagnostic mémoire : endpoint `/api/v1/system/heap` et `/api/v1/system/tasks` (doc/commands.md:35-38), canaries de stack (`CONFIG_FREERTOS_CHECK_STACKOVERFLOW_CANARY`, sdkconfig.defaults:11), heap poisoning comprehensive + abort on alloc fail (sdkconfig.defaults:13-14).

### 4.3 Tâches additionnelles du build INTERNAL (pour comparaison)

Définies dans `platformio.ini:87-106` et `include/app/app_limits.hpp:30-38` : Reactor 4096/prio 5, Bus 4096/prio 15, ClientManager 4096/prio 12 (lib eBUS) ; MQTT 7168/prio 3 (+`CONFIG_MQTT_TASK_STACK_SIZE=8192`), cron 2048/prio 2, system_monitor 4096/prio 4. Capacités commandes : `COMMAND_CAPACITY=96`, `COMMAND_MAX_FIELDS=13`, `WRITE_CMD_CAPACITY=16` (platformio.ini:73-76).

---

## 5. Ce que le mode bridge apporterait à notre projet (question 5)

**Oui, il peut remplacer un adaptateur eBUS du commerce pour alimenter ebusd sur un autre hôte** — c'est son but affiché : « transparent bus interface for external software like `ebusd` on another host. No autonomous participation » (README.md:22-24). Côté ebusd, aucune configuration particulière n'est nécessaire (vérifié) : `ebusd -d enh:<ip-esp32>:3335` (protocole enhanced identifié ci-dessus, arbitrage délégué à l'ESP32) ou `ebusd -d <ip-esp32>:3333` (mode plain transparent) ; `-r/--readonly` pour un client passif sur 3334. C'est fonctionnellement équivalent à un eBUS Adapter Shield v3/v5 branché en réseau, à ceci près que l'arbitrage est logiciel.

Conditions et limites (vérifiées, sauf mention contraire) :
1. **Matériel dédié obligatoire** : le firmware exige la carte adaptateur danman/esp-ebus (étage PWM/comparateur, protection, alimentation propre — jamais depuis le bus, README.md:7,106-113). Un module ESP32-C3 nu ne suffit pas (README.md:111-113) ; notre projet devra donc soit reprendre ce schéma matériel, soit réutiliser un adaptateur existant.
2. **Précision d'arbitrage logicielle** : dans le build bridge par défaut (`USE_ASYNCHRONOUS=0`, main.hpp:19-20), l'horodatage du start bit vient d'un `read()` ordinaire (bus_type.cpp:236-238) et non d'une interruption de start bit ; les compteurs `nbr_late`/`nbr_errors` existent précisément pour surveiller les arbitrages manqués (bus_type.cpp:340-356). Déduit : en environnement WiFi chargé, privilégier le port enhanced et vérifier ces compteurs.
3. **Un seul maître TCP à la fois** (port enhanced, mutex `setArbitrationClient`, bus_type.cpp:63-79) ; sur 3333, émissions concurrentes possibles sans protection (§1.5).
4. **Aucune intelligence protocole** : pas de CRC8 (0x9B), pas d'échappement 0xA9, pas de décodage (§1.3). Pour notre firmware PAC Saunier Duval (fabricant 0xB5, dialecte Vaillant), le bridge seul ne suffit pas : il faudrait la variante INTERNAL (lib yuhu-/ebus, fichiers de commandes) — ou notre propre couche protocole — en s'inspirant du `ebusd-configuration` TypeSpec.
5. **Code réutilisable pour notre projet** : la machine à états `BusState` + `Arbitration` (timing 4300-4456 µs, 2 tours, relances) est une implémentation compacte (≈ 500 lignes) directement transposable en FreeRTOS/ESP-IDF ; les constantes fenêtre `window_min_us=4332 / window_max_us=4424` / défaut 4350 (`app_limits.hpp:40-42`, `app_config.cpp:22`) et le watchdog 250 ms (`app.cpp:280`) donnent les plages eBUS validées ; l'ADC à 30 kS/s + décodage 8N1 inversé côté navigateur est un outil de mise au point électrique très utile ; le pattern OTA double (espota UDP 3232 + upload HTTP) est complet.
6. Enfin, la simu INTERNAL de `src/app/ebus_accessor.cpp:41-48` injecte déjà des messages eBUS **de PAC Vaillant 0xB5** (brine/buffer/compressor `b509…`, scan `b5090124`) : indice fort que ce projet a servi à piloter une PAC, donc directement pertinent pour notre cible Saunier Duval.

---

## Récapitulatif vérifié / déduit

- **Vérifié** : ports 3333/3334/3335 ; 4 clients/port ; protocole enhanced identique à `ebusd` `device_enhanced.h` ; arbitrage 2 tours avec fenêtre 4300-4456 µs ; un seul client arbitrant (mutex) ; UART1 2400 8N1 sur GPIO20/21 ; PWM 10 kHz 8 bits GPIO6 (défaut 130) ; reset usine GPIO20 ≥ 1 s ; ADC 30 kS/s GPIO0-4 ; OTA UDP 3232 + HTTP `/api/v1/upgrade/upload` ; tâches et stacks listées en §4 ; absence totale de CRC/échappement/décodage dans le bridge.
- **Déduit** : câblage de la carte (bouton reset sur TX, bouclage TX→RX via comparateur, inversion de signal vue par l'ADC) ; risque de collision multi-clients sur le port 3333 brut ; dégradation de la précision d'arbitrage hors mode asynchrone ; équivalence fonctionnelle avec l'Adapter Shield d'ebusd.
