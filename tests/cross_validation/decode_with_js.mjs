// SPDX-License-Identifier: GPL-3.0-or-later
// Decode WAV files produced by libjl1 (jl1-encode) with the existing
// JungleLink Studio JavaScript modem/protocol.
// Usage: node decode_with_js.mjs <studio-js-dir> <wav> [wav...]
// Prints one JSON object per file; exit code 1 if any file fails.
import { readFileSync } from 'node:fs';
import { join, basename } from 'node:path';
import { pathToFileURL } from 'node:url';

const [studioDir, ...files] = process.argv.slice(2);
if (!studioDir || files.length === 0) {
  console.error('usage: node decode_with_js.mjs <studio-js-dir> <wav> [wav...]');
  process.exit(2);
}
const modem = await import(pathToFileURL(join(studioDir, 'junglelink-modem.mjs')));
const proto = await import(pathToFileURL(join(studioDir, 'junglelink-protocol.mjs')));

function readWav(path) {
  const data = readFileSync(path);
  if (data.toString('ascii', 0, 4) !== 'RIFF') throw new Error('not WAV');
  let pos = 12;
  while (pos + 8 <= data.length) {
    const id = data.toString('ascii', pos, pos + 4);
    const len = data.readUInt32LE(pos + 4);
    if (id === 'data') {
      const samples = new Float32Array(len / 2);
      for (let i = 0; i < samples.length; i++)
        samples[i] = data.readInt16LE(pos + 8 + i * 2) / 32768;
      return samples;
    }
    pos += 8 + len + (len & 1);
  }
  throw new Error('no data chunk');
}

let failures = 0;
for (const file of files) {
  const samples = readWav(file);
  const result = modem.jlDemodulate(samples);
  if (!result || result.incomplete) {
    console.log(JSON.stringify({ file: basename(file), ok: false,
                                 error: 'no packet demodulated' }));
    failures++;
    continue;
  }
  const frame = proto.decodeFrame(result.bytes);
  if (!frame) {
    console.log(JSON.stringify({ file: basename(file), ok: false,
                                 error: 'frame CRC/format rejected',
                                 speed: result.speed }));
    failures++;
    continue;
  }
  const out = {
    file: basename(file), ok: true,
    type: frame.typeName, from: frame.src, to: frame.dst,
    msgId: frame.msgId, flags: frame.flags,
    fragIndex: frame.fragIndex, fragCount: frame.fragCount,
    speed: result.speed, snrDb: Math.round(result.snrDb * 10) / 10,
    freqOffsetHz: result.freqOffsetHz,
  };
  if (frame.type === proto.JL_TYPES.HELLO) {
    const hello = proto.decodeHelloPayload(frame.payload);
    out.grid = hello.grid;
    out.text = hello.info;
  } else if (frame.type === proto.JL_TYPES.ACK) {
    out.ack = proto.decodeAckPayload(frame.payload);
  } else {
    out.text = new TextDecoder().decode(frame.payload);
  }
  console.log(JSON.stringify(out));
}
process.exit(failures ? 1 : 0);
