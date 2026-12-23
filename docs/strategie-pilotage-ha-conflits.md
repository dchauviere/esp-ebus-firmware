# Stratégie de pilotage Home Assistant ↔ PAC et gestion des conflits miPro / Remote

Document de travail : architecture cible pour piloter la PAC Saunier Duval depuis
Home Assistant (HA) avec un minimum d'intermédiaires (idéalement **sans ebusd**),
en fonction des sondes de température Zigbee, sans entrer en conflit avec les
contrôleurs existants (miPro, Remote). Méthode : toute affirmation bus est sourcée
depuis `docs/observations-bus-pac-2025-12-10.md` (abrégé « OBS »), `AGENTS.md`
(faits structurants) ou les `.tsp` cités ; ce qui ne l'est pas est marqué « hypothèse ».

## 1. Architecture cible

```
Sondes Zigbee ──(Z2M/ZHA)──► Home Assistant ──(MQTT)──► Firmware ESP32 ──► bus eBUS ──► PAC
                             (régulation)                (topics ebusd)             HMU 0x08
                                                                    │
                     miPro 0x10/0x15 ◄──────── même bus ────────────┘
```

- **Un seul intermédiaire** : le firmware ESP32 (maître eBUS + client MQTT). Il
  implémente lui-même l'interface MQTT ebusd (topics `ebusd/<circuit>/<name>`
  + `/get`/`/set`, JSON, `ebusd/global/*`, découverte HA) — cf. `AGENTS.md` fait
  structurant n° 4. HA ne dépend alors ni d'ebusd ni d'aucun autre daemon.
- **Étape transitoire acceptée** : adaptateur shield v5 en mode bridge + ebusd
  distant (`ebusd -d enh:<ip>:3335`) pour les campagnes de capture et la
  validation des écritures avant que le firmware ne soit prêt (cf. OBS §6, et
  `.scratch/esp-ebus-analysis/synthese.md` §5). ebusd reste alors un
  intermédiaire provisoire, retiré ensuite sans changer les topics vus de HA.
- **La régulation vit dans HA** : les sondes Zigbee sont la mesure, HA calcule la
  consigne, le firmware n'est qu'un exécutant translucide (aucune logique de
  régulation côté ESP32, hypothèse d'architecture — à confirmer avec l'usage).

## 2. Où écrire sur le bus : trois niveaux possibles

