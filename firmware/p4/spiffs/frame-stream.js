(() => {
  'use strict';

  const maxJpegBytes = 2 * 1024 * 1024;
  const maxHeaderBytes = 2048;
  const maxDiagnosticAgeUs = 500000;
  const decoder = new TextDecoder();

  async function* readFrames(response) {
    const type = response.headers.get('content-type') || '';
    const boundaryMatch = /^multipart\/x-mixed-replace\s*;\s*boundary=(?:"([^"]+)"|([^;\s]+))$/i.exec(type.trim());
    if (!response.ok || !response.body || !boundaryMatch) {
      throw Error('Kamerastream liefert kein Multipart-MJPEG.');
    }
    const boundary = '--' + (boundaryMatch[1] || boundaryMatch[2]);
    const reader = response.body.getReader();
    let bytes = new Uint8Array(0);
    let offset = 0;

    async function haveBytes() {
      while (offset === bytes.length) {
        const {done, value} = await reader.read();
        if (done) return false;
        bytes = value;
        offset = 0;
      }
      return true;
    }

    async function readLine(limit) {
      let line = '';
      while (await haveBytes()) {
        const lf = bytes.indexOf(10, offset);
        const end = lf < 0 ? bytes.length : lf;
        if (line.length + end - offset > limit) throw Error('MJPEG-Header zu groß.');
        line += decoder.decode(bytes.subarray(offset, end));
        offset = lf < 0 ? end : lf + 1;
        if (lf < 0) continue;
        if (!line.endsWith('\r')) throw Error('MJPEG-Zeilenende ungültig.');
        return line.slice(0, -1);
      }
      if (line) throw Error('MJPEG-Header unvollständig.');
      return null;
    }

    async function readJpeg(length) {
      const jpeg = new Uint8Array(length);
      let written = 0;
      while (written < length) {
        if (!await haveBytes()) throw Error('MJPEG-Bild unvollständig.');
        const size = Math.min(bytes.length - offset, length - written);
        jpeg.set(bytes.subarray(offset, offset + size), written);
        offset += size;
        written += size;
      }
      return jpeg;
    }

    try {
      let first = true;
      while (true) {
        let line = await readLine(maxHeaderBytes);
        if (!first && line === '') line = await readLine(maxHeaderBytes);
        if (line === null || line === boundary + '--') return;
        if (line !== boundary) throw Error('MJPEG-Bildgrenze ungültig.');
        first = false;

        const headers = new Map();
        let remaining = maxHeaderBytes;
        while ((line = await readLine(remaining)) !== '') {
          if (line === null) throw Error('MJPEG-Header unvollständig.');
          remaining -= line.length + 2;
          const colon = line.indexOf(':');
          if (remaining < 2 || colon < 1) throw Error('MJPEG-Header ungültig.');
          const key = line.slice(0, colon).trim().toLowerCase();
          if (headers.has(key)) throw Error('MJPEG-Header doppelt vorhanden.');
          headers.set(key, line.slice(colon + 1).trim());
        }

        const lengthText = headers.get('content-length') || '';
        const length = Number(lengthText);
        if (headers.get('content-type')?.toLowerCase() !== 'image/jpeg' ||
            !/^[1-9][0-9]{0,6}$/.test(lengthText) || length > maxJpegBytes) {
          throw Error('MJPEG-Bildtyp oder Bildlänge ungültig.');
        }

        const headerTimeMs = performance.now();
        const session = headers.get('x-lina-frame-session') || '';
        const sequence = headers.get('x-lina-frame-sequence') || '';
        const age = headers.get('x-lina-frame-age-us') || '';
        const valid = /^[1-9][0-9]{0,19}$/.test(session) && /^[1-9][0-9]{0,19}$/.test(sequence) &&
                      /^(0|[1-9][0-9]{0,15})$/.test(age) && Number.isSafeInteger(Number(age)) &&
                      headers.get('x-lina-jpeg-envelope') === 'ok';
        const jpeg = await readJpeg(length);
        const metadata = valid ? {session: BigInt(session), sequence: BigInt(sequence),
                                  ageUs: Number(age), headerTimeMs} : null;
        yield {jpeg, metadata};
      }
    } finally {
      try {
        await reader.cancel();
      } catch {
        // A fetch abort can already have closed the reader.
      }
      reader.releaseLock();
    }
  }

  function frameStatus(metadata, previous, nowMs) {
    if (!metadata) return 'invalid';
    const repeated = previous?.session === metadata.session && previous.sequence === metadata.sequence;
    const firstSeen = repeated ? previous : metadata;
    const elapsedUs = (nowMs - firstSeen.headerTimeMs) * 1000;
    if (!Number.isFinite(elapsedUs) || elapsedUs < 0 ||
        firstSeen.ageUs + elapsedUs > maxDiagnosticAgeUs ||
        metadata.ageUs > maxDiagnosticAgeUs) return 'invalid';
    if (!previous) return 'fresh';
    if (metadata.session < previous.session ||
        (metadata.session === previous.session && metadata.sequence < previous.sequence)) return 'invalid';
    if (metadata.session > previous.session) return 'reset';
    return repeated ? 'duplicate' : 'fresh';
  }

  window.LinaFrameStream = {readFrames, frameStatus};
})();
