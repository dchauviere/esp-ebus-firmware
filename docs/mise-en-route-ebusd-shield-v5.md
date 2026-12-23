# Adaptateur eBUS Shield v5 — mise en route ebusd pour les captures

Document de travail : matériel disponible et procédure de démarrage d'ebusd pour les
captures du bus de la PAC Saunier Duval. Toutes les options citées sont vérifiées dans
le dépôt local `ebusd/` (chemin:ligne) ; les valeurs par défaut l'éventuel hors dépôt
sont marquées « à confirmer sur place ».

## 1. Matériel : eBUS Adapter Shield v5

- Adaptateur officiel de l'écosystème ebusd (documentation : <https://adapter.ebusd.eu/v5/>),
  basé ESP32, alimenté par sa propre alim — ne jamais l'alimenter depuis les bornes eBUS.
- Supporté nativement par ebusd en **protocole enhanced** : « enhanced ebusd protocol
  allowing arbitration to be done directly by the hardware, e.g. for recent
  eBUS Adapter Shields C6, Stick, and v5 » (`ebusd/README.md:26-30`). L'arbitrage est
  fait dans le matériel de l'adaptateur, avec un timing plus sûr que toute implémentation
  logicielle (cf. l'analyse d'esp-ebus : `esp-ebus-firmware/` + `ebus-lib/` (à la racine) + `.scratch/esp-ebus-analysis/`).
- Auto-découverte réseau par mDNS supportée : l'option `-d mdns:` est « only for
  eBUS Adapter Shield » (`ebusd/src/ebusd/main_args.cpp:138-147`).

Conséquence projet : **pas besoin du firmware esp-ebus ni d'une carte danman** pour
l'exploitation. Les forks `esp-ebus-firmware/` et `ebus-lib/` (à la racine) sont la
base de travail du firmware à adapter au Shield v5 (cf. `AGENTS.md`, objectif actuel).

## 2. Démarrage ebusd en lecture seule (campagne de capture)

Principe (fait structurant n°5 de `AGENTS.md`) : toujours démarrer en lecture seule.
L'option `-r/--readonly` (« Only read from device, never write to it ») est appliquée
dès le démarrage (`ebusd/src/ebusd/main_args.cpp:148,251-252`) — ebusd n'émet alors
rien, même pas le scan initial si on ne le demande pas explicitement.

1. **Installer ebusd** : paquet officiel, ou image Docker `john30/ebusd`. Sur Docker,
   le réseau doit supporter le multicast pour `mdns:` (note de `main_args.cpp:140-141`) ;
   à défaut, utiliser `enh:<ip>:3333` avec l'IP fixe de l'adaptateur.
2. **Lancer en lecture seule** :
   ```bash
   ebusd -d mdns: -r
   # ou, si le mDNS ne passe pas :
   ebusd -d enh:<ip-shield>:3333 -r
   ```
3. **Vérifier le lien** : `ebusctl info` et `ebusctl state` (champ `signal`).
4. **Scanner** : `ebusctl scan full`, puis comparer la liste des participants au scan
   de référence du 2025-12-10 (`docs/observations-bus-pac-2025-12-10.md` §1) : HMU01
   0x03/0x08, VRC 700 0x10/0x15 et 0xEC, VR_70 0x52, VWZIO 0x71/0x76, FMU00 0xE8.
   Toute adresse nouvelle ou manquante invalide la capture en cours.
5. **Capturer** : `ebusctl grab` (active l'enregistrement de tous les messages,
   `ebusd/src/ebusd/bushandler.cpp:866-874`), attendre la fenêtre voulue, puis
   `ebusctl grab result` et sauvegarder la sortie dans `evidences/grab-<date>.log`.
   Les trames inconnues y apparaissent avec des indices de décodage
   (`bushandler.cpp:877-881`).
6. **Analyser** : passer le fichier au skill `ebus-grab-analyze` (parseur prêt à
   l'emploi), puis mettre à jour `docs/observations-bus-pac-*.md` après décodage.

Options utiles de capture brute : `--lograwdatafile=FILE` + `--lograwdatasize`
(`main_args.cpp:216-218`) pour garder les octets bruts, et `--enablehex`
(`main_args.cpp:195`) pour les commandes hex d'ebusctl — à réserver aux sessions
d'analyse, car `--enablehex` ouvre aussi l'injection (mais `-r` bloque l'écriture
réelle sur le bus).

## 3. Branchement Home Assistant (après validation des captures)

Une fois les lectures validées, exposer à HA via MQTT (ebusd en mode ebusd-compatible, cf. §4) :

- Options MQTT d'ebusd (`ebusd/src/ebusd/mqtthandler.cpp:62-90`) : `--mqtthost`,
  `--mqttport` (**0 par défaut = MQTT désactivé**, `mqtthandler.cpp:63`),
  `--mqttuser/--mqttpass`, `--mqtttopic` [ebusd], `--mqttjson[=short]` (:77),
  `--mqttretain` (:72), `--mqttint=FILE` (:79).
- Pour l'autodiscovery HA : `--mqttport=1883 --mqttjson --mqttint=/etc/ebusd/mqtt-hassio.cfg`
  avec le fichier `ebusd/contrib/etc/ebusd/mqtt-hassio.cfg` (entête :6 du fichier).
- Écritures : **ne pas activer** tant que le mode écriture n'a pas été délibérément
  décidé et testé ; `-r` reste l'état par défaut de toute session de travail.

## 4. Place dans le projet

- Ce mode « Shield v5 + ebusd » est le chemin de capture et d'exploitation immédiat.
- Objectif suivant : adapter `esp-ebus-firmware/` (+ `ebus-lib/`) pour que l'ESP32 du
  Shield v5 remplace ebusd lui-même (pilotage de la PAC depuis HA, sans exigence de
  compatibilité des topics ebusd — cf. fact 4 de `AGENTS.md`), via
  Ethernet W5500 (USR-ES1). Les chantiers et leurs points d'entrée dans le code sont
  listés dans `AGENTS.md` ; les enseignements d'architecture d'esp-ebus, dans
  `.scratch/esp-ebus-analysis/synthese.md` (§3 et §5).
