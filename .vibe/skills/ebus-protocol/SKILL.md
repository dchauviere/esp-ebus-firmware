---
name: ebus-protocol
description: Charge ce skill pour implémenter, tester ou déboguer la couche eBUS (trames, CRC8, échappement, arbitrage, timings, machine à états) dans le firmware ESP32, ou pour décoder une trace eBUS brute. Toutes les constantes sont extraites et vérifiées du code source ebusd présent dans ce dépôt.
---

# Protocole eBUS — référence validée sur le code ebusd

Sources : `ebusd/src/lib/ebus/{symbol,protocol,protocol_direct,transport}.cpp/.h`,
`ebusd/src/ebusd/{bushandler,scan}.cpp`, `ebusd/docs/enhanced_proto.md`.
Les numéros de ligne renvoient au checkout de ce dépôt.

## 1. Couche physique

- **2400 bauds, 8N1**, half-duplex, bus 2 fils au repos MARK (haut, ~24 V).
  `ebusd/src/lib/ebus/transport.cpp:281-290`.
- Symbole = 10 bits (start+8+stop) ≈ 4,17 ms ; le code tolère 4,7 ms
  (`SYMBOL_DURATION_MICROS 4700`, `protocol.h:47-51`).
- Le bus ne transporte le SYN que via le générateur AUTO-SYN ; tout SYN reçu termine
  le transfert en cours.

## 2. Symboles réservés (`symbol.h:62-73`)

| Symbole | Valeur |
|---|---|
| ESC | 0xA9 |
| SYN | 0xAA |
| ACK | 0x00 |
| NAK | 0xFF |
| BROADCAST | 0xFE |

## 3. Formats de trame (vue non échappée)

Maître→esclave (MS) — le cas standard vers la PAC :
```
QQ ZZ PB SB NN DD[0..NN-1] CRC     ← partie commande (maître)
        ACK (0x00) | NAK (0xFF)    ← esclave adressé
        NN DD[0..NN-1] CRC         ← partie réponse (esclave)
ACK                                ← maître demandeur
SYN
```

Maître→maître (MM) : même partie commande, ACK du maître destinataire puis SYN
(pas de partie réponse) — `protocol_direct.cpp:528-533`.

Broadcast (ZZ=0xFE) : partie commande seulement, **aucun ACK**, le SIN final est émis
par le demandeur — `protocol_direct.cpp:506-512, 615-618`. Erreur CRC = rejet silencieux.

- NN max 255 par partie ; limite de champ de définition : 31 octets (`datatype.h:70`).
- QQ et ZZ ne sont **jamais** échappés.

## 4. Adressage (`symbol.cpp:209-270`)

- 25 adresses maître : les deux nibbles dans {0,1,3,7,F} (0x00, 0x01, 0x03, 0x07, 0x0F, 0x10…0xFF).
- Adresse esclave = adresse maître + 5 (ex. maître 0x31 ↔ esclave 0x36).
- Le nibble bas = classe de priorité (0x0 la plus forte … 0xF la plus faible).
- ebusd utilise par défaut 0x31 (`main_args.cpp:57`). L'ESP32 doit **sniffer le bus** au
  démarrage, collecter les adresses vues (`addSeenAddress`, `protocol.cpp:300-330`) et
  réclamer une adresse maître libre de **classe de priorité basse** (ex. 0x70, 0x71, 0x73, 0x77)
  en vérifiant aussi la liberté de l'adresse esclave QQ+5. Toute rémanence = conflit
  permanent (`m_addressConflict`, `protocol.h:338-346`).
- Classes ZZ métier (issues des fichiers de config, pas du code) : 0x08 contrôleur,
  0x10-0x17 circuits de chauffage, 0x23 circulation, 0x25 ECS, 0x26 circuit chauffage,
  0x50 mélangeur, 0x15 unité salle, 0xFE broadcast.

## 5. CRC8 et échappement — le piège n°1

- Polynôme **0x9B**, init **0x00**, table 256 entrées (`symbol.cpp:36-65`),
  mise à jour : `crc = table[crc] ^ octet` (`symbol.cpp:103-105`).
- Le CRC est calculé **sur le flux échappé** : un octet 0xA9 contribue deux pas de table
  (0xA9 puis 0x00), un octet 0xAA contribue (0xA9 puis 0x01) — `symbol.cpp:186-200`.
  L'octet CRC lui-même est échappé sur le fil à l'émission (`protocol_direct.cpp:262-270`).
- Échappement (seulement ces deux cas, `symbol.cpp:124-145`) :
  - 0xA9 → `0xA9 0x00`
  - 0xAA → `0xA9 0x01`
- Après réception d'un ESC, seul 0x00 (→0xA9) ou 0x01 (→0xAA) est légal ; tout autre
  octet = erreur, abandon du message (`protocol_direct.cpp:431-447`).
- L'état d'échappement est réinitialisé à chaque SYN (`protocol_direct.cpp:726`).

Implémentation de référence à porter telle quelle :

