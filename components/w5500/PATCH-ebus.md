# Patch local — espressif/w5500

Copie locale du composant `espressif/w5500` 2.0.1 (registry Espressif),
référencée via `override_path` dans `src/idf_component.yml`.

## Contenu du patch

`src/esp_eth_mac_w5500.c`, `w5500_setup_default()` : le bit 0x80
(`W5500_SMR_MAC_FILTER`) ne doit pas être positionné dans `Sn_MR` en mode
MACRAW. Sur un W5500 réel (shield v5, chip rev v0.4), ce bit bloque TOUTE
réception — broadcast et unicast (ARP, DHCP, ping ignorés, compteur matériel
`Sn_RX_RSR` resté à 0). La datasheet W5500 documente dans `Sn_MR` (MACRAW)
les bits de blocage `UCASTB`/`MMB`/`MIP6B` ; le composant amont (jusqu'au
master inclus) positionne ce bit sous le nom « MAC filter ».

Le driver W5500 historique d'ESP-IDF (≤ 5.x) n'écrivait jamais `Sn_MR`.

Le bit `W5500_SMR_MAC_BLOCK_MCAST` (0x20) est conservé : il ne bloque que le
multicast IPv4 non enregistré (levé dynamiquement à l'arrivée sur un groupe
mDNS).

## À retirer quand

Une version amont corrigeant ce point est publiée (ou PR acceptée) : remettre
la dépendance registry dans `src/idf_component.yml` et supprimer ce dossier.

## Vérification du diagnostic (2026-12-13)

- `RX_RSR=0` pendant des pings/broadcasts UDP (paquets non reçus par le chip)
- avec `smr = W5500_SMR_MAC_RAW` seul : ping OK immédiatement
- DHCP obtenue en 1 s après retour en configuration normale