| Niveau | Message | Verdict |
|---|---|---|
| A. SetMode direct à la HMU | `B5 10 00` (circuit `hmu`) | **À proscrire en concurrence du miPro** : le VRC 700 réémet son SetMode toutes les 10–20 s et écrase tout (OBS §8.2, #604/#690). Deux émetteurs = bascule permanente. |
| B. Consignes du contrôleur mural 0x15 (miPro) | famille `B5 24 02 …` (circuit `700`, cf. `15.700.tsp` = `15.b7s.tsp` pour notre B7S00, OBS §8.2 #619) | **Voie recommandée** : le miPro reste le seul émetteur de SetMode ; HA écrit la consigne, le miPro la transforme en SetMode cohérent. |
| C. miPro neutralisé + SetMode direct | `B5 10 00` | Cas avancé (miPro en mode off ou débranché). À n'envisager qu'après validation du niveau B. |

Définitions écrivables utiles sur le contrôleur (source `15.700.tsp`, tous
`@inherit(r_x, w_x)` donc lecture+écriture, ID à 5 octets = 01 <grp> 00 <ext> 00) :

| Message | ID (après `B5 24 02`) | Type | Rôle |
|---|---|---|---|
| `OpMode` | `01 00 00 7b 00` | `opmode` | mode opératoire des zones (select HA : auto/manual/off…) |
| `Z1ActualRoomTempDesired` | `01 03 00 14 00` | `tempv` (EXP) | consigne d'ambiance effective zone 1 |
| `HwcTempDesired` | `01 01 00 04 00` | `tempv` | consigne ECS |
| `HwcOpMode` | `01 01 00 03 00` | `opmode` | mode ECS |

Lectures de contrôle associées (mêmes modèles côté `r_3`/`r_6`) :
`Hc1ActualFlowTempDesired` (`01 02 00 07 00`, lecture seule — montre ce que le
miPro demande réellement à la HMU), `Hc1FlowTemp` (`01 02 00 08 00`),
`Z1RoomTemp` (`01 03 00 0f 00`, lecture seule).

> **Précision 2026-12-23 (validée au tap, CRC vérifiés)** : l'adresse
> d'écriture **dépend de la zone**. Zone 1 (bloc `03 00`) : écritures
> `OpMode` appliquées via l'esclave **0xEC**, refusées via 0x15. Zone 2
> (bloc `03 01`) : écritures appliquées via **0x15**, refusées via 0xEC.
> La même unité répond sous les deux adresses esclaves 0x15 et 0xEC (même
> n° de série 0020197167, cf. `observations-bus-pac-2025-12-10.md` §2). Les
> `write_cmd` de `pac.json` sont donc 08 = `ec…`, 09 = `15…`. Limite :
> `off` (0) n'est pas pris en compte sur la zone 2 (toutes adresses
> confondues) ; `auto`/`night` fonctionnent via 0x15. Les écritures de
> consignes float32 (SB `0a`, clés 12/13/31-34) vers 0x15 restent validées
> (NightTemp z1).
>
> **Précision 2026-12-23 (après-midi, corrigée)** : les écritures `OpMode`
> fonctionnent **si l'encodage est correct** — `opmode` est UIN **16 bits**
> (2 octets LE) : `write_cmd` NN=08 + profil `uint16` (commit `f6cc7f8`).
> Les trames historique NN=07 / valeur 1 octet étaient mal formées et refusées
> (DD=`02 03`), d'où la « limite off zone 2 » constatée plus haut. Validé sur
> le bus : z2 `OpMode=off` écrit via l'API, réponse `00 03`, relecture `0000`,
> tenue > 4 min. La télécommande RF reste hors bus (état interne miPro) et met
> la consigne de la zone à 5 °C quand elle est en `off`. Détail :
> `reference-champs-pac.md`, avertissement en tête.

## 3. Modèle de conflit et règles d'arbitrage

### 3.1 Qui écrit quoi (constaté sur le bus, OBS §2 et §7)

| Acteur | Adresse | Écritures observées |
|---|---|---|
| miPro (VRC 700 / B7S00) | maître 0x10 | `SetMode` vers HMU (17×), SetMode vers VWZIO, Valuerange, broadcasts horloge/T° ext, CoolingStatus, SystemStatus |
| VWZIO (module hydraulique) | maître 0x71 | écriture `B5 07 03 0b ff ff` vers HMU (~1/cycle), balayage registres `B5 1A` |
| HMU (contrôleur PAC) | maître 0x03 | lectures/écriture ventilateur vers FMU 0xE8 |
| Remote (télécommande RF du miPro) | **aucune** (hors bus) | pas d'acteur eBUS : ses ordres modifient l'état interne du miPro, qui les réémet ensuite lui-même (SetMode, consignes) |

Confirmé par l'utilisateur (2025-12-11) : le « miPro » est le régulateur mural
B7S00 / VRC 700 (0x10/0x15) et le « Remote » sa télécommande RF.

### 3.2 Règles

1. **Un seul émetteur de `SetMode` par circuit.** Le miPro le réémet toutes les
   10–20 s : toute écriture concurrente `B5 10 00` de l'ESP32 est perdue d'avance.
2. **HA pilote donc à travers le miPro** (niveau B) : consigne d'ambiance
   (`Z1ActualRoomTempDesired`) et mode (`OpMode`). Le miPro, qui connaît la loi
   d'eau, les bivalences et les protections, traduit en SetMode.
3. **Boucle de vérification** : après écriture, relire la même adresse ; si la
   valeur revient différente (le planning interne du miPro écrase la consigne
   externe), passer à la variante forte
   du niveau B : basculer
   `OpMode` en mode manuel avant d'écrire la consigne, ou en dernier recours le
   niveau C. **Précision 2026-12-14 (confirmé par l'utilisateur)** : les zones
   sont laissées en mode « réduit » (= `night` de `OpMode`, obs. 3) ; dans ce
   mode le planning interne du miPro ne commute pas et n'écrase pas une
   consigne externe écrite sur `Z1/Z2ActualRoomTempDesired` — la règle ne
   concerne que les modes `day`/`auto` où le planning commute les consignes.
4. **Single source de vérité côté HA** : une entité `select` « source de pilotage »
   (`miPro` / `HA`) pilote qui écrit quoi. En `miPro`, HA n'écrit rien (lecture
   seule) ; en `HA`, HA écrit la consigne selon les sondes Zigbee. Transition
   `HA → miPro` = ne plus écrire, le miPro reprend la main à son cycle suivant.
5. **Le Remote (télécommande RF du miPro)** : pas un acteur bus — tout conflit
   avec lui se manifeste uniquement comme un changement non sollicité de l'état
   du miPro. Détection : HA journalise toute variation de
   `Z1ActualRoomTempDesired` / du contenu de `hmu/SetMode` lu passivement qui ne
   suit pas une écriture HA dans le cycle précédent ; en source de pilotage `HA`,
   HA réécrit simplement la consigne à l'échéance du throttle (il n'y a pas de
   lutte au niveau bus puisque les deux « candidats » passent par le même unique
   émetteur SetMode) ; en source `miPro`, c'est le comportement attendu, rien à
   faire.
