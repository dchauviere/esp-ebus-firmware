# Saunier Duval — pompe à chaleur (groupe Vaillant, fabricant 0xB5)

`pac.json` décrit les 30 commandes de **lecture** de l'installation PAC décrite dans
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
| `02` | `HMU/State` | `B5 11 01 07`, esclave HMU | `uint8_percent`, `uint16_kwh_div10`, `uint8` | passive |
| `03` | `HMU/StateCompressor` | `B5 11 01 00`, esclave HMU | `data2c_celsius`, `uint8` | passive |
| `04` | `Broadcast/Outsidetemp` | `B5 16 03 01`, broadcast | `data2b_celsius` | passive |
| `05` | `FMU/FanRpm` | `B5 12 06 0b`, esclave FMU | `uint16_rpm` | passive |
| `06` | `VR70/SensorData` | `B5 23 01 03`, esclave VR_70 | `data2c_celsius` | passive |
| `07` | `HMU/CurrentElectricPower` | registre `B5 09 03 29 18 0b` | `int16_w` | 60 s |
| `08`–`09` | `Mipro/Zone{1,2}/OpMode` | `B5 24 06 02 00 03 0Z 06 00` | `uint16` (UIN 16 bits) | 60 s |
| `10`–`11` | `Mipro/Zone{1,2}/ValveStatus` | `B5 24 06 02 00 03 0Z 12 00` | `uint8` | 60 s |
| `12`–`13` | `Mipro/Zone{1,2}/RoomTempDesired` | `B5 24 06 02 00 03 0Z 14 00` | `float32_celsius` | 60 s |
| `14`–`15` | `Mipro/Zone{1,2}/RoomTemp` | `B5 24 06 02 00 03 0Z 0f 00` | `float32_celsius` | 60 s |
| `16` | `Mipro/Hc1ActualFlowTempDesired` | `B5 24 06 02 00 02 00 07 00` | `float32_celsius` | 60 s |
| `17` | `VR70/Mc2Operation` | `B5 23 04 02`, maître→maître | `uint8`, `data1c_celsius` | passive |
| `18` | `VR70/SetActorState` | `B5 23 08`, maître→maître | `uint8` | passive |
| `19` | `HMU/TargetFlowTemp` | live monitor `B5 1A 04 · 05 FF 32 1F` | `data2c_celsius` | 60 s |
| `20` | `HMU/CurrentConsumedPower` | live monitor `B5 1A 04 · 05 FF 32 24` | `int8_kw_div10` | 60 s |
| `21` | `HMU/CurrentYieldPower` | live monitor `B5 1A 04 · 05 FF 32 23` | `int8_kw_div10` | 60 s |
| `22` | `HMU/CurrentCompressorUtil` | live monitor `B5 1A 04 · 05 FF 32 25` | `int8_percent` | 60 s |
| `23` | `HMU/SourceTempInput` | live monitor `B5 1A 04 · 05 FF 32 22` | `data2c_celsius` | 60 s |
| `24` | `HMU/SourceTempOutput` | live monitor `B5 1A 04 · 05 FF 32 27` | `data2c_celsius` | 60 s |
| `25` | `HMU/CompressorHours` | live monitor `B5 1A 04 · 05 FF 34 00` | `uint16_hour` | 300 s |
| `26` | `HMU/CompressorStarts` | live monitor `B5 1A 04 · 05 FF 34 01` | `uint16` | 300 s |
| `27`/`28` | `Mipro/Zone1/Name` + `Name2` (append) | `B5 24 06 02 00 03 0Z 1P 00` | `char5` | 300 s |
| `29`/`30` | `Mipro/Zone2/Name` + `Name2` (append) | `B5 24 06 02 00 03 0Z 1P 00` | `char5` | 300 s |

`Z` vaut 0 pour la zone 1 (radiateurs, sous-sol) et 1 pour la zone 2 (plafonds
chauffants, rez-de-chaussée, circuit mixé MC2 du VR_70).

## Les températures du miPro : `float32_celsius` (clés 12–16)

Les températures et consignes d'ambiance du miPro (`Z*RoomTempDesired`,
`Z*RoomTemp`, `Hc1ActualFlowTempDesired`) sont des **float IEEE 32 bits
little-endian** en position 5 des réponses `B5 24 06` — **pas** des EXP (DPT-9).
Captures du 2025-12-14 (broadcast `ff 15 b5 24 …`, CRC validés) :

