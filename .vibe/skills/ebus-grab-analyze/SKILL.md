---
name: ebus-grab-analyze
description: Charge ce skill quand un fichier "grab result decode" d'ebusd est fourni (ex. evidences/grab*.log) : parser le fichier, agréger les messages, comparer à des captures précédentes et croiser avec les .tsp sans ré-établir le format à chaque fois.
---

# Analyse d'un grab ebusd (`grab result decode`)

## Format du fichier (vérifié dans le code ebusd de ce dépôt — ne pas ré-établir)

Produit par `ebusctl grab result [decode]` et ne contient que les messages **inconnus**
du CSV chargé (`ebusd/src/ebusd/mainloop.cpp:1664-1682` : `onlyUnknown = true` par défaut ;
`ebusd/src/ebusd/bushandler.cpp:218-221`). Chaque message inconnu est dédupliqué par clé
(ZZ/PB/SB + jusqu'à 4 octets DD, `bushandler.cpp:435-443`) et suivi du décodage de tous
les types de données (`bushandler.cpp:270-312`).

- Ligne message (en colonne 0) : `QQ ZZ PB SB DD / NN DD = compteur`
  - partie maître affichée **sans** l'octet NN (skippé par `getStr`, `symbol.cpp:148-168`) ;
  - partie esclave affichée **avec** l'octet NN (vérifié empiriquement : le dump de types
    commence au 2e octet de la partie esclave) ;
  - les messages maître-maître et broadcast (ZZ=0xFE) n'ont **pas** de partie esclave :
    ligne `QQ ZZ PB SB DD = compteur` (pas de ACK ni de dump de types exploitables) ;
  - compteur d'occurrences **décimal** (`bushandler.cpp:265-268`).
- Lignes de dump de types : indentées d'un espace, format ` TYPE [hex=val, ...]`.
  Elles correspondent au **dernier** exemplaire vu du message : seules les valeurs de fin
  de capture sont disponibles. Les dumps `NTS:` peuvent contenir des octets NUL — lire le
  fichier en latin1, pas en utf8.
- **Pas d'horodatage** : aucune corrélation temporelle possible ; seulement les dernières
  valeurs et les compteurs (une boucle lente se devine par des compteurs convergeant
  vers le même ordre de grandeur).
- Les messages *connus* du CSV n'apparaissent jamais : un message absent du grab peut
  avoir circulé.

## Procédure

1. Lancer le parseur sur le(s) fichier(s) :

   ```bash
   node .vibe/skills/ebus-grab-analyze/parse-grab.js evidences/grab2.log
   # comparaison avec une capture précédente (nouveaux/disparus/delta compteurs/valeurs changées) :
   node .vibe/skills/ebus-grab-analyze/parse-grab.js evidences/grab1.log evidences/grab2.log
   # sortie machine :
   node .vibe/skills/ebus-grab-analyze/parse-grab.js --json evidences/grab2.log
   ```

2. Vérifier la structure : le parseur contrôle `NN == nombre d'octets DD` des deux
   parties et, si des dumps de types sont présents, que le dump commence bien au 2e
   octet de la partie esclave. Toute violation est signalée en `WARN`.
3. Croiser avec les `.tsp` de `ebusd-configuration/src/vaillant/` : `grep -rn
   'base(MF, 0x<pb>' src/vaillant/` (SB = 2e argument de `@base` après MF ; l'ID =
   octets DD). Consulter aussi `archived/en/vaillant/*.csv` pour la forme historique.
4. Confronter aux connaissances spécifiques à l'installation (topologie, familles déjà
   vues, hypothèses en cours) : `docs/observations-bus-pac-2025-12-10.md` — à mettre à
   jour après le décodage, comme l'exige `AGENTS.md`.
5. Interprétation des champs : types et échelles depuis le skill `saunier-duval-pac`
   (D2C ÷16, D1C ÷2, D2B ÷256, UIN LE 16 bits, replacement 0x8000/0xFF…). Toute valeur
   non sourcée reste une « hypothèse » explicite.

## Pièges connus

- Le grab ne garde que la dernière valeur de chaque message : pour voir une valeur
  évoluer, faire plusieurs `grab result decode` rapprochés dans le temps et les
  comparer avec le mode deux-fichiers du parseur.
- Un message inconnu peut disparaître du grab suivant simplement parce qu'il a cessé de
  circuler pendant la fenêtre — un compteur faible n'est pas une preuve de rareté.
- La clé de déduplication tronque à 4 octets DD : deux messages ne différant qu'au-delà
  seraient fusionnés dans le grab.
