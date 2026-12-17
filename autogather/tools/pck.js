// Angelica PCK (v0x00020002) tool. Analysis/build helper, not shipped to players.
// usage: node pck.js list    <file.pck>
//        node pck.js extract <file.pck> <outdir> <regex>
//        node pck.js md5     <file.pck>                       (path + md5 of each entry's content)
//        node pck.js replace <in.pck> <out.pck> <srcdir>      (replace/add the files under srcdir)
//
// Layout: [12-byte header: 0x4DCA23EF, file size, 0x56A089B7][file data][entry table][280-byte trailer]
// Trailer: 0xFDFDFEEE, version, tableOffset^KEY1, description, 0xF00DBEEF, entry count, version.
// Table entry: u32 len^KEY1, u32 len^KEY2, then a 276-byte record (zlib-compressed when that is
// shorter): path[260] (GBK), offset, size, compressed size, reserved.
// replace keeps every byte of the original data and the encoded records of untouched entries; it
// appends the new data after the old data, then writes the new table and trailer.
import { openSync, readSync, writeSync, fstatSync, closeSync, mkdirSync, writeFileSync, readFileSync, readdirSync, copyFileSync, ftruncateSync } from "node:fs";
import { inflateSync, deflateSync } from "node:zlib";
import { createHash } from "node:crypto";
import { dirname, join, relative, resolve } from "node:path";

const KEY1 = 0xa8937462, KEY2 = 0xf1a43653;
const VERSION = 0x00020002, HEADER_LEN = 12, TRAILER_LEN = 280, RECORD_LEN = 0x114, PATH_LEN = 260;
const gbk = new TextDecoder("gbk");

function readAt(fd, pos, len) {
  const b = Buffer.alloc(len);
  if (readSync(fd, b, 0, len, pos) !== len) throw new Error(`short read at ${pos}`);
  return b;
}

function openPck(file) {
  const fd = openSync(file, "r");
  const size = fstatSync(fd).size;
  const trailer = readAt(fd, size - TRAILER_LEN, TRAILER_LEN);
  const count = trailer.readUInt32LE(TRAILER_LEN - 8);
  const version = trailer.readUInt32LE(TRAILER_LEN - 4);
  if (version !== VERSION) throw new Error(`unsupported version ${version.toString(16)}`);
  const tableStart = (trailer.readUInt32LE(8) ^ KEY1) >>> 0;
  const table = readAt(fd, tableStart, size - TRAILER_LEN - tableStart);
  const entries = [];
  let pos = 0;
  for (let i = 0; i < count; i++) {
    const len = (table.readUInt32LE(pos) ^ KEY1) >>> 0;
    if (len !== (table.readUInt32LE(pos + 4) ^ KEY2) >>> 0) throw new Error(`entry ${i}: size check failed`);
    const block = table.subarray(pos, pos + 8 + len);
    const rec = len < RECORD_LEN ? inflateSync(block.subarray(8)) : block.subarray(8);
    const nul = rec.indexOf(0);
    entries.push({
      path: gbk.decode(rec.subarray(0, nul < 0 || nul > PATH_LEN ? PATH_LEN : nul)),
      offset: rec.readUInt32LE(260),
      size: rec.readUInt32LE(264),
      csize: rec.readUInt32LE(268),
      block,
    });
    pos += 8 + len;
  }
  if (pos !== table.length) throw new Error(`table has ${table.length - pos} trailing bytes`);
  return { fd, size, trailer, tableStart, entries };
}

function readEntry(pck, e) {
  const data = readAt(pck.fd, e.offset, e.csize);
  return e.csize < e.size ? inflateSync(data) : data;
}

function encodeRecord(path, offset, size, csize) {
  const rec = Buffer.alloc(RECORD_LEN);
  const name = Buffer.from(path, "latin1");
  if (!/^[\x20-\x7e]+$/.test(path) || name.length >= PATH_LEN) throw new Error(`unsupported path: ${path}`);
  name.copy(rec, 0);
  rec.writeUInt32LE(offset, 260);
  rec.writeUInt32LE(size, 264);
  rec.writeUInt32LE(csize, 268);
  const packed = deflateSync(rec, { level: 1 });
  const body = packed.length < RECORD_LEN ? packed : rec;
  const head = Buffer.alloc(8);
  head.writeUInt32LE((body.length ^ KEY1) >>> 0, 0);
  head.writeUInt32LE((body.length ^ KEY2) >>> 0, 4);
  return Buffer.concat([head, body]);
}

function walk(dir) {
  return readdirSync(dir, { withFileTypes: true }).flatMap((d) =>
    d.isDirectory() ? walk(join(dir, d.name)) : [join(dir, d.name)]);
}

function replace(inFile, outFile, srcDir) {
  if (resolve(inFile) === resolve(outFile)) throw new Error("out.pck must differ from in.pck");
  const pck = openPck(inFile);
  const byPath = new Map(pck.entries.map((e, i) => [e.path.toLowerCase(), i]));
  const blocks = pck.entries.map((e) => e.block);

  copyFileSync(inFile, outFile);
  const out = openSync(outFile, "r+");
  ftruncateSync(out, pck.tableStart);
  let pos = pck.tableStart;
  for (const file of walk(srcDir).sort()) {
    const path = relative(srcDir, file).replaceAll("/", "\\").toLowerCase();
    const data = readFileSync(file);
    const packed = deflateSync(data, { level: 1 });
    const stored = packed.length < data.length ? packed : data;
    writeSync(out, stored, 0, stored.length, pos);
    const i = byPath.get(path);
    const storedPath = i === undefined ? path : pck.entries[i].path;
    const block = encodeRecord(storedPath, pos, data.length, stored.length);
    if (i === undefined) blocks.push(block);
    else blocks[i] = block;
    console.log(`${i === undefined ? "add" : "replace"}\t${data.length}\t${storedPath}`);
    pos += stored.length;
  }
  if (pos > 0x7fffffff) throw new Error("package would exceed 2 GB");

  const table = Buffer.concat(blocks);
  const trailer = Buffer.from(pck.trailer);
  trailer.writeUInt32LE((pos ^ KEY1) >>> 0, 8);
  trailer.writeUInt32LE(blocks.length, TRAILER_LEN - 8);
  writeSync(out, table, 0, table.length, pos);
  writeSync(out, trailer, 0, TRAILER_LEN, pos + table.length);
  const header = Buffer.alloc(4);
  header.writeUInt32LE(pos + table.length + TRAILER_LEN, 0);
  writeSync(out, header, 0, 4, 4);
  closeSync(out);
}

const [cmd, ...args] = process.argv.slice(2);
if (cmd === "list") {
  for (const e of openPck(args[0]).entries) console.log(`${e.size}\t${e.csize}\t${e.path}`);
} else if (cmd === "extract") {
  const [file, outdir, pattern] = args;
  const pck = openPck(file);
  const re = new RegExp(pattern, "i");
  for (const e of pck.entries) {
    if (!re.test(e.path)) continue;
    const out = join(outdir, e.path.replaceAll("\\", "/"));
    mkdirSync(dirname(out), { recursive: true });
    writeFileSync(out, readEntry(pck, e));
    console.log(`${e.size}\t${e.path}`);
  }
} else if (cmd === "md5") {
  const pck = openPck(args[0]);
  for (const e of pck.entries) console.log(`${createHash("md5").update(readEntry(pck, e)).digest("hex")}\t${e.path}`);
} else if (cmd === "replace") {
  replace(...args);
} else {
  throw new Error("usage: list <pck> | extract <pck> <outdir> <regex> | md5 <pck> | replace <in> <out> <srcdir>");
}
