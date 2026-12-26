# esp-ebus-firmware — Variante INTERNAL : couche application, MQTT & Home Assistant

Analyse en lecture seule du dépôt `/home/david/src/ebus/esp-ebus-firmware`
(esp-ebus/esp-ebus-firmware, commit `69c2f79` — « feat(profiles): expand datatype and HA profile inventory (#467) »).

**Conventions de citation** : `chemin:ligne` relatifs à la racine du dépôt firmware. Tout ce qui est
marqué **[V]** est vérifié dans le code du commit 69c2f79 ; **[D]** = déduction/interprétation de
l'analyste. Aucun fichier source n'a été modifié (seul ce rapport est écrit, hors des répertoires
protégés `ebusd/`, `ebusd-configuration/` et `esp-ebus-firmware/` + `ebus-lib/` (à la racine)).

---

## 1. Démarrage et câblage des composants

**[V]** Point d'entrée `app_main` : `src/main.cpp:23` configure le log sink de la lib eBUS
(`ebus::Controller::setLogSink`, `src/main.cpp:25-45`), puis instancie `App` et appelle
`app.begin()` puis `app.loop()` (`src/main.cpp:58-64`). `App::loop()` ne fait plus rien — il
boucle sur `vTaskDelay(1 s)` pour ne jamais libérer l'instance App (`src/app/app.cpp:494-501`).

**[V]** Séquence `App::begin()` (`src/app/app.cpp:50-63`) :
1. `initPlatform()` — reset reason, unique ID (6 derniers octets d'efuse MAC, tronqué à 24 bits :
   `src/system/device_identity.cpp:26-33`), LED status, `disableTX()` ;
2. `initConfig()` — NVS + snapshot `AppConfig` (`src/app/app.cpp:83-89`) ;
3. `initNetwork()` — WiFi + captive DNS ;
4. `initServices()` — le cœur du mode INTERNAL (voir ci-dessous) ;
5. `initHttp()` — enregistrement des handlers HTTP ;
6. `startTasks()` — démarre uniquement la tâche MQTT en INTERNAL (`src/app/app.cpp:482-488`).

**[V]** Câblage INTERNAL dans `App::initServices()` (`src/app/app.cpp:113-419`) :
- Configuration MQTT : `mqtt_.setup(getUniqueId())`, broker `mqtt://<host>:1883` (port codé en
  dur, `src/app/app.cpp:128`), credentials, root topic optionnel, payload mode
  (`src/app/app.cpp:125-137`) ;
- `mqtt_ha_` reçoit le même root topic, le will topic, et le « thing name »
  (`src/app/app.cpp:139-152`) ; les deux objets sont câblés explicitement dans les deux sens via
  `setTransport()` / `setHaHooks()` (`src/app/app.cpp:149-167`) — pas de globals croisés ;
- Publie l'autodiscovery dès l'obtention de l'IP STA (`App::onStaIpAssigned`,
  `src/app/app.cpp:101-110`, callback branché `src/app/app.cpp:168-171`) ;
- Configuration du contrôleur eBUS (lib tierce dans `lib/`/`include/ebus/`) via
  `ebus::RuntimeConfig` : adresse source QQ (hex), `system_inquiry`/`system_response`,
  fenêtre d'arbitrage, scheduler, ports TCP 3333/3334 (read-only)/3335
  (`src/app/app.cpp:226-266`, `src/app/ebus_accessor.cpp:10-26`) ;
- Callbacks protocole : `setProtocolCallback` → monitor (`src/app/app.cpp:281-284`),
  `setReactiveCallback` qui répond au scan 07h 04h avec identification fabricant 0xd9
  « danman.eu » + 'ESPDA' (`src/app/app.cpp:286-314`) ;
- **Polling** : chaque commande active (`interval > 0`) est enregistrée auprès du contrôleur via
  `getEbusController().addPollItem(3, cmd->getReadCmd(), cmd->getInterval() * 1000)` (priorité 3,
  `src/app/app.cpp:364-365`) ; retrait symétrique via `removePollItem`
  (`src/app/app.cpp:356-361`, `391-394`). Les callbacks `setCommandChangedCallback` /
  `setCommandRemovedCallback` synchronisent le `CommandManager` avec le scheduler de la lib
  (`src/app/app.cpp:353-399`) ;
- Flux de données : `setProtocolCallback` → `monitor_.enqueueProtocolInfo`, et
  `command_manager.setDataUpdatedCallback(Mqtt::publishValue)` → publication MQTT des valeurs
  fraîches (`src/app/app.cpp:342-346`). `CommandManager::updateData()` route les données par
  `poll_id` (poll actif) ou par matching de trame (commandes passives `interval == 0`,
  `src/app/command_manager.cpp:465-511`, `findPassiveCommands` `170-181`) ;
- Fichiers : `command_manager.initFileSystem()` (LittleFS), `loadCommands()`
  (`src/app/app.cpp:402-412`), puis `cron.initFileSystem()/loadRules()/start()`
  (`src/app/app.cpp:414-417`).

**[D]** L'ESP32 est donc bien « autonome » : la lib ebus embarque le protocole complet
(arbitration, slave, ports TCP ebusd-like) et l'application ajoute commandes/cron/MQTT/HA/HTTP.
Aucun daemon externe n'est requis.

---

## 2. Format de déclaration d'une commande

### 2.1 Format JSON (source de vérité applicative)

**[V]** Deux formes acceptées à l'upload et au boot (`src/app/command_manager.cpp:640-676`) :
objet JSON (« form ») ou tableau tabulaire avec ligne d'en-tête.

Champs objet, parsés dans `Command::fromJson` (`src/app/command.cpp:538-655`) et validés par
`Command::evaluate` (`src/app/command.cpp:795-973`) :

| Champ | Type | Obligatoire | Rôle / notes |
|---|---|---|---|
| `key` | string | oui | identifiant unique de la commande ; utilisé comme suffixe de topic `set/<key>` et dans les `unique_id` HA (`config/README.md:32-33`) |
| `name` | string | oui | hiérarchie `Circuit/Sous_Nom` ; devient le topic `values/<name minuscule>` (`config/README.md:34-35`) |
| `read_cmd` | hex string | oui | trame maître complète **QQ..PBSB..ID.. données**, ex. `"08b50903290100"` (`config/README.md:36-37`) |
| `write_cmd` | hex string | non | préfixe maître d'écriture (`src/app/command.cpp:565-570`) ; stocké dans un pool partagé dédupliqué de 16 entrées (`WRITE_CMD_CAPACITY`, `platformio.ini:75`, `src/app/command.cpp:146-160`, `src/app/command_manager.cpp:653-667`) |
| `write_encoding` | `simple` \| `weishaupt` | non (défaut `simple`) | `src/app/command.cpp:24-32` ; clé legacy `write_type` acceptée une fois puis fichier réécrit (`src/app/command_manager.cpp:183-202`, `764-790`) |
| `interval` | number (s) | non (défaut 60, `include/app/command.hpp:146`) | `0` = passif, écoute uniquement (`src/app/command.cpp:207-209`) |
| `master` | bool | non | `true` = données dans le payload maître, `false` = réponse esclave (`src/app/command_manager.cpp:479-501`) |
| `fields[]` | array (max `COMMAND_MAX_FIELDS`) | oui | 4 par défaut (`include/app/command.hpp:23`), **13** pour l'env `esp32-c3-internal` (`platformio.ini:74`) |

Champs d'un field (`src/app/command.cpp:589-618`, validation `src/app/command.cpp:862-940`) :
- `name` (string, requis), `profile` (nom dans `profiles/data_profiles.json`, requis),
  `position` (offset 1-based dans le payload, requis — 0 = non défini → défaut 1,
  `src/app/command.cpp:600-602`), `ha_profile` (string, optionnel), `raw` (bool, optionnel :
  désactive le mapping sentinelle→null, `include/app/command.hpp:26-28`),
  `min`/`max` (float, overrides de validation d'écriture, stockés dans un pool séparé de 16,
  `src/app/command.cpp:608-613`, `src/app/command_manager.cpp:688-760`).
- ⚠️ L'échelle/divider et l'unité ne sont **pas** déclarés par champ : ils viennent du
  **data profile** référencé (`DataProfile{name, datatype, unit, divider, digits, min, max}`,
  `include/app/data_profile.hpp:9-17`) ; les seuls overrides per-commande sont `min`/`max`.

**[V]** Exemples conformes : `config/weishaupt-wtc.json` (17 commandes, `read_cmd` hex, profils
`uint16_celsius`, `int16_celsius_div10`, `write_encoding: "weishaupt"` avec `min:5/max:30`),
`config/README.md:10-45`, `config/simulation.json`.

**[V]** Exécution d'une écriture : `Command::buildWriteSequence` (`src/app/command.cpp:55-87`) :
- `simple` = préfixe write_cmd + octets encodés de la valeur ;
- `weishaupt` = vérifie un préfixe de 7 octets (PBSB 0x50 0x23, NN=9), insère la valeur, un
  suffixe `{0x5d,0x01,0x00,0x00}` et calcule un **CRC interne Weishaupt** (polynôme décalé
  0x5c, `src/app/command.cpp:18-38`) — spécifique Weishaupt, sans équivalent ebusd ;
- encodage/décodage des valeurs par `ebus::encode/decode` avec types eBUS standards
  (`src/app/command.cpp:396-414`, `479-530`), endianness little, division par `divider`,
  arrondi à `digits`, validation stricte `min ≤ val ≤ max` (`src/app/command.cpp:419-478`) ;
- envoi par `getEbusController().enqueue(ebus::priority::send, full_write)`
  (`src/app/mqtt.cpp:746`, `src/app/mqtt.cpp:821`, `src/api/values_api.cpp:90`,
  `src/app/cron.cpp:531`).

**[V]** Persistence : `/littlefs/commands.json`, format tabulaire compressé avec en-tête
`["key","name","read_cmd","write_cmd","interval","master","fields","write_encoding"]`
(`src/app/command_manager.cpp:31-32`, `263-311`), écriture atomique via `commands.json.tmp` +
`rename` après vérification intégrale des octets (`src/app/command_manager.cpp:240-266`).

### 2.2 Comparaison avec le format CSV ebusd

**[V]** Le CSV ebusd (en-tête de `ebusd/contrib/etc/ebusd/broadcast.csv:1`) porte :
`type (r[1-9];w;u), class, name, comment, QQ, ZZ, PBSB, ID, puis par champ : field, part (m/s),
type / templates, divider / values, unit, comment` — avec la notion de `class` en premier niveau
de topic. Les définitions Vaillant sont aujourd'hui en TypeSpec
(`ebusd-configuration/src/vaillant/08.hmu.tsp`, 1707 lignes) : `@base(MF, PBSB…)` avec `MF=0xb5`
(`_templates.tsp:8`), `@ext(id)`, `@inherit`, scalars typés (`temps extends SCH`, `tempv extends
EXP`), `@unit`, `@divisor`, `@minValue/@maxValue`, `@values(...)` pour les enums, `@zz(0x08)`
pour le ZZ.

**[V→comparaison]** Ce que le format esp-ebus **ne couvre pas** :
- **`class`/circuit en tant que niveau de topic séparé** : le « circuit » est codé dans la
  chaîne `name` (`Circuit/Sous_Nom`), pas un champ dédié ;
- **direction par message `r[1-9]` / `w` / `u` (passive read / write / update)** : remplacé par
  le couple `interval` (= 0 → passif) + `master` — pas de distinction `u` (trame passive qu'on
  sait aussi lire activement) ni de priorité de poll par message (le poll a une priorité unique
  3, `src/app/app.cpp:364`) ;
- **QQ paramétrable par message** : le QQ est global (`runtime_config.address`,
  `src/app/app.cpp:231-232`) ; le `read_cmd` l'embarque en dur dans l'hex ;
- **`@auth("service"/"install")` (niveaux d'authentification Vaillant)** : présent dans le
  TypeSpec (`08.hmu.tsp:790,799,1237,1269,1275,1298,1360`) mais **aucune notion équivalente**
  dans esp-ebus (ni PIN, ni niveau utilisateur, `doc/commands.md` n'en parle pas) ;
- **cycles / compteurs d'erreurs structurés** : le TypeSpec contient des modèles `cycles` et un
  module `Errors_inc` (erreurs courantes + historique, `08.hmu.tsp:4,1704`,
  `errors_inc.tsp:8-27`) ; en esp-ebus tout se réduit à des champs typés — un « cycle » doit être
  déclaré comme un simple champ `uint32` etc. ;
- **`@values` nommés partagés entre messages** : remplacés par les `key_value_pairs` copiés dans
  chaque profil HA (`profiles/ha_profiles.json`, max 8 paires, `include/app/ha_profile.hpp:14`) ;
- **part `m/s` multi-messages (listes de télégrammes, `m`/`s` alternés)** et **templates de
  champs** TypeSpec : absents — un champ = un offset unique dans un seul payload ;
- **polymorphisme d'ID / variantes HW** (`08.hmu.HW5103.tsp`), `@inherit`/`@ext` : le firmware
  n'a qu'un jeu de commandes plat, chargé en totalité, sans résolution par produit détecté ;
- **types**: couverture correcte des types eBUS de base (DATA1C/2B/2C, BCD, DATE/TIME, PIN,
  TEM_P, UINT16R… `profiles/data_profiles.json`) mais pas de `STR:n` variable (CHAR1..16 et
  HEX1..16 sont des tailles fixes ; pas de champ de longueur variable), pas de type « man ».

**[D]** Bilan : le modèle esp-ebus est un sous-ensemble « plat, 1 télégramme ↔ N champs à offset
fixe » adapté à un firmware embarqué sans fichiers volumineux. Pour notre PAC Saunier Duval, une
transposition mécanique de `08.hmu.tsp` vers `commands.json` est possible pour les lectures
simples, mais les messages à `@auth`, l'historique d'erreurs multi-télégrammes et les champs
variables demanderont un travail manuel ou une gestion hors firmware.

---

## 3. Exposition des valeurs (data_profile + fetchValues)

**[V]** Profils de données générés à la compile en table statique C++ par
`scripts/generate_data_profiles.py` (décrit dans `profiles/README.md:5-8`) — zéro allocation.
`findDataProfile` renvoie `nullptr` + warning si nom inconnu (`src/app/data_profile.cpp:11-24`) ;
indexation 1-based (`src/app/data_profile.cpp:27-40`).

**[V]** Décodage d'un champ : `Command::writeFieldValue` (`src/app/command.cpp:231-283`) →
`ebus::decode(dt, range, Endian::little, !raw)` ; sentinelle → JSON `null` ; numérique →
`roundDigits(raw / divider, digits)` ; HEX → chaîne hexadécimale ; sinon chaîne décodée.

**[V]** Format d'exposition HTTP : `CommandManager::fetchValues`
(`src/app/command_manager.cpp:513-602`) produit un tableau d'objets — une ligne par commande si
un seul champ, **une ligne par champ si plusieurs** (`name` = `cmd/field`) avec :
`key, name, field, value, unit, text (label d'enum via `writeFieldText`, `src/app/command.cpp:285-318`), age (s), write (bool), active (bool)`.

**[V]** Format d'exposition MQTT : voir §4. L'unité n'est **jamais** publiée dans le payload MQTT
des valeurs (elle l'est uniquement dans l'autodiscovery HA et l'API HTTP).

---

## 4. MQTT : topics réels, payloads, retain

### 4.1 Topics

**[V]** Root topic par défaut : `ebus/<unique_id>/` où `unique_id` = 6 chiffres hex de l'efuse
(`src/app/mqtt.cpp:135-139`, `src/system/device_identity.cpp:26-33`) ; configurable
(`rootTopic` en NVS, `src/app/mqtt.cpp:181-198`). Client id : `ebus-<unique_id>`
(`src/app/mqtt.cpp:136`).

| Topic (relatif au root) | Direction | Payload | Retain | Source |
|---|---|---|---|---|
| `available` (LWT) | pub | `{"value":"online"}` / `{"value":"offline"}` | **oui** (LWT QoS1 retain) | `src/app/mqtt.cpp:138-149`, `553-565` |
| `state` | pub, toutes les 10 s (`include/app/mqtt.hpp:209`) | JSON : `uptime, reset_code, version, build, heap{free,largest,min}, rssi, bus{error_rate, error_total, messages_active, messages_total}` | non | `src/app/mqtt.cpp:388-431` |
| `values/<name en minuscules>` (mode `json_multi`) | pub | JSON `{"<field>":v,…}` (clé `value` si un seul champ) | non | `src/app/mqtt.cpp:858-874`, `src/app/command.cpp:320-328` |
| `values/<field>` (mode `json_single`) | pub | JSON `{"value":v}` | non | `src/app/mqtt.cpp:883-900`, `include/app/mqtt_payload.hpp:5-13` |
| `values/<field>` (mode `plain`) | pub | texte brut (scalaire, `null` si indécodable) | non | `src/app/mqtt.cpp:865-868`, `890-893`, `src/app/command.cpp:330-352` |
| `request` (souscrit) | sub | JSON `{"id":"read"\|"write"\|"restart", "key":…, "value":…}` | — | `src/app/mqtt.cpp:536-544`, `651-787` |
| `set/<key>` (souscrit `set/#`) | sub | **texte brut** (nombre ou chaîne) | — | `src/app/mqtt.cpp:546-552`, `572-576`, `789-832` |
| `response` | pub | JSON `{"id":…, "status":…}` (accusé read/write) | non | `src/app/mqtt.cpp:698-794`, `906-920` |
| `errors` | pub | JSON de `ebus::ProtocolInfo` (trames en erreur) | non | `src/app/mqtt.cpp:459-468` |
| `response` (brut) | pub | JSON `{"id":…, "master":hex, "slave":hex}` (trames monitorées) | non | `src/app/mqtt.cpp:469-479` |

**[V]** Les valeurs ne sont publiées que sur changement (callback `data_updated_callback_`
déclenché par `updateData`, `src/app/command_manager.cpp:504-507`) et **sans retain**
(`src/app/mqtt.cpp:868-874, 889-900`). File sortante statique de `max_outgoing_queue_size_`
actions, drop-oldest si pleine (`src/app/mqtt.cpp:275-298`).

### 4.2 Comparaison avec ebusd (compatibilité attendue par notre projet)

**[V]** Référence ebusd : topic par défaut `ebusd/%circuit/%name` (PACKAGE `ebusd` + séparateur,
`src/lib/ebus/stringhelper.cpp:142-166` dans le dépôt ebusd) ; abonnements `…/<circuit>/<name>/{set,get,list}` (parsing de la direction après le dernier `/` :
`ebusd/src/ebusd/mqtthandler.cpp:560-578`) ; écritures en **texte brut** sur `/set`
(`mqtthandler.cpp:649-662` passe `data` tel quel à `readFromBus`) ; topics globaux
`ebusd/global/{running,version,signal,uptime,scan,updatecheck}` (`mqtthandler.cpp:509, 542-544,
671-695, 712-715`) ; JSON optionnel via `--mqttjson` (`mqtthandler.cpp:77-78, 256-259`) avec
`{"field":value,…}` (et `circuit/name/fields{}` en topic statique, `mqtthandler.cpp:1195-1230`).

**Écarts structurants [V]** :
1. **Préfixe** : `ebus/<uid>/…` vs `ebusd/…`. Pas de notion de `circuit` réel (le circuit est une
   convention de nommage dans `name`) ;
2. **Pas de `/get` ni `/list`** : la relecture se fait en publiant `{"id":"read","key":…}` sur
   `request` — sémantique complètement différente ; un client ebusd-like ne peut pas interroger
   une valeur ;
3. **Pas de `/set` au format ebusd** : `set/<key>` existe mais la clé est l'identifiant
   applicatif (`key`), pas `circuit/name`, et seuls 2 octets de valeur sont couverts (un seul
   champ, `field_idx = 0` implicite dans `handleWrite`/`handleDirectWrite`,
   `src/app/mqtt.cpp:710-745, 789-832`) ;
4. **Payloads** : `values/…` = `{"value":…}` ou texte brut, jamais
   `{"Champ":{"value":..,"unit":..}}` — l'unité et les métadonnées ne sont pas publiées ; pas
   d'horodatage ; pas de retain (ebusd : retain sur les topics globaux et, avec `--mqttretain`,
   sur tout) ;
5. **Topics globaux** : `available`/`state` remplacent `running`/`version`/`signal`/`uptime`/`scan`
   — même intention (LWT ≈ `running`), formats incompatibles (JSON multi-champs vs scalaires) ;
   pas d'équivalent `scan` ni `updatecheck` ;
6. **Pas d'intégration fichier ebusd** (`mqtt-integration.cfg`/`mqtt-hassio.cfg` de
   `ebusd/contrib/etc/ebusd/`) : les templates HA sont codés en dur dans `mqtt_ha.cpp`.

**Conclusion [D]** : **non, un esp-ebus INTERNAL n'est pas consommable par Home Assistant
« comme un ebusd »** au sens drop-in : aucun client supposant la convention ebusd
(`ebusd/<circuit>/<name>`, `/get`, `/set`, `/list`, JSON `{"champ":{"value","unit"}}`) ne
fonctionnera sans adaptateur. En revanche il est **directement consommable par HA nativement**
grâce à son propre autodiscovery MQTT (§5), et pour notre projet il faudra soit un shim
(adaptateur de topics), soit généraliser les attentes. Points à noter pour l'interopérabilité :
les écritures MQTT sont en texte brut (comme ebusd `/set`), et le mode `plain` donne des
scalaires comparables aux topics ebusd sans `--mqttjson`.

---

## 5. Autodiscovery Home Assistant

**[V]** Activation : `config.mqtt_ha.enabled` (NVS `haEnabled`, `include/config/app_config.hpp:77-80`,
`src/config/config_manager.cpp:374`). Déclenché : à la connexion MQTT (`OutgoingActionType::ha_connected`
différé hors de la tâche d'événements IDF, `src/app/mqtt.cpp:556-567, 597-610`), à l'IP STA
(`src/app/app.cpp:101-110`), après insertion/upload de commandes (`src/api/commands_api.cpp:300,
352, 362`).

**Device** **[V]** (`src/app/mqtt_ha.cpp:117-249`) : `identifiers = "ebus" + unique_id`
(`src/app/mqtt_ha.cpp:69-77`) ; infos complètes (name = `thingName` NVS, manufacturer,
model « esp-eBus Adapter », model_id, hw_version, sw_version, configuration_url = `http://<ip>/`)
uniquement sur les entités de diagnostic publiées avec `with_device_info`
(`src/app/app.cpp:151-155`, `src/app/mqtt_ha.cpp:163-176`). Les entités de commande ne répètent
que `identifiers` (`src/app/mqtt_ha.cpp:366-368`) — HA regroupe par `identifiers`.

**Entités** **[V]** (`src/app/mqtt_ha.cpp:253-446`) :
- Topic de découverte : `homeassistant/<component>/<device_identifiers>/<object_id>/config`
  avec `object_id = <key>_<name>_<field>` sanitisé (minuscules, `/` et espace → `_`,
  `src/app/mqtt_ha.cpp:280-302`), publié **retained** (`transport_.publish_stream(topic_buf, 0, true, …)`,
  `src/app/mqtt_ha.cpp:310-316, 440-446`) ; suppression = publication d'un payload vide
  (`src/app/mqtt_ha.cpp:306-309, 470-485`) ;
- `unique_id = ebus<uid>_<key>_<field_idx>` (`src/app/mqtt_ha.cpp:357-360`) ;
- `state_topic = <root>values/<name ou field>` (minuscules, `createStateTopic`,
  `src/app/mqtt_ha.cpp:323-341, 502-518`) + `value_template` adapté au payload mode
  (`{{value_json.value}}`, `{{value_json.<field>}}`, ou brut en mode `plain`,
  `src/app/mqtt_ha.cpp:271-278, 428-432`) ;
- `availability_topic` = will topic avec `availability_template {{value_json.value}}`
  (compatible avec le LWT JSON `{"value":"offline"}`, `src/app/mqtt_ha.cpp:362-364`) ;
- Composants par profil HA (`profiles/ha_profiles.json`, 28 profils) : `sensor` (device_class,
  state_class, unit du data profile, `src/app/mqtt_ha.cpp:405-412`), `number` (min/max du champ +
  step/mode du profil, command_template `{{value}}`, `src/app/mqtt_ha.cpp:413-421`),
  `switch`/`binary_sensor` (payload_on/off du profil), `select` (options + command_template
  Jinja généré par `createOptions` avec fallback `default_key`, `src/app/mqtt_ha.cpp:434-441,
  520-575`), `button` (Restart → `request` `{"id":"restart"}`) et 8 capteurs de diagnostic
  (uptime, heap, rssi, version, error rate…, `src/app/mqtt_ha.cpp:184-249`) ;
- Une entité par **champ** ayant `ha_profile` non vide (mapping `fields[i].ha_profile_idx`,
  `include/app/command.hpp:30-33`, `src/app/mqtt_ha.cpp:457-464`).

**[D]** La génération est entièrement statique et commandée par les profils : pas de scan de la
configuration ebusd, pas de templating ebusd (`mqtt-hassio.cfg`), et pas de notion de
« circuit » dans les noms d'entités autre que le pretty-print de `name`
(`formatPrettyName`, `src/app/mqtt_ha.cpp:34-53`).

---

## 6. Protection des écritures (set)

**[V]** **Aucune protection.** Inventaire des chemins d'écriture sur le bus :
1. MQTT `request {"id":"write"}` → `Mqtt::handleWrite` (`src/app/mqtt.cpp:680-787`) ;
2. MQTT `set/<key>` (texte brut) → `Mqtt::handleDirectWrite` (`src/app/mqtt.cpp:789-832`) ;
3. HTTP POST `/api/v1/app/values/write` (`src/api/values_api.cpp:53-101`) ;
4. Règles cron → `Cron::tick` → `enqueue(priority::send)` (`src/app/cron.cpp:485-541`) ;
5. HTTP `/api/v1/app/commands/*` (insert/upload/wipe — modifications de config, pas du bus) et
   `/api/v1/app/config` (`src/api/commands_api.cpp:86-370`, `src/config/config_manager.cpp:393-449`).

- **[V]** Il n'existe **ni authentification HTTP** (aucun `Authorization`, Basic Auth ou token
  dans `src/network/http.cpp` / `http_utils.cpp`), **ni mot de passe MQTT appliqué côté
  firmware comme garde-fou** (les credentials MQTT servent uniquement au broker), **ni mode
  lecture seule applicatif** : la seule « lecture seule » du système est le port TCP 3334 de la
  lib ebus (protocol ebusd read-only, `src/app/app.cpp:205,244`, `src/bridge/client.cpp:35,39`),
  qui ne concerne pas MQTT/HTTP/cron ;
- **[V]** Garde-fous existants : validation stricte de la valeur (parse numérique strict
  `toNumStrict`, bornes `min`/`max` du profil ou override, `src/app/command.cpp:419-478`,
  `src/app/mqtt.cpp:710-730`) et format d'écriture validé (`buildWriteSequence` retourne vide →
  refus, `src/app/mqtt.cpp:733-741`) ;
- **[V]** Le bus lui-même peut répondre (`runtime_config.system_response`, identification
  07h/04h, `src/app/app.cpp:286-314`) mais il n'initie pas d'écritures.

**[D]** Implication pour notre règle « démarrage en lecture seule » : si nous réutilisons cette
architecture, il faudra ajouter une porte applicative (flag de config + refus dans
`handleWrite`/`handleDirectWrite`/`handleValuesWrite`/`Cron::tick`, voire priorité d'envoi
désactivée dans le contrôleur) car rien ne distingue un firmware « observer » d'un firmware
« actif » : le simple fait d'avoir un `write_cmd` dans `commands.json` rend le système scriptible
en écriture par MQTT/HTTP/cron dès le boot.

---

## 7. Configuration runtime (`src/config/`)

**[V]** Deux stockages distincts :
- **NVS** (namespace `esp-ebus`) pour la configuration applicative : WiFi, SNTP, PWM, bus
  (adresse, window_us, system_inquiry/response, scan_on_startup), MQTT (server/user/pass,
  root_topic, payload_mode), mqtt_ha (enabled, thing_name), headers HTTP
  (`include/config/app_config.hpp:12-93`, `src/config/config_manager.cpp:20-31, 331-393`) ;
- **LittleFS** (partition `littlefs` @0x3D0000, 128 Ko, `min_spiffs.csv:7`) pour
  `commands.json` (`src/app/command_manager.cpp:29-32`) et `cron.json`
  (`src/app/cron.cpp:34-38`) ; montage avec `format_if_mount_failed = true`
  (`src/app/command_manager.cpp:60-80`).

**[V]** Hot-reload : **partiel et incohérent selon les composants**.
- `App::applyFlatConfigJson` (POST `/api/v1/app/config`) **valide, persiste en NVS, mais ne
  swappe pas le snapshot live** : « No live swap: the UI contract is restart-to-apply »
  (`src/app/app.cpp:438-466`) ; l'écart staged/live est exposé via GET
  `/api/v1/app/config/drift` (`src/config/config_manager.cpp:280-308`). Certaines modifications
  déclenchent quand même des effets immédiats par side-effect (ex. MQTT restart via
  `Mqtt::change()` dans le réseau, non vérifié en détail) — [D] à confirmer côté `network_api` ;
- **Commandes** : `insert`, `upload`, `load`, `save`, `wipe` sont appliqués à chaud — le
  callback `command_changed_callback_` réenregistre les poll items et republie l'autodiscovery
  HA immédiatement (`src/app/app.cpp:353-399`, `src/api/commands_api.cpp:300,352,362,369`) ;
- **Cron** : `POST /api/v1/app/cron` remplace et sauvegarde les règles à chaud
  (`Cron::replaceRules`, `src/app/cron.cpp:393-419`, `src/api/cron_api.cpp:26-30`) ;
- Migration de schéma one-shot : un fichier legacy `write_type` est accepté puis réécrit au
  premier chargement (`src/app/command_manager.cpp:183-202, 757-790`).

**[V]** Sécurité d'écriture : écriture temporaire + `rename` + vérification octets pour
`commands.json` (`src/app/command_manager.cpp:240-266`) ; mots de passe jamais resservis via
l'API (rule « keep on empty », `src/config/config_manager.cpp:157-163, 411-419`).

---

## 8. API HTTP (résumé)

**[V]** Endpoints (`src/api/*.cpp`, `doc/commands.md`) :
- Santé/diag : `/api/v1/health`, `/metrics` (+`/reset`, `/breaker/reset`), `/system{,/heap,/tasks}`,
  `/app/logs`, `/app/tap` (`src/api/status_api.cpp:33-35`, `metrics_api.cpp:22-25`,
  `system_api.cpp:41-43`, `logs_api.cpp:31-36`) ;
- Bus : `/devices{,/scan,/scan/full}` (`src/api/devices_api.cpp:22-25`) ;
- Valeurs : `/api/v1/app/values` (GET, JSON détaillé §3), `/values/read` (POST, force un poll via
  `setLast(0)`, `src/api/values_api.cpp:104-135`), `/values/write` (POST, écriture immédiate) ;
- Commandes : `/api/v1/app/commands{,/evaluate,/insert,/upload,/remove,/load,/save,/wipe}`
  (`src/api/commands_api.cpp:86-96`) — `evaluate` valide sans appliquer ;
- Cron : `/api/v1/app/cron{,/load,/evaluate}` (`src/api/cron_api.cpp:26-30`) ;
- Config : `/api/v1/app/config{,/reset,/drift}` (`src/config/config_manager.cpp:426-432`) ;
- OTA : `/api/v1/upgrade/upload` (`doc/commands.md:15-19`), redémarrage `/restart`.

---

## 9. Synthèse des risques pour notre firmware (PAC Saunier Duval / dialecte Vaillant 0xB5)

1. **[D]** Modèle de commandes trop plat pour couvrir directement 08.hmu.tsp (auth, erreurs,
   cycles, messages multi-parties) — nécessaire de garder une étape de génération ou un
   sous-équivalent CSV/TypeSpec.
2. **[D]** MQTT non compatible ebusd : prévoir un shim de topics ou définir notre propre
   convention dès maintenant ; le mode `plain` + `values/<field>` est le plus proche d'ebusd.
3. **[V]** Pas de lecture seule : ajouter un flag bloquant d'écriture si on reprend ces flux.
4. **[V]** Valeurs non retenues (`retain=false`) : un client qui se connecte après doit attendre
   le prochain cycle de poll ; prévoir un retain ou un `request`/`list` équivalent.
5. **[V]** Port MQTT 1883 codé en dur (`src/app/app.cpp:128`) — limite pour un broker non standard.
6. **[D]** La qualité d'ingénierie (atomique LittleFS, files statiques, parsing strict,
   découverte idempotente) est un bon gabarit pour notre couche application.