| Trame esclave (après ACK) | Champ | float32 LE | Valeur |
|---|---|---|---|
| `08 01 03 0f 00 00 80 af 41` | Zone1/RoomTemp | `00 80 ae 41` | 21,8 °C |
| `08 01 03 0f 00 00 80 af 41` | Zone2/RoomTemp | `00 80 af 41` | 21,9 °C |
| `08 03 03 14 00 00 00 b0 41` | Zone{1,2}/RoomTempDesired | `00 00 b0 41` | 22,0 °C |
| `08 01 02 07 00 00 00 00 00` | Hc1ActualFlowTempDesired | `00 00 00 00` | 0,0 °C (off) |

La lecture initiale en `exp_celsius` (2 octets en position 5) tombait sur
`00 80` = 0x8000, interprété −20,48 °C — la moitié basse du float32, pas une
valeur du bus. Le profil `float32_celsius` (unité °C, plage −50 à 180 °C,
1 décimale) est déclaré dans `profiles/data_profiles_user.json`. Le type
EXP/DPT-9 n'est pas implémenté dans `ebus-lib` (branche `saunier_duval`) :
cette première piste a été abandonnée et le type retiré du fork ; si un
champ `tempv` devait être lu un jour, il faudra le réintroduire en le
validant contre les vecteurs `test_data.cpp` d'ebusd.

Ces commandes sont mises à jour **passivement** : le miPro diffuse ses
`B5 24 06 …` en broadcast (QQ=ff) toutes les ~2 min ; aucune trame `B5 24`
adressée (poll) n'existe sur ce bus.

## Les noms de zones du miPro : `char5` (clés 27–30, option `append`)

Le libellé d'une zone, saisi au miPro, est stocké en deux registres de 5
caractères ASCII : `Z*Name1` (registre `17 00`) et `Z*Name2` (registre
`18 00`), définis dans `ebusd-configuration/src/vaillant/15.b7s.tsp`
(`Z1Name1`/`Z1Name2` :1150/:1158, `Z2Name1`/`Z2Name2` :1322/:1330 ; type
`zname` = `STR` 5 caractères, `_templates.tsp:501`). Le libellé complet est la
concaténation `Name1 + Name2` (≤ 10 caractères) ; le profil `char5` décode en
chaîne (0x00 termine la chaîne, `ebus-lib/src/ebus/models/data_types.cpp:899`
`renderEbusString`) sans couper les espaces de padding.

