# Observations bus eBUS — PAC Saunier Duval (captures du 2025-12-10 et du 2025-12-11)

Document de travail : ce que les captures réelles du bus ont appris, pour reprendre
le travail plus tard. Méthode imposée par `AGENTS.md` : décodage structurel vérifié par
exécution (CRC8 poly 0x9B calculé sur flux échappé, table confrontée à
`ebusd/src/lib/ebus/symbol.cpp:38-65`), puis interprétation des champs depuis les `.tsp`
de `ebusd-configuration`. Tout ce qui n'est pas sourcé ci-dessous est marqué « hypothèse ».

## 1. Matériel capturé

- Capture passive `ebusctl` (aucun trafic du maître ebusd 0x31 pendant la fenêtre :
  ebusd n'émettait pas).
- Scan complet fourni :

```
08;Vaillant;HMU01;0305;8802;21;18;44;0010011923;1610;005339;N9
15;Vaillant;B7S00;0422;5503;21;18;42;0020197167;0082;007538;N9
52;Vaillant;VR_70;0109;2903;??;??;??;???0257508;0082;006281;??
76;Vaillant;VWZIO;0111;0103;21;18;40;0020231661;0082;005615;N2
e8;Vaillant;FMU00;0203;6502;21;18;44;0010011923;1610;005339;N9
ec;Vaillant;B7S00;0422;5503;21;18;42;0020197167;0082;007538;N9
```

## 2. Topologie du bus (faits vérifiés)

| Adresses | Ident | Rôle | Config applicable | Notes |
|---|---|---|---|---|
| maître 0x03 ↔ esclave 0x08 | HMU01, SW 0305, HW 8802 | contrôleur PAC (HMU) | `08.hmu.tsp` | la HMU est elle-même maître 0x03. **Pas** la variante `08.hmu.HW5103.tsp` (réservée HW 5103) |
| maître 0x10 ↔ esclave 0x15 | B7S00 | régulateur mural VRC 700 | `15.b7s.tsp` | le fichier `b7s` est bien le VRC 700 (namespace `_700`, commentaire « ,70000,VRC 700,700 110 ») ; c'est lui qui écrit `SetMode` et pilote le vr_70 |
| esclave 0x52 | VR_70, 0109/2903 | module d'acteurs/mixeur (relais, circuit MC2) | `52.vr_70.tsp` | adressé par le VRC 700 (0x10) |
| maître 0x71 ↔ esclave 0x76 | VWZIO, 0111/0103 | module hydraulique (VWZ MEH 61 côté Vaillant) | `76.vwzio.tsp` | **n'est pas ebusd** : c'est lui qui sonde la HMU (Status01 60×, State 55×, Errorhistory 44×, registres `3d32…5d32`) ; `76.vwzio.tsp` ne contient que des messages de test/service B5 14 05 |
| esclave 0xE8 | FMU00, 0203/6502 | **unité extérieure** de la PAC | aucune | même n° produit que la HMU (0010011923) ; sondée par la HMU (maître 0x03) en `B5 12 06` |
| 0x15 et 0xEC | B7S00 | le même VRC 700 (même n° série 0020197167) répond sous deux adresses | | |

Rôle du FMU00 confirmé par l'issue amont
[john30/ebusd-configuration#203](https://github.com/john30/ebusd-configuration/issues/203)
(ouverte fin 2020, « help wanted », **aucune PR liée**, rien non plus dans l'historique git
local toutes branches) : « FMU00: this is the outside unit (the heat pump itself) » ;
le 76 VWZIO y est décrit comme le module hydraulique VWZ MEH 61.

Choix d'adresse pour le futur ESP32 (au 2025-12-10) : maîtres occupés 0x03, 0x10, 0x71 ;
esclaves occupés 0x08, 0x15, 0x52, 0x76, 0xE8, 0xEC. Sniffer au démarrage avant de
réclamer une adresse (cf. skill `ebus-protocol`, section 4).

## 3. Messages décodés (layout vérifié)

Types et valeurs de remplacement vérifiés dans `ebusd/src/lib/ebus/datatype.cpp` :
UCH replacement 0xFF (ligne 1296), D1C replacement 0xFF (1358), D2B/D2C replacement
0x8000 petit-boutiste (1360/1362), UIN 16 bits petit-boutiste (1372). Dates : BDA 4 octets
= [jour BCD, mois BCD, jour-semaine ignoré, année 2000+BCD] ; BTI = BCD|REV → fil
[sec, min, heure] (ordre inversé) ; HDA3 = [jour, mois, année] BCD ; VTM = minutes depuis
minuit, 16 bits LE.

| Message | Fil (sans QQ/ZZ/CRC) | Décodage | Source |
|---|---|---|---|
| `hmu.SetMode` (écrit par VRC 700, 17×) | `B5 10 09 00 00 7d ff ff ff 06 00 00` | hcmode=0 auto ; flowtempdesired=0x7D=62,5 °C ; hwctempdesired=0xFF invalide ; hwcflowtempdesired=0xFF ; bits 0x06 → disablehc=0, disablehwctapping=1, disablehwcload=1 ; bits2 0x00 → remoteControlHcPump=0, releaseBackup=0, releaseCooling=0 | `hcmode_inc.tsp` modèle `SetMode` |
| `SetMode` vers VWZIO (0x76) | `B5 10 09 00 00 00 ff ff ff 01 00 00` | hcmode=auto, flowtempdesired=0, disablehc=1 | idem |
| Broadcast `Vdatetime` | `B5 16 08 00 00 08 12 09 12 03 26` | ext 0x00 ; 12:08:00 ; 09/12/2026, dow=3 | `broadcast.tsp` `Vdatetime` (BTI/BDA) |
| Broadcast `Outsidetemp` | `B5 16 03 01 24 06` | ext 0x01 ; D2B LE 0x0624 = 6,1 °C | `broadcast.tsp` `Outsidetemp` |
| `hmu.Status01` (60×) | `B5 11 01 01` / rép `09 5a 4b 00 80 ff ff 01 00 ff` | flowtemp=45,0 °C ; returntemp=37,5 °C ; outsideTemp=0x8000 **invalide** ; hwctemp=0xFF invalide ; storageTemp=0xFF invalide ; pumpstate=on ; +2 octets finaux non définis (commentaire « potential last byte: currentmode » dans `hcmode_inc.tsp`) | `hcmode_inc.tsp` `Status01` |
| `hmu.State` (55×) | `B5 11 01 07` / rép `05 5d 43 01 01 09` | energy UCH=93 ; energy UIN16=323 kWh ; onoff=on ; state=0x09=heating | `08.hmu.tsp:19-29`, enum `Values_state` ligne 1627 |
| `hmu.Errorhistory` (44×) | `B5 03 03 01 01 09` / rép `08 02 06 03 31 03 26 19 02` | status=0x02 ; 12:54 (VTM 774 min) ; 31/03/2026 (HDA3 BCD) ; code erreur 537 (0x0219, **absent** de l'enum `errors` de `_templates.tsp`) | `errors_inc.tsp` `Errorhistory`, `_templates.tsp:342` |
| `vr_70.SensorData` (16×) | `B5 23 01 03` / rép `0f 00 80 00 80 00 80 00 80 67 02 3b 02 c8 7d 00` | s1–s4 = 0x8000 invalides ; s5=38,4 °C ; s6=35,7 °C ; 3 octets ignorés | `52.vr_70.tsp` `SensorData` |
| `vr_70.SetActorState` (17×) | `B5 23 08 01 14 ff 14 00 ff ff 00` | r1=on(20), r2=0xFF, r3=on, r4=off, r5=0xFF, r6=0xFF, s7=off | `52.vr_70.tsp` `SetActorState` |
| `vr_70.Mc2Operation` (17×) | `B5 23 04 02 01 01 49` / rép `02 01 0a` | circuit MC2 : status=on, flowtempdesired=36,5 °C | `52.vr_70.tsp` `Mc2Operation` |

Constat utile : sur cette installation, la température extérieure ne passe **pas** dans
`Status01` (0x8000 invalide) mais uniquement par le broadcast `Outsidetemp` émis par le
régulateur.

## 4. Messages non résolus (à décoder plus tard)

> Mise à jour après la seconde capture : voir §7 — les points 3, 4, 5, 6, 7 et 8 y sont
> enrichis (et le point 6 est résolu structurellement).
>
> Mise à jour 2025-12-11 (analyse des issues/PR amont) : voir §8 — les points 1, 4, 7
> (structure) et 8 sont désormais largement décodés ; le point 6 (FMU) est **résolu**.

ebusctl ne les nomme pas car ils sont absents des `.tsp` pour ces idents :

1. **`B5 11 01 00`** (ext 0, lu par 0x10 et 0x71) — rép 9 octets
   `7a 02 ff 71 0a 09 00 81 71` puis `d2 02 ff bb 0a 09 00 81 bb`.
   1er mot D2C LE = 39,6 puis 45,1 °C (départ vraisemblable) ; rép[8]==rép[3] dans les deux
   échantillons. Non défini même dans `08.hmu.HW5103.tsp`.
2. **`B5 11 01` vers VWZIO** (0x76) — même format que Status01, tout invalide sauf pump=off.
3. **`B5 07 02 09 58` → `5d 01`** et **`B5 07 03 0b ff ff` → `01 01`** (16×, écriture).
4. **`B5 09 02 28 02` → `02 00 03 05 20 01`** (5×). À noter : la classe 09 admet d'autres
   octets de commande que 0x0D/0x0E (cf. RunData HW5103 `B5 09 54 02 00` dans
   `08.hmu.HW5103.tsp:233`).
5. **`B5 12 03 0f 03 01` vers VWZIO → `00 80 00 00 80 ff 03`**.
6. **`B5 13 04 0d 00` vers VWZIO** — structure `Valuerange` de `general.tsp` (id=13, cur=0,
   min=3, max=3), lecture de bornes de réglage par le VRC 700.
7. **22 lectures `B5 1A 04 05 <xx> 32 <yy>`** de la part du VWZIO : registres 3 octets
   (même format que `TargetTempHwc` = `C6 32 07`), réponses `<écho> 08 2f <val> 01 00…`.
   Le TODO à `08.hmu.tsp:253` confirme que ces préfixes varient selon le HW
   (ff34/e534/b434 observés ailleurs ; ici `3d32…5d32`).
8. **15 lectures `B5 12 06 0b <id1> <id2> 00` de la HMU (0x03) vers le FMU (0xE8)** —
   rép 11 octets `c9 01 00 00 01 ff ff ff ff ff 00`, premier mot LE variant de 301 à 620
   (hypothèse non vérifiée : minutes de la journée). Modélisées dans l'ébauche
   `e8.fmu.draft.tsp` (annexe A).

## 5. Points d'attention installation

- **Horloge décalée** : le broadcast `Vdatetime` indique le 09/12/**2026** 12:08:00 et le
  jour de semaine (dow=3 = mercredi) colle avec 2026, pas 2025. À corriger sur le régulateur.
- **Erreur 537** dans l'historique (31/03, 12:54) — code absent de l'enum `errors` ;
  à lire sur l'afficheur du VRC 700.
- **flowtempdesired = 62,5 °C** écrit par le VRC 700 vers la HMU alors que le départ mesuré
  est 45 °C — surprenant pour une PAC ; à confronter à `hmu.TargetFlowTemp` (B5 1A 05 FF 32 1F)
  et à observer selon le fonctionnement (backup électrique ?).
- **SetMode : NN=09 pour 8 champs CSV** (`hcmode, flowtempdesired, hwctempdesired,
  hwcflowtempdesired, IGN:1, bits, IGN:1, bits2` de `hcmode_inc.tsp` / CSV archivé
  `hcmode.inc`). Les trames captées ont 9 octets DD ; la lecture du §3 (compatible avec un
  octet supplémentaire après `hcmode`, bits en DD[6] = 0x06/0x01) n'est **pas confirmée** :
  l'octet en DD[1] et la position des IGN restent à trancher. À lever par
  une capture dirigée en faisant varier une seule consigne (départ ou ECS).

## 6. Prochaines étapes

> (Mise à jour après la seconde capture : le point 1 est partiellement réalisé — un grab
> long a été analysé en §7, mais sans horodatage ni couverture d'une journée complète.)

1. `ebusctl grab` + `decode` sur une journée complète (méthode recommandée par john30 dans
   l'issue #203) pour identifier la sémantique des messages FMU et des registres `xx 32`.
2. Finaliser `e8.fmu.draft.tsp` (annexe A), le compiler en CSV, le charger via
   `--configpath` local, puis contribuer en amont sur l'issue #203.
3. Compléter `76.vwzio.tsp` (SetMode/Status01/Valuerange côté VWZIO) si besoin pour HA.
4. Vérifier horloge PAC et erreur 537 sur place.
5. Pour le firmware ESP32 : les lectures de la HMU utiles à HA sont déjà identifiées
   (Status01, State, TargetFlowTemp, FlowTemp, CurrentYieldPower/ConsumedPower,
   rendements et heures via `B5 1A 05 FF 32/FF 34`) ; démarrage en lecture seule,
   cf. `AGENTS.md` section sécurité.

## 7. Seconde capture — `evidences/grab1.log` (grab long, fourni le 2025-12-11)

### 7.1 Format du fichier (vérifié dans le code ebusd)

Fichier produit par `ebusctl grab result decode` : **uniquement les messages inconnus**
du CSV chargé (`mainloop.cpp:1664-1682` : `onlyUnknown = true` par défaut ;
`bushandler.cpp:218-221`), dédupliqués par clé (ZZ/PB/SB + jusqu'à 4 octets DD,
`bushandler.cpp:435-443`), chaque message étant suivi du décodage de **tous** les types
de données (`bushandler.cpp:270-312`).

- Ligne message : `QQ ZZ PB SB NN DD / NN DD = compteur` — l'octet `NN` (longueur) est
  affiché et égal au nombre d'octets DD qui le suivent (vérifié sur les 100 messages) ;
  le compteur d'occurrences est décimal (`bushandler.cpp:265-268`). Les messages
  maître-maître / broadcast (ZZ=0xFE) n'ont pas de partie esclave.
- **Pas d'horodatage** : impossible de corréler temporellement ; seules la dernière
  valeur vue de chaque message et les compteurs sont exploitables.
- Contenu : 100 messages uniques (dont 3 broadcasts), 588 occurrences. Par maître :
  VWZIO 0x71 = 308, VRC 700 0x10 = 222, HMU 0x03 = 58. Le VWZIO reste le poller dominant.
- Les messages *connus* du CSV (SetMode vers HMU, Status01 id 01 vers HMU, etc.)
  n'apparaissent pas — normale, ils sont décodés par ebusd.

### 7.2 Cadence : une boucle lente d'environ 58 cycles

Plusieurs compteurs convergent vers ~58 occurrences, suggérant une boucle lente commune
(les valeurs exactes dépendent de la durée de capture, inconnue) :

| Message | Compte | |
|---|---|---|
| `B5 11 01 01` VRC 700 → VWZIO (Status01) | 58 | |
| `B5 10 …` SetMode VRC 700 → VWZIO | 59 | |
| `B5 07 03 0b ff ff` VWZIO → HMU (écriture) | 57 | |
| `B5 12 06 …` HMU → FMU (lecture) | 57 | |
| somme `B5 12 03 0f <1|2|3> 01` VRC 700 → VWZIO | 15+5+38 = 58 | un id différent à chaque cycle |

À cadence plus rapide : `B5 11 01 00` vers HMU : 167 (157 VWZIO + 10 VRC 700), soit
~2,9 par cycle. Balayage de registres `B5 1A` : 79 lectures. `B5 09 02 28 02` : 15.

### 7.3 Le balayage `B5 1A` du VWZIO décodé (résout la structure du §4.7)

Les 79 lectures forment un balayage de registres HMU avec **le même mécanisme** que les
registres connus de la HMU (live monitor) :

- Fil : `71 08 b5 1a 04 05 <A> 32 <B>` → SB=0x1A, NN=04, DD = `05 <A> 32 <B>`.
  Même forme que l'exemple officiel de `08.hmu.tsp` (LiveMonitorDesiredSupplyTemp) :
  `3108b51a040500321f / 0a000805f0000000000000`, soit DD = `05 00 32 1f` = opcode 05 +
  adresse registre 3 octets `<A> <mid> <B>` (CSV archivé : PBSB `B51A`, ID `050032`).
  Pour la HMU : A=00/FF/E5…, mid=32/34/35, B=index ; ici mid=32 constant, A=0x1f…0x94.
- A couverts : `0x1f`, puis `0x21`–`0x94` avec un A sur trois absent
  (`0x20, 0x23 … 0x3b`, puis `0x3f, 0x42 … 0x93`), soit 79 registres, chacun lu une
  seule fois pendant la capture (compteur = 1).
- Réponse : NN=0x0a, DD = `<A> 08 2f <v> 00 00 00 00 00 00` — 3 octets IGN (écho de A,
  puis `08 2f` constants — cf. `08 05` dans l'exemple officiel), puis la valeur.
- **`v = 0x0d` pour 11 registres** (A = 0x21, 24, 27, 2a, 2d, 30, 33, 36, 39, 3c, 3d —
  tous avec B=00, et alignés sur 0x21 + 3k sauf 0x3d), `v = 0x00` pour les 68 autres.
  Hypothèses non tranchées : si D1C, v = 6,5 °C (proche des 6,1 °C extérieurs du 10/12) ;
  si UCH, v = 13. À re-tester lors d'une prochaine capture (le grab ne garde que la
  dernière valeur : des lectures rapprochées montreront si v varie).

### 7.4 Famille `B5 07` (nouvelle, absente de tous les `.tsp`)

- Lecture `B5 07 02` DD = `09 <r>` (VRC 700 → HMU, 10 lectures) → réponse 2 octets LE :
  r=00 → 0x032e=814 ; r=40 → 0x01e5=485 ; r=4a → 0x01c1=449 (×7) ; r=4b → 0x01bf=447.
  (Capture du 10/12 : r=58 → 0x015d=349.) Interprétés en D2C ÷16 : 50,9 / 30,3 / 28,1 /
  27,9 / 21,8 °C — ordres de grandeur de températures plausibles (hypothèse).
- Écriture `B5 07 03` DD = `0b ff ff` (VWZIO → HMU, 57×, ~1 par cycle lent) →
  acquittement `01`. Répétition régulière d'une même écriture : peine à interpréter
  sans contexte (keep-alive ? consigne ?).

### 7.5 Autres messages observés (tous absents des `.tsp`)

| Message | Fil (maître / esclave) | Compte | Remarques |
|---|---|---|---|
| `B5 12 02` VRC→HMU | `04 ff` → `01` | 2 | |
| `B5 13 02` VRC→HMU | `05 28` → `01` | 2 | |
| `B5 13 03` VRC→VWZIO | `04 0d 00` → `0d 00 03 00 00 00 03 00 03 00` | 10 | **Valuerange confirmé** : structure de `general.tsp` — id=0x000d=13, ign=3, cur=0, min=3, max=3 (le champ `def` n'est pas transmis sur le fil). Résout le §4.6 |
| `B5 12 03` VRC→VWZIO | `0f <id> 01` → `00 80 00 00 80 ff 03`, id ∈ {1,2,3} | 15/5/38 | complète le §4.5 : ids 1 et 2 aussi sondés, réponse identique |
| `B5 09 02` VWZIO→HMU | `28 02` → `02 00 03 05 20 01` | 15 | cf. §4.4 (5× au 10/12) |
| `B5 11 01 00` VRC+VWZIO→HMU | rép `a3 01 ff 00 04 08 00 80 00` | 10+157 | 3e échantillon du §4.1 ; `DD[8]==DD[3]` de nouveau vrai (3/3) ; `DD[0..1]` en D2C = 26,2 °C |

### 7.5 bis Broadcasts du VRC 700 (ZZ=0xFE, aucune définition dans les `.tsp`)

| Fil | Compte | Remarques |
|---|---|---|
| `10 fe b5 05 02 5c 00` | 10 | PB 0x05 = famille « write mode » (cf. `hwcmode_inc.tsp` : `wm` ext 0x2 = SetMode `hwcmode` UCH) mais 0x5c n'est pas une valeur `hwcmode` valide (0-3) ; en D1C, 0x5c = 46,0 °C (hypothèse : consigne diffusée) ; même compte (10) que les lectures `B5 11 01 00` du VRC 700 vers la HMU |
| `10 fe b5 08 02 09 00` | 1 | famille B5 08 totalement inconnue |
| `10 fe b5 10 02 06 01` | 2 | PB 0x10 = famille SetMode (`uw`), id 02 non défini en écriture ; DD `06 01` |

Rappel : un broadcast n'attend ni ACK ni réponse ; tous les esclaves l'entendent
(`protocol_direct.cpp:506-512`). Le CSV `broadcast.tsp` ne définit PB 0x05 broadcast que
pour les ext 0x06 (Load) et 0x27 (HwcStatus).

### 7.6 FMU (unité extérieure 0xE8) — deux progrès

1. **Nouvel id sondé** : `B5 12 06` DD = `0b 00 00 00 00 00` (57×) → id 0x0000,
   valeur réponse 0x0000 (`00 00 00 00 01 ff ff ff ff ff 00`, même gabarit que les
   15 ids du 10/12). L'espace d'adresses commence donc à 0. L'hypothèse « minutes de la
   journée » de l'annexe A n'est ni confirmée ni infirmée par ce point.
2. **Première écriture observée vers l'unité extérieure** : HMU (0x03) → FMU (0xE8),
   `B5 12 0a` DD = `0c 01 00 00 00 00 28 00 64 01` → acquittement `01` (1×).
   Aucune définition `B5 12 0a` en amont. À mettre en regard des lectures `B5 12 06`
   (même PB, SB différent : lecture vs écriture ?).

### 7.7 Rappels utiles pour le firmware

- Le grab ebusd déduplique par clé ZZ/PB/SB + 4 octets DD max
  (`bushandler.cpp:435-443`) : deux messages ne différant qu'au-delà du 4e octet DD
  seraient fusionnés dans un grab. À garder en tête si l'ESP32 expose un équivalent.
- Sur cette installation, tout ce qui n'est pas dans les `.tsp` tourne autour du couple
  VWZIO ↔ HMU ↔ FMU ; les familles `B5 07`, `B5 08` (broadcast), `B5 09 02`,
  `B5 12 02/03/06/0a`, `B5 13 02/03`, les broadcasts `B5 05/10` id 02 et le balayage
  `B5 1A` constituent la liste complète des inconnues au
  2025-12-11 (100 messages, liste exhaustive dans `evidences/grab1.log`).

### 7.8 Prochaines étapes propres à cette capture

1. Refaire `grab result decode` à quelques heures d'intervalle et comparer : les valeurs
   `v` du balayage `B5 1A` (0x0d vs 0x00), les lectures `B5 07 02`, et la liste des A
   balayés (si les registres diffèrent d'un grab à l'autre, le balayage est tournant sur
   un espace plus grand que 79 registres).
2. Enregistrer le grab **avec horodatage** (par exemple `grab result` lancé périodiquement
   par cron, ou trace ebusd complète) pour corréler les valeurs entre elles — le format
   grab actuel ne conserve que la dernière valeur de chaque message.
3. Étendre l'ébauche `e8.fmu.draft.tsp` avec l'id 0x0000 observé (§7.6) et garder la
   trame d'écriture `B5 12 0a` de côté avant toute écriture vers l'unité extérieure.

## 8. Apports des issues/PR amont john30/ebusd-configuration (2025-12-11)

Analyse de 766 issues/PR, lecture détaillée de ~45. Source principale : **l'issue/PR
[#763](https://github.com/john30/ebusd-configuration/pull/763)** (iMajna) qui décrit un
matériel **strictement identique** au nôtre (HMU01 SW 0305 / HW 8802, VWZIO 0111/0103,
FMU00 0203/6502, contrôleur en 10/15) — ses layouts s'appliquent donc directement à notre
génération classique, contrairement au corpus HW5103/HMUX0 (aroTHERM plus récents) qui
domine le reste des discussions. Les fichiers bruts (JSON issues + commentaires) sont dans
le scratchpad de session ; tout ci-dessous cite l'issue et, quand utile, l'auteur.

### 8.1 Résolutions par message (reprenant la numérotation du §4)

**Point 6 — `B5 12 06 0b` / `B5 12 0a 0c` HMU→FMU : RÉSOLU, c'est le ventilateur** (#763 ;
déjà visible dans les trames de #171) :

- Requête : `0b <rpm cible UIN LE> <2ᵉ UIN LE> 00` (le 2ᵉ ≈ 97 % de la cible sous
  680 rpm, cible − 677 au-dessus ; sens inconnu) — toutes les ~10 s.
- Réponse : `0b <rpm réel UIN LE> 00 00 01 ff ff ff ff ff 00` — les 9 octets finaux sont
  **constants**, pas des données. Nos valeurs 301–620 du §4.8/§7.6 sont donc des **tr/min
  de ventilateur** (`c9 01` = 457 rpm), et l'« id 0x0000 » = ventilateur à l'arrêt.
- Comportement : cible > 0 en chauffage/ECS (5 220/5 221 intervalles), **cible 0 pendant le
  dégivrage** → signal passif de dégivrage. Démarrage typique 350 → 300 → +38 rpm/5 s.
- L'écriture `B5 12 0a 0c 01 00 00 00 00 28 00 64 01` (§7.6) est **octet pour octet**
  celle de #763, interprétée comme configuration ventilateur constante (~1×/10 min) —
  à ignorer, pas une commande dangereuse.
- Mise à jour annexe A : remplacer « hypothèse minutes de la journée » par rpm ventilateur.

**Point 1 — `B5 11 01 00` = StateCompressor (ex-Status00) : décodé à ~80 %** (#763, avec
HMUX0 en contrepoint chez lars077) :

| octet | HMU01 (notre génération) |
|---|---|
| 0–1 | départ D2C (= `hmu FlowTemp`) |
| 2 | `ff` constant chez nous (`10` sur HMUX0) |
| 3 | **modulation compresseur × 2** (pas de 0,5 % ; 0xC8 = 100 %) |
| 4 | **phase** (codes 0, 2, 3, 6, 9, 10, 11, 12, 13, 14, 15–17 observés ; 12 = compresseur au mini avec départ > consigne → arrêt ~10 min après) |
| 5 | flags : bit 0 = running, bit 3 = demand (HMUX0 ajoute bit 4 = ECS) |
| 6 | `00` chez nous ; sur HMUX0 : octet de défaut (bit 0 défaut actif, bit 1 perte de pression) |
| 7 | bit 7 toujours à 1 ; bit 0 = côté chauffage ; bit 5 = dégivrage |
| 8 | **copie de l'octet 3** — explique notre observation DD[8]==DD[3] (3/3 échantillons §4.1/§7.5) |

⚠️ Le décodage de #743 (BAI00 : pression eau, modulation brûleur…) est une autre
génération — ne pas mélanger. Les codes de phase diffèrent entre générations
(HMUX0 : 0 standby, 1 prérun, 4 chauffage, 24 ECS, 110 dégivrage, cf. #690) : ne pas
fusionner les définitions sans condition sur l'ident. #763 le renomme `StateCompressor`.

**Point 4 — `B5 12 03 0f <id> 01` vers VWZIO = StatusDhw/WaterSide : décodé** (#598, long
fil consolidé ; même lecture chez #763 sur notre génération) :

- Les deux octets après `0f` sont des **données maître, pas un id** : octet 1 = bitfield
  « consommateur sélectionné » (bit 0 = demande chauffage/froid, bit 1 = pompe de
  circulation ECS), octet 2 = demande ECS (`01` normal, `02` chargement ballon, `00`
  idle). **Nos « ids » 1, 2, 3 (§7.5) sont donc ce bitfield** (3 = chauffage +
  circulation), avec ~1 message par cycle lent de 10 s — cohérent avec 15+5+38 = 58.
- Réponse 7 octets : **stockage D2C | multifunctioninput UCH | supply D2C | pression eau
  UCH /10 | 1 octet final**. Notre réponse `00 80 00 00 80 ff 03` = pas de sonde ballon,
  pas de MFI, supply invalide, pas de donnée pression, octet final **03** — valeur
  observée constante sur le matériel identique de #763 (sur HW5103 : `ff`).
- `supplytemp` suit le départ HC hors charge ECS et la sortie compresseur sinon
  (r = 0,993, #598).

**Point 3 — `B5 09 02 28 02` → `02 00 03 05 20 01` : décodé, identification étendue**
(#745, mruessler) : format `02 00` (version) + **SW sur 2 octets BCD/LE** (`09 02` pour
SW0902 chez lui, **`03 05` = notre SW 0305** ✓) + softwareProductNumber UIN LE
(`5f 01` = 351 pour HMU03) + `00` + nom produit (« HMU03 » ; tronqué dans notre capture à
`02 00 03 05 20 01`). C'est la requête d'identification que la passerelle myVAILLANT envoie
au boot — même trame observée chez #743 côté BAI.

**Point 7 — balayage `B5 1A 04 05 <A> 32 <B>` : structure comprise** (cadre #598/#607 ;
portée #728) :

- `05` = lecture, **`<A>` = compteur de séquence** (écho en tête de réponse), pas un
  registre ; registre lu = **0x32xx** (registre-hi 0x32, octet bas B) — le VWZIO lit en
  rafale les D-codes 0x32xx de l'HMU. #728 : un balayage complet ne renvoie des données
  que dans les blocs 32 à 35.
- Réponse `<A> 08 2f <v>…` : écho du compteur + `08` = forme « valeur mesurée » (l'autre
  forme `02` = paramètre avec min/max/step) + **`2f` = octet de type** (non recensé à ce
  jour dans les tables types connues : `3e`=°C/16, `2c`=bar/10, `35`=kW/10, `27`=h,
  `25`=°min, `1b`=% — cf. #690/buliwyf42, #540) + valeur U16 LE.
- `02 ff 01` en réponse = « pas de données pour ce registre » (transitoire ou permanent
  selon config, #598).
- La réponse `01 ff` du §4.3 (`B5 07 03`) reste à part (écriture, voir 8.2).

**Point 2 — famille `B5 07` : en grande partie comprise** (#641, #676, #690 §9) :

- `B5 07 02 09 <r>` : **`<r>` = 2 × température cible de départ** (coïncidence 99,98 %
  avec Hc1ActualFlowTempDesired en chauffe ; 0 hors chauffe). La réponse 2 octets LE est
  une **valeur d'enveloppe fonction de (paramètre, température extérieure en direct)**,
  plafonnée à 75 °C, quantifiée en 0,5 °C — pas une température capteur. #690 : le
  basculement de `<r>` se fait à température extérieure fixe (~0,35 K par pas). Nos
  lectures (§7.4 : 814, 485, 449, 447 raw) s'interprètent dans ce cadre.
- `B5 07 01 0a` (variante) : réponse `03 XX YY ZZ`, XX/YY = deux limites d'enveloppe en
  0,5 °C (join à 75 °C ≈ 19,7 °C ext), **ZZ bit 0 = refroidissement disponible**
  (confirmé par retrofit, #676).
- **L'écriture `B5 07 03 0b ff ff` reste inexpliquée** (aucune issue) — à documenter par
  capture dirigée en variant la consigne.

**Point 8 — broadcasts du VRC 700 : nommés** (#707 ; cadences banales, #641) :
`B5 05 02 5c 00` = **CoolingStatus** (0=off ; 0x5c probablement « on » en D1C = 46 °C,
hypothèse §7.5 à réviser), `B5 08 02 09 00` = **SystemStatus** — tous deux émis ~1/min et
~1/10 min par n'importe quel régulateur Vaillant (1 975 et 198 occurrences en 33 h chez
#641). `B5 10 02 06 01` reste non couvert (famille SetMode, sous-commandes 02/09 vues
ailleurs).

**Points restés ouverts** : `B5 12 02 04 ff` (famille StatusCirPump/commande module —
`02 00`/`02 64` = circulation off/on chez #598/niltrip ; notre id 04 non couvert),
`B5 13 02 05 28` (exactement le même message non décodé chez #641 ; famille B513 =
télémétrie « panneau en service » chez #743), `B5 10 02 06 01`, et le status/erreur 537.

### 8.2 Autres faits directement applicables

- **Errorhistory en BCD** (#740, confirmé sur 4 familles ; PR #662) : heure = `BTM`,
  date = `BDA:3` (le CSV amont actuel `VTM`/`HDA:3` décode faux) ; entrée 8 = marqueur de
  fin de liste ; 1–2 octets de fin non décodés par entrée. Notre décodage manuel BCD
  (§3) était donc correct. **L'erreur 537 n'apparaît nulle part** ; l'enum est
  objectivement incomplète (#754 : 8 codes manquants dont 176 limite puissance externe,
  203 test d'actionneurs, 290 délai démarrage compresseur ; S.285 inversé). Index 03 =
  statut courant, index 01 = historique (#690).
- **`hmu.Status01`** : les 2 derniers octets finaux sont `00 ff` constants → **IGN**
  (#598 ; le 9ᵉ octet est `ff` dans 100 % de 500 000+ trames sur HW5103/HMUX0). Le
  commentaire « potential last byte: currentmode » de `hcmode_inc.tsp` peut être clos.
  `hmu State` champ 3 : **25 = demande mais pas démarré** (aussi pendant blocage EVU),
  **27 = pré-run ~60 s puis marche** (#690) ; variante `B5 11 07` : bit 0x02 = compresseur
  on, 0x04 = résistance demandée (#728).
- **B7S00 = alias OEM Saunier Duval du VRC 700** — PR **#619** (`15.b7s00.tsp`) testée
  matériellement sur le même couple SW 0422 / HW 5503 (n° série 0020197167 = le nôtre) :
  lectures ET écritures OK avec la définition VRC 700. En attendant la PR : copier
  `15.700.csv` en local suffit. **Point important pour le firmware : pour piloter, écrire
  aux registres du contrôleur (0x15) plutôt qu'un SetMode direct à la PAC** — le VRC 700
  réémet son SetMode toutes les 10–20 s (#604/#690) et écrase tout.
- **SetMode** : les deux `IGN:1` doivent devenir `setmode1`/`setmode2` (UCH) sinon la
  modulation reste au plancher sur certaines générations (#537, BAI) ; l'octet après
  `hwcflowtempdesired` doit rester `0xff` (#767). `releasecooling` bascule exactement
  avec la demande de froid (#624). Lecture passive OK : le contrôleur publie le SetMode
  en continu.
- **VWZIO HW 0103 (le nôtre)** : ⚠️ 9 des registres b51a définis pour HW5103 (appoint
  électrique `3246/3249/324a/324c`, `331a`, `b516 14`, …) **timeout** sur ce matériel
  (#598, buliwyf42) ; l'ancien CSV (#513) faisait surtout répondre la famille test
  `B5 14`. Ne pas plaquer les définitions HW5103 sur notre 0x76 sans test. Registres
  appoint utiles si répondants : `324c` = puissance appoint /10 kW (#609, échelle
  confirmée par pince ampèremétrique).
- **`B5 12 06 13` (VWZIO, pour référence)** : `06 13 <préfixe> <pression ×10> <débit U16
  LE l/h> <état>` ; état 5 = maintien interruptible ~8 s après arrêt débit, 6 = sans
  débit après ~495 s ; **préfixe passe à `04` pendant les dégivrages** (#689, #690 §6) —
  pas observé sur notre bus, mais c'est la cousine structurelle de nos `B5 12 06 0b`.
- **VR_70** : la config entrées/relais se lit en `b523 09 00` (12 lignes, doc VRC 700
  p. 33) — #483.
- **Registre 0x0B18 = `CurrentElectricPower` (SIN, watts)** sur notre génération : seule
  mesure de puissance incluant le standby (7–79 W) ; la famille `RunData` (`b509 54…`)
  ne répond pas sur HMU01 (#763). Trame : `f1 08 b5 09 03 29 18 0b` → `04 18 0b 32 04`.

### 8.3 Méthodes à retenir

1. **Export « EU Data Act » de l'app myVAILLANT** (#745, #690) : le JSON
   (`ebus.responses.interpreted`) contient les octets bruts + noms/valeurs/unités
   officiels Vaillant de chaque requête/réponse (24 169/24 169 payloads byte-exact chez
   mruessler). C'est la méthode décisive pour nommer nos inconnus restants (notamment les
   registres 0x32xx du balayage et les trames FMU). Artefact connu : l'export tronque
   parfois au premier octet.
2. **Prudence de polling firmware** (burmistrzak #604) : ne scruter activement que B509
   et les registres déjà interrogés par un maître existant ; b51a en lecture passive OK,
   écriture réservée aux valeurs éprouvées (`TargetTempHc/Hwc`, `BuildingPumpPower`).
3. `ebusctl grab result all` n'est pas un histogramme par payload (#598) ; pour corréler,
   préférer le log décodé horodaté (déjà noté §7.8 point 2).
4. Une installation n'exerce que sa configuration : les enums d'autrui peuvent être
   fausses pour la nôtre (deux corrections d'enum dans #598 ont exactement ce piège).

### 8.4 Issues/PR à surveiller

- **#763** (ouverte) : contient des définitions `.tsp` pour Status00/StateCompressor,
  registre 0x0B18, ventilateur FMU, VWZIO B512 0F — directement notre génération ; à
  suivre/soutenir et à recycler dans notre `e8.fmu.draft.tsp`.
- **#745** (ouverte, 28 commentaires) : gros ajout B509/B51A validé sur 6 installations
  avec l'export Data Act ; nomenclature officielle.
- **#619** (`15.b7s00.tsp`), **#662** (types BCD pour Errorhistory), **#754** (codes
  manquants), **#703** (compteurs YieldHc/TotalEnergyUsage sur 4 octets), **#719**
  (CurrentYieldPower doit être signé, SIN/10).



## Annexe A — ébauche `e8.fmu.draft.tsp`

Ébauche non testée, à ne pas committer telle quelle dans `ebusd-configuration/`
(dépôt de référence en lecture seule). Sémantique inconnue, voir sections 4.8 et 7.6.

```typespec
import "@ebusd/ebus-typespec";
import "./_templates.tsp";
using Ebus;
using Ebus.Num;
using Ebus.Dtm;
using Ebus.Str;
namespace Vaillant;

// @zz(0xe8)
namespace Fmu {
  // ,FMU00,FMU,0010011923
  //
  // EBAUCHE non testée, générée à partir d'une capture réelle du 2025-12-10
  // (PAC Saunier Duval, HMU01 SW 0305 / HW 8802 maître 0x03, FMU00 SW 0203 / HW 6502 esclave 0xe8).
  // Le FMU00 est l'unité extérieure de la PAC (cf. issue john30/ebusd-configuration#203).
  //
  // Seuls messages observés : lectures du maître HMU (0x03) :
  //   03 e8 b5 12 06 0b <id1_lo> <id1_hi> <id2_lo> <id2_hi> 00
  // réponse :
  //   0b <val_lo> <val_hi> 00 00 01 ff ff ff ff ff 00
  //
  // Observations brutes (id1/id2 en LE, valeur en LE) :
  //   0217/0206 -> 0x01c9 = 457
  //   012c/0123 -> 0x012d = 301   (demande répétée 8x, valeur stable)
  //   0238/0226 -> 0x01ea = 490
  //   014d/0143 -> 0x012e = 302
  //   025a/0247 -> 0x020f = 527
  //   015e/0153 -> 0x0141 = 321
  //   016e/0163 -> 0x0138 = 312
  //   027a/0266 -> 0x022f = 559
  //   0190/0184 -> 0x0147 = 327
  //   0293/027f -> 0x015c = 348
  //   029b/0286 -> 0x024b = 587
  //   02a3/028e -> 0x026c = 620
  //   01b2/01a4 -> 0x0167 = 359
  //   01d4/01c5 -> 0x018c = 396
  //   01f5/01e5 -> 0x01ab = 427
  // Hypothèse non vérifiée : valeur en minutes de la journée (5:01 à 10:20).

  /** structure de réponse observée (à confirmer) */
  model FmuValue {
    /** valeur 16 bits LE, signification inconnue */
    value: UIN;

    /** 9 octets non décodés : 00 00 01 ff ff ff ff ff 00 */
    @maxLength(9)
    ign: IGN;
  }

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x17, 0x02, 0x06, 0x02, 0x00)
  model Value0217 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x2c, 0x01, 0x23, 0x01, 0x00)
  model Value012c {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x38, 0x02, 0x26, 0x02, 0x00)
  model Value0238 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x4d, 0x01, 0x43, 0x01, 0x00)
  model Value014d {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x5a, 0x02, 0x47, 0x02, 0x00)
  model Value025a {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x5e, 0x01, 0x53, 0x01, 0x00)
  model Value015e {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x6e, 0x01, 0x63, 0x01, 0x00)
  model Value016e {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x7a, 0x02, 0x66, 0x02, 0x00)
  model Value027a {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x90, 0x01, 0x84, 0x01, 0x00)
  model Value0190 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x93, 0x02, 0x7f, 0x02, 0x00)
  model Value0293 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0x9b, 0x02, 0x86, 0x02, 0x00)
  model Value029b {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xa3, 0x02, 0x8e, 0x02, 0x00)
  model Value02a3 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xb2, 0x01, 0xa4, 0x01, 0x00)
  model Value01b2 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xd4, 0x01, 0xc5, 0x01, 0x00)
  model Value01d4 {}

  @inherit(FmuValue)
  @base(MF, 0x12, 0x6, 0xb, 0xf5, 0x01, 0xe5, 0x01, 0x00)
  model Value01f5 {}
}
```
