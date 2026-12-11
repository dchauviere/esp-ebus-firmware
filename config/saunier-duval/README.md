# Saunier Duval — pompe à chaleur (groupe Vaillant, fabricant 0xB5)

`pac.json` décrit les 18 commandes de **lecture** de l'installation PAC décrite dans
`docs/configuration-installation-pac.md` (dépôt racine). Le fichier suit le format
compact une-commande-par-ligne des autres dossiers de `config/`.

L'installation est composée d'une HMU (contrôleur PAC, adresses 0x03/0x08), d'un
régulateur mural miPro B7S00 / VRC 700 (0x10/0x15), d'un module hydraulique VR_70
(0x52), d'un VWZIO (0x71/0x76) et d'une unité extérieure FMU (0xE8). Voir la
topologie complète dans `docs/observations-bus-pac-2025-12-10.md` (§2).

## Table des commandes

| Clé | Message | Source | Profil(s) | Mise à jour |
|---|---|---|---|---|
| `01` | `HMU/Status01` | `B5 11 01 01`, esclave HMU | `data1c_celsius`, `uint8_celsius`, `uint8` | passive |
| `02` | `HMU/State` | `B5 11 01 07`, esclave HMU | `uint8_percent`, `uint16_kwh`, `uint8` | passive |
| `03` | `HMU/StateCompressor` | `B5 11 01 00`, esclave HMU | `data2c_celsius`, `uint8` | passive |
| `04` | `Broadcast/Outsidetemp` | `B5 16 03 01`, broadcast | `data2b_celsius` | passive |
| `05` | `FMU/FanRpm` | `B5 12 06 0b`, esclave FMU | `uint16_rpm` | passive |
| `06` | `VR70/SensorData` | `B5 23 01 03`, esclave VR_70 | `data2c_celsius` | passive |
| `07` | `HMU/CurrentElectricPower` | registre `B5 09 03 29 18 0b` | `int16_percent` | 60 s |
| `08`–`09` | `Mipro/Zone{1,2}/OpMode` | `B5 24 06 02 00 03 0Z 06 00` | `uint8` | 60 s |
| `10`–`11` | `Mipro/Zone{1,2}/ValveStatus` | `B5 24 06 02 00 03 0Z 12 00` | `uint8` | 60 s |
| `12`–`13` | `Mipro/Zone{1,2}/RoomTempDesired` | `B5 24 06 02 00 03 0Z 14 00` | `exp_celsius` | 60 s |
| `14`–`15` | `Mipro/Zone{1,2}/RoomTemp` | `B5 24 06 02 00 03 0Z 0f 00` | `exp_celsius` | 60 s |
| `16` | `Mipro/Hc1ActualFlowTempDesired` | `B5 24 06 02 00 02 00 07 00` | `exp_celsius` | 60 s |
| `17` | `VR70/Mc2Operation` | `B5 23 04 02`, maître→maître | `uint8`, `data1c_celsius` | passive |
| `18` | `VR70/SetActorState` | `B5 23 08`, maître→maître | `uint8` | passive |

`Z` vaut 0 pour la zone 1 (radiateurs, sous-sol) et 1 pour la zone 2 (plafonds
chauffants, rez-de-chaussée, circuit mixé MC2 du VR_70).

## Le profil `exp_celsius`

Les consignes et températures d'ambiance du miPro (`Z*RoomTempDesired`,
`Z*RoomTemp`, `Hc1ActualFlowTempDesired`) utilisent le type `tempv` de la famille
Vaillant : le format **EXP** d'ebusd (DPT-9), 16 bits little-endian — mantisse
11 bits signée, exposant 4 bits, valeur = 0,01 · m · 2ᵉ, sentinelle 0x7fff =
valeur invalide. Ce format n'était pas décodable par les profils compilés de
l'INTERNAL : ces cinq commandes étaient exposées en brut (`hex2`, champs
`value_exp_raw`).

Le type `DataType::exp` a été ajouté à la bibliothèque `ebus-lib` (branche
`saunier_duval`), validé contre les 16 vecteurs de
`ebusd/src/lib/ebus/test/test_data.cpp` (bornes ±0,01, ±1, ±670 k, null,
hors plage) et les round-trips des consignes réelles (21,5 / 22,0 / 36,5 °C).
Le profil `exp_celsius` (unité °C, plage −50 à 180 °C, 1 décimale) est déclaré
dans `profiles/data_profiles.json`.

Dans les réponses `B5 24`, les 4 premiers octets esclaves répètent le préfixe de
requête ; la valeur EXP est en **position 5** (1-based, cf.
`docs/configuration-installation-pac.md`, notes techniques).

## Lecture seule — limites

- Toutes les commandes ont `write_cmd` vide : le firmware v1 n'écrit rien sur le
  bus. Les écritures de consigne suivront la stratégie « voie B » (écriture à
  l'adresse 0x15, le miPro restant le seul émetteur de SetMode), cf.
  `docs/strategie-pilotage-ha-conflits.md`.
- Les commandes `Mipro/*` (clés 08–16) n'ont **jamais été capturées** sur ce bus
  (le grab du 2025-12-11 ne contient aucun `B5 24`) : les positions et le type
  EXP reposent sur `15.700.tsp` et sur l'analogue prouvé du registre
  `B5 09 03 29 18 0b`. À confronter au miPro dès la première mise sous tension,
  en lecture seule.
- `07` (`power_w`) : `int16_percent` décode le registre brut en W (observé
  1074 W). Le profil « watt » dédié reste à créer si une échelle différente
  apparaît lors des captures dirigées.

## Chargement

```sh
curl -f -X POST -H 'Content-Type: application/json' \
  --data-binary @config/saunier-duval/pac.json \
  "http://192.168.x.x/api/v1/app/commands/upload"
```

Le fichier utilise 18 des 64 commandes, au maximum 4 champs par commande, et ses
clés, noms et noms de champs occupent environ 700 des 2048 octets du pool de
chaînes. L'upload fusionne par clé : il ne supprime pas les commandes
précédemment chargées qui ne sont pas dans ce fichier.

## Exemple de lecture MQTT

Le firmware publie les valeurs décodées sur `<root>values/<nom-de-commande>`, où
`<root>` vaut par défaut `ebus/<device-id>/` (client `ebus-<device-id>`, LWT sur
`<root>available`) et reste configurable via la clé `rootTopic` de l'interface web.
Le nom de commande est celui de `pac.json`, en minuscules (les `/` du nom sont
conservés). Le payload est un objet JSON plat, une entrée par champ, valeurs
décodées (unité et décimales issus du profil, mais **sans** l'unité dans le
payload — l'unité est portée par l'entité découverte HA) :

```
ebus/<device-id>/values/mipro/zone1/roomtempdesired  {"value":21.5}
ebus/<device-id>/values/hmu/status01  {"flowtemp":55.0,"returntemp":48.5,"hwctemp":48.9,"pumpstate":100}
```

(champ unique → clé forcée à `value`, cf. `src/app/command.cpp:322-324` ;
commandes multi-champs → clés = noms des champs de `pac.json`)

Les topics ne sont pas retenus (`retain` = 0 pour les valeurs) ; seules les
configurations de découverte Home Assistant le sont. À noter : ce format n'est pas
celui d'ebusd (`ebusd/<circuit>/<name>` + `{"Champ":{"value":..,"unit":..}}`) —
c'est assumé, seul le pilotage depuis HA compte (cf. fact 4 de `AGENTS.md`).
