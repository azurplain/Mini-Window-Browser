'use strict';
// Deterministic, offline script tests. No WebView, network, system input or timers.
const assert = require('node:assert/strict');
const vm = require('node:vm');
const path = require('node:path');
const { execFileSync } = require('node:child_process');
const binary = path.resolve(process.argv[2]);
const scripts = execFileSync(binary, ['--media-scripts'], { encoding: 'utf8', windowsHide: true }).split('\0');
const names = ['boot', 'toggle', 'back', 'forward', 'holdBack', 'holdForward', 'stop', 'previous', 'next', 'pause', 'diagnose', 'aspect'];
const commands = Object.fromEntries(names.map((name, i) => [name, new vm.Script(scripts[i], { filename: name })]));
let failures = 0, checks = 0;
function check(name, run) {
    ++checks;
    try { run(); console.log('PASS', name); }
    catch (error) { ++failures; console.error('FAIL', name, String(error.message).replace(/\s+/g, ' ')); }
}
function element(tagName, fields = {}) {
    return { tagName, nodeType: 1, getAttribute() { return null; }, ...fields };
}
function media(fields = {}) {
    return element('VIDEO', {
        paused: false, ended: false, currentTime: 8, duration: 30, playbackRate: 1.25,
        isConnected: true, style: { opacity: 1 }, videoWidth: 960, videoHeight: 540,
        getBoundingClientRect() { return { top: 0, left: 0, bottom: 320, right: 600 }; },
        play() { this.paused = false; return Promise.resolve(); },
        pause() { this.paused = true; },
        closest(tag) { return tag === 'video' ? this : null; },
        ...fields
    });
}
function page(videos = [], options = {}) {
    const handlers = new Map(), timers = new Map(), messages = [], micros = [];
    const listen = (name, callback) => {
        if (!handlers.has(name)) handlers.set(name, []);
        handlers.get(name).push(callback);
    };
    const fire = (name, event = {}) => {
        for (const callback of handlers.get(name) ?? []) callback(event);
        while (micros.length) micros.shift()();
    };
    const frame = { frames: [], addEventListener: listen };
    frame.parent = options.parent ?? frame;
    frame.top = options.parent ?? frame;
    let timer = 0;
    const document = {
        visibilityState: 'visible', hidden: false, activeElement: null, focused: true, scans: 0,
        addEventListener: listen, dispatchEvent: event => fire(event.type, event),
        hasFocus() { return this.focused; },
        querySelector(selector) { return options.buttons?.[selector] ?? null; },
        querySelectorAll(selector) {
            if (selector === 'video') return videos;
            if (selector === '*') { ++this.scans; return options.descendants ?? []; }
            const match = this.querySelector(selector);
            return Array.isArray(match) ? match : match ? [match] : [];
        },
        getElementById() { return null; }
    };
    const context = vm.createContext({
        window: frame, document, location: { hostname: options.site ?? 'example.org', pathname: options.route ?? '/' },
        Node: { ELEMENT_NODE: 1 }, innerHeight: 600, innerWidth: 1200,
        chrome: { webview: { postMessage: v => messages.push(v) } },
        getComputedStyle: node => node.style ?? { opacity: 1 }, queueMicrotask: f => micros.push(f),
        setInterval(f) { timers.set(++timer, f); return timer; }, clearInterval(id) { timers.delete(id); },
        KeyboardEvent: class { constructor(type, args) { Object.assign(this, { type }, args); } }
    });
    const run = name => commands[name].runInContext(context, { timeout: 1000 });
    run('boot');
    fire('ready');
    return { run, frame, document, fire, messages, timers, tick() { for (const f of timers.values()) f(); } };
}
check('seek bounds', () => {
    const v = media({ currentTime: 2 });
    const p = page([v]);
    p.run('back'); assert.equal(v.currentTime, 0);
    v.currentTime = 29; p.run('forward'); assert.equal(v.currentTime, 30);
});
check('paused player restores rate and state', () => {
    const v = media({ paused: true }), p = page([v]);
    p.run('holdForward'); assert.equal(v.playbackRate, 3); assert.equal(v.paused, false);
    p.run('stop'); assert.equal(v.playbackRate, 1.25); assert.equal(v.paused, true);
});
check('reverse seek and release', () => {
    const v = media(), p = page([v]);
    p.run('holdBack'); p.tick(); p.tick(); assert.ok(Math.abs(v.currentTime - 7.4) < .001);
    p.run('stop'); assert.equal(v.paused, false); assert.equal(p.timers.size, 0);
});
check('removed video timer cleanup', () => {
    const v = media(), p = page([v]);
    p.run('holdBack'); v.isConnected = false; p.tick(); assert.equal(p.timers.size, 0);
});
for (const cross of [false, true]) {
    check(cross ? 'cross-origin child hold release' : 'same-origin child hold release', () => {
        const v = media(), host = page(), child = page([v], { parent: host.frame });
        host.frame.frames.push(cross ? {
            get __miniWindowBridge() { throw Error('Frame boundary'); },
            postMessage(data) { child.fire('message', { source: host.frame, data }); }
        } : child.frame);
        host.run('holdForward'); assert.equal(v.playbackRate, 3);
        host.run('stop'); assert.equal(v.playbackRate, 1.25);
        host.run('holdBack'); assert.equal(child.timers.size, 1);
        host.run('stop'); assert.equal(child.timers.size, 0); assert.equal(v.paused, false);
    });
}
for (const cross of [false, true]) {
    check((cross ? 'cross-origin' : 'same-origin') + ' nested player receives press, release and pause once', () => {
        const v = media(), host = page(), middle = page([], { parent: host.frame });
        const inner = page([v], { parent: middle.frame });
        const link = (parent, child) => parent.frame.frames.push(cross ? {
            get __miniWindowBridge() { throw Error('Frame boundary'); },
            postMessage(data) { child.fire('message', { source: parent.frame, data }); }
        } : child.frame);
        link(host, middle); link(middle, inner);
        host.run('forward'); assert.equal(v.currentTime, 13);
        host.run('holdForward'); assert.equal(v.playbackRate, 3);
        host.run('stop'); assert.equal(v.playbackRate, 1.25);
        host.run('pause'); assert.equal(v.paused, true);
    });
}
check('focused frame leaves and restores the input guard with its document', () => {
    const p = page([], { parent: {} });
    p.document.activeElement = element('TEXTAREA');
    p.fire('focusin'); assert.equal(p.messages.at(-1), 'MWB_TYPING:1');
    p.fire('pagehide'); assert.equal(p.messages.at(-1), 'MWB_TYPING:0');
    p.fire('pageshow'); assert.equal(p.messages.at(-1), 'MWB_TYPING:1');
});
check('one broken player does not prevent pausing others', () => {
    const broken = media({ pause() { throw Error('Detached'); } }), v = media();
    const p = page([broken, v]); p.run('pause'); assert.equal(v.paused, true);
});
check('a nonseekable live video does not leave a reverse timer behind', () => {
    const v = media({ duration: Infinity });
    Object.defineProperty(v, 'currentTime', { get() { return 8; }, set() { throw Error('Cannot seek'); } });
    const p = page([v]); p.run('holdBack'); p.tick();
    assert.equal(p.timers.size, 0); assert.equal(v.paused, false);
});
check('pagehide releases playback override', () => {
    const v = media(), p = page([v]);
    p.run('holdForward'); p.fire('pagehide'); assert.equal(v.playbackRate, 1.25);
});
check('frame ignores unrelated sender', () => {
    const v = media(), p = page([v], { parent: {} });
    p.fire('message', { source: {}, data: { type: 'MWB_MEDIA_COMMAND_V1', name: 'togglePlay' } });
    assert.equal(v.paused, false);
});
check('typing, blur and refocus', () => {
    const p = page();
    p.document.activeElement = element('INPUT', { type: 'text' });
    p.fire('focusin'); assert.equal(p.messages.at(-1), 'MWB_TYPING:1');
    p.document.focused = false; p.fire('blur'); assert.equal(p.messages.at(-1), 'MWB_TYPING:0');
    p.document.focused = true; p.fire('focus'); assert.equal(p.messages.at(-1), 'MWB_TYPING:1');
});
check('open shadow editor typing', () => {
    const p = page();
    p.document.activeElement = element('HOST', { shadowRoot: { activeElement: element('TEXTAREA') } });
    p.fire('focusin'); assert.equal(p.messages.at(-1), 'MWB_TYPING:1');
});
check('non-text input and readonly fields', () => {
    const p = page();
    for (const type of ['checkbox', 'range', 'button', 'radio', 'file', 'submit']) {
        p.document.activeElement = element('INPUT', { type });
        p.fire('focusin'); assert.equal(p.messages.at(-1), 'MWB_TYPING:0');
    }
    p.document.activeElement = element('TEXTAREA', { readOnly: true });
    p.fire('focusin'); assert.equal(p.messages.at(-1), 'MWB_TYPING:0');
});
check('hidden stale player is not preferred', () => {
    const old = media(), active = media(), p = page([old, active]);
    p.fire('pointerdown', { target: old });
    old.paused = true; old.style.display = 'none';
    p.run('toggle'); assert.equal(active.paused, true); assert.equal(old.paused, true);
});
check('missing controls perform at most one full DOM scan', () => {
    const p = page([media()]);
    p.run('next'); assert.ok(p.document.scans <= 1, 'full scans=' + p.document.scans);
});
check('episode button precedes player API', () => {
    let clicks = 0, calls = 0;
    const button = element('BUTTON', { click() { clicks++; }, getClientRects() { return [{}]; } });
    const p = page([media()], { site: 'www.bilibili.com', route: '/bangumi/play/ep1',
                               buttons: { '.bpx-player-ctrl-next': button } });
    p.frame.player = { next() { calls++; } };
    p.run('next'); assert.equal(clicks, 1); assert.equal(calls, 0);
});
check('automatic pause reaches embedded and secondary players', () => {
    const v = media(), v2 = media(), v3 = media();
    const host = page([v, v2]), child = page([v3], { parent: host.frame });
    host.frame.frames.push(child.frame);
    host.run('pause');
    assert.ok(v.paused && v2.paused && v3.paused);
});
check('the first hidden control does not mask a second usable control', () => {
    let clicks = 0;
    const hidden = element('BUTTON', { click() { clicks += 10; }, getClientRects() { return []; } });
    const usable = element('BUTTON', { click() { clicks++; }, getClientRects() { return [{}]; } });
    const p = page([], { buttons: { '[data-action="next"]': [hidden, usable] } });
    p.run('next'); assert.equal(clicks, 1);
});
check('video snapshot is numeric and has no address or position', () => {
    const v = media({ webkitDroppedFrameCount: 77, currentTime: 1234,
        getVideoPlaybackQuality() { return { droppedVideoFrames: 0, totalVideoFrames: 620 }; } });
    const p = page([v], { site: 'private.invalid' });
    assert.equal(JSON.stringify(p.run('diagnose')), '[960,540,0,620,0]');
});
check('unavailable media counters are distinct from zero', () => {
    const v = media({ paused: true, getVideoPlaybackQuality() { throw Error('not supported'); } });
    const p = page([v]);
    assert.equal(JSON.stringify(p.run('diagnose')), '[960,540,1,-1,-1]');
    v.webkitDecodedFrameCount = 260;
    v.webkitDroppedFrameCount = 6;
    assert.equal(JSON.stringify(p.run('diagnose')), '[960,540,1,260,6]');
});
check('fullscreen must not use a video elsewhere on the page', () => {
    const p = page([media()]);
    assert.equal(p.run('aspect'), 0);
    p.document.fullscreenElement = element('DIV', { clientWidth: 1600, clientHeight: 900, querySelectorAll: () => [] });
    assert.equal(p.run('aspect'), 0);
});
check('direct and portrait fullscreen use intrinsic video dimensions', () => {
    const p = page();
    p.document.fullscreenElement = media({ videoWidth: 720, videoHeight: 1280, clientWidth: 1000, clientHeight: 600 });
    assert.equal(p.run('aspect'), 9/16);
    p.document.fullscreenElement = media({ videoWidth: 0, videoHeight: 0, clientWidth: 800, clientHeight: 600 });
    assert.equal(p.run('aspect'), 4/3);
});
check('fullscreen skips hidden stale players in the same container', () => {
    const p = page();
    const first = media({ style: { opacity: 0 } });
    const second = media({ videoWidth: 500, videoHeight: 400 });
    p.document.fullscreenElement = element('DIV', { querySelectorAll: () => [first, second] });
    assert.equal(p.run('aspect'), 1.25);
});
check('embedded fullscreen observes the frame boundary', () => {
    const p = page([media()]);
    p.document.fullscreenElement = element('IFRAME', { contentDocument: null });
    assert.equal(p.run('aspect'), 0);
    p.document.fullscreenElement.contentDocument = { fullscreenElement:
        element('DIV', { shadowRoot: { fullscreenElement: media({ videoWidth: 600, videoHeight: 600 }) } }) };
    assert.equal(p.run('aspect'), 1);
});
check('empty media is harmless', () => {
    const p = page();
    assert.equal(p.run('toggle'), false); assert.equal(p.run('diagnose'), null);
});
console.log('media checks=' + checks + ' failures=' + failures);
process.exitCode = failures ? 1 : 0;
