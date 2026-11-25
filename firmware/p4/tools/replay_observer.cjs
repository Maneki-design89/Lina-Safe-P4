const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const vm = require('node:vm');

const html = fs.readFileSync(path.join(__dirname, '../spiffs/record.html'), 'utf8');
const source = [...html.matchAll(/<script>([\s\S]*?)<\/script>/g)]
  .map(match => match[1])
  .find(script => script.includes('function edgeCircleEvidence('));
assert(source);
const instrumented = source.replace(/\}\)\(\);\s*$/, `
window.qa = {
  setup({x, y, bedLeft, bedRight}) {
    anchor = {x, y};
    anchorMode = 'nozzle';
    neckDir = {x: 1, y: 0};
    bed = {a: {x: 0, y: bedLeft}, b: {x: 159, y: bedRight}};
    const f = sample().data;
    reference = new Uint8Array(PIX * 3);
    for (let i = 0; i < PIX; i++) {
      for (let channel = 0; channel < 3; channel++) reference[i*3+channel] = f[i*4+channel];
    }
    startTime = 0;
    clearTracking();
  },
  scan() { scan(); return window.LINA_OBSERVER_QA; },
};
})();
`);

const width = 160;
const height = 120;
const stride = width * height * 4;

function buildReplay(raw) {
  let currentFrame = 0;
  let time_ms = 0;
  const window = {addEventListener() {}};
  const canvasContext = new Proxy({
    getImageData() {
      const start = currentFrame * stride;
      return {data: raw.subarray(start, start + stride), width, height};
    },
    createImageData(w, h) {
      return {data: new Uint8ClampedArray(w * h * 4), width: w, height: h};
    },
  }, {
    get(target, name) { return target[name] ?? (() => {}); },
  });
  const canvas = {getContext: () => canvasContext, addEventListener() {}};
  const elements = new Map();
  function element(id) {
    if (!elements.has(id)) {
      elements.set(id, {...canvas, dataset: {}, style: {}, naturalWidth: 640, naturalHeight: 480});
    }
    return elements.get(id);
  }
  vm.runInNewContext(instrumented, {
    window,
    document: {createElement: () => ({...canvas}), getElementById: element},
    performance: {now: () => time_ms},
    setInterval: () => 1,
    clearInterval() {},
  });
  return {
    setup(config, referenceFrame) {
      currentFrame = referenceFrame;
      window.qa.setup(config);
    },
    scan(index, clockFrame = index) {
      currentFrame = index;
      time_ms = clockFrame * 200;
      return window.qa.scan();
    },
  };
}

const [rawFile, x, y, bedLeft, bedRight] = process.argv.slice(2);
const calibration = {x: Number(x), y: Number(y), bedLeft: Number(bedLeft), bedRight: Number(bedRight)};
if (!rawFile || Object.values(calibration).some(value => !Number.isInteger(value)) ||
    calibration.x < 0 || calibration.x >= width ||
    [calibration.y, calibration.bedLeft, calibration.bedRight].some(value => value < 0 || value >= height)) {
  console.error('Usage: node replay_observer.cjs frames.rgba nozzle_x nozzle_y bed_y_left bed_y_right');
  process.exit(2);
}

const raw = fs.readFileSync(rawFile);
const frameCount = raw.length / stride;
const referenceFrame = 2; // The third sample at 5 fps.
assert(Number.isInteger(frameCount) && frameCount > referenceFrame, 'Expected 160x120 RGBA frames at 5 fps.');
const qa = buildReplay(raw);
qa.setup(calibration, referenceFrame);

const frames = [];
for (let index = 0; index < frameCount; ++index) {
  const result = qa.scan(index);
  frames.push({
    time_s: index / 5,
    presence: result.balloon_presence,
    edge_evidence: result.edge_nozzle_evidence,
    geometry_quality: result.quality,
    state: result.state,
  });
}

const positiveIndex = frames.findIndex(frame => frame.presence);
let repeatSameImage = null;
if (positiveIndex >= 0) {
  const frozen = buildReplay(raw);
  frozen.setup(calibration, referenceFrame);
  const first = frozen.scan(positiveIndex);
  const second = frozen.scan(positiveIndex, positiveIndex + 1);
  repeatSameImage = {
    frame: positiveIndex,
    first: first.balloon_presence,
    second: second.balloon_presence,
  };
}

console.log(JSON.stringify({calibration, frameCount, repeatSameImage, frames}, null, 2));
