# Configuration de l'installation — PAC Saunier Duval, zones et circuits

Document de référence pour le **contexte réel de l'installation** : configuration
hydraulique, zones de chauffe, paramétrage du régulateur miPro, équipements Zigbee
et contraintes de pilotage. Complète `docs/observations-bus-pac-2025-12-10.md`
(« OBS », topologie et messages bus) et `docs/strategie-pilotage-ha-conflits.md`
(« STRAT », architecture de pilotage) : ce document dit **ce que l'installation est**,
les deux autres disent **comment le bus se comporte** et **comment piloter sans conflit**.

Dernière mise à jour : 2026-12-11.

## 1. Topologie bus (résumé, détail dans OBS §2)

| Acteur | Adresse eBUS | Rôle dans l'installation |
|---|---|---|
| HMU (contrôleur PAC) | maître 0x03 / esclave 0x08 | heat manager de la PAC |
| miPro = VRC 700 / B7S00 | maître 0x10 / esclave 0x15 | régulateur mural, **maître des deux zones** (RAD + PLAFOND) ; seul émetteur de `SetMode` et pilote le VR_70 |
| Remote | hors bus | télécommande RF du miPro (pas d'acteur eBUS, cf. STRAT §3.1) |
| VR_70 | esclave 0x52 | module d'acteurs/mixeur (relais, circuit mixé MC2) |
| VWZIO | maître 0x71 / esclave 0x76 | module hydraulique |
| FMU | esclave 0xE8 | unité extérieure (ventilateur) |

## 2. Zones de chauffe

Le miPro gère **deux zones** (à distinguer du « circuit HC1 unique » évoqué par la
règle 6 de la STRAT, écrite avant que la configuration réelle ne soit précisée ;
la règle 6 est obsolète sur ce point).

### Zone 1 « RAD » — radiateurs, sous-sol

- **3 pièces** : bureau, salle de bain, chambre.
- **Émetteurs** : radiateurs équipés de **vannes thermostatiques Zigbee** pilotables
  depuis Home Assistant (consigne par pièce réglée dans HA ; la vanne se ferme
  d'elle-même quand la pièce atteint sa consigne).
- **Pilotage miPro** : zone configurée en « mode réduit » à 22 °C.
- **Contrainte de pilotage** : le circuit RAD doit être **arrêté quand toutes les
  vannes sont fermées**, pour que le circulateur de la zone ne force pas à vide.
  Prévu via l'écriture de `Z1OpMode` (circuit `700`, ID `B5 24 02 01 03 00 06 00`,
  valeurs `off: 0 / auto: 1 / night: 3` — le mode `day` (2) n'existe pas sur le
  miPro R, cf. §5, cf. `15.700.tsp` et
  `_templates.tsp:942`) avec mémorisation du mode précédent et hystérésis
  (~10–15 min toutes vannes fermées). **Non validé sur le bus** : cf. §5.

### Zone 2 « PLAFOND » — plafonds chauffants, rez-de-chaussée

- **4 pièces** : salon, cuisine, entrée/couloir, salle de bain/WC.
- **Émetteurs** : aucun acteur pilotable par pièce pour l'instant ; **à terme, une
  vanne Zigbee par pièce** est prévue.
- **Pilotage miPro** : zone configurée en « mode réduit » à 22 °C.
- **Hypothèse (à confirmer par capture)** : la zone 2 du miPro pilote le circuit
  mixé **MC2 du VR_70** — OBS montre le miPro émettant `vr_70.Mc2Operation`
  (`B5 23 04 02`) 17×/cycle avec un départ demandé de 36,5 °C, cohérent avec un
  plafond chauffant. Conséquence : **ne jamais écrire `Mc2Operation` en
  concurrence du miPro** (même logique que la règle 1 de la STRAT, mais sur le
  circuit mixé) ; la voie de pilotage reste l'écriture de
  `Z2ActualRoomTempDesired` (circuit `700`, ID `B5 24 02 01 03 01 14 00`,
  `15.700.tsp:1327` ; correction 2026-12-11 : l'octet de zone est le 4ᵉ octet du
  DD (`03 01` pour la zone 2, cf. base `*w` `02010301` du `15.700.csv` archivé),
  pas le dernier — l'ancienne forme `03 00 14 01` écrivait un paramètre inconnu
  de la zone 1) que le miPro traduit en loi d'eau.

## 3. Stratégie de pilotage par zone (état des décisions)

| Zone | Mesure | Consigne écrite par HA | Arrêt circuit |
|---|---|---|---|
| RAD | sondes Zigbee des 3 pièces, **filtrées : seules les pièces à vanne ouverte** (une vanne indisponible compte comme ouverte — fail-safe) | `ebusd/700/Z1ActualRoomTempDesired/set` ; consigne = max des consignes des vannes ouvertes | `Z1OpMode` = `off` si toutes vannes fermées, restauration du mode mémorisé sinon |
| PLAFOND | sondes Zigbee des 4 pièces (moyenne ou pièce de référence ; attention SDB RDC plus chaude) | `ebusd/700/Z2ActualRoomTempDesired/set` | **Réglage manuel uniquement pour l'instant** : `Z2OpMode` (select) et `Z2ActualRoomTempDesired` (number 5–30 °C) modifiables depuis HA, sans automatisation. La régulation automatique (offset de sonde, arrêt circuit si toutes vannes fermées) reste à écrire, quand les vannes RDC seront posées |

Commun aux deux zones : voie de niveau B de la STRAT (HA écrit la consigne, le
miPro seul émet `SetMode`), source de pilotage `miPro`/`HA`, throttle ≥ 5 min /
0,5 °C, détection de contre-ordre (règle 5) et repli de sécurité (règle 7)
**par zone** ; le repli doit restaurer `Z1OpMode`/`Z2OpMode` avant de rendre
la main.
Garde-fou ajouté côté RAD : si toutes les vannes sont fermées mais qu'une sonde
de pièce descend sous ~8–10 °C, forcer la restauration du mode (TRV défaillant).

Le paquet `homeassistant/pac_saunier_duval.yaml` actuel n'implémente encore que
la zone 1, sans la logique de vannes ; l'extension 2 zones et `Z1OpMode` reste à
écrire. En attendant, la zone 2 reste pilotable **manuellement** depuis HA via
les entités découvertes (select `Mipro Zone2 OpMode`, number
`Mipro Zone2 RoomTempDesired`) — aucune automation n'écrit sur ces commandes.

## 4. Sondes et équipements Zigbee

- Vannes thermostatiques Zigbee (zone RAD) : bureau, salle de bain, chambre —
  consigne par pièce pilotée dans HA, position de vanne exposée (utilisée pour
  la demande de la zone). Entity_id exacts : à consigner ici lors du câblage du paquet.
- Sondes de température Zigbee : une par pièce (3 en sous-sol, 4 au
  rez-de-chaussée). Entity_id exacts : à consigner ici.
- À venir : une vanne Zigbee par pièce du rez-de-chaussée (zone PLAFOND).

## 5. Validations et travail restant (état 2026-12-23)

### Validé sur le bus le 2026-12-23
- Écritures `OpMode` z1/z2 (clés 08/09, UIN 16 bits : NN=08 + profil `uint16`,
  commit `f6cc7f8`) : z2 `off` appliqué et tenu > 10 min, z1 no-op accepté.
- Écritures de consignes (clés 12/13 `RoomTempDesired`, 33/34 `NightTemp`) :
  aller-retour 22,0 → 21,5 → 22,0 tenu en relecture sur les deux zones.
- En mode réduit, écrire `RoomTempDesired` met aussi à jour `NightTemp`.

### Reste à valider sur le bus
1. **Pilotage en `auto`** : le planning du miPro écrase-t-il la consigne
   externe ? (STRAT règle 3) — seul le mode réduit est validé. Le mode `day`
   n'existe pas sur le miPro R (menu : Off/Auto/Réduit = 0/1/3).
2. **Tenue longue des `OpMode`** : observer si le planning réécrit `off`/`auto`
   au-delà de ~10 min et après redémarrage de l'adaptateur.
3. **Z2 → MC2** : changer la consigne z2 et vérifier que `vr_70.Mc2Operation`
   suit (tranche l'hypothèse du §2, zone PLAFOND = circuit mixé MC2).
4. **Effet de `Z1OpMode=off` sur le circulateur RAD** : le relais VWZIO
   `SetActorState` r1/r3 passe-t-il à off ? (validation de bout en bout de
   l'arrêt circuit « toutes vannes fermées »).
5. **Latence consigne → départ** par zone (cale le throttle HA).

### Côté Home Assistant (à implémenter)
6. Paquet `homeassistant/pac_saunier_duval.yaml` : select « source de
   pilotage » par zone, agrégation max des vannes ouvertes, arrêt circuit
   avec hystérésis 10–15 min, garde-fou sonde < 8–10 °C, détection de
   contre-ordre (STRAT règle 5), repli (règle 7). Actuel : zone 1 seule,
   sans logique vannes.
7. Consigner les entity_id des sondes et vannes Zigbee (§4).
8. Zone 2 : étendre la logique après pose des vannes RDC (actuellement
   pilotage manuel uniquement).

Rappels : ne jamais écrire `VR70/SetActorState`, `VR70/Mc2Operation` ni
`HMU/SetMode` (émis par le miPro, conflit). Les écritures exigent
`busWriteEnabled` (fact n°5).

## 6. Commandes de lecture pour le firmware

La configuration des commandes eBUS du firmware ESP32 vit dans
`esp-ebus-firmware/config/saunier-duval/pac.json` (clé, nom logique
`circuit/Message`, trame brute `ZZ+PB+SB+NN+DD…` — le firmware insère son
propre QQ à l'émission —, intervalle de polling, champs décodés avec leur
profil et leur entité HA cible). Référence détaillée champ par champ :
`docs/reference-champs-pac.md`. État actuel : 32 commandes, dont 6 avec un
`write_cmd` préparé (clés 08/09 `Z{1,2}OpMode`, 12/13
`Z{1,2}RoomTempDesired`, 33/34 `Z{1,2}NightTemp` —
inertes tant que le mode écriture
`busWriteEnabled` n'est pas activé, fact n° 5). Les écritures suivent la
STRAT (via le paquet HA, MQTT `ebus<id>/set/<clé>`).

**Note (2026-12-23)** : les clés 31/32 (`DayTemp`) ont été retirées de la
configuration. Le miPro R ne propose que 3 modes par zone (Off/Auto/Réduit
= 0/1/3), le mode `day` (2) n'a pas d'entrée menu et n'est pas utilisable.
Les consignes jour ne sont donc pas pilotables depuis HA.

(L'ancien fichier `commands-pac-saunier-duval.json` à la racine du dépôt,
obsolète, a été supprimé le 2026-12-14.)

- **Passives** (`interval: 0`, l'adaptateur n'émet rien, valeurs déjà présentes
  sur le bus) : `HMU/Status01`, `HMU/State`, `HMU/StateCompressor`,
  `Broadcast/Outsidetemp`, `FMU/FanRpm`, `VR70/SensorData` (s5/s6 = températures
  du circuit mixé), `VR70/Mc2Operation` (statut et départ demandé du MC2 = zone
  PLAFOND, écrit par le miPro 17×/cycle), `VR70/SetActorState` (relais r1/r3 =
  circulateur RAD, écrit par le miPro).
- **Polling actif 60 s** : `HMU/CurrentElectricPower` (registre B5 09, autorisé
  par #604), les registres `B5 1A` (TargetFlowTemp, puissances, heures
  compresseur…) et les paramètres de zone du miPro (0x15, famille `B5 24 06`) :
  `Mipro/Zone{1,2}/OpMode` (0=off, 1=auto, 3=night ; le menu du
  miPro R n'offre que Off/Auto/Réduit = 0/1/3, `day` (2) sans entrée menu),
  `Mipro/Zone{1,2}/ValveStatus`, `Mipro/Zone{1,2}/RoomTempDesired`,
  `Mipro/Zone{1,2}/RoomTemp`, `Mipro/Hc1ActualFlowTempDesired` (loi d'eau
  demandée par le miPro à la HMU), `Mipro/Zone{1,2}/NightTemp` (consigne
  nuit/réduit, ext 0x09) — write_cmd préparé ;
  **validées sur le bus le 2026-12-23** : clés 12/13 (`RoomTempDesired`
  z1/z2, aller-retour 22,0 → 21,5 → 22,0 avec relectures), clé 33
  (`NightTemp` z1) et clé 34 (`NightTemp` z2, restauration 5 → 22 °C).
  **Comportement miPro en mode réduit** : écrire `RoomTempDesired` met aussi
  à jour `NightTemp` de la zone (le « desired » effectif en nuit *est* le
  setpoint nuit) — une écriture de consigne suffit donc, mais vérifier les
  deux registres après un test.

Notes techniques vérifiées dans les sources :
- réponses `B5 24` : les 4 premiers octets esclave répètent le préfixe de
  requête (`02 00 03 0Z`), la valeur est en **position 5** (analogue prouvé par
  la trame réelle `B5 09 03 29 18 0b → 18 0b 32 04` et le `IGN:2`/`IGN:4` des
  bases `*r` des CSV archivés ; part par défaut esclave pour une lecture,
  `ebusd/src/lib/ebus/data.cpp:250-256`) ;
- les valeurs des zones miPro sont décodées : le miPro répond sur la famille
  `B5 24 06` en **float32 IEEE 754 LE** (profil `float32_celsius`, position 5),
  alors que `15.ctls2.tsp` déclare ces champs `tempv` (EXP) — l'observation du
  14/12/2026 (valeurs réalistes : consignes 22 °C, pièces 19,4/21,5 °C, loi
  d'eau 50,1 °C) a tranché contre le `.tsp` ; la référence à jour est
  `docs/reference-champs-pac.md` §3.8 et
  `esp-ebus-firmware/config/saunier-duval/pac.json` (clés 12–16, sans `_raw`) ;
- les commandes `Mipro/*` ont été validées en lecture sur le bus réel le
  14/12/2026 (cf. `docs/reference-champs-pac.md`, valeurs observées issues de
  `/api/v1/app/values`).
