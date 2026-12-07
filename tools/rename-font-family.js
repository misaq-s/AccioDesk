// Gives a TrueType font a new family name, so that it can never be mixed up with a font of the
// same name that is installed on the user's system (see app/fonts/README.md).
//
// Usage: node tools/rename-font-family.js <in.ttf> <out.ttf> <old family> <new family>
// Example: node tools/rename-font-family.js Inter-Regular.ttf AccioInter-Regular.ttf "Inter" "Accio Inter"
//
// Only the `name` table is rewritten (name ids 1, 3, 4, 6, 16); glyphs and metrics are untouched.
'use strict';
const fs = require('fs');

const [, , inFile, outFile, oldFamily, newFamily] = process.argv;
if (!newFamily) {
  console.error('usage: node rename-font-family.js <in.ttf> <out.ttf> <old family> <new family>');
  process.exit(2);
}
const src = fs.readFileSync(inFile);
const numTables = src.readUInt16BE(4);
const tables = [];
for (let i = 0; i < numTables; i++) {
  const o = 12 + i * 16;
  tables.push({
    tag: src.toString('latin1', o, o + 4),
    offset: src.readUInt32BE(o + 8),
    length: src.readUInt32BE(o + 12),
  });
}

function decode(buf, platform) {
  if (platform === 3 || platform === 0) {
    let s = '';
    for (let i = 0; i + 1 < buf.length; i += 2) s += String.fromCharCode(buf.readUInt16BE(i));
    return s;
  }
  return buf.toString('latin1');
}
function encode(text, platform) {
  if (platform === 3 || platform === 0) {
    const b = Buffer.alloc(text.length * 2);
    for (let i = 0; i < text.length; i++) b.writeUInt16BE(text.charCodeAt(i), i * 2);
    return b;
  }
  return Buffer.from(text, 'latin1');
}

const nameTable = tables.find(t => t.tag === 'name');
const name = src.subarray(nameTable.offset, nameTable.offset + nameTable.length);
const count = name.readUInt16BE(2);
const stringOffset = name.readUInt16BE(4);
const oldPostScript = oldFamily.replace(/ /g, '');
const newPostScript = newFamily.replace(/ /g, '');
const records = [];
let changed = 0;
for (let i = 0; i < count; i++) {
  const o = 6 + i * 12;
  const rec = {
    platform: name.readUInt16BE(o), encoding: name.readUInt16BE(o + 2),
    language: name.readUInt16BE(o + 4), id: name.readUInt16BE(o + 6),
  };
  const length = name.readUInt16BE(o + 8), offset = name.readUInt16BE(o + 10);
  let text = decode(name.subarray(stringOffset + offset, stringOffset + offset + length), rec.platform);
  const before = text;
  if ([1, 3, 4, 16].includes(rec.id)) text = text.split(oldFamily).join(newFamily);
  if (rec.id === 6) text = text.split(oldPostScript).join(newPostScript);
  if (text !== before) changed++;
  rec.data = encode(text, rec.platform);
  records.push(rec);
}
if (changed === 0) {
  console.error(`no name record contains "${oldFamily}"`);
  process.exit(1);
}

const header = Buffer.alloc(6 + records.length * 12);
header.writeUInt16BE(0, 0);
header.writeUInt16BE(records.length, 2);
header.writeUInt16BE(header.length, 4);
let at = 0;
records.forEach((rec, i) => {
  const o = 6 + i * 12;
  header.writeUInt16BE(rec.platform, o);
  header.writeUInt16BE(rec.encoding, o + 2);
  header.writeUInt16BE(rec.language, o + 4);
  header.writeUInt16BE(rec.id, o + 6);
  header.writeUInt16BE(rec.data.length, o + 8);
  header.writeUInt16BE(at, o + 10);
  at += rec.data.length;
});
const newName = Buffer.concat([header, ...records.map(r => r.data)]);

function checksum(buf) {
  let sum = 0;
  const padded = Buffer.concat([buf, Buffer.alloc((4 - (buf.length % 4)) % 4)]);
  for (let i = 0; i < padded.length; i += 4) sum = (sum + padded.readUInt32BE(i)) >>> 0;
  return sum;
}

// Write the tables again in their old order of offsets, each padded to 4 bytes.
const directory = Buffer.from(src.subarray(0, 12 + numTables * 16));
const parts = [];
let offset = directory.length;
for (const t of [...tables].sort((a, b) => a.offset - b.offset)) {
  let data = t.tag === 'name' ? newName : Buffer.from(src.subarray(t.offset, t.offset + t.length));
  if (t.tag === 'head') data.writeUInt32BE(0, 8); // checkSumAdjustment, set below
  const index = tables.indexOf(t);
  const o = 12 + index * 16;
  directory.writeUInt32BE(checksum(data), o + 4);
  directory.writeUInt32BE(offset, o + 8);
  directory.writeUInt32BE(data.length, o + 12);
  const padding = Buffer.alloc((4 - (data.length % 4)) % 4);
  parts.push(data, padding);
  if (t.tag === 'head') t.newOffset = offset;
  offset += data.length + padding.length;
}
const out = Buffer.concat([directory, ...parts]);
const head = tables.find(t => t.tag === 'head');
out.writeUInt32BE((0xB1B0AFBA - checksum(out)) >>> 0, head.newOffset + 8);
fs.writeFileSync(outFile, out);
console.log(`${outFile}: ${changed} name records changed, ${out.length} bytes`);