6. **Régulation multi-pièces** : le miPro gère **deux zones** (RAD + PLAFOND,
   cf. `configuration-installation-pac.md` §2 — cette règle corrige l'ancienne
   formulation « circuit HC1 unique »). La régulation pièce par pièce se fait
   **par les vannes Zigbee** (locales, hors bus) ; HA agrège **par zone**
   (RAD : max des consignes des vannes ouvertes ; PLAFOND : moyenne ou pièce de
   référence) → une écriture de consigne par zone, plus `OpMode=off` pour
   l'arrêt circuit quand toutes les vannes sont fermées. Un pilotage
   réellement par pièce côté PAC exigerait des acteurs par pièce (hors
   périmètre bus actuel).
7. **Sécurité** (AGENTS.md n° 5) : firmware démarré en lecture seule ; `/set`
   ignorés tant que le mode écriture n'est pas activé explicitement ; aucun
   message `@auth("install"|"service")` exposé ; garde-fous HA (plafond de consigne,
   repli en cas de perte des sondes Zigbee → stopper les écritures et repasser en
   source `miPro`).

## 4. Boucle de régulation côté HA

```
Sondes Zigbee ─► template/filter HA ─► consigne cible ─► automation (throttle ≥ 5 min)
    ─► MQTT publish ebusd/700/Z1ActualRoomTempDesired/set   (source = HA)
    ─► lecture retour ebusd/700/Z1ActualRoomTempDesired      (vérif R3)
```

- Throttle : écrire au plus toutes les 5 min et seulement si |Δ| ≥ 0,5 °C
  (pas du type `tempv`/D2C, cf. saunier-duval-pac §2) — hypothèse de cadence
  prudente, à ajuster après capture.
- Sujets MQTT à exposer côté firmware : `700/OpMode`, `700/Z1ActualRoomTempDesired`,
  `700/HwcTempDesired`, `700/Hc1ActualFlowTempDesired` (lecture),
  `hmu/SetMode` (lecture passive — voit les ordres du miPro),
  `hmu/Status01`, `hmu/State`, `hmu/FlowTemp`, `hmu/TargetFlowTemp`.
- Le topic `hmu/SetMode` en lecture passive sert d'arbitre visible : HA peut
  afficher en continu ce que le miPro demande réellement à la PAC.
- Implémentation : `homeassistant/pac_saunier_duval.yaml` (paquet HA : select
  « source de pilotage », moyenne des sondes Zigbee, automation d'écriture
  throttlée, détection de contre-ordre règle 5, repli de sécurité règle 7).
  Les `entity_id` des sondes y sont des espaces réservés à adapter.

## 5. Plan de validation (captures dirigées, bus réel)

Fait le 2026-12-23 : écritures `OpMode` et consignes validées en mode réduit
(détail dans `configuration-installation-pac.md` §5). Restent :

1. Piloter en `day`/`auto` : le SetMode réémis par le miPro suit-il la consigne
   externe ? la consigne relue tient-elle plus d'un cycle lent ? → tranche la
   règle 3.
2. Manipuler la télécommande RF (Remote) pendant un grab horodaté : vérifier
   que son effet n'apparaît bien que via les messages du miPro 0x10 (aucun
   nouveau maître sur le bus), et mesurer le délai Remote → SetMode réémis.
   (Constaté : la Remote n'émet aucune trame eBUS, état interne miPro seul.)
3. Mesurer la latence consigne → départ (pour caler le throttle HA).
4. Vérifier l'effet de `Z1OpMode=off` sur le relais circulateur RAD (VWZIO
   `SetActorState` r1/r3).

## 6. Questions ouvertes

- Le planning interne du miPro écrase-t-il une consigne externe écrite hors de
  ses plages ? (mode réduit/`night` : non — confirmation utilisateur
  2026-12-14 et écriture validée sur le bus le 2026-12-23 ; reste à vérifier
  en `day`/`auto`, plan §5.1)
- Acceptabilité fonctionnelle du throttle HA (5 min / 0,5 °C) face à la réactivité
  souhaitée : à ajuster après la mesure §5.4.
