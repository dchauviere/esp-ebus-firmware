---
name: saunier-duval-pac
description: Charge ce skill pour choisir, encoder ou décoder les messages eBUS d'une pompe à chaleur Saunier Duval (groupe Vaillant, MF 0xB5) — commandes B5 xx, registres, types de données, échelles, valeurs d'énumération, écritures autorisées. Source : evidences/ebusd-configuration/src/vaillant/ de ce dépôt.
---

# Messages eBUS d'une PAC Saunier Duval

Saunier Duval appartient au groupe Vaillant : ses PAC (Geosplit, Althea, HPI…)
parlent le dialecte Vaillant avec code fabricant **0xB5** et se pilotent via les
fichiers `evidences/ebusd-configuration/src/vaillant/`. Le contrôleur PAC est la
**Heat Manager Unit (HMU)**, ZZ 0x08, fichier `08.hmu.tsp` (+ variante `08.hmu.HW5103.tsp`).

## 1. Grammaire des définitions (TypeSpec → CSV)

- Fichiers `.tsp` compilés en CSV (`npx tsp compile --emit @ebusd/ebus-typespec evidences/ebusd-configuration/src/main.tsp`),
  servis sur https://ebus.github.io/<langue>/vaillant/.
- Circuit et ZZ sont déduits du nom de fichier : `ZZ.[IDENT.][CIRCUIT.][.HWvvvv][.SWvvvv]`
  → `08.hmu.tsp` = ZZ 0x08, circuit `hmu` ; `25.ehp.hwc.tsp` = ZZ 0x25, circuit `hwc`.
- Modèles de base (`src/vaillant/_templates.tsp:1093-1178`, MF = 0xB5) :

| Modèle | Commande filaire | Sens |
|---|---|---|
| `r` @base(MF,0x09,0x0D) | `B5 09 0D <registre…>` | lecture registre |
| `w` @write @base(MF,0x09,0x0E) | `B5 09 0E <registre…>` | écriture registre |
| `u` @passive @base(MF,0x09,0x29) | `B5 09 29` | mise à jour passive |
| `rm` @base(MF,0x04) | `B5 04 <id>` | lecture "mode" |
| `wm` @write @base(MF,0x05) | `B5 05 <id>` | écriture "mode" |
| `rt`/`wt` @base(MF,0x15) | `B5 15 …` | minuteries |

  `Register<T>` = lecture+écriture ; `InstallRegister`/`ServiceRegister` = écriture
  protégée (`@auth("install"|"service")`).
- Décorateurs : `@ext` (octets d'extension d'ID = décalage de registre), `@values`
  (énumération), `@divisor(n)` (valeur = brut/n), `@factor(n)`, `@minValue`/`@maxValue`/
  `@step`, `@unit`, `@constValue`, `@in`/`@out`, `@condition`, `@chain`, `@poll(n)`, `@qq`, `@zz`.
- Les écritures niveau install/service sont interdites d'exposition par défaut vers HA.

## 2. Types de données et échelles (`src/_templates.tsp`, `src/vaillant/_templates.tsp`)

| Gabarit | Type brut | Échelle | Plage |
|---|---|---|---|
| `temp` | D2C | ÷16 | −50…180 °C, pas 0,5 |
| `temp0` | UCH | 1 | 0…180 °C |
| `temp1` | D1C | ÷2 | 0…100 °C, pas 0,5 |
| `temp2` | D2B | ÷256 | −50…127 °C |
| `tempv` | EXP | flottant | haute résolution |
| `temps` | SCH | 1 | −50…127 °C |
| `percent` | D2C | ÷16 | 0…100 % |
| `energy`/`energy4`/`energye` | UIN/ULG/EXP | 1 / 1 / ÷1000 | kWh |
| `hoursum`/`hoursum2` | ULG/UIN | 1 | heures |
| `minutes4` | ULG | 1 | minutes |

Énumérations clés : `hcmode` `0=auto;1=off;2=heat;3=water` ; `hwcmode`
`0=disabled;1=on;2=off;3=auto` ; `hwcmode2` `0=off;1=on;2=auto;3=manual` ;
`onoff` `0=off;1=on` ; `pumpstate` `0=off;1=on;2=overrun;4=hwc`.
UCH : 0…254, 0xFF = invalide.

## 3. Commandes de pilotage (écriture)

| Message | Commande | Champs |
|---|---|---|
| **`hmu.SetMode`** (le message central) | **`B5 10 00`** | `hcmode` UCH (auto/off/heat/water), `flowtempdesired` D1C ÷2 °C, `hwctempdesired` D1C ÷2 °C, `hwcflowtempdesired` UCH °C, `disablehc` BI0, `disablehwctapping` BI1, `disablehwcload` BI2, `remoteControlHcPump` BI0, `releaseBackup` BI1, `releaseCooling` BI2 |
| `hmu.StatusCirPump` | `B5 12 00` | UCH `0=off; 100=on` |
| `hwc.SetMode` (ZZ 0x25) | `B5 05 02` | `hwcmode` UCH |
| `hwc.SetTempDesired` | `B5 05 01` | `temp0` °C |
| `hwc.SetFlowTempMin/Max` | `B5 05 0e/0f` | UCH °C |
| `hwc.OperatingMode` | `B5 09 0D/0E 2B 00` | `hwcmode` UCH |
| `hwc.StorageTempDesiredStop/Start` | `B5 09 0E 82/83 00` | `temp` D2C (install) |
| `cc.CirPumpED` (ZZ 0x23) | `B5 09 0D/0E E6 01` | UCH |