La concaténation est **déclarée dans ce fichier** par l'option `"append"` du
champ principal : les clés `27`/`29` (`Mipro/Zone{1,2}/Name`, champ `name`)
portent `"append":"28:name2"` / `"append":"30:name2"` — la valeur texte du
champ `name2` de la commande 28/30 est collée à la fin au moment de la
publication (`Command::writeFieldValue` → `appendCompanionValue`,
`src/app/command.cpp` ; CHARn uniquement, garde anti-cycle, compagnon absent
ou sans valeur = rien à coller). Les clés `28`/`30` (`Mipro/Zone{1,2}/Name2`)
restent pollées (elles alimentent l'append) mais n'ont pas de profil HA
(`"ha_profile":""`) : **une seule entité MQTT/HA par zone** (`Mipro Zone{1,2}
Name`), la vue debug `/api/v1/app/values` listant toujours les 30 commandes.
Côté HA, `PAC zone {1,2} libellé` lit directement ce capteur unique.

Ces commandes sont lues **activement** (poll toutes les 300 s) : contrairement
aux registres d'état des zones, aucune diffusion passive des registres 16–18
n'a été observée à ce jour. Découverte HA via le profil `sensor_text`
(`profiles/ha_profiles_user.json`) : sensor sans `device_class` ni
`state_class`, requis pour un état non numérique. Les registres `Z*Shortname`
(`16 00`, 6 caractères, « Kurzbezeichnung ») existent aussi dans le `.tsp` mais
ne sont pas exposés.

Particularité de décodage (validée sur le bus le 2025-12-15) : le miPro répond
par une chaîne ASCII **terminée par NUL et dimensionnée au texte réel**, plus
courte que les 5 octets déclarés — capture `ff15b52406020003001700 /
080303170052414400`, soit « RAD\0 » sur 4 octets. Le décodage à taille fixe de
`ebus::decode` rejetait cette trame ; `Command::writeFieldValue`
(`src/app/command.cpp`) complète désormais par des NUL les données plus courtes
que la taille déclarée pour les champs `CHARn` uniquement (les champs numériques
tronqués restent `null`). Test de régression : `command_tests.cpp`
(« decodes short NUL-terminated CHARn data »).

## La famille live monitor (clés 19–26)

Les clés 19–24 lisent la famille `B5 1A 04 · 05 FF 32 <ext>` et les clés 25–26 la
famille `B5 1A 04 · 05 FF 34 <ext>` du HMU (fabricant 0xB5, SB 0x1A, NN=0x04,
données maître `05 FF 32 <ext>`) : `08.hmu.tsp:31` (`@base(MF, 0x1a, 0x5,
0xff, 0x32)`) et `08.hmu.tsp:256` (`@base(MF, 0x1a, 0x5, 0xff, 0x34)`),
génération SW 0305 / HW 8802 (pas la variante HW5103, cf.
`docs/observations-bus-pac-2025-12-10.md` §1). Dans les réponses, les 3 premiers
octets esclaves sont ignorés (`ign: IGN` avec `@maxLength(3)`,
`08.hmu.tsp:32-34`) : la valeur est en **position 4**.

⚠️ Les read_cmd initiales (`08b51a05ff32…`) étaient **mal formées** : NN=0x05
avec 3 octets de données au lieu de NN=0x04 avec 4 (`05 ff 32 <ext>`) — le
firmware rejetait le télégramme (« sequence is too short ») et le HMU ne
répondait jamais. Corrigé le 2025-12-14.

Sur le bus réel, le VWZIO (QQ=0x71) interroge le HMU avec une famille voisine
`05 <param> 32 <sub>` (params observés 36, 37, 39, 3a, 61, 64, 65) ; la valeur
`2a 02` (554, soit 55,4 kWh en div 10 — identique à `energy_total`) y apparaît
pour les params 36/39/64. Si la famille `FF 32` ne répond pas après correctif,
c'est cette famille `05 <param> 32 <sub>` qu'il faudra cartographier.

Types sourcés du CSV archivé vérifié par la communauté
(`ebusd-configuration/archived/en/vaillant/08.hmu.csv`, base `B51A 05FF32` / `05FF34`) :

| Clé | Champ | Type ebusd | Profil firmware |
|---|---|---|---|
| 19 | TargetFlowTemp | `temp` (= D2C, ÷256) | `data2c_celsius` |
| 20 | CurrentConsumedPower | `D1B`, div 10, kW | `int8_kw_div10` |
| 21 | CurrentYieldPower | `D1B`, div 10, kW | `int8_kw_div10` |
| 22 | CurrentCompressorUtil | `D1B`, div 1, % | `int8_percent` (nouveau) |
| 23 | SourceTempInput | `temp` (= D2C, ÷256) | `data2c_celsius` |
| 24 | SourceTempOutput | `temp` (= D2C, ÷256) | `data2c_celsius` |
| 25 | CompressorHours | `UIN`, h | `uint16_hour` |
| 26 | CompressorStarts | `UIN` | `uint16` |

Limites connues, à valider à la première mise sous tension (lecture seule) :

**Validation du 2025-12-14 (après correction NN=04 + reflash, PAC en marche) :**

| Clé | Résultat |
|---|---|
| 19 TargetFlowTemp | ✓ 47,5 °C |
| 20 CurrentConsumedPower | ✓ 2 kW (cohérent avec 2220 W de la clé 07) |
| 21 CurrentYieldPower | ✓ 3 kW |
| 22 CurrentCompressorUtil | ✓ 24–42 % |
| 23 SourceTempInput | ✗ réponse `02 ff 01` (« not working », cf. `08.hmu.tsp:189` : même motif pour `@ext(0x4d)`) — non supporté par cette HW/SW via `FF 32` |
| 24 SourceTempOutput | ✗ idem |
| 25 CompressorHours | ✓ 17946 h |
| 26 CompressorStarts | ✓ 45017 (≈ 24 min de marche moyenne par démarrage, cohérent) |

Pour les températures de source (clés 23–24), chercher côté famille
`05 <param> 32 <sub>` polluée par le VWZIO (params 36/37/39/3a/61/64/65
observés) ou via les capteurs du `B5 23 01 03` du VR_70 (S5/S6, clé 06).

Autres limites :

- Les exemples `@Ebus.example` du `.tsp` pour `CurrentCompressorUtil` (22 % / 52 %)
  sont **incohérents avec tous les types plausibles** (`08.hmu.tsp:192-193` :
  la réponse `0aff083867 01…` ne décode ni en D1B, ni en D2C, ni en EXP vers 22 %) ;
  le CSV archivé (`D1B`, div 1) est retenu, mais une valeur > 100 % ou aberrante sur
  le bus réel signalera un layout différent à corriger.
- Le préfixe `FF 34` de la famille heures est **HW/SW-dépendant** : le CSV archivé
  note « ff34 prefix also seen as e534 in PR 330 » (`08.hmu.tsp:260`). Si les clés
  25–26 ne répondent pas, réessayer avec `e5` à la place de `ff`
  (`08b51a0405e53400…`).
- Contrairement à la famille `00 32` (live monitor « service », `08.hmu.tsp:1265`
  : « EnableLiveMonitorMain message needs to be sent before the read message
  works »), la famille `FF 32` se lit **directement**, sans message d'activation ;
  c'est elle qui est utilisée ici.
- La famille `00 32` (LiveMonitor*, `@auth("service")`) n'est pas utilisée : elle
  exige l'activation préalable via `B5 03 02 00 03` (une écriture) et les valeurs
  y sont doublons des clés 19–22.

## Écritures — limites

- Huit commandes ont un `write_cmd` (clés 08/09 OpMode, 12/13
  RoomTempDesired, 31-34 DayTemp/NightTemp) ; les écritures sont conditionnées
  à `busWriteEnabled` (défaut `false`, lecture seule) et suivent la stratégie
  « voie B » (le miPro reste le seul émetteur de SetMode), cf.
  `docs/strategie-pilotage-ha-conflits.md`. **Adresses d'écriture par zone**
  (validé au bus le 2026-12-23) : OpMode zone 1 (clé 08) vers l'adresse
  esclave **0xEC**, OpMode zone 2 (clé 09) vers **0x15**. **Correction
  2026-12-23 (commit `f6cc7f8`)** : `opmode` est UIN **16 bits** — les
  `write_cmd` OpMode sont en NN=**08** (6 octets d'ID + 2 de valeur LE) avec
  profil `uint16` ; la forme historique NN=07 / valeur 1 octet était mal
  formée et refusée par le miPro (DD=`02 03`), ce qui faisait passer pour une
  « limite off zone 2 ». Validé : z2 `OpMode=off` écrit via l'API, réponse
  `00 03`, relecture `0000`, tenue > 4 min. Consignes float32
  (NN `0a`, clés 12/13/31-34) vers 0x15 (NightTemp z1 validé).
- Les commandes `Mipro/*` (clés 08–16) : les valeurs sont observées depuis le
  2025-12-14 via les broadcasts `B5 24 06` du miPro (cf. section float32
  ci-dessus) ; températures en float32 LE confirmées (21,8/21,9/22,0 °C).
- `07` (`power_w`) : profil `int16_w` (créé dans `data_profiles_user.json`),
  INT16 LE en W — observé 7 W en veille (standby 7–79 W documenté dans
  `docs/observations-bus-pac-2025-12-10.md`), 1074 W en fonctionnement.
- `02` (`energy_total`) : profil `uint16_kwh_div10` — le HMU compte en dixièmes
  de kWh (554 brut = 55,4 kWh, valeur confirmée sur l'afficheur de la PAC).

## Chargement

```sh
curl -f -X POST -H 'Content-Type: application/json' \
  --data-binary @config/saunier-duval/pac.json \
  "http://192.168.x.x/api/v1/app/commands/upload"
```

Le fichier utilise 30 des 64 commandes, au maximum 4 champs par commande, et ses
clés, noms et noms de champs occupent environ 930 des 2048 octets du pool de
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
