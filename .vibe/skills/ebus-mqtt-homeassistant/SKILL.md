---
name: ebus-mqtt-homeassistant
description: Charge ce skill pour définir ou vérifier les topics MQTT et payloads que le firmware ESP32 doit publier/souscrire pour être compatible ebusd et s'intégrer à Home Assistant (découverte MQTT, disponibilité, retain, écritures). Source : ebusd/src/ebusd/mqtthandler.cpp et contrib/etc/ebusd/mqtt-hassio.cfg.
---

# Interface MQTT compatible ebusd ↔ Home Assistant

Sources : `ebusd/src/ebusd/mqtthandler.{h,cpp}` (toute la logique de topics/payloads),
`ebusd/src/ebusd/datahandler.{h,cpp}`, `ebusd/contrib/etc/ebusd/mqtt-hassio.cfg`.
Version de référence : ebusd 26.1.

## 1. Structure des topics

Template par défaut : `ebusd/%circuit/%name` (circuit en minuscules, nom tel que défini
dans la config, ex. `hmu/SetMode`).

| Topic | Rôle | Payload |
|---|---|---|
| `ebusd/<circuit>/<name>` | valeur (mise à jour) ; aussi déclencheur de lecture | valeur ou JSON ; payload `?N` = lecture avec priorité N |
| `ebusd/<circuit>/<name>/get` | demande de lecture | éventuellement `?prio` |
| `ebusd/<circuit>/<name>/set` | écriture | **texte brut uniquement**, champs séparés par `;` |
| `ebusd/<circuit>/<name>/list` | republication en masse | jokers `*` tolérés dans circuit/name |
| `ebusd/global/<name>` | statut global | voir §4 |
| `ebusd/scan.<hh>/` | ident d'un esclave (MF/ID/SW/HW) | décodé |

Le firmware doit souscrire `ebusd/#` et router sur le dernier segment
(`set`, `get`, `list`) comme le fait `notifyMqttTopic` (`mqtthandler.cpp:554-666`).

## 2. Formats de payload

- **Brut** (défaut) : valeurs séparées par `;`, ex. `21.5` ou `on;50`.
- **JSON complet** (`--mqttjson`, requis par la config HA) :
  `{"Field":{"value":21.5,"unit":"°C","comment":"…"}}` — clé = nom du champ si unique
  dans le message, sinon l'index `"0"`, `"1"`…
- **JSON court** (`--mqttjson=short`) : `{"0":21.5}` — la config HA fournie ne le
  supporte pas (son `value_template` lit `value_json["<Field>"].value`).
- Les énumérations se publient sous forme de **texte** (`on`, `auto`), pas du code numérique.
- Unités et commentaires : attributs `unit`/`comment` de la définition (`data.cpp:149-183`).

## 3. Écritures (`/set`)

- Payload **toujours en texte brut, jamais en JSON** : les valeurs sont tokenisées sur
  `;` dans l'ordre des champs (`data.cpp:908-935`).
  - nombres : décimal (le diviseur de la définition est appliqué) ;
  - listes de valeurs : le **texte** de l'entrée (`on`, `auto`, `heat`) ou sa valeur numérique ;
  - `-` = valeur nulle/remplacement pour les champs non requis.
- Après une écriture réussie, la nouvelle valeur est publiée sur le topic de données
  (`mqtthandler.cpp:656-665`) → le firmware doit faire pareil (retour d'état automatique).
- Exemple : consigne ECS via `hmu/SetMode` → publier sur `ebusd/hmu/SetMode/set` un
  payload `;`-séparé couvrant tous les champs du message (voir skill `saunier-duval-pac`).

## 4. Topics globaux (avec flags de retain)

| Topic | Payload | Retain | Particularité |
|---|---|---|---|
| `ebusd/global/running` | `true`/`false` | oui | **Last Will = `false`** à l'enregistrement |
| `ebusd/global/version` | `"ebusd 26.1"` | oui | à la connexion |
| `ebusd/global/signal` | `true`/`false` (signal eBUS) | oui | re-vérifié toutes les 15 s |
| `ebusd/global/uptime` | secondes | seulement si retain global | toutes les 15 s |
| `ebusd/global/scan` | `running`/`finished`/`OK` | oui | clear (payload vide) à l'arrêt |
| `ebusd/scan.<hh>/` | ident décodé | non (sauf retain global) | à réception de l'ident |

Les mises à jour de valeurs ne sont **pas** retained par défaut, QoS 0. Une valeur
inconnue se publie en payload vide. Événements de publication : messages polled à
chaque cycle, messages passifs à chaque occurrence (option `--mqttchanges` : seulement
sur changement), publication immédiate après un `get`/`set` MQTT.

## 5. Découverte Home Assistant

Support natif via le fichier d'intégration `contrib/etc/ebusd/mqtt-hassio.cfg`
(activé par `--mqttint`, avec `--mqttjson`). À répliquer si le firmware publie lui-même
la découverte :

- Topic : `homeassistant/<component>/<TOPIC>_<FIELD>/config`, où `<TOPIC>`/`<FIELD>` =
  forme majuscule normalisée du topic/field (tout non alphanumérique → `_`).
  `<component>` ∈ sensor, binary_sensor, number, switch, select, text, update.
- Payload type :
  ```json
  {
    "unique_id": "<TOPIC>_<FIELD>",
    "name": "<name> <field>",
    "device": {"identifiers":"ebusd_<circuit>","manufacturer":"ebusd.eu",
               "name":"ebusd <circuit>","via_device":"ebusd","suggested_area":"Heating"},
    "state_topic": "<topic>",
    "value_template": "{{value_json[\"<Field>\"].value}}"
  }
  ```
- `number` ajoute : `command_topic: "<topic>/set"`, `min`, `max`, `step`, unité.
- `switch`/`binary_sensor` : `payload_on`/`payload_off` = `on`/`off` ou `yes`/`no`.
- `select` : `options` = tableau JSON des textes de la liste de valeurs du champ.
- Les configs de découverte ne sont **pas** retained par défaut ; elles sont
  republiées quand HA publie `homeassistant/status` = `online` (à souscrire).
- Filtres par défaut de la config HA : messages vus ≥ 5 fois (et poll priorité 5
  posée automatiquement), direction r|u (lecture seule), pas de champ string simple.
  Les écritures sont exclues par défaut (`filter-direction`), à activer explicitement.

## 6. Checklist firmware

- [ ] Publier `ebusd/<circuit>/<name>` en JSON complet, QoS 0, non retained.
- [ ] Souscrire `ebusd/#` ; gérer `/set` (texte brut, `;`), `?N` sur topic de données,
      `/list` avec jokers.
- [ ] `ebusd/global/running` avec LWT `false`, `version`, `signal`, `uptime`, `scan`
      avec les flags de retain du §4.
- [ ] Découverte HA : conformer au §5 + réaction à `homeassistant/status`=`online`.
- [ ] Après chaque `set` réussi : publier la valeur résultante sur le topic de données.