```c
// Émission : échapper d'abord, puis calculer le CRC sur le tableau échappé.
// symbol.cpp:186-200
if (value == 0xA9)      { updateCrc(0xA9, &crc); updateCrc(0x00, &crc); }
else if (value == 0xAA) { updateCrc(0xA9, &crc); updateCrc(0x01, &crc); }
else                    { updateCrc(value, &crc); }
```

## 6. Timings (`protocol.h:35-54`, `main_args.cpp:59-64`)

| Constante | Valeur | Rôle |
|---|---|---|
| SLAVE_RECV_TIMEOUT | 15 ms | attente ACK / réponse esclave (CLI : 25 ms) |
| SYN_INTERVAL | 40 ms | délai AUTO-SYN voulu après dernier symbole |
| SYN_TIMEOUT | 51 ms | attente max du AUTO-SYN |
| SIGNAL_TIMEOUT | 250 ms | absence de signal (5× SYN_TIMEOUT) |
| SEND_TIMEOUT | 10 ms | écho de l'octet envoyé |
| bus acquire timeout | 10 ms | délai pour poser QQ après SYN |
| retries | bus perdu 3, envoi échoué 2 | |

Ne pas porter la compensation HOST_LATENCY_MS (10 ms) : inutile sur ESP32, elle
élargirait les fenêtres d'ACK au-delà de la fenêtre d'arbitrage du maître suivant.

## 7. Arbitrage (`protocol_direct.cpp:165-486`, `device_trans.cpp:107-131`)

1. Émettre QQ juste après un SYN (≤ ~10 ms) et relire l'écho.
2. Octet suivant identique → gagné ; différent → perdu ; SYN reçu pendant
   l'arbitrage → réémettre QQ immédiatement.
3. Perdu face à la **même classe de priorité** (même nibble bas) → retenter après
   **2 SYN** ; classe différente → attendre max(3, nombre de maîtres vus) SYN
   (`protocol_direct.h:76-77`, `protocol_direct.cpp:719-729`).
4. Motif spécial SYN / adresse / SYN → attendre un SYN de plus (`protocol_direct.cpp:402-406`).
5. Après victoire : envoi octet par octet avec vérification d'écho (10 ms),
   toute divergence = abandon (`protocol_direct.cpp:412-415`).

## 8. Règles de répétition et d'erreur

- NAK d'une partie → **répéter cette partie une seule fois**, puis abandon
  (`protocol_direct.cpp:542-553, 591-601`).
- Erreur CRC d'une partie répétée → abandon immédiat (`protocol_direct.cpp:519-520`).
- SYN au milieu d'un message = transfert avorté ; un timeout d'ACK pendant
  l'attente d'ACK ou de réponse se signale comme *timeout* (`protocol_direct.cpp:683-690`).
- Validation à la réception : le 1er octet doit être une adresse maître,
  le 2e une adresse valide ; QQ == ZZ rejeté (`protocol_direct.cpp:493-496, 737-741`).
- Signal présent = ≥ 1 SYN valide en 250 ms (`protocol_direct.cpp:377-380`).

## 9. Scan / identification

- Trame : `QQ 0xFE 0x07 0x04 0x00 CRC SYN` (broadcast, NN=0) ou variante par esclave
  (`QQ <esclave> 0x07 0x04 0x00 CRC` + flux MS) — `message.cpp:501-503`,
  `bushandler.cpp:527-557`.
- Réponse esclave : 10 octets `MF(1) ID(5, STR) SW(2, BCD inversé) HW(2, BCD)`
  (`data.cpp:1005-1041`). **MF 0xB5 = Vaillant** = Saunier Duval.
- L'ID (ex. "HMU00", "EHP00") + SW/HW déterminent le fichier de config à appliquer
  (voir skill `saunier-duval-pac`).

## 10. Checklist d'implémentation ESP32

- [ ] UART 2400 8N1 half-duplex, grand ring buffer RX (le bus débite ~240 o/s).
- [ ] Machine à états de réception (skip→ready→recvCmd→ack→recvRes→ack→syn) avec
      un-échappement et CRC sur flux échappé.
- [ ] TX octet par octet avec vérification d'écho (10 ms) et échappement.
- [ ] Arbitrage post-SYN ≤ 10 ms, règles de lock (2 SYN même classe, ≥3 sinon).
- [ ] NAK → répétition unique ; retries bus perdu 3 / envoi 2.
- [ ] Sniffing initial puis réclamation d'adresse (maître basse priorité + esclave QQ+5 libres).
- [ ] Détection de signal (SYN valide en 250 ms).
- [ ] Scan 0x07 0x04 et décodage ident (MF/ID/SW/HW).
- [ ] Répondre (mode esclave) aux messages adressés à ses propres adresses
      (`--answer`, `protocol_direct.cpp:752-844`) — optionnel.
- [ ] Variante optionnelle : implémenter `docs/enhanced_proto.md` (115200 bauds,
      trames 0x80-échappées) pour faire de l'ESP32 un adaptateur ebusd `enh:`.
