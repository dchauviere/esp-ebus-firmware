<!-- SPDX-License-Identifier: GPL-3.0-or-later -->

# Référence des champs PAC — Saunier Duval (dialecte Vaillant eBUS)

Document de référence des 30 commandes / 41 champs configurés dans
`esp-ebus-firmware/config/saunier-duval/pac.json` pour la PAC de
l'installation : qu'est-ce que chaque champ mesure, où est-il lu sur le bus,
quelles valeurs possibles, quelle entité Home Assistant.

**Sources** : chaque valeur d'enum et chaque échelle est citée
(`ebusd-configuration/src/vaillant/*.tsp`, `docs/observations-bus-pac-2025-12-10.md`
ou code du firmware). Les « valeurs observées » proviennent de l'API du device
(`/api/v1/app/values`) le **14/12/2026**, PAC en chauffage, zones miPro en
mode réduit 22 °C. Ce document doit être mis à jour après chaque nouvelle
observation ou correction de mapping.

**Avertissement** : ce document décrit des **lectures** (valeurs observées le
14/12/2026). Six commandes ont de plus un `write_cmd` configuré dans
`config/saunier-duval/pac.json` (les clés 31/32 `DayTemp` ont été retirées le
2026-12-23 : le miPro R ne propose que 3 modes — Off/Auto/Réduit = 0/1/3 — le
mode `day` n'a pas d'entrée menu). **Première écriture validée sur le bus le
2026-12-15** (firmware ≥ `aa5c974`, mode écriture activé) : `NightTemp` zone 1
(clé 33), aller-retour 22.0 → 21.5 → relecture OK (~60 s) → restauration 22.0
(~40 s) ; la trame vue au tap est `ff15b5240a020103000900 0000b041`
(l'octet 2 de l'ID passe de `00` à `01` en écriture, convention `*w` des bases
`w_6`/`w_7` de `15.b7s.tsp:1002-1005` / `:1178-1181`). **Écriture `OpMode`
zones 1/2 (clés 08/09) validée sur le bus le 2026-12-23** : l'adresse
d'écriture **dépend de la zone** (captures tap CRC-validées, relectures).
Zone 1 (bloc `03 00`) : écritures **appliquées via 0xEC**, refusées via 0x15
(miPro acquitte mais ne l'applique pas). Zone 2 (bloc `03 01`) : écritures
**appliquées via 0x15** (`auto` tenu > 4 min), refusées via 0xEC. La même
unité répond sous deux adresses esclaves, 0x15 et 0xEC (même n° de série
0020197167, `docs/observations-bus-pac-2025-12-10.md` §2). `write_cmd`
08 = `ecb52407020103000600`, 09 = `15b52407020103010600` (+ 1 octet).
**Limite zone 2** : `off` (0) n'est **pas pris en compte** sur la zone 2,
quelle que soit l'adresse (relecture immédiate `night`) — `auto` (1) et
`night` (3) fonctionnent via 0x15 ; restriction probable du miPro pour la
zone PLAFOND/MC2. Les écritures de consignes float32 (SB `0a`, clés
12/13/31-34) vers 0x15 restent validées (NightTemp z1, 2026-12-15 et
2026-12-23). **Observation et correction du 2026-12-23 (après-midi)** : `opmode` est un type
**UIN = 16 bits (2 octets little-endian)** — `opmode extends UIN`
(`15.700.tsp:1049/1225`, `ebusd/src/lib/ebus/datatype.cpp:1372` `UIN` = 16 bits,
vs `UCH` = 8 bits `:1296`). Les `write_cmd` OpMode historiques (NN=07, valeur
**1 octet** via profil `uint8`) produisaient des trames **mal formées**
(NN ne correspond pas au nombre d'octets de données) que le miPro refusait
(réponse `02 02 03`, DD=`02 03`). **Correction validée sur le bus le
2026-12-23** : `write_cmd` NN=**08** (6 octets d'ID + 2 de valeur) et profil
champ `uint16` — commit firmware `f6cc7f8`. Test clé 09 (z2) : trame
`ff15b524080201030106000000`, réponse `02 00 03` (DD=`00 03` = appliqué),
relecture `opmode: 0000 -> 0` = **off**, **tenue > 4 min sans revert**. Les
écritures OpMode fonctionnaient donc ; c'est l'encodage 8 bits qui était faux.
Sémantique de la réponse d'écriture observée : DD = `<statut> <bloc>`, `00` =
appliqué, `02` = refusé (`00 03` bloc zone appliqué, `02 03` refusé, `02 00`
refusé bloc global 00). La télécommande RF est **hors bus** : sa manipulation
(capture tap+logs de 4 min pendant un changement z2 off→night) n'émet
**aucune trame eBUS**, le miPro met à jour son état interne localement ; quand
z2 est en `off` via la télécommande, le miPro règle lui-même sa consigne à
5 °C (`0000a040`). Point firmware annexe : les `write_cmd` sont stockés dans
16 slots **jamais vidés en session** (`command_manager.hpp:95`) — des tests
multiples saturent le stockage et font perdre les `write_cmd` au rechargement
(reboot nécessaire pour le vider).

**Validation des écritures de consignes du 2026-12-23 (après-midi)** : clés
12/13 (`RoomTempDesired` z1/z2) et 34 (`NightTemp` z2) validées sur le bus —
aller-retour 22,0 → 21,5 → 22,0, trames `ff15b5240a0201030{0,1}{14,09}00`
+ float32 LE, réponse `00 03`, relectures tenues. **En mode réduit, écrire
`RoomTempDesired` met aussi à jour `NightTemp` de la zone** (le desired
effectif en nuit *est* le setpoint nuit) : une seule écriture de consigne
suffit, mais vérifier les deux registres après un test. Clés 31/32
(`DayTemp`) retirées de la config le 2026-12-23 (miPro R sans mode `day`).

**Capture octet par octet du 2026-12-22** (tap corrigé, commit `818c81e`) :
la transaction d'écriture NightTemp z1 se déroule **parfaitement** —
`ff 15 b5 24 0a 02 01 03 00 09 00 00 00 b0 41 e5` (commande+CRC),
`00` (ACK esclave), `02 00 03 2f` (réponse NN=2, DD=`00 03`, CRC),
`00` (ACK maître), `aa` (SYN). **Le miPro RÉPOND donc aux écritures** avec
`00 03` (aussi sur OpMode) ; latence POST → émission mesurée à 0,2–0,4 s.
Les write_cmd restants (OpMode zone 2, RoomTempDesired, NightTemp zone 2)
sont validés ; `DayTemp` (clés 31/32) retiré de la config le 2026-12-23. Comportement d'écriture (observé 2026-12-22) : ~18 % des
transmissions actives (lectures **et** écritures) sont interrompues en cours
de trame sur ce bus multi-maîtres (0x03/0x10/0x71/nous) — un SYN arrivé en
milieu de trame termine le transfert (spec) ; le scheduler retry avec backoff
(100/200/400 ms, 3 tentatives). Des writes ont loggué `Total transfer
timeout` ou `Illegal FSM Transition` pendant la phase de diagnostic ;
la latence POST → émission est ensuite mesurée à 0,2–0,4 s. L'API exige un
**flottant** JSON pour les profils `float32_celsius` (`22.0`, pas `22` → 400).
Comportement d'écriture :
l'écriture est **placée dans la file du scheduler derrière les polls** —
latence mesurée 0,2–0,4 s après redémarrage ; si la file est pleine,
l'API répond `503` (à réessayer), MQTT/cron loggent un drop. Les
écritures eBUS peuvent perturber l'installation (cf. `AGENTS.md`, fact n°5) ;
le firmware démarre en lecture seule et exige l'activation explicite de
`busWriteEnabled` (le mode écriture gate aussi l'API HTTP depuis `aa5c974`).

**Validation après correctif FSM du 2026-12-23 (commit `0945f9f`)** : test API
sur `Mipro/Zone1/NightTemp` (clé 33, zone en mode `night`). Valeur initiale relue
sur le bus : 22,0 °C. Écriture 21,5 °C : trame `ff15b5240a0201030009000000ac41`
à `t=371049`, réponse miPro `020003`, puis relecture `0000ac41` = 21,5 °C à
`t=395899`. Restauration 22,0 °C : trame `ff15b5240a0201030009000000b041` à
`t=415024`, réponse `020003`, relecture `0000b041` = 22 °C à `t=456183`.
Aucun `Illegal FSM Transition` dans la capture de 180 s couvrant les deux
transactions. Ce test valide la chaîne API → scheduler → bus → miPro → relecture,
mais un aller-retour ne prouve pas à lui seul la disparition de l'intermittence.

**Cache et relecture après écriture (commits `5e1597c`, `eeda737`)** : les
chemins API, MQTT et cron marquent la commande `pending:true` et exposent
`value:null` tant que la valeur n'est pas confirmée. À l'acquittement terminal
(ou à l'échec final), une lecture one-shot est enfilée avec une session dédiée ;
seule sa réponse décodée lève `pending`. Les erreurs retryables sont marquées
`terminal:false` et ne déclenchent pas de relecture premature. Test réel du
2026-12-23 sur la clé 33 : 22,0 → 21,5 → 22,0 °C, avec `pending:true` observable
pendant chaque write et readback automatique. Une relecture de restauration a
timeout, la valeur est restée `null/pending:true`, puis le retry a confirmé
22 °C avec `pending:false`. Capture de 180 s sans `Illegal FSM Transition`.
Les write_cmd restants (OpMode zone 2, RoomTempDesired, NightTemp zone 2)
sont validés ; `DayTemp` (clés 31/32) retiré de la config le 2026-12-23.

Inventaire des `write_cmd` : clés 08/09 `Mipro/Zone{1,2}/OpMode`
(08 = `ecb52407020103000600`, 09 = `15b52407020103010600` + 1 octet —
adresses par zone, voir avertissement en tête de document), clés 12/13
`Mipro/Zone{1,2}/RoomTempDesired` (`15b5240a0201030{0,1}1400` + float32 LE),
clés 33/34 `Mipro/Zone{1,2}/NightTemp`
(`15b5240a0201030{0,1}0900` + float32 LE, même convention) ; entités HA
correspondantes : select (OpMode, 3 options off/auto/night — `day` retiré le
2026-12-23) et number 5–30 °C (consignes).

---

## 1. Conventions de lecture

### Trames (`read_cmd`)

`read_cmd` = `ZZ PB SB DD…` : destination (`ZZ`), puis `PB=0xB5`
(Vaillant) et `SB` (identifiant du service), puis les données maître.
Adresses vues sur cette installation : HMU `0x08` (PAC), régulateur
miPro/VRC 700 `0x15`, VR_70 `0x52`, FMU (unité extérieure) `0xE8`,
broadcast `0xFE`.

### Position d'un champ (`position`)

Convention du firmware (cf. `command_manager.cpp:490-492`) :

- **Message maître** (`master: true`, broadcasts et écritures du miPro
  écoutés passivement) : `position` = offset **1-based** dans les données
  maître, après `QQ ZZ PB SB NN` (position 1 = identifiant d'extension pour
  les broadcasts).
- **Réponse esclave** (`master: false`, lectures) : la réponse esclave
  commence par son octet de longueur **NN** (vérifié sur tap live : `09` pour
  Status01, `0b` pour la réponse FMU) ; le firmware ignore cet octet et
  `position` = offset **1-based** dans les données qui suivent.

### Types de données (profils `data_profiles.json` + overlay `data_profiles_user.json`)

| Profil | Type bus | Codage | Unité | Bornes |
|---|---|---|---|---|
| `data1c_celsius` | DATA1C | entier non signé ÷ 2 | °C | 0…75 |
| `data2b_celsius` | DATA2B | entier 16 bits LE ÷ 256 | °C | −50…180 |
| `data2c_celsius` | DATA2C | entier 16 bits LE ÷ 16 | °C | −50…180 |
| `float32_celsius` | FLOAT32 | IEEE 754 LE | °C | −50…180 |
| `float32_bar` | FLOAT32 | IEEE 754 LE | bar | 0…70 |
| `uint8_celsius` | UINT8 | brut | °C | −50…180 |
| `uint8_percent` / `int8_percent` | UINT8/INT8 | brut | % | 0…100 |
| `uint16_kwh_div10` | UINT16 LE | brut ÷ 10 | kWh | — |
| `int8_kw_div10` | INT8 | brut ÷ 10 | kW | — |
| `int16_w` *(user)* | INT16 LE | brut | W | ±30000 |
| `uint16_hour` | UINT16 LE | brut | h | — |
| `uint16_rpm` | UINT16 LE | brut | rpm | 0…1000 |
| `uint8` / `uint16` | UINT8/16 LE | brut (souvent un enum) | — | — |

**Valeurs invalides** usuelles du dialecte Vaillant : `0x80` (DATA1C),
`0x8000` (DATA2B/2C), `0xFF` (UINT8) → le firmware publie `null`
(« valeur inexistante / sonde absente »).

### Entités Home Assistant / MQTT

- Découverte : `homeassistant/<composant>/ebus<id>/<objet>/config` (retained).
- Valeurs : `ebus<id>/values/<commande minuscule>` (commande 1 champ) ou
  `ebus<id>/values/<commande>/<champ>` (commande multi-champs), JSON plat,
  sans retain.
- `unique_id` : `ebus<id>_<clé>_<index de champ>` ; nom d'entité =
  « <Commande> <Champ> » (ex. « Mipro Zone1 OpMode »).

---

## 2. Vue d'ensemble des messages

| Clé | Message | `read_cmd` | Acquisition | Intervalle | Rôle |
|---|---|---|---|---|---|
| 01 | HMU/Status01 | `08b5110101` | poll | continu | températures PAC + pompe |
| 02 | HMU/State | `08b5110107` | poll | continu | puissance/énergie, on/off, état |
| 03 | HMU/StateCompressor | `08b5110100` | poll | continu | compresseur : départ, modulation, phase |
| 04 | Broadcast/Outsidetemp | `feb5160301` | écoute (broadcast) | continu | température extérieure |
| 05 | FMU/FanRpm | `e8b512060b` | poll | continu | ventilateur unité extérieure |
| 06 | VR70/SensorData | `52b5230103` | poll | continu | sondes circuit mixé MC2 |
| 07 | HMU/CurrentElectricPower | `08b5090329180b` | poll | 60 s | puissance électrique instantanée |
| 08/09 | Mipro/Zone{1,2}/OpMode | `15b524060200030{X}0600` | poll | 60 s | mode opératoire des zones |
| 10/11 | Mipro/Zone{1,2}/ValveStatus | `15b524060200030{X}1200` | poll | 60 s | vannes des zones |
| 12/13 | Mipro/Zone{1,2}/RoomTempDesired | `15b524060200030{X}1400` | poll | 60 s | consigne de pièce |
| 14/15 | Mipro/Zone{1,2}/RoomTemp | `15b524060200030{X}0f00` | poll | 60 s | température de pièce |
| 16 | Mipro/Hc1ActualFlowTempDesired | `15b52406020002000700` | poll | 60 s | loi d'eau demandée à la PAC |
| 27/28+29/30 | Mipro/Zone{1,2}/Name + Name2 (append) | `15b524060200030{X}1{7,8}00` | poll | 300 s | libellés des zones (concaténation firmware) |
| 33/34 | Mipro/Zone{1,2}/NightTemp | `15b524060200030{X}0900` | poll | 60 s | consigne nuit/réduit de zone |
| 17 | VR70/Mc2Operation | `52b5230402` | écrite par le miPro (maître) | continu | circuit mixé MC2 (zone PLAFOND) |
| 18 | VR70/SetActorState | `52b52308` | écrite par le miPro (maître) | continu | relais r1/r3 (circulateur RAD) |
| 19 | HMU/TargetFlowTemp | `08b51a0405ff321f` | poll | 60 s | départ cible HMU |
| 20 | HMU/CurrentConsumedPower | `08b51a0405ff3224` | poll | 60 s | puissance consommée |
| 21 | HMU/CurrentYieldPower | `08b51a0405ff3223` | poll | 60 s | puissance produite |
| 22 | HMU/CurrentCompressorUtil | `08b51a0405ff3225` | poll | 60 s | modulation compresseur |
| 23 | HMU/SourceTempInput | `08b51a0405ff3222` | poll | 60 s | entrée source (évaporateur) |
| 24 | HMU/SourceTempOutput | `08b51a0405ff3227` | poll | 60 s | sortie source |
| 25 | HMU/CompressorHours | `08b51a0405ff3400` | poll | 300 s | heures compresseur |
| 26 | HMU/CompressorStarts | `08b51a0405ff3401` | poll | 300 s | démarrages compresseur |

Sources des modèles : `hcmode_inc.tsp` (Status01/SetMode),
`08.hmu.tsp` (State, registres B5 1A), `broadcast.tsp` (Outsidetemp),
`52.vr_70.tsp` (VR_70), `15.ctls2.tsp` (zones miPro), `15.b7s.tsp`
(registres globaux miPro, cf. §3.12), FMU via
`docs/observations-bus-pac-2025-12-10.md` annexe A.

---

## 3. Détail des champs

Légende : « Obs. » = valeur relevée le 14/12/2026 (`null` = invalide sur le bus).

### 3.1 `HMU/Status01` — B5 11 01 01 (`hcmode_inc.tsp:74`)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `flowtemp` | 1 | DATA1C (÷2) | 0…75 °C, `0x80` invalide | Température de départ chauffage (côté PAC) | 60 °C |
| `returntemp` | 2 | DATA1C (÷2) | idem | Température de retour | 54,5 °C |
| `hwctemp` | 5 | UINT8 °C | −50…180, `0xFF` invalide | Température ballon ECS (pas de sonde chez nous → `null`) | null |
| `pumpstate` | 7 | UINT8 enum | 0=off, 1=on, 2=overrun, 4=hwc | État de la pompe de circulation (*Values_pumpstate*, `_templates.tsp:843`) | 1 (on) |

Remarque : la température extérieure **ne passe pas** dans Status01 sur cette
installation (0x8000 invalide) ; elle n'arrive que par le broadcast 04.
Les 2 derniers octets de la réponse sont constants `00 ff` (IGN, cf. obs. §7 #598).

### 3.2 `HMU/State` — B5 11 01 07 (`08.hmu.tsp:20`)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `power` | 1 | UINT8 % | 0…100 | Nommé `energy` dans le `.tsp` (UCH) ; traité comme un pourcentage (coherent avec la marche compresseur : 79 % puis 46 %) — interprétation à confirmer | 46 % |
| `energy_total` | 2 | UINT16 LE (÷10) | kWh | Énergie consommée **du jour** — remise à zéro chaque jour à minuit (confirmé par observation). Côté HA, le profil `sensor_energy` utilise `state_class: total_increasing`, qui gère correctement ce reset quotidien (le reset compte pour 0, pas comme une chute) | 52,8 kWh |
| `onoff` | 4 | UINT8 enum | 0=off, 1=on, **25**=demande mais pas démarré (blocage EVU), **27**=pré-run ~60 s puis marche | Marche/arrêt demandé — enum `Values_onoff` (`_templates.tsp:765`) incomplète, valeurs 25/27 documentées par #690 (obs. §7) | 1 (on) |
| `state` | 5 | UINT8 enum | 1=ready, 9=heating, 11=error, 17=cooling, 129=heating_water | État de la PAC (*Values_state*, `08.hmu.tsp:1627`) | 9 (heating) |

### 3.3 `HMU/StateCompressor` — B5 11 01 00 (décodé via #763, obs. §7 point 1)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `flowtemp` | 1 | DATA2C (÷16) | −50…180 °C | Départ mesuré côté compresseur (doublonne Status01/flowtemp) | 60,1 °C |
| `modulation_raw` | 4 | UINT8 | 0…200, `0xFF` invalide | **Modulation compresseur × 2** (0xC8 = 100 %) — pas de 0,5 % | 92 (= 46 %) |
| `phase` | 5 | UINT8 (code) | codes observés : 0, 2, 3, 6, 9, 10, 11, 12, 13, 14, 15–17 ; 12 = compresseur au mini avec départ > consigne | Phase du compresseur — **pas d'enum fiable pour notre génération** (les codes HMUX0 : 0 standby, 1 prérun, 4 chauffage, 24 ECS, 110 dégivrage, sont une autre génération — ne pas fusionner, obs. §7) | 10 |

### 3.4 `Broadcast/Outsidetemp` — B5 16 03 01 (`broadcast.tsp`)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `outside` | 2 | DATA2B (÷256, LE) | −50…180 °C | Température extérieure, diffusée en broadcast par le régulateur (0x0624 = 6,1 °C le 10/12) | 3,1 °C |

### 3.5 `FMU/FanRpm` — B5 12 06 0b (unité extérieure 0xE8)

Réponse esclave : `NN=0b` puis `val_lo val_hi 00 00 01 ff ff ff ff ff 00` —
le mot rpm est aux **positions 1-2** (UINT16 LE).

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `fan_rpm` | 1 | UINT16 LE | 0 (arrêt) ; ~300–680 rpm en marche (obs. annexe A : 301–620 ; tap live : 673–677) | Vitesse ventilateur de l'unité extérieure. ⚠️ Ancienne config lisait la position 2 (= octet haut seul → « 2 » constant) ; corrigée en position 1 le 14/12/2026 | 677 rpm |

### 3.6 `VR70/SensorData` — B5 23 01 03 (`52.vr_70.tsp`)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `s5` | 9 | DATA2C (÷16) | −50…180 °C, `0x8000` invalide | Sonde s5 du VR_70 = départ du circuit mixé MC2 (plafonds chauffants RDC) | 59 °C |
| `s6` | 11 | DATA2C (÷16) | idem | Sonde s6 = retour du circuit mixé | 39 °C |

(s1–s4 = 0x8000 invalides chez nous — sondes non câblées.)

### 3.7 `HMU/CurrentElectricPower` — registre B5 09 03 29 18 0b

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `power_w` | 3 | INT16 LE | ±30000 W | Puissance électrique instantanée absorbée par la PAC (lecture registre autorisée par #604) | 2541 W |

### 3.8 Zones miPro — famille B5 24 06 02 (`15.ctls2.tsp`, contrôleur 0x15)

Réponses : les 4 premiers octets esclaves répètent le préfixe de requête
(`02 00 03 0Z`), la valeur utile est en **position 5**
(`docs/configuration-installation-pac.md`).

| Champ | Clé | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|---|
| `opmode` (zone 1) | 08 | 5 | UINT8 enum | 0=off, 1=auto, 2=day, 3=night | Mode opératoire de la zone RAD — **mapping spécifique miPro**, différent de l'enum générique `Values_opmode2` (0=off, 1=auto, 2=manual) de `_templates.tsp:949` ; 3 = « réduit ». **Menu miPro R** : 3 choix seulement (Off, Auto, Réduit = 0/1/3) ; `2=day` n'est pas proposé dans le menu (confirmation utilisateur 2026-12-14) | 3 (night) |
| `opmode` (zone 2) | 09 | 5 | idem | idem | Mode opératoire de la zone PLAFOND | 3 (night) |
| `valve` (zone 1) | 10 | 5 | UINT8 enum | 0=close, 1=open | Vanne thermostatique zone 1 (*Values_openclose*, `_templates.tsp:753`) | 1 (open) |
| `valve` (zone 2) | 11 | 5 | idem | idem | Vanne zone 2 | 1 (open) |
| `desired` (zone 1) | 12 | 5 | FLOAT32 °C | consigne (réduit 22 °C chez nous) | Consigne de pièce active zone 1 (mode réduit = consigne réduit) | 22 °C |
| `desired` (zone 2) | 13 | 5 | FLOAT32 °C | idem | Consigne de pièce active zone 2 | 22 °C |
| `room` (zone 1) | 14 | 5 | FLOAT32 °C | −50…180 | Température de pièce mesurée zone 1 | 19,4 °C |
| `room` (zone 2) | 15 | 5 | FLOAT32 °C | idem | Température de pièce mesurée zone 2 | 21,5 °C |
| `desired` (HC1) | 16 | 5 | FLOAT32 °C | — | Loi d'eau : départ chauffage demandé par le miPro à la HMU (`Hc1ActualFlowTempDesired`) | 50,1 °C |
| `daytemp` (zone 1) | 31 | 5 | FLOAT32 °C | 5…30, pas 0,5 | Consigne **jour/confort** zone 1 (`Z1DayTemp`, `15.b7s.tsp:1056`) — **retirée de la config le 2026-12-23** : le miPro R n'a pas de mode `day` (menu : Off/Auto/Réduit = 0/1/3) | 19 °C |
| `daytemp` (zone 2) | 32 | 5 | idem | idem | Consigne jour/confort zone 2 (`Z2DayTemp`, même bloc zone 2) — **retirée de la config le 2026-12-23** (même raison) | 19 °C |
| `nighttemp` (zone 1) | 33 | 5 | FLOAT32 °C | 5…30, pas 0,5 | Consigne **nuit/réduit** zone 1 (`Z1NightTemp` `15.b7s.tsp:1080` = `Z1SetbackTemp` `15.ctls2.tsp:1618`, bornes 5–30 pas 0,5) — entité HA number. **Écriture validée sur le bus le 2026-12-15** : 22.0 → 21.5 relu à ~60 s, restauration 22.0 à ~40 s (trame `ff15b5240a020103000900` + float32 LE) | 22 °C |
| `nighttemp` (zone 2) | 34 | 5 | idem | idem | Consigne nuit/réduit zone 2 (`Z2NightTemp`/`Z2SetbackTemp`) — write_cmd préparé, non validé | 22 °C |
| `name` (zone 1) | 27 | 5 | CHAR5 | 5 car. ASCII | Libellé complet zone 1 = `name` + append `"28:name2"` (1re partie `Z1Name1`, `15.b7s.tsp:1150`) | « RAD » |
| `name2` (zone 1) | 28 | 5 | CHAR5 | idem | 2e partie (`Z1Name2`, `15.b7s.tsp:1158`) — sans profil HA, alimente l'append de la clé 27 | « ND » |
| `name` (zone 2) | 29 | 5 | CHAR5 | idem | Libellé complet zone 2 = `name` + append `"30:name2"` (1re partie `Z2Name1`, `15.b7s.tsp:1322`) | « PLAFO » |
| `name2` (zone 2) | 30 | 5 | CHAR5 | idem | 2e partie (`Z2Name2`, `15.b7s.tsp:1330`) — sans profil HA, alimente l'append de la clé 29 | « ND » |

Les clés 27–30 sont lues **activement** (poll 300 s) : aucune diffusion passive
des registres 16–18 (shortname/libellés) n'a été observée. La concaténation
des deux parties est **déclarée dans `pac.json`** par l'option `"append"`
(`"append":"28:name2"` sur la clé 27, `"30:name2"` sur la clé 29) : le firmware
colle la valeur texte du champ compagnon (`Command::writeFieldValue` →
`appendCompanionValue`, `src/app/command.cpp` — CHARn uniquement, garde
anti-cycle, compagnon sans valeur = rien à coller) et publie **une seule
entité HA par zone** (« Mipro Zone{1,2} Name », profil `sensor_text`
(`profiles/ha_profiles_user.json`), sans `state_class` — obligatoire pour un
état texte). Les clés 28/30 (`"ha_profile":""`) restent pollées pour alimenter
l'append mais sont invisibles en MQTT/HA ; la vue debug `/api/v1/app/values`
liste toujours les 30 commandes. Les registres `Z*Shortname` (`16 00`, 6 car.)
existent dans le `.tsp` mais ne sont pas exposés.

Réponse validée sur le bus le 2025-12-15 : le miPro renvoie une chaîne ASCII
**NUL-terminée à longueur variable** (`ff15b52406020003001700 /
080303170052414400` = « RAD\0 » sur 4 octets au lieu des 5 déclarés) ;
`Command::writeFieldValue` complète par des NUL les données courtes pour les
champs `CHARn` (test de régression dans `command_tests.cpp`).

### 3.9 `VR70/Mc2Operation` — B5 23 04 02 (`52.vr_70.tsp:63`, écrit par le miPro)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `status` | 2 | UINT8 enum | 0=off, 1=on | Demande d'activation du circuit mixé MC2 (zone PLAFOND) | 1 (on) |
| `flowtempdesired` | 3 | DATA1C (÷2) | 0…75 °C | Départ demandé pour le MC2 | 39 °C |

### 3.10 `VR70/SetActorState` — B5 23 08 (`52.vr_70.tsp:25`, écrit par le miPro)

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `r1` | 2 | UINT8 enum | 0=off, 20=on | Relais 1 du VR_70 = circulateur circuit radiateurs (*Values_ActorState*, `52.vr_70.tsp:88`) | 20 (on) |
| `r3` | 4 | UINT8 enum | 0=off, 20=on | Relais 3 | 20 (on) |

(r2, r4–r6 = 0xFF chez nous : non câblés ; `s7` = sonde, off.)

### 3.11 Registres « Live Monitor » B5 1A 05 FF 32/FF 34 (`08.hmu.tsp:145-260`)

| Champ | Clé | Registre | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|---|---|
| `target` | 19 | FF32 1F | 4 | DATA2C (÷16) | −50…180 °C | Départ cible calculé par la HMU (`TargetFlowTemp`, `08.hmu.tsp:150`) | 61 °C |
| `power` | 20 | FF32 24 | 4 | INT8 (÷10) | kW signé | Puissance électrique consommée (`CurrentConsumedPower`, `08.hmu.tsp:178`) | 3 kW |
| `power` | 21 | FF32 23 | 4 | INT8 (÷10) | kW signé | Puissance produite prélevée à l'environnement (`CurrentYieldPower`, `08.hmu.tsp:172` ; le type doit être signé, #719) | 3 kW |
| `modulation` | 22 | FF32 25 | 4 | INT8 % | 0…100 | Modulation compresseur (`CurrentCompressorUtil`, `08.hmu.tsp:191`) | 42 % |
| `source_in` | 23 | FF32 22 | 4 | DATA2C (÷16) | −50…180 °C | Température d'entrée de la source (évaporateur, air) (`SourceTempInput`, `08.hmu.tsp:213`) | null |
| `source_out` | 24 | FF32 27 | 4 | DATA2C (÷16) | idem | Température de sortie de la source (`SourceTempOutput`, `08.hmu.tsp:219`) | null |
| `hours` | 25 | FF34 00 | 4 | UINT16 LE | h | Heures de fonctionnement compresseur | 17 959 h |
| `starts` | 26 | FF34 01 | 4 | UINT16 LE | — | Nombre de démarrages compresseur (45045 ≈ 2,5/h × 17959 h : plausible, mais préfixe à confirmer) | 45 045 |

⚠️ Les préfixes de ces registres varient selon le matériel
(`ff34`/`e534`/`b434`, TODO `08.hmu.tsp:261`) et 9 des registres B5 1A définis
pour le HW5103 timeout sur notre VWZIO HW 0103 (obs. §7) : si un registre
renvoie `null` ou une valeur incohérente, le soupçon doit d'abord porter sur le
préfixe, pas sur l'échelle. Un registre non supporté par notre HMU (SW 0305)
répond `02 ff 01` — écho `ff` puis code `01` au lieu de `08` (« valeur
mesurée ») — décodé `null` (vérifié le 15/12/2026 sur FF32 3D/3E, essayés en
clés 36/37 puis retirés de la config, cf. §6.1).

### 3.12 `Mipro/WaterPressure` — B5 24 06 02 00 00 39 00 (`15.b7s.tsp:165`)

**Essai du 2026-12-15, clé 35 retirée de `pac.json` le jour même** après
constat (résultat conservé ici, la mesure n'existe pas sur notre bus) :
première lecture du registre global miPro 0x39, seul endroit du bus où la
pression d'eau est définie pour la VRC 700 (`pressv`,
`vaillant/_templates.tsp:30-34` : EXP, bar, 0–70). Trame réelle relevée au log
(`/api/v1/app/logs`) :

`ff15b52406020000003900 / 0800003900ffffff7f`

Le miPro répond `NN=08`, 4 octets d'écho se terminant par l'ID du registre
(`00 00 39 00`), puis la valeur en position 5-8 : **`0x7fffffff` = invalide**
→ `null` côté firmware et HA. La VRC 700 ne fournit donc **aucune pression
d'eau** sur cette installation (pas de sonde raccordée au régulateur) ;
l'entité restait en « unknown » tant que le bus renvoie l'invalide. Même mécanisme
que les `null` de §5.4.

| Champ | Pos. | Type | Valeurs possibles | Description | Obs. |
|---|---|---|---|---|---|
| `pressure` | 5 | FLOAT32 (bar) | 0…70 bar, invalide `0x7fffffff` → null | Pression d'eau du circuit de chauffage vue par le miPro (`WaterPressure`, `15.b7s.tsp:165`) | null |

⚠️ Le type `EXP` du dialecte Vaillant est un **IEEE 754 float32 little-endian**
(`ebusd/src/lib/ebus/datatype.cpp:1368`), pas un entier au pas 0,5 : le
`@step(0.5)` du `.tsp` ne concerne que la saisie. Toute nouvelle config d'un
registre EXP doit donc utiliser un profil `float32_*` avec l'invalide
`0x7fffffff`.

---

## 4. Enums : récapitulatif des sources

| Enum | Valeurs | Source |
|---|---|---|
| `Values_pumpstate` | off=0, on=1, overrun=2, hwc=4 | `_templates.tsp:843` |
| `Values_onoff` | off=0, on=1 (+25, 27 observés #690) | `_templates.tsp:765`, obs. §7 |
| `Values_state` | ready=1, error=11, heating=9, cooling=17, heating_water=129 | `08.hmu.tsp:1627` |
| OpMode zones miPro | off=0, auto=1, day=2, night=3 | `docs/configuration-installation-pac.md:117` (≠ `Values_opmode2` générique) |
| `Values_openclose` | close=0, open=1 | `_templates.tsp:753` |
| `Values_ActorState` | off=0, on=20 | `52.vr_70.tsp:88` |
| Phase compresseur | codes bruts, génération-dépendants, non énumérés | obs. §7 point 1 |

---

## 5. Points de vigilance

1. **OpMode miPro** : ne pas réutiliser `Values_opmode2` du `_templates.tsp`
   pour les zones du miPro (0=off, 1=auto, 2=manual) — le bus renvoie 3 pour
   « réduit ». Toute nouvelle lecture de la famille B5 24 doit utiliser le
   mapping 0/1/3 = off/auto/night. Le menu du miPro R n'offre que 3
   choix (Off, Auto, Réduit = 0/1/3) : `day` (2) est un état bus sans entrée
   menu, **retiré de la config HA et des write_cmd le 2026-12-23**
   (confirmation utilisateur 2026-12-14, applied 2026-12-23).
2. **`phase`** : codes non énumérés pour notre génération ; se fier aux
   observations (12 = compresseur au mini).
3. **Registres B5 1A** : préfixes HW-dépendants ; `SourceTempInput/Output`
   sont invalides chez nous pour l'instant.
4. **Valeurs invalides** : `0x80`/`0x8000`/`0xFF` → `null` côté firmware et
   HA (état « unknown »), c'est normal (sonde absente, registre non supporté).
5. **`energy_total`** : compteur journalier (reset à minuit) — ne pas
   l'utiliser comme compteur annuel ; pour l'énergie annuelle, sommer côté HA
   (utility meter) ou lire un autre registre.
6. **Un champ « figé » sur une petite valeur** (ex. `fan_rpm` resté à 2) doit
   faire suspecter un mauvais `position` : vérifier la trame réelle via le tap
   (`/api/v1/app/tap`) avant de toucher au profil de données.

---

## 6. Catalogue des champs disponibles non configurés

Inventaire des champs **définis dans les `.tsp`** pour le matériel de
l'installation (HMU 0x08, miPro/VRC 700 → `15.b7s.tsp` namespace `_700`,
VR_70 0x52, broadcasts, ECS 0x25) et **non configurés** dans
`config/saunier-duval/pac.json` (sections 2-3). But : permettre de choisir les
prochains champs à récupérer. Aucune valeur observée ici : tout est à valider
par une lecture (poll ou tap) avant d'ajouter une entité.

**Construction des `read_cmd`** (mêmes conventions que §1, vérifiées contre
les clés existantes) :

- `read_cmd` = `ZZ PB SB NN <ID…> <ext…>` : `NN` = nombre d'octets de données
  maître ; la réponse esclave commence par son propre `NN`.
- HMU live monitor : `08b51a0405ff32<ext>` / `08b51a0405ff34<ext>` (comme
  clés 19-26). Réponse de forme `ff 08 <type> <valeur…>` : écho de l'octet
  `ff`, forme « valeur mesurée » (`08`), octet de type, valeur — **valeur en
  position 4** (obs. §7.7, tsp `@example` FF32 25).
- HMU registres menu (ext 3 octets) : `08b51a0605ff34<A> <B> <C>` (NN=06) —
  format de réponse **non vérifié** (mécanisme D-code 3 octets, cf. obs. §7.7) ;
  relever la position au tap avant config.
- miPro bloc global : `15b5240602000000<R>00` ; bloc HC1 :
  `15b5240602000200<R>00` (comme clé 16) ; zones : `15b524060200030{X}<R>00`
  (comme clés 08-16). Réponse = écho des 4 octets d'ID + valeur en
  **position 5**.
- Broadcasts : écoute passive uniquement (`master: true`).

**Prudence de polling** (#604, obs. §8.2) : ne scruter activement que `B5 09`
et les registres déjà interrogés par un maître existant ; les registres
`B5 1A` peuvent être lus en passif (le VWZIO balaie déjà `B5 1A` en continu,
obs. §7.3-7.4). Les préfixes `ff34` varient selon le matériel (§5.3).

### 6.1 HMU — Live monitor FF32 complémentaire (`08.hmu.tsp`, valeur pos. 4)

| Registre | `read_cmd` | Modèle | Type | Description |
|---|---|---|---|---|
| FF32 1C | `08b51a0405ff321c` | `TargetTempHc` (`08.hmu.tsp:208`) | DATA2C (÷16) | Température cible du circuit de chauffage (live monitor) |
| FF32 20 | `08b51a0405ff3220` | `FlowTemp` (`08.hmu.tsp:158`) | DATA2C (÷16) | Départ mesuré côté live monitor (redondant Status01/StateCompressor, résolution 1/16) |
| FF32 21 | `08b51a0405ff3221` | `EnergyIntegral` (`08.hmu.tsp:165`) | SIN (°min) | Intégrale d'énergie en cours ( diagnostic modulation) |
| FF32 26 | `08b51a0405ff3226` | `AirIntakeTemp` (`08.hmu.tsp:200`) | DATA2C (÷16) | Température d'air aspiré (côté ventilateur) |
| FF32 3C | `08b51a0405ff323c` | `BuildingCircuitFlow` (`08.hmu.tsp:226`) | UINT16 (l/h) | Débit du circuit bâtiment |
| FF32 3D | `08b51a0405ff323d` | `FlowPressure` (`08.hmu.tsp:233`) | DATA2C (÷4, bar) | Pression circuit de chauffage — ⚠️ conditionné `sw≥902` dans la variante HW5103 (`08.hmu.HW5103.tsp:215`) — **testé le 15/12/2026** (clé 36, retirée ensuite) : confirmé non supporté, réponse `02 ff 01` (§3.11) |
| FF32 3E | `08b51a0405ff323e` | `SourcePressure` (`08.hmu.tsp:241`) | DATA2C (÷4, bar) | Pression circuit source (frigorifique) — **testé le 15/12/2026** (clé 37, retirée ensuite) : non supporté, réponse `02 ff 01` (§3.11) |
| FF32 4D | `08b51a0405ff324d` | `TotalEnergyUsage` (`08.hmu.tsp:250`) | UINT16 (kWh) | Énergie totale consommée — registre voisin des `324x` en timeout chez #598, tester |

### 6.2 HMU — Rendements, COP et heures (FF32, valeur pos. 4)

| Registre | `read_cmd` | Modèle | Type | Description |
|---|---|---|---|---|
| FF32 00 | `08b51a0405ff3200` | `YieldHcDay` (`08.hmu.tsp:39`) | UINT16 (÷10 kWh) | Rendement chauffage du jour |
| FF32 01 | `08b51a0405ff3201` | `YieldCoolDay` (`08.hmu.tsp:47`) | UINT16 (÷10 kWh) | Rendement refroidissement du jour |
| FF32 02 | `08b51a0405ff3202` | `YieldHwcDay` (`08.hmu.tsp:55`) | UINT16 (÷10 kWh) | Rendement ECS du jour |
| FF32 0E | `08b51a0405ff320e` | `YieldHcMonth` (`08.hmu.tsp:63`) | UINT16 (÷10 kWh) | Rendement chauffage du mois |
| FF32 0F | `08b51a0405ff320f` | `CopHcMonth` (`08.hmu.tsp:71`) | UINT16 (÷10) | COP chauffage du mois |
| FF32 10 | `08b51a0405ff3210` | `YieldHc` (`08.hmu.tsp:78`) | UINT16 (kWh) | Rendement chauffage total |
| FF32 11 | `08b51a0405ff3211` | `CopHc` (`08.hmu.tsp:85`) | UINT16 (÷10) | COP chauffage total (avec clé 20 = conso, permet un COP réel) |
| FF32 12 | `08b51a0405ff3212` | `YieldHwcMonth` (`08.hmu.tsp:92`) | UINT16 (÷10 kWh) | Rendement ECS du mois |
| FF32 13 | `08b51a0405ff3213` | `CopHwcMonth` (`08.hmu.tsp:100`) | UINT16 (÷10) | COP ECS du mois |
| FF32 16 | `08b51a0405ff3216` | `YieldHwc` (`08.hmu.tsp:108`) | UINT32 (kWh) | Rendement ECS total |
| FF32 17 | `08b51a0405ff3217` | `CopHwc` (`08.hmu.tsp:114`) | UINT16 (÷10) | COP ECS total |
| FF32 40 | `08b51a0405ff3240` | `Hours` (`08.hmu.tsp:122`) | UINT32 (h) | Heures de fonctionnement totales |
| FF32 41 | `08b51a0405ff3241` | `HoursHc` (`08.hmu.tsp:129`) | UINT32 (h) | Heures chauffage |
| FF32 43 | `08b51a0405ff3243` | `HoursCool` (`08.hmu.tsp:136`) | UINT32 (h) | Heures refroidissement |
| FF32 44 | `08b51a0405ff3244` | `HoursHwc` (`08.hmu.tsp:143`) | UINT32 (h) | Heures ECS |

### 6.3 HMU — Compteurs FF34 complémentaires (`08.hmu.tsp:256-339`, valeur pos. 4)

| Registre | `read_cmd` | Modèle | Type | Description |
|---|---|---|---|---|
| FF34 02 | `08b51a0405ff3402` | `BuildingPumpHours` (`08.hmu.tsp:285`) | UINT16 (h) | Heures pompe bâtiment |
| FF34 03 | `08b51a0405ff3403` | `BuildingPumpStarts` (`08.hmu.tsp:291`) | UINT16 | Démarrages pompe bâtiment |
| FF34 06 | `08b51a0405ff3406` | `FourWayValveHours` (`08.hmu.tsp:297`) | UINT16 (h) | Heures vanne 4 voies |
| FF34 07 | `08b51a0405ff3407` | `FourWayValveSwitches` (`08.hmu.tsp:303`) | UINT16 | Commutations vanne 4 voies |
| FF34 0D | `08b51a0405ff340d` | `EEVSteps` (`08.hmu.tsp:309`) | UINT16 | Position vanne EEV (détendeur électronique) |
| FF34 30 | `08b51a0405ff3430` | `FourWayValveSwitchingOperations` (`08.hmu.tsp:315`) | UINT16 | Opérations de commutation vanne 4 voies |
| FF34 51 | `08b51a0405ff3451` | `Fan1Hours` (`08.hmu.tsp:321`) | UINT16 (h) | Heures ventilateur 1 |
| FF34 52 | `08b51a0405ff3452` | `Fan1Starts` (`08.hmu.tsp:327`) | UINT16 | Démarrages ventilateur 1 |
| FF34 5E | `08b51a0405ff345e` | `Fan2Hours` (`08.hmu.tsp:333`) | UINT16 (h) | Heures ventilateur 2 |
| FF34 5F | `08b51a0405ff345f` | `Fan2Starts` (`08.hmu.tsp:339`) | UINT16 | Démarrages ventilateur 2 |

### 6.4 HMU — Status complémentaires et broadcasts

| Commande | `read_cmd` | Modèle | Champs (pos.) | Description |
|---|---|---|---|---|
| B5 11 01 02 | `08b5110102` | `Status02` (`hcmode_inc.tsp:97`) | `hwcmode` (1, enum), `temp0` (2), `temp1` (3), `temp0` (4), `temp1` (5) | Mode ECS + couples max/courant (2 circuits) |
| B5 11 01 03 | `08b5110103` | `Status` (`hcmode_inc.tsp:117`) | temp D2C (1-2), press FLT bar (3-6), press (7-10), `hcmode2` (11), HEX (12) | Pressions du circuit (FLT 4 octets IEEE) + mode |
| B5 04 16 | `08b504160116` | `Status16` (`hcmode_inc.tsp:25`) | temp D2C (1) | Température extérieure, lisible activement (rm) |
| B5 04 00 | `08b504160100` | `DateTime` (`hcmode_inc.tsp:15`) | `dcfstate` (1), btime (2-4), bdate (5-7), temp2 (8-9) | Horloge + T° ext du contrôleur |
| B5 16 00 (bcast) | écoute | `Vdatetime` (`broadcast.tsp:25`) | BTI (2-4), BDA (5-7) | Date/heure diffusée en broadcast |
| B5 05 27 (bcast) | écoute | `HwcStatus` (`broadcast.tsp:46`) | `onoff` (2), temp0 (3), `onoff` (5) | État charge ECS diffusé |
| B5 05 06 (bcast) | écoute | `Load` (`broadcast.tsp:55`) | `onoff` (2) | Remplissage ballon en cours |

### 6.5 HMU — Totalisateurs et historiques

| Commande | `read_cmd` | Modèle | Champs (pos.) | Description |
|---|---|---|---|---|
| B5 16 18 01 | `08b516021801` | `YieldTotal` (`08.hmu.tsp:496`) | UINT16 kWh | Rendement total (énergétique) — position à valider au tap |
| B5 16 18 02 | `08b516021802` | `ConsumptionTotal` (`08.hmu.tsp:503`) | UINT16 kWh | Consommation électrique totale |
| B5 16 1A 01 n 0 | `08b516041a01<n>00` | `YieldThisYear1-12` (`08.hmu.tsp:516-638`) | D1B mois + UINT16 kWh | Rendement mensuel (n = 1…12) |
| B5 16 1A 02 n 0 | `08b516041a02<n>00` | `ConsumptionThisYear1-12` (`08.hmu.tsp:656-778`) | D1B mois + UINT16 kWh | Consommation mensuelle (n = 1…12) |
| B5 11 18 01 | `08b511021801` | `RunStatsCompressorHc` (`08.hmu.tsp:1611`) | minutes ULG (2-5) + cycles (6-8) | Durée + cycles compresseur en chauffage |
| B5 11 18 02 | `08b511021802` | `RunStatsCompressorHwc` (`08.hmu.tsp:1620`) | idem | Durée + cycles compresseur en ECS |

### 6.6 HMU — Registres du menu installation (ext 3 octets, préfixe `ff34`)

`read_cmd` = `08b51a0605ff34<A> <B> <C>` ; format de réponse à relever au tap
(mécanisme 3 octets ≠ famille FF32 1 octet). Tous **lecture seule** dans
`08.hmu.tsp` (`r_3`, lignes 346-486) sauf mention contraire.

| Registre | Modèle | Type | Description |
|---|---|---|---|
| 8F 35 2D | `HeatCurve` (`08.hmu.tsp:346`) | BCD (÷10) | Courbe de chauffage (0,1-4,0) |
| 8F 35 2E | `SummerSwitchOffTemp` (`08.hmu.tsp:357`) | D2C | Seuil arrêt été |
| 8F 35 2F | `HcBivalencePoint` (`08.hmu.tsp:367`) | D2C | Point de bivalence chauffage |
| 8F 35 30 | `HwcBivalencePoint` (`08.hmu.tsp:377`) | D2C | Point de bivalence ECS |
| 8F 35 32 | `MaxFlowTemp` (`08.hmu.tsp:387`) | D2C | Départ maximum |
| 8F 35 33 | `MinFlowTemp` (`08.hmu.tsp:397`) | D2C | Départ minimum |
| 8F 35 34 | `HcModeActive` (`08.hmu.tsp:407`) | yesno | Mode chauffage actif |
| 8F 35 35 | `HwcModeActive` (`08.hmu.tsp:417`) | yesno | Mode ECS actif |
| 8F 35 39 | `HwcChargeHysteresis` (`08.hmu.tsp:427`) | calibration | Hystérésis charge ECS |
| C4 33 1E | `ImmersionHeaterMode` (`08.hmu.tsp:437`) | onoff | Mode appoint électrique |
| F8 34 43 | `CompressorHysteresisHc` (`08.hmu.tsp:447`) | calibration | Hystérésis compresseur chauffage |
| 86 35 3F | `CompressorHysteresisCooling` (`08.hmu.tsp:457`) | calibration | Hystérésis compresseur refroidissement |
| 52 34 44 | `HwcMode` (`08.hmu.tsp:467`) | enum 0=eco, 1=normal, 2=balance (`08.hmu.tsp:1638`) | Mode ECS |
| C6 32 07 | `TargetTempHwc` (`08.hmu.tsp:478`) | D2C | Consigne ECS cible (lecture seule ; se modifie via `SetMode.hwctempdesired`) |

### 6.7 HMU — RunData haute résolution B5 09 54 : **non disponible**

Définis dans `08.hmu.tsp:1432-1618` (`r_7`, commentaire « potentially for
HW5103+SW0607 only ») : vitesse compresseur (rps), position EEV, vitesses
ventilateurs, puissance électrique (W), haute pression, T° aspiration/refoulement
compresseur, T° sortie EEV, départ/retour, air entrée (`0d 0a`, `28 0a`,
`47 0a`, `49 0a`, `53 0d`, `5b 0d`, `6a 09`, `98 08`, `a2 08`, `ac 08`,
`fc 08`, `06 09`, `de 08`). **La famille `B5 09 54` ne répond pas sur notre
HMU01** (SW 0305 / HW 8802, #763 obs. §8.2) : ne pas configurer.

### 6.8 miPro/VRC 700 — Registres globaux (bloc `02 00 00 00`, valeur pos. 5)

`read_cmd` = `15b5240602000000<R>00` (réponse = `NN` + 4 octets d'écho se
terminant par `<R> 00` + valeur en position 5 — vérifié au log 2026-12-15 pour
0x39, cf. §3.12).
Source `15.b7s.tsp` (namespace `_700`), base `r_1` (`15.b7s.tsp:16`).

| R | Modèle | Type | Description |
|---|---|---|---|
| 0x39 | `WaterPressure` (`15.b7s.tsp:165`) | EXP (bar — float32 LE, cf. §3.12) | **Pression d'eau du circuit de chauffage** — **testée le 15/12/2026** (clé 35, retirée ensuite) : le miPro répond invalide `0x7fffffff` → `null` (pas de sonde raccordée au régulateur) |
| 0x4B | `SystemFlowTemp` (`15.b7s.tsp:213`) | EXP °C | Départ système vu par le miPro |
| 0x73 | `DisplayedOutsideTemp` (`15.b7s.tsp:402`) | EXP °C | T° extérieure affichée au miPro |
| 0x95 | `OutsideTempAvg` (`15.b7s.tsp:474`) | EXP °C | T° extérieure moyenne (mise à jour toutes les 3 h) |
| 0x3E | `YieldTotal` (`15.b7s.tsp:181`) | UINT32 kWh | Rendement environnement total (côté régulateur) |
| 0x4F | `PrEnergySumHcThisMonth` (`15.b7s.tsp:236`) | UINT32 kWh | Consommation électrique chauffage du mois |
| 0x50 | `PrEnergySumHwcThisMonth` (`15.b7s.tsp:244`) | UINT32 kWh | Consommation ECS du mois |
| 0x53 | `PrEnergySumHcLastMonth` (`15.b7s.tsp:268`) | UINT32 kWh | Consommation chauffage mois précédent |
| 0x54 | `PrEnergySumHwcLastMonth` (`15.b7s.tsp:276`) | UINT32 kWh | Consommation ECS mois précédent |
| 0x57 | `PrEnergySumHc` (`15.b7s.tsp:300`) | UINT32 kWh | Consommation chauffage totale |
| 0x58 | `PrEnergySumHwc` (`15.b7s.tsp:308`) | UINT32 kWh | Consommation ECS totale |
| 0x5C | `PrEnergySum` (`15.b7s.tsp:324`) | UINT32 kWh | Consommation totale |
| 0x46 | `HwcMaxFlowTempDesired` (`15.b7s.tsp:205`) | EXP °C | Départ max pour charge ECS |
| 0x36 | `HydraulicScheme` (`15.b7s.tsp:156`) | UINT8 | Schéma hydraulique configuré |
| 0x07 | `GlobalSystemOff` (`15.b7s.tsp:60`) | yesno | Système à l'arrêt (écriture protégée `wi`) |
| 0x02 | `ContinuosHeating` (`15.b7s.tsp:36`) | EXP °C | Seuil T° ext du chauffage continu (−26 = off) |
| 0x0E | `MaxRoomHumidity` (`15.b7s.tsp:76`) | UINT8 % | Humidité de pièce max (si sonde) |
| 0x7B | `OpMode` (`15.b7s.tsp:425`) | opmode | Mode opératoire global (zone(s) selon `OpModeEffect`) |
| 0x69 | `OpModeEffect` (`15.b7s.tsp:342`) | zonesel | Zone affectée par l'affichage de base |
| 0x74 | `SFMode` (`15.b7s.tsp:410`) | sfmode (enum, `_templates.tsp:921`) | Mode spécial (réduit/relâche) |
| 0x96 | `MaintenanceDue` (`15.b7s.tsp:482`) | yesno | Maintenance à faire |
| 0x9D/0x9E | `HwcStorageTempTop/Bottom` (`15.b7s.tsp:490,498`) | EXP °C | Ballon ECS haut/bas |
| 0x9F/0xA0 | `HcStorageTempTop/Bottom` (`15.b7s.tsp:506,514`) | EXP °C | Ballon/buffer chauffage haut/bas |

(Les modèles `Date` 0x34, `Time` 0x35, vacances 0x71-0x72/0x82-0x84,
`MultiRelaySetting` 0x4D, téléphones/installateurs 0x6C-0x70 existent aussi —
peu d'intérêt HA, non détaillés.)

### 6.9 miPro/VRC 700 — Registres circuit HC1 (bloc `02 00 02 00`, valeur pos. 5)

`read_cmd` = `15b5240602000200<R>00` (comme clé 16). Source `15.b7s.tsp:605-734`.

| R | Modèle | Type | Description |
|---|---|---|---|
| 0x02 | `Hc1CircuitType` (`15.b7s.tsp:619`) | mctype | Type de circuit (direct/mixé) |
| 0x08 | `Hc1FlowTemp` (`15.b7s.tsp:636`) | EXP °C | Départ HC1 **mesuré** (vs 0x07 demandé = clé 16) |
| 0x0B | `Hc1ExcessTemp` (`15.b7s.tsp:645`) | EXP (K) | Surtemp de garde pour la vanne mélangeuse |
| 0x0E | `Hc1AutoOffMode` (`15.b7s.tsp:655`) | offmode | Comportement en période réduite |
| 0x0F | `Hc1HeatCurve` (`15.b7s.tsp:663`) | EXP | Pente de la courbe de chauffe |
| 0x10 | `Hc1MaxFlowTempDesired` (`15.b7s.tsp:671`) | EXP °C | Départ max (fin de courbe) |
| 0x12 | `Hc1MinFlowTempDesired` (`15.b7s.tsp:680`) | EXP °C | Départ min |
| 0x14 | `Hc1SummerTempLimit` (`15.b7s.tsp:688`) | EXP °C | Seuil T° ext « été » (chauffe OFF au-dessus) |
| 0x15 | `Hc1RoomTempSwitchOn` (`15.b7s.tsp:696`) | rcmode | Modulation par T° de pièce (thermostat/AF) |
| 0x1A | `Hc1MixerMovement` (`15.b7s.tsp:704`) | EXP | Mouvement vanne mélangeuse (<0 ferme, >0 ouvre) |
| 0x1B | `Hc1Status` (`15.b7s.tsp:720`) | UINT8 | État du circuit HC1 |
| 0x1C | `Hc1HeatCurveAdaption` (`15.b7s.tsp:712`) | EXP | Adaptation auto de la courbe |
| 0x1E | `Hc1PumpStatus` (`15.b7s.tsp:728`) | UINT8 | État pompe HC1 |

### 6.10 miPro/VRC 700 — Registres de zone complémentaires (bloc `02 00 03 0Z`)

`read_cmd` = `15b524060200030{X}<R>00` avec `{X}` = 0 (zone RAD) / 1 (zone
PLAFOND), valeur pos. 5. Source zone 1 : `15.b7s.tsp:996-1168` ; zone 2 :
`15.b7s.tsp:1172-1340` (mêmes registres). ⚠️ `opmode` : garder le mapping
miPro 0/1/3 = off/auto/night (§5.1) — le mode `day` (2) n'existe pas sur le
miPro R.

| R | Modèle (Z1) | Type | Description |
|---|---|---|---|
| 0x01 | `Z1OpModeCooling` (`15.b7s.tsp:1009`) | opmode | Mode refroidissement de la zone |
| 0x02 | `Z1CoolingTemp` (`15.b7s.tsp:1017`) | EXP °C | Consigne refroidissement |
| 0x03/0x04/0x05 | `Z1HolidayStart/EndPeriod`, `Z1HolidayTemp` (`15.b7s.tsp:1025,1033,1041`) | HDA3 / EXP °C | Période et consigne vacances |
| 0x07 | `Z1DayTemp` (`15.b7s.tsp:1057`) | EXP °C | Consigne **jour/confort** (vs 0x14 = consigne active) — **retirée de la config le 2026-12-23** : miPro R sans mode `day` |
| 0x08 | `Z1QuickVetoTemp` (`15.b7s.tsp:1065`) | EXP °C | Override manuel temporaire (Quick Veto) |
| 0x09 | `Z1NightTemp` (`15.b7s.tsp:1081`) | EXP °C | Consigne **nuit/réduit** (= 22 °C chez nous) — **configurée en clés 33/34 (write_cmd préparé)** ; même registre que `Z1SetbackTemp` (`15.ctls2.tsp:1618`, bornes 5–30 pas 0,5) |
| 0x0C/0x0D | `Z1BankHolidayStart/EndPeriod` (`15.b7s.tsp:1089,1097`) | HDA3 | Période jours fériés |
| 0x0E | `Z1SFMode` (`15.b7s.tsp:1105`) | sfmode | Mode spécial de la zone |
| 0x13 | `Z1RoomZoneMapping` (`15.b7s.tsp:1128`) | zmapping | Affectation de la sonde de pièce |
| 0x16 | `Z1Shortname` (`15.b7s.tsp:1145`) | STR (6 car.) | Nom court de la zone |

Registre à part (identifiant complet `06 00 09 01 07 00`) :

| `read_cmd` | Modèle | Type | Description |
|---|---|---|---|
| `15b52406060009010700` | `RoomHumidity` (`15.b7s.tsp:1072`) | EXP % | **Humidité de pièce** (commentaire du `.tsp` : « zone 1 only? ») |

### 6.11 VR_70 (0x52)

| Commande | Modèle | Description |
|---|---|---|
| B5 23 04 02 00 (passif, `52b523040200`) | `Mc1Operation` (`52.vr_70.tsp:44`) | Circuit mixé MC1 : status, départ demandé, pompe, mélangeur — **non câblé chez nous** (seul MC2 est utilisé, clé 17) |
| B5 23 09 00 (obs. §8.2, doc VRC 700 p. 33, #483) | — | Configuration entrées/relais du VR_70 (12 lignes) — lecture seule, intérêt diagnostic |

### 6.12 ECS (0x25, `25.ehp.hwc.tsp`) — sous réserve d'un ballon

`hwctemp` est invalide chez nous (§3.1) : l'existence d'un circuit ECS dédié
est à confirmer par le scan avant toute config.

| Registre | Modèle | Type | Description |
|---|---|---|---|
| B5 09 0D/0E 2B 00 | `OperatingMode` (`25.ehp.hwc.tsp:19`) | hwcmode | Mode ECS (Register : lecture + écriture) |
| B5 09 0D/0E 82/83 00 | `StorageTempDesiredStop/Start` (`25.ehp.hwc.tsp:23,29`) | D2C | Consignes arrêt/démarrage charge (écriture `install`) |

### 6.13 Pistes communautaires non observées sur notre bus

À ne configurer qu'après capture dirigée (aucune trame vue chez nous au
10/12) :

- **B5 12 06 13** : pression ×10 + débit (l/h) + état pompe, variante
  « cousine » de notre `B5 12 06 0b` (#689, #690 §6, obs. §8.2).
- **B5 05 02 5C 00** (`CoolingStatus`) et **B5 08 02 09 00** (`SystemStatus`) :
  broadcasts ~1/min chez #641 (obs. §7 point 8).
- **B5 07 02 09** : enveloppe de consigne de départ = 2 × consigne (obs. §7
  point 2, #690) ; **B5 07 01 0A** : deux limites + bit « refroidissement
  disponible » (#676).

### 6.14 Synthèse : quoi choisir en priorité

- **Sécurité/santé installation** : `MaintenanceDue` (6.8). Les trois
  registres de pression du bus sont **tous invalides chez nous** (essais du
  15/12/2026, clés 35–37 retirées de la config ensuite) : `WaterPressure`
  miPro 0x39 (`0x7fffffff`, §3.12), `FlowPressure` FF32 3D et `SourcePressure`
  FF32 3E (`02 ff 01`, §3.11, §6.1) — la HMU SW 0305 ne les expose pas.
  Restent à tenter : `B5 12 06 13` (pression ×10 côté FMU, 6.13) ou une sonde
  externe.
- **Performance (COP réel)** : `YieldHc` + `CopHc` (6.2) croisés avec la clé 20
  (`CurrentConsumedPower`) ; `PrEnergySum*` (6.8) pour les compteurs
  mensuels/annuels sans utility meter côté HA.
- **Suivi d'usage** : compteurs FF34 complémentaires (6.3) et `RunStats` (6.5)
  pour cycles/jour ; `BuildingCircuitFlow` (6.1) pour le débit.
- **Confort/pilotage** : `Z*NightTemp` (6.10, consigne
  réduit configurée au miPro — **fait : clés 33/34 le 2026-12-14**,
  obs. 22 °C, validées en écriture le 2026-12-15 et 2026-12-23),
  `Z*QuickVetoTemp`,
  `Hc1FlowTemp` (départ mesuré), `Hc1MixerMovement`, `RoomHumidity`.
  Note : `Z*DayTemp` retiré de la config le 2026-12-23 (miPro R sans mode
  `day`, menu Off/Auto/Réduit = 0/1/3).
- **À éviter** : famille `B5 09 54` RunData (6.7, ne répond pas), menus de
  test `B5 14` et VWZIO (niveau service, interdits d'exposition — fact n°5),
  écritures `install`/`service` (6.6, 6.12).