---

## 10. Registre vérifié / déduit

| Affirmation | Statut | Source |
|---|---|---|
| Format commande JSON (champs, types, max 13 champs en INTERNAL) | V | `src/app/command.cpp:538-655`, `platformio.ini:74` |
| Écriture simple/weishaupt + CRC interne 0x5c | V | `src/app/command.cpp:18-87` |
| Persistence `/littlefs/commands.json` tabulaire + rename atomique | V | `src/app/command_manager.cpp:31-32, 240-311` |
| Comparaison avec CSV ebusd (`broadcast.csv`) et TypeSpec (`08.hmu.tsp`) : manques `class`, `r/w/u`, `@auth`, cycles/erreurs, templates, multi-part | V (côté ebusd) / D (conclusion) | `ebusd/contrib/etc/ebusd/broadcast.csv:1`, `ebusd-configuration/src/vaillant/08.hmu.tsp:790,1615` |
| Topics MQTT `ebus/<uid>/…`, payload modes, LWT JSON, retain seulement sur `available` + discovery | V | `src/app/mqtt.cpp:135-149, 536-576, 835-905`, `src/app/mqtt_ha.cpp:298-316` |
| Incompatibilité avec les topics ebusd (`/get`,`/set`,`/list`, `global/*`) | V (écart) | `ebusd/src/ebusd/mqtthandler.cpp:509-544, 560-578`, `stringhelper.cpp:142-166` |
| Autodiscovery HA : topics `homeassistant/…/config`, device par `identifiers`, entités par profil HA | V | `src/app/mqtt_ha.cpp:117-500`, `profiles/ha_profiles.json` |
| Aucune auth HTTP ni read-only applicatif ; writes ouverts MQTT/HTTP/cron | V | absence constatée dans `src/network/http*.cpp`, `src/app/mqtt.cpp`, `src/api/values_api.cpp`, `src/app/cron.cpp` |
| Config en NVS, restart-to-apply, drift endpoint, commandes/cron à chaud | V | `src/app/app.cpp:438-466`, `src/config/config_manager.cpp:280-308` |
| Hot-reload MQTT côté réseau sans reboot | D (non vérifié en détail, hors périmètre app/) | — |
