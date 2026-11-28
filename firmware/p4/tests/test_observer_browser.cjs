const assert = require('node:assert/strict');
const fs = require('node:fs');
const http = require('node:http');
const path = require('node:path');
const {chromium} = require('playwright');
const {setTimeout: delay} = require('node:timers/promises');

const root = path.join(__dirname, '../spiffs');
const [backgroundPath, balloonPath] = process.argv.slice(2);
if (!backgroundPath || !balloonPath) {
  console.error('Usage: node test_observer_browser.cjs baseline.jpg balloon.jpg');
  process.exit(2);
}
const background = fs.readFileSync(backgroundPath);
const balloon = fs.readFileSync(balloonPath);
const boundary = '123456789000000000000987654321';

let stream = null;
let first = true;
let streamStarts = 0;
let cameraStops = 0;
let taught = null;
const server = http.createServer((req, res) => {
  if (req.url === '/record.html' || req.url === '/frame-stream.js') {
    res.writeHead(200, {'Content-Type': req.url.endsWith('.js') ? 'text/javascript' : 'text/html'});
    res.end(fs.readFileSync(root + req.url));
    return;
  }
  if (req.method === 'POST' && req.url.startsWith('/api/balloon/reference?')) {
    taught = Object.fromEntries(new URL(req.url, 'http://localhost').searchParams);
    res.writeHead(200, {'Content-Type': 'application/json'});
    res.end(JSON.stringify({state: 'reference_pending'}));
    return;
  }
  if (req.url === '/api/balloon') {
    res.writeHead(200, {'Content-Type': 'application/json'});
    res.end(JSON.stringify({state: 'reference_ready', reference_saved: taught !== null}));
    return;
  }
  if (req.url === '/api/cameras') {
    res.writeHead(200, {'Content-Type': 'application/json'});
    res.end(JSON.stringify({cameras: [{id: '0', resolutions: [{width: 640, height: 480, index: 0}]}]}));
    return;
  }
  if (req.url === '/api/active' || req.url === '/api/deactivate') {
    if (req.url === '/api/deactivate') cameraStops++;
    req.resume();
    res.end('{"code":200}');
    return;
  }
  if (req.url === '/api/stream/0') {
    streamStarts++;
    stream = res;
    first = true;
    res.writeHead(200, {'Content-Type': 'multipart/x-mixed-replace; boundary=' + boundary});
    res.flushHeaders();
    return;
  }
  res.writeHead(404);
  res.end();
});

function part(body, sequence, envelope = 'ok', ageUs = 0, session = 1) {
  const start = first ? '' : '\r\n';
  first = false;
  const labels = sequence == null ? '' :
    `X-Lina-Frame-Session: ${session}\r\nX-Lina-Frame-Sequence: ${sequence}\r\n` +
    `X-Lina-Frame-Age-Us: ${ageUs}\r\nX-Lina-Jpeg-Envelope: ${envelope}\r\n`;
  return Buffer.concat([Buffer.from(start + '--' + boundary + '\r\n' +
    `Content-Type: image/jpeg\r\nContent-Length: ${body.length}\r\n` + labels + '\r\n'), body]);
}

async function send(body, sequence, envelope, ageUs, session) {
  const bytes = part(body, sequence, envelope, ageUs, session);
  for (const [from, to] of [[0, 4], [4, 110], [110, 115], [115, 1700], [1700, bytes.length]]) {
    stream.write(bytes.subarray(from, to));
    await delay(2);
  }
}