Pour l'ECS, `TargetTempHwc` (C6 32 07) est **en lecture seule** dans `08.hmu.tsp` :
la consigne ECS se change via `SetMode.hwctempdesired` (B5 10 00), les registres `hwc`,
ou l'unité salle (VRC 700 : `B5 24 02 … 01 00 04 00` ; sensoCOMFORT VRC 720 : 
`HotWaterCircuit.HwcTempDesired`, 35-70 °C pas 1).

## 4. Télémétrie (lecture)

| Message | Commande | Champs |
|---|---|---|
| `State` | `B5 11 07` | état UCH (1=ready; 9=chauffage; 0x11=refroidissement; 0xB=erreur; 0x81=chauffe ECS), énergie kWh |
| `Status01` | `B5 11 01` | départ D1C, retour D1C, extérieur D2B, ECS D1C, ballon D1C, pompe |
| `Status` | `B5 11 03` | temp D2C, 2× pression FLT bar, `hcmode2` |
| `Status16` / `DateTime` | `B5 04 16` / `B5 04 00` | température extérieure / horloge |
| Live monitor, base `B5 1A 05 FF32 <ext>` | | |
| — TargetFlowTemp / FlowTemp / TargetTempHc | ext 1F / 20 / 1C | `temp` D2C |
| — CurrentYieldPower / CurrentConsumedPower | ext 23 / 24 | D1B ÷10 kW |
| — CurrentCompressorUtil | ext 25 | percent D2C ÷16 % |
| — AirIntakeTemp / SourceTempIn / SourceTempOut | ext 26 / 22 / 27 | `temp` |
| — FlowPressure / SourcePressure (sw≥902) | ext 3D / 3E | D2C ÷4 bar |
| Rendements | ext 00/01/02 (jour), 0E/0F (mois), 10/11 (total HC/COP), 16/17 (ECS) | ÷10 kWh |
| Heures compteurs | base `B5 1A 05 FF34 <ext>` | 0 compresseur HC, 1 ECS, 2/3 pompe bâtiment, 6/7 vanne 4 voies, 0xd EEV, 0x51/52 ventilateurs |
| Totalisateurs | `B5 16 18 01/02` | kWh (rendement / consommation) |
| Mensuel | `B5 16 1A 01/02 n 0` | mois + kWh |
| RunStats compresseur | `B5 11 18 01/02` | minutes ULG + cycles |

## 5. Registres de configuration (lecture seule dans `08.hmu.tsp`)

Base `B5 1A 05 FF34 <ext>` : HeatCurve `8F 35 2D` (BCD ÷10, 0.1-4.0),
SummerSwitchOffTemp `8F 35 2E`, HcBivalencePoint `8F 35 2F`, HwcBivalencePoint
`8F 35 30`, MaxFlowTemp `8F 35 32`, MinFlowTemp `8F 35 33`, HwcChargeHysteresis
`8F 35 39`, ImmersionHeaterMode `C4 33 1E`, CompressorHysteresisHc `F8 34 43`,
HwcMode `52 34 44` (`0=eco;1=normal;2=balance`), TargetTempHwc `C6 32 07` (D2C).

RunData haute résolution (HW5103, base `B5 09 54 02 00 <ext 2 o>`) :
vitesse compresseur `0D 0A` (EXP r/s), puissance électrique `5B 0D` (EXP W),
haute pression `6A 09`, départs/retours FC 08 / 06 09 (EXP °C), EEV `28 0A`.

Messages service (`B5 03 00 03` live monitor, `B5 14 05 …` menu test,
`memory.tsp` RAM/EEPROM) : **ne jamais exposer via HA**.

## 6. Correspondance vers MQTT

Circuit (du nom de fichier) → topic ebusd : `hmu`, `ehp`, `bai`, `hwc`, `cc`, `mc`,
`700`, `720`, `350`… Exemples : `ebusd/hmu/FlowTemp`, `ebusd/hmu/SetMode`,
`ebusd/700/HwcTempDesired`. Écriture sur `ebusd/<circuit>/<name>/set`
(format payload : voir skill `ebus-mqtt-homeassistant`).

## 7. Ensemble recommandé pour Home Assistant

- **Lectures** : `hmu/State`, `hmu/Status01` (temps + T° ext), `hmu/TargetFlowTemp`,
  `hmu/FlowTemp`, `hmu/CurrentYieldPower`, `hmu/CurrentConsumedPower`,
  `hmu/CurrentCompressorUtil`, `hmu/CopHc`, `hmu/YieldHc*`, `hmu/HeatCurve`,
  `hmu/TargetTempHwc`, `hmu/HwcMode`.
- **Écritures** : `hmu/SetMode` (B5 10 00), `hmu/StatusCirPump`, registres `hwc`,
  consigne ECS via l'unité salle si présente.
- Toujours vérifier une commande inconnue dans `evidences/ebusd-configuration/src/vaillant/*.tsp`
  (et ses `@example`) avant de l'utiliser.
