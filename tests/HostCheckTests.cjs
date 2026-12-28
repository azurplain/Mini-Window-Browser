// Run just the offline page script in a synthetic DOM. No WebView or display.
'use strict';
const vm = require('node:vm');
const assert = require('node:assert/strict');
const fs = require('node:fs');
const path = require('node:path');
const html = fs.readFileSync(path.join(__dirname, 'HostCheck.html'), 'utf8');
const scripts = Array.from(html.matchAll(/<script>([\s\S]*?)<\/script>/g));
assert.equal(scripts.length, 1);
assert.match(html, /connect-src 'none'/);
assert.doesNotMatch(html, /https?:|fetch\s*\(|XMLHttpRequest|sendBeacon|localStorage|sessionStorage/i);
const ids = Array.from(html.matchAll(/\bid="([^"]+)"/g), match => match[1]);
assert.equal(ids.length, new Set(ids).size);
const nodes = Object.fromEntries(ids.map(key => [key, {
    style: {}, setAttribute(name, value) { this[name] = value; },
    requestFullscreen() { document.fullscreenElement = this; return Promise.resolve(); }
}]));
const document = {
    getElementById(id) { assert.ok(nodes[id], id); return nodes[id]; },
    fullscreenElement: null,
    exitFullscreen() { this.fullscreenElement = null; return Promise.resolve(); }
};
const { video, result, stage, start, read, file } = nodes;
const events = {}, revoked = [];
let id = 0, rejectPlay, total = 0, lost = 0, plays = 0;
Object.assign(video, {
    hidden: true, readyState: 0,
    pause() {},
    play() { ++plays; return new Promise((ok, reject) => { rejectPlay = reject; }); },
    load() { this.readyState = 0; this.error = null; },
    removeAttribute(name) { delete this[name]; },
    getVideoPlaybackQuality() { return { totalVideoFrames:total, droppedVideoFrames:lost }; }
});
vm.runInNewContext(scripts[0][1], {
    window: { addEventListener(key, fn) { events[key] = fn; } },
    document, URL: { createObjectURL() { return 'blob:test' + ++id; }, revokeObjectURL(src) { revoked.push(src); } }
}, { timeout: 1000, filename: 'HostCheck.html' });
let passed = 0;
function test(name, ok) {
    assert.ok(ok, name);
    ++passed;
    console.log('PASS', name);
}
async function run() {
    test('no playback on open', plays === 0 && !video.src);
    nodes.red.onclick();
    test('red sample', video.hidden && stage.style.backgroundColor === '#ff0000' && start.disabled);
    await nodes.full.onclick();
    test('solid fills stage', document.fullscreenElement === stage);
    await nodes.full.onclick();
    nodes.slow.onclick();
    const rejectOld = rejectPlay;
    test('30 fps source', video.src === '30.mp4' && !video.hidden && start.disabled);
    nodes.fast.onclick();
    rejectOld();
    await Promise.resolve();
    test('stale play failure ignored', video.src === '60.mp4' && nodes.status.textContent.includes('60'));
    await nodes.full.onclick();
    test('video fullscreen', document.fullscreenElement === video);
    await nodes.full.onclick();
    video.readyState = 3;
    video.onloadeddata();
    test('metadata enables baseline only', !start.disabled && read.disabled);
    start.onclick();
    total = 503; lost = 2;
    read.onclick();
    test('first delta includes zero baseline', result.textContent.includes('503 帧，丢帧 2'));
    start.onclick();
    total = 543;
    read.onclick();
    test('second baseline is independent', result.textContent.includes('40 帧，丢帧 0'));
    total = 1; lost = 0;
    read.onclick();
    test('counter restart invalidates measurement', read.disabled && result.textContent.includes('重置'));
    total = undefined;
    start.onclick();
    test('unavailable counter is distinct from zero', read.disabled && result.textContent.includes('未提供'));
    total = 8; lost = 9;
    start.onclick();
    test('invalid counters rejected', read.disabled);
    file.files = [{}];
    file.onchange({target: file});
    test('file stays local', video.src === 'blob:test1' && !file.value);
    video.error = {};
    video.onerror();
    test('read disabled after error', read.disabled && start.disabled && nodes.status.textContent.includes('无法播放'));
    nodes.gray.onclick();
    test('gray releases file', revoked.join() === 'blob:test1' && stage.style.backgroundColor === '#808080');
    file.onchange({target: file});
    events.pagehide({ persisted:true });
    test('retain on back-forward cache', video.src === 'blob:test2');
    events.pagehide({ persisted:false });
    test('release on exit', !video.src && revoked.join() === 'blob:test1,blob:test2');
    console.log('offline checks=' + passed + ' failures=0');
}
run().catch(error => { console.error(error); process.exitCode = 1; });