async function main() {
  await new Promise(resolve => server.listen(0, '127.0.0.1', resolve));
  const browser = await chromium.launch({executablePath: process.env.CHROMIUM_PATH});
  try {
    const page = await browser.newPage();
    const errors = [];
    page.on('pageerror', error => errors.push(error.message));
    await page.goto(`http://127.0.0.1:${server.address().port}/record.html`);
    await page.getByText('Kamera erkannt.', {exact:false}).waitFor();
    await page.locator('#previewStart').click();
    for (let i = 0; !stream && i < 30; ++i) await delay(20);
    assert(stream);
    await send(background, 1);
    await page.waitForFunction(() => document.getElementById('preview').linaFrame?.metadata?.sequence === 1n);

    await page.waitForFunction(() => document.getElementById('preview').naturalWidth === 640);
    await page.locator('#p4Teach').click();
    await page.locator('#preview').evaluate(img => {
      const box = img.getBoundingClientRect();
      const scale = Math.min(box.width / 640, box.height / 480);
      img.dispatchEvent(new MouseEvent('click', {
        clientX: box.left + (box.width - 640 * scale) / 2 + 170 * scale,
        clientY: box.top + (box.height - 480 * scale) / 2 + 234 * scale,
      }));
    });
    await page.getByText('Referenz gespeichert. Das Livebild kann geschlossen werden.').waitFor();
    assert.deepEqual(taught, {camera: '0', x: '42', y: '58'});

    async function mark(select, points) {
      await page.locator(select).click();
      for (const [x, y] of points) {
        await page.locator('#obsCanvas').evaluate((canvas, [x, y]) => {
          const r = canvas.getBoundingClientRect();
          const init = {bubbles: true, pointerId: 1, clientX: r.left + (x + .5) * r.width / 160,
                        clientY: r.top + (y + .5) * r.height / 120};
          canvas.dispatchEvent(new PointerEvent('pointerdown', init));
          canvas.dispatchEvent(new PointerEvent('pointerup', init));
        }, [x, y]);
      }
    }

    await mark('#obsBed', [[0, 72], [159, 58]]);
    await mark('#obsNozzle', [[42, 58]]);
    await mark('#neckDirection', [[72, 58]]);
    await page.locator('#obsCalibrate').click();

    await send(balloon, 2);
    await page.waitForFunction(() => document.getElementById('preview').linaFrame?.metadata?.sequence === 2n);
    await page.locator('#obsStart').click();
    let state = await page.evaluate(() => window.LINA_OBSERVER_QA);
    assert(state.edge_nozzle_evidence, state.state);
    assert.equal(state.balloon_presence, false);

    await send(balloon, 2);
    await delay(225);
    state = await page.evaluate(() => window.LINA_OBSERVER_QA);
    assert.equal(state.balloon_presence, false);
    assert.notEqual(state.state, 'FRAME_UNGUELTIG');

    await send(balloon, 3);
    await page.waitForFunction(() => window.LINA_OBSERVER_QA?.balloon_presence === true, null, {timeout: 400});
    for (let i = 0; i < 4; ++i) {
      await send(balloon, 3);
      await delay(150);
    }
    await page.waitForFunction(() => window.LINA_OBSERVER_QA?.state === 'FRAME_UNGUELTIG', null, {timeout: 1000});

    await send(balloon, 4, 'ok', 600000);
    await delay(240);
    assert.equal(await page.evaluate(() => window.LINA_OBSERVER_QA.state), 'FRAME_UNGUELTIG');
    await send(balloon, 5);
    await page.waitForFunction(() => window.LINA_OBSERVER_QA?.state === 'BALLON_ANWESENHEIT_IN_PRUEFUNG', null, {timeout: 450});
    await send(balloon, 6, 'invalid');
    await page.waitForFunction(() => window.LINA_OBSERVER_QA?.state === 'FRAME_UNGUELTIG', null, {timeout: 450});

    stream.end();
    await page.getByText('Kamerastream beendet.', {exact:true}).waitFor();
    assert.equal(await page.evaluate(() => document.getElementById('preview').linaFrame), null);

    stream = null;
    await page.locator('#previewStart').click();
    for (let i = 0; !stream && i < 30; ++i) await delay(20);
    assert(stream);
    await send(background, null);
    await page.waitForFunction(() => document.getElementById('preview').naturalWidth === 640);
    assert.equal(await page.evaluate(() => document.getElementById('preview').linaFrame.metadata), null);
    await page.locator('#recStart').click();
    for (let i = 0; i < 8; ++i) {
      await send(i % 2 ? background : balloon, null);
      await delay(100);
    }
    await page.locator('#recStop').click();
    await page.locator('#downloadLink').waitFor();
    await page.locator('#previewStop').click();
    for (let i = 0; cameraStops < 2 && i < 20; ++i) await delay(20);
    assert.equal(streamStarts, 2);
    assert.equal(cameraStops, 2);
    assert.deepEqual(errors, []);
    console.log('PASS: Chromium preview, P4 teaching, manual calibration, frame identity, duplicate rejection, timeout, invalid JPEG metadata, disconnect, fallback display, WebM recording, single stream.');
  } finally {
    await browser.close();
    server.closeAllConnections();
    server.close();
  }
}

main().catch(error => {console.error(error); process.exitCode = 1;});
