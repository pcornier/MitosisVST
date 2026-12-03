#!/usr/bin/env node
// Convertit Resources/ui/wavetable_pack.js (window.WAVETABLE_PACK) en un
// fichier binaire compact lu par le moteur C++.
//
// Format (little endian) :
//   char[8]  "MITOWT01"
//   uint32   tableCount
//   pour chaque table :
//     uint32 nameLength
//     char[nameLength] name (UTF-8)
//     uint32 frameSize
//     uint32 frameCount
//     float32 data[frameCount * frameSize]  (normalisé -1..1)
const fs = require('fs');
const path = require('path');
const vm = require('vm');

const root = path.resolve(__dirname, '..');
const src = path.join(root, 'Resources/ui/wavetable_pack.js');
const dst = path.join(root, 'Resources/ui/wavetables.bin');

const sandbox = { window: {} };
vm.createContext(sandbox);
vm.runInContext(fs.readFileSync(src, 'utf8'), sandbox);
const pack = sandbox.window.WAVETABLE_PACK;
if (!Array.isArray(pack)) throw new Error('WAVETABLE_PACK introuvable');

const chunks = [];
const header = Buffer.alloc(12);
header.write('MITOWT01', 0, 'ascii');
header.writeUInt32LE(pack.length, 8);
chunks.push(header);

for (const entry of pack) {
  const name = Buffer.from(String(entry.name || 'TABLE'), 'utf8');
  const frameSize = entry.frameSize | 0;
  const frameCount = entry.frames | 0;
  const raw = Buffer.from(entry.data, 'base64');
  if (raw.length < frameSize * frameCount * 2) {
    throw new Error(`Données incomplètes pour ${entry.name}`);
  }
  const head = Buffer.alloc(4);
  head.writeUInt32LE(name.length, 0);
  chunks.push(head, name);
  const dims = Buffer.alloc(8);
  dims.writeUInt32LE(frameSize, 0);
  dims.writeUInt32LE(frameCount, 4);
  chunks.push(dims);
  const floats = Buffer.alloc(frameSize * frameCount * 4);
  for (let i = 0; i < frameSize * frameCount; i++) {
    // Int16 natif little endian -> float
    floats.writeFloatLE(raw.readInt16LE(i * 2) / 32768, i * 4);
  }
  chunks.push(floats);
}

fs.writeFileSync(dst, Buffer.concat(chunks));
console.log(`Écrit ${dst} (${fs.statSync(dst).size} octets, ${pack.length} tables)`);
