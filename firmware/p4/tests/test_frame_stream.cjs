const assert = require('node:assert/strict');
const {readFileSync} = require('node:fs');
const {join} = require('node:path');
const {test} = require('node:test');
const {runInNewContext} = require('node:vm');

const context = {window: {}, TextDecoder, performance};
runInNewContext(readFileSync(join(__dirname, '../spiffs/frame-stream.js'), 'utf8'), context);
const {readFrames, frameStatus} = context.window.LinaFrameStream;

function part(bytes, headers = '', declaredLength = bytes.length) {
  return Buffer.concat([
    Buffer.from(`--test\r\nContent-Type: image/jpeg\r\nContent-Length: ${declaredLength}\r\n${headers}\r\n`),
    Buffer.from(bytes),
  ]);
}

function streamResponse(bytes, fragmentSize = 1) {
  let offset = 0;
  const stream = new ReadableStream({
    pull(controller) {
      if (offset === bytes.length) {
        controller.close();
        return;
      }
      controller.enqueue(bytes.subarray(offset, offset + fragmentSize));
      offset = Math.min(bytes.length, offset + fragmentSize);
    },
  });
  return new Response(stream, {headers: {'content-type': 'multipart/x-mixed-replace; boundary="test"'}});
}

const identity = 'X-Lina-Frame-Session: 9\r\nX-Lina-Frame-Sequence: 11\r\n' +
                 'X-Lina-Frame-Age-Us: 1000\r\nX-Lina-Jpeg-Envelope: ok\r\n';

test('each part keeps its own image and identity, including when headers are split byte by byte', async () => {
  const data = Buffer.concat([
    part([1, 2, 3], identity), Buffer.from('\r\n'),
    part([4, 5]), Buffer.from('\r\n--test--\r\n'),
  ]);
  const frames = [];
  for await (const frame of readFrames(streamResponse(data))) frames.push(frame);
  assert.equal(frames.length, 2);
  assert.deepEqual([...frames[0].jpeg], [1, 2, 3]);
  assert.equal(frames[0].metadata.session, 9n);
  assert.equal(frames[0].metadata.sequence, 11n);
  assert.equal(frames[0].metadata.ageUs, 1000);
  assert.deepEqual([...frames[1].jpeg], [4, 5]);
  assert.equal(frames[1].metadata, null);
});

test('missing or rejected metadata still allows preview without optical measurements', async () => {
  const invalid = identity.replace('Envelope: ok', 'Envelope: invalid');
  const bytes = part([8, 9], invalid);
  const frames = readFrames(streamResponse(bytes, 7));
  const {value} = await frames.next();
  await frames.return();
  assert.deepEqual([...value.jpeg], [8, 9]);
  assert.equal(value.metadata, null);
});

test('a truncated payload or invalid length ends the stream', async () => {
  for (const length of [3, 2097153, -5]) {
    const bytes = part([1, 2], identity, length);
    await assert.rejects(readFrames(streamResponse(bytes, 9)).next(), /MJPEG-Bild/);
  }
});

test('only fresher sequences in the same session advance the observation', () => {
  const first = {session: 1n, sequence: 2n, ageUs: 1000, headerTimeMs: 100};
  assert.equal(frameStatus(first, null, 100), 'fresh');
  assert.equal(frameStatus(first, first, 200), 'duplicate');
  assert.equal(frameStatus(first, first, 600), 'invalid');
  assert.equal(frameStatus({...first, headerTimeMs: 600}, first, 600), 'invalid');
  assert.equal(frameStatus({...first, sequence: 1n}, first, 200), 'invalid');
  assert.equal(frameStatus({...first, sequence: 3n}, first, 200), 'fresh');
  assert.equal(frameStatus({...first, session: 2n, sequence: 1n}, first, 200), 'reset');
  assert.equal(frameStatus(null, first, 200), 'invalid');
});
