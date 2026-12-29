// SPDX-License-Identifier: GPL-3.0-or-later
// Generate reference WAV vectors with the existing JungleLink Studio
// JavaScript modem/protocol, for cross-validation of libjl1.
// Usage: node generate_js_vectors.mjs <studio-js-dir> <output-dir>
// The Studio sources are NOT bundled with libjl1; point this at a
// checkout of the Studio site/js directory.
import { writeFileSync, mkdirSync } from 'node:fs';
import { join } from 'node:path';
import { pathToFileURL } from 'node:url';

const [studioDir, outDir] = process.argv.slice(2);
if (!studioDir || !outDir) {
  console.error('usage: node generate_js_vectors.mjs <studio-js-dir> <output-dir>');
  process.exit(2);
}
const modem = await import(pathToFileURL(join(studioDir, 'junglelink-modem.mjs')));
const proto = await import(pathToFileURL(join(studioDir, 'junglelink-protocol.mjs')));
mkdirSync(outDir, { recursive: true });

function writeWav(path, samples, sampleRate = 12000) {
  const data = Buffer.alloc(44 + samples.length * 2);
  data.write('RIFF', 0);
  data.writeUInt32LE(36 + samples.length * 2, 4);
  data.write('WAVEfmt ', 8);
  data.writeUInt32LE(16, 16);
  data.writeUInt16LE(1, 20);
  data.writeUInt16LE(1, 22);
  data.writeUInt32LE(sampleRate, 24);
  data.writeUInt32LE(sampleRate * 2, 28);
  data.writeUInt16LE(2, 32);
  data.writeUInt16LE(16, 34);
  data.write('data', 36);
  data.writeUInt32LE(samples.length * 2, 40);
  samples.forEach((s, i) => {
    const v = Math.max(-1, Math.min(1, s));
    data.writeInt16LE(Math.round(v * 32767), 44 + i * 2);
  });
  writeFileSync(path, data);
}

const enc = new TextEncoder();
const cases = [
  { file: 'js-robust-directed.wav', speed: 0, speedName: 'robust',
    frame: { type: proto.JL_TYPES.CHAT, src: 'PD1ABC', dst: 'PD1XYZ',
             msgId: 0x1234, flags: proto.JL_FLAGS.ACK_REQUESTED,
             payload: enc.encode('PD1ABC Hello Jungle JO22NC') },
    expect: { type: 'CHAT', from: 'PD1ABC', to: 'PD1XYZ', grid: 'JO22NC',
              text: 'Hello Jungle' } },
  { file: 'js-normal-broadcast.wav', speed: 1, speedName: 'normal',
    frame: { type: proto.JL_TYPES.CHAT, src: 'PD1ABC', dst: '*',
             msgId: 0x1235, flags: proto.JL_FLAGS.BROADCAST,
             payload: enc.encode('PD1ABC CQ all stations JO22NC') },
    expect: { type: 'CHAT', from: 'PD1ABC', to: '*', grid: 'JO22NC',
              text: 'CQ all stations' } },
  { file: 'js-fast-directed.wav', speed: 2, speedName: 'fast',
    frame: { type: proto.JL_TYPES.CHAT, src: 'PD1ABC', dst: 'PD1XYZ',
             msgId: 0x1236, flags: proto.JL_FLAGS.ACK_REQUESTED,
             payload: enc.encode('PD1ABC Fast hello JO22NC') },
    expect: { type: 'CHAT', from: 'PD1ABC', to: 'PD1XYZ', grid: 'JO22NC',
              text: 'Fast hello' } },
  { file: 'js-normal-beacon.wav', speed: 1, speedName: 'normal',
    frame: { type: proto.JL_TYPES.HELLO, src: 'PD1ABC', dst: '*',
             msgId: 0, flags: proto.JL_FLAGS.BROADCAST,
             payload: proto.encodeHelloPayload(
               { grid: 'JO22NC', info: 'JungleLink beacon' }) },
    expect: { type: 'HELLO', from: 'PD1ABC', to: '*', grid: 'JO22NC',
              text: 'JungleLink beacon' } },
  { file: 'js-normal-ack.wav', speed: 1, speedName: 'normal',
    frame: { type: proto.JL_TYPES.ACK, src: 'PD1XYZ', dst: 'PD1ABC',
             msgId: 0, flags: 0,
             payload: proto.encodeAckPayload(
               { msgId: 0x1234, bitmap: 1, snrDb: 9, suggestedSpeed: 1 }) },
    expect: { type: 'ACK', from: 'PD1XYZ', to: 'PD1ABC', grid: '',
              text: '' } },
  { file: 'js-normal-ping.wav', speed: 1, speedName: 'normal',
    frame: { type: proto.JL_TYPES.PING, src: 'PD1ABC', dst: 'PD1XYZ',
             msgId: 0, flags: 0, payload: new Uint8Array(0) },
    expect: { type: 'PING', from: 'PD1ABC', to: 'PD1XYZ', grid: '',
              text: '' } },
];

const manifest = {
  generator: 'JungleLink Studio JavaScript modem (junglelink-modem.mjs + junglelink-protocol.mjs) under Node',
  sampleRate: 12000,
  format: 'WAV PCM16 mono',
  vectors: [],
};
for (const c of cases) {
  const frameBytes = proto.encodeFrame(c.frame);
  const audio = modem.jlModulate(frameBytes, c.speed);
  writeWav(join(outDir, c.file), audio);
  manifest.vectors.push({
    file: c.file, speed: c.speedName, samples: audio.length,
    frameBytes: frameBytes.length, expect: c.expect,
  });
  console.log(`${c.file}: speed=${c.speedName} frame=${frameBytes.length}B samples=${audio.length}`);
}
manifest.cVectors = [
  { file: 'c-robust-directed.wav', speed: 'robust',
    generator: 'libjl1 jl1-encode',
    expect: { type: 'CHAT', from: 'PD1ABC', to: 'PD1XYZ', grid: 'JO22NC',
              text: 'Hello Jungle' },
    verifiedWith: 'Studio JS jlDemodulate+decodeFrame' },
  { file: 'c-normal-broadcast.wav', speed: 'normal',
    generator: 'libjl1 jl1-encode',
    expect: { type: 'CHAT', from: 'PD1ABC', to: '*', grid: 'JO22NC',
              text: 'CQ all stations' },
    verifiedWith: 'Studio JS jlDemodulate+decodeFrame' },
  { file: 'c-fast-directed.wav', speed: 'fast',
    generator: 'libjl1 jl1-encode',
    expect: { type: 'CHAT', from: 'PD1ABC', to: 'PD1XYZ', grid: 'JO22NC',
              text: 'Fast hello' },
    verifiedWith: 'Studio JS jlDemodulate+decodeFrame' },
  { file: 'c-normal-beacon.wav', speed: 'normal',
    generator: 'libjl1 jl1-encode',
    expect: { type: 'HELLO', from: 'PD1ABC', to: '*', grid: 'JO22NC',
              text: 'JungleLink beacon' },
    verifiedWith: 'Studio JS jlDemodulate+decodeFrame' },
  { file: 'c-normal-ping.wav', speed: 'normal',
    generator: 'libjl1 jl1-encode',
    expect: { type: 'PING', from: 'PD1ABC', to: 'PD1XYZ', grid: '',
              text: '' },
    verifiedWith: 'Studio JS jlDemodulate+decodeFrame' },
];
writeFileSync(join(outDir, 'manifest.json'),
              JSON.stringify(manifest, null, 2) + '\n');
console.log('manifest.json written');
