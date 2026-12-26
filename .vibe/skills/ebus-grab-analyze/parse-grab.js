#!/usr/bin/env node
// Parseur de fichiers "ebusctl grab result [decode]" d'ebusd.
// Format vérifié dans ebusd/src/ebusd/bushandler.cpp:216-312 et symbol.cpp:148-168 :
//   ligne message (colonne 0) : <QQ ZZ PB SB DD> / <NN DD> = <compte décimal>
//     - partie maître affichée SANS l'octet NN, partie esclave AVEC l'octet NN ;
//   lignes suivantes (indentées) : dump de tous les types de données du dernier exemplaire.
// Usage :
//   node parse-grab.js <fichier> [fichier2 ...] [--json] [--dump <sous-chaîne>]
//   - 1 fichier  : agrégat (totaux, par maître, par famille PB/SB, détail).
//   - 2 fichiers : comparaison (nouveaux, disparus, compteurs, valeurs changées).
//   - --dump <sous-chaîne> : affiche le bloc de types du message dont la ligne contient la sous-chaîne.
'use strict';
const fs = require('fs');

function parseFile(path) {
  const raw = fs.readFileSync(path, 'latin1'); // latin1 : les dumps NTS contiennent des octets NUL
  const lines = raw.split('\n');
  const messages = [];
  let current = null;
  const warns = [];
  const msgRe = /^([0-9a-f]+)(?: \/ ([0-9a-f]+))? = (\S+)\s*$/;
  for (let i = 0; i < lines.length; i++) {
    const line = lines[i];
    if (line.length === 0 || line[0] === ' ' || line[0] === '\t') {
      if (current && line.trim().length > 0) current.dump.push(line);
      continue;
    }
    const m = line.match(msgRe);
    if (!m) { warns.push(`${path}:${i + 1} ligne non reconnue: ${JSON.stringify(line.slice(0, 80))}`); continue; }
    const master = m[1].match(/../g).map(x => parseInt(x, 16));
    const slave = m[2] ? m[2].match(/../g).map(x => parseInt(x, 16)) : [];
    const count = parseInt(m[3], 10); // compteur décimal, bushandler.cpp:265-268
    current = { line, count, dump: [], path };
    // structure : maître = QQ ZZ PB SB DD (sans NN) ; esclave = NN DD
    const [qq, zz, pb, sb] = master;
    const dd = master.slice(4);
    const nn = slave.length ? slave[0] : null;
    const sdd = slave.length ? slave.slice(1) : [];
    if (slave.length && nn !== sdd.length) {
      warns.push(`${path}:${i + 1} NN esclave (${nn}) != longueur DD (${sdd.length}) : ${line}`);
    }
    // validation par le dump de types (heuristique) : aucun dump ne référencant sdd[0]
    // signerait un NN mal placé (les dumps ne listent que les offsets décodables)
    if (sdd.length > 0) {
      const first = sdd[0].toString(16).padStart(2, '0');
      const block = [];
      for (let j = i + 1; j < lines.length && lines[j].startsWith(' '); j++) block.push(lines[j]);
      if (block.length && !block.some(l => l.includes(first + '='))) {
        warns.push(`${path}:${i + 1} aucun dump de types ne référence le 1er octet esclave (NN inclus ?) : ${line}`);
      }
    }
    messages.push({ line, qq, zz, pb, sb, dd, nn, sdd, count, dump: current.dump, path });
  }
  return { path, messages, warns };
}

const hex = a => a.map(x => x.toString(16).padStart(2, '0')).join(' ');
const key = m => `${m.pb.toString(16).padStart(2, '0')} ${m.sb.toString(16).padStart(2, '0')} ${hex(m.dd)} @${m.qq.toString(16)}->${m.zz.toString(16)}`;

function summarize(files) {
  for (const f of files) {
    const ms = f.messages;
    const total = ms.reduce((a, m) => a + m.count, 0);
    console.log(`\n== ${f.path} : ${ms.length} messages uniques, ${total} occurrences ==`);
    if (f.warns.length) { console.log('WARN:'); f.warns.forEach(w => console.log('  ' + w)); }
    const byQQ = {}, byZZ = {}, byFam = {};
    for (const m of ms) {
      byQQ[m.qq] = (byQQ[m.qq] || 0) + m.count;
      byZZ[m.zz] = (byZZ[m.zz] || 0) + m.count;
      const k = `${m.pb.toString(16).padStart(2, '0')} ${m.sb.toString(16).padStart(2, '0')}`;
      byFam[k] = byFam[k] || { u: 0, c: 0 };
      byFam[k].u++; byFam[k].c += m.count;
    }
    console.log('-- occurrences par maître QQ --');
    for (const [q, c] of Object.entries(byQQ).sort((a, b) => a[0] - b[0])) console.log(`  0x${Number(q).toString(16)}: ${c}`);
    console.log('-- occurrences par destinataire ZZ --');
    for (const [z, c] of Object.entries(byZZ).sort((a, b) => a[0] - b[0])) console.log(`  0x${Number(z).toString(16)}: ${c}`);
    console.log('-- familles PB SB --');
    for (const [k, v] of Object.entries(byFam).sort()) console.log(`  B5 ${k}: ${v.u} uniques, ${v.c} occurrences`);
  }
}

function detail(f) {
  console.log(`\n-- détail ${f.path} --`);
  for (const m of f.messages) {
    const rep = m.sdd.length ? ` rep(nn=${m.nn.toString(16)})=${hex(m.sdd)}` : ' (MM/broadcast, pas de réponse)';
    console.log(`  qq=${m.qq.toString(16)} zz=${m.zz.toString(16)} | B5 ${m.sb.toString(16).padStart(2, '0')} | dd=${hex(m.dd)} |${rep} | x${m.count}`);
  }
}

function compare(a, b) {
  const map = f => new Map(f.messages.map(m => [key(m), m]));
  const ma = map(a), mb = map(b);
  console.log(`\n== comparaison ${a.path} -> ${b.path} ==`);
  const added = [...mb.keys()].filter(k => !ma.has(k));
  const removed = [...ma.keys()].filter(k => !mb.has(k));
  if (added.length) {
    console.log(`-- nouveaux (${added.length}) --`);
    for (const k of added) { const m = mb.get(k); console.log(`  + qq=${m.qq.toString(16)} zz=${m.zz.toString(16)} | B5 ${m.sb.toString(16).padStart(2, '0')} | dd=${hex(m.dd)} | rep=${m.sdd.length ? hex(m.sdd) : '-'} | x${m.count}`); }
  }
  if (removed.length) {
    console.log(`-- disparus (${removed.length}) --`);
    for (const k of removed) { const m = ma.get(k); console.log(`  - qq=${m.qq.toString(16)} zz=${m.zz.toString(16)} | B5 ${m.sb.toString(16).padStart(2, '0')} | dd=${hex(m.dd)} | x${m.count}`); }
  }
  const common = [...mb.keys()].filter(k => ma.has(k));
  const changed = common.filter(k => hex(ma.get(k).sdd) !== hex(mb.get(k).sdd));
  if (changed.length) {
    console.log(`-- valeur de réponse changée (${changed.length}) --`);
    for (const k of changed) console.log(`  ~ ${k} | ${hex(ma.get(k).sdd)} -> ${hex(mb.get(k).sdd)}`);
  }
  const stable = common.filter(k => !changed.includes(k));
  console.log(`-- stables : ${stable.length}/${common.length} communs --`);
  // familles dont le compte total a bougé
  const tot = f => { const o = {}; for (const m of f.messages) { const k = `${m.pb.toString(16).padStart(2, '0')} ${m.sb.toString(16).padStart(2, '0')}`; o[k] = (o[k] || 0) + m.count; } return o; };
  const ta = tot(a), tb = tot(b);
  console.log('-- compteurs par famille --');
  for (const k of [...new Set([...Object.keys(ta), ...Object.keys(tb)])].sort()) {
    const x = ta[k] || 0, y = tb[k] || 0;
    if (x !== y) console.log(`  B5 ${k}: ${x} -> ${y}`);
  }
}

function showDump(f, needle) {
  const m = f.messages.find(x => x.line.includes(needle)) || f.messages.find(x => key(x).includes(needle));
  if (!m) { console.log(`aucun message ne correspond à "${needle}"`); return; }
  console.log(m.line);
  m.dump.forEach(l => console.log(l));
}

function main() {
  const args = process.argv.slice(2);
  const json = args.includes('--json');
  const dumpIdx = args.indexOf('--dump');
  const needle = dumpIdx >= 0 ? args[dumpIdx + 1] : null;
  const paths = args.filter((a, i) => !a.startsWith('--') && (dumpIdx < 0 || i !== dumpIdx + 1));
  if (!paths.length) { console.error('usage: node parse-grab.js <fichier> [fichier2] [--json] [--dump <sous-chaîne>]'); process.exit(1); }
  const files = paths.map(parseFile);
  if (needle !== null && needle !== undefined) { showDump(files[0], needle); return; }
  if (json) {
    console.log(JSON.stringify(files.map(f => ({ path: f.path, warns: f.warns, messages: f.messages.map(({ dump, ...m }) => ({ ...m, dumpLines: dump.length })) })), null, 2));
    return;
  }
  summarize(files);
  files.forEach(detail);
  if (files.length >= 2) compare(files[0], files[1]);
}

main();
