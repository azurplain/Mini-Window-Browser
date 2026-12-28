#include "MediaBridge.h"

#include <algorithm>

namespace xiaochuang {

const wchar_t* MediaBridge::BootstrapScript() {
    return LR"MWBJS(
(() => {
  if (window.__miniWindowBridge) return;

  const state = {
    hold: null,
    reverseTimer: 0,
    originalRate: 1,
    originalPaused: true,
    lastInteracted: null
  };
  const frameCommandType = 'MWB_MEDIA_COMMAND_V1';

  const isEditable = (node) => {
    if (!node || node.nodeType !== Node.ELEMENT_NODE) return false;
    const element = /** @type {HTMLElement} */ (node);
    const tag = element.tagName ? element.tagName.toLowerCase() : '';
    if (element.readOnly || element.disabled || element.getAttribute('aria-readonly') === 'true') return false;
    if (tag === 'input') return !['checkbox', 'radio', 'button', 'submit', 'reset', 'file',
      'image', 'color', 'range', 'hidden'].includes((element.type || '').toLowerCase());
    return tag === 'textarea' || tag === 'select' ||
      element.isContentEditable || element.getAttribute('role') === 'textbox' ||
      element.getAttribute('role') === 'searchbox' ||
      element.getAttribute('aria-multiline') === 'true';
  };

  let lastTyping = null, suspended = false;
  const publishTyping = () => {
    let active = document.activeElement;
    while (active && active.shadowRoot && active.shadowRoot.activeElement)
      active = active.shadowRoot.activeElement;
    const typing = !suspended && !document.hidden && document.hasFocus() && isEditable(active);
    if (typing === lastTyping) return;
    lastTyping = typing;
    try { chrome.webview.postMessage(typing ? 'MWB_TYPING:1' : 'MWB_TYPING:0'); } catch (_) {}
  };
  document.addEventListener('focusin', publishTyping, true);
  document.addEventListener('focusout', () => queueMicrotask(publishTyping), true);
  document.addEventListener('pointerdown', (event) => {
    const video = event.target && event.target.closest ? event.target.closest('video') : null;
    if (video) state.lastInteracted = video;
    queueMicrotask(publishTyping);
  }, true);
  window.addEventListener('blur', () => queueMicrotask(publishTyping), true);
  window.addEventListener('focus', () => queueMicrotask(publishTyping), true);
  document.addEventListener('visibilitychange', publishTyping, true);
  document.addEventListener('compositionstart', publishTyping, true);
  window.addEventListener('pagehide', () => { suspended = true; publishTyping(); }, true);
  window.addEventListener('pageshow', () => { suspended = false; publishTyping(); }, true);
  queueMicrotask(publishTyping);

  const scoreVideo = (video) => {
    const rect = video.getBoundingClientRect();
    const visibleWidth = Math.max(0, Math.min(innerWidth, rect.right) - Math.max(0, rect.left));
    const visibleHeight = Math.max(0, Math.min(innerHeight, rect.bottom) - Math.max(0, rect.top));
    const style = getComputedStyle(video);
    const visibleArea = style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0
      ? 0 : visibleWidth * visibleHeight;
    let score = visibleArea;
    if (!video.paused && !video.ended) score += 1e12;
    if (video === state.lastInteracted && (visibleArea > 0 || (!video.paused && !video.ended))) score += 2e12;
    return score;
  };

  const activeVideo = () => {
    let best = null, bestScore = -1;
    for (const video of document.querySelectorAll('video')) {
      const score = scoreVideo(video);
      if (score > bestScore) { best = video; bestScore = score; }
    }
    return best;
  };

  const clickFirst = (selectors) => {
    // Prefer the common document path. Discover open shadow roots only
    // on a miss, at most once per root for this complete selector list.
    const roots = [document];
    for (let i = 0; i < roots.length; ++i) {
      const root = roots[i];
      for (const selector of selectors) {
        for (const element of root.querySelectorAll(selector)) {
          if (typeof element.click !== 'function' || element.disabled ||
              element.getAttribute('aria-disabled') === 'true' || !element.getClientRects().length) continue;
          const style = getComputedStyle(element);
          if (style.visibility === 'hidden' || style.display === 'none' || Number(style.opacity) === 0) continue;
          try { element.click(); return true; } catch (_) {}
        }
      }
      for (const element of root.querySelectorAll('*')) {
        if (element.shadowRoot) roots.push(element.shadowRoot);
      }
    }
    return false;
  };

  const callPlayerMethod = (player, method) => {
    try {
      if (player && typeof player[method] === 'function') {
        player[method]();
        return true;
      }
    } catch (_) {}
    return false;
  };

  const site = () => {
    const host = location.hostname.toLowerCase();
    if (host === 'bilibili.com' || host.endsWith('.bilibili.com')) return 'bilibili';
    if (host === 'douyin.com' || host.endsWith('.douyin.com')) return 'douyin';
    if (host === 'youtube.com' || host.endsWith('.youtube.com') ||
        host === 'youtu.be' || host.endsWith('.youtu.be')) return 'youtube';
    return 'html5';
  };

  const stopHold = (resume = true) => {
    if (!state.hold) return;
    const video = state.hold.video;
    state.hold = null;
    if (state.reverseTimer) {
      clearInterval(state.reverseTimer);
      state.reverseTimer = 0;
    }
    if (video && video.isConnected) {
      try { video.playbackRate = state.originalRate; } catch (_) {}
      try {
        if (state.originalPaused) video.pause();
        else if (resume && video.paused) video.play()?.catch(() => {});
      } catch (_) {}
    }
  };
  window.addEventListener('pagehide', () => stopHold(false), true);

)MWBJS" L"\n" LR"MWBJS(
  const handlePreviousNext = (direction) => {
    const currentSite = site();
    if (currentSite === 'youtube') {
      const player = document.getElementById('movie_player');
      const api = direction < 0 ? 'previousVideo' : 'nextVideo';
      if (callPlayerMethod(player, api)) return true;
      return clickFirst(direction < 0
        ? ['.ytp-prev-button', 'a.ytp-prev-button']
        : ['.ytp-next-button', 'a.ytp-next-button']);
    }
    if (currentSite === 'bilibili') {
      const selectors = direction < 0
        ? ['.bpx-player-ctrl-prev', '[data-title="上一个"]', '[data-title="上一集"]',
           '[aria-label="上一个"]', '[aria-label="上一集"]', '[title="上一个"]', '[title="上一集"]']
        : ['.bpx-player-ctrl-next', '[data-title="下一个"]', '[data-title="下一集"]',
           '[aria-label="下一个"]', '[aria-label="下一集"]', '[title="下一个"]', '[title="下一集"]'];
      // Bangumi pages expose player.prev/next functions that currently do
      // nothing. Their real episode navigation is wired to the control-bar
      // buttons, so use those first instead of treating the no-op API as success.
      const isBangumi = location.pathname.startsWith('/bangumi/play/');
      if (isBangumi && clickFirst(selectors)) return true;
      const player = window.player || window.bilibiliPlayer;
      if (callPlayerMethod(player, direction < 0 ? 'prev' : 'next')) return true;
      return clickFirst(selectors);
    }
    if (currentSite === 'douyin') {
      const clicked = clickFirst(direction < 0
        ? ['[data-e2e="arrow-left"]', '[aria-label*="上一"]', '[class*="xgplayer-playswitch-prev"]']
        : ['[data-e2e="arrow-right"]', '[aria-label*="下一"]', '[class*="xgplayer-playswitch-next"]']);
      if (clicked) return true;
      document.dispatchEvent(new KeyboardEvent('keydown', {
        key: direction < 0 ? 'ArrowUp' : 'ArrowDown',
        code: direction < 0 ? 'ArrowUp' : 'ArrowDown',
        bubbles: true
      }));
      return true;
    }
    return clickFirst(direction < 0
      ? ['[data-action="previous"]', '[data-action="prev"]', '[aria-label="上一集"]',
         '[title="上一集"]', 'button[rel="prev"]', 'a[rel="prev"]']
      : ['[data-action="next"]', '[aria-label="下一集"]', '[title="下一集"]',
         'button[rel="next"]', 'a[rel="next"]']);
  };

  const command = (name, value) => {
    if (name === 'stopHold') {
      stopHold();
      return true;
    }
    if (name === 'pause') {
      stopHold(false);
      for (const video of document.querySelectorAll('video')) {
        try { if (!video.paused) video.pause(); } catch (_) {}
      }
      return true;
    }
    if (name === 'previous') return handlePreviousNext(-1);
    if (name === 'next') return handlePreviousNext(1);

    const video = activeVideo();
    if (!video) return false;
    state.lastInteracted = video;

    if (name === 'togglePlay') {
      if (video.paused) video.play().catch(() => {});
      else video.pause();
      return true;
    }
    if (name === 'seekBackward' || name === 'seekForward') {
      const delta = name === 'seekBackward' ? -5 : 5;
      const duration = Number.isFinite(video.duration) ? video.duration : Number.MAX_SAFE_INTEGER;
      video.currentTime = Math.max(0, Math.min(duration, video.currentTime + delta));
      return true;
    }
    if (name === 'holdForward' || name === 'holdBackward') {
      stopHold();
      const rate = Math.max(2, Math.min(5, Number(value) || 3));
      state.originalRate = Number(video.playbackRate) || 1;
      state.originalPaused = video.paused;
      state.hold = { video, direction: name === 'holdForward' ? 1 : -1, rate };
      const hold = state.hold;
      try {
        if (name === 'holdForward') {
          video.playbackRate = rate;
          if (video.paused) video.play()?.catch(() => { if (state.hold === hold) stopHold(); });
        } else {
          video.pause();
          const stepMs = 100;
          state.reverseTimer = setInterval(() => {
            if (state.hold !== hold) return;
            if (!video.isConnected) return stopHold();
            try {
              video.currentTime = Math.max(0, video.currentTime - rate * stepMs / 1000);
            } catch (_) { stopHold(); }
          }, stepMs);
        }
        return true;
      } catch (_) {
        stopHold();
        return false;
      }
    }
    return false;
  };

  // The same dispatcher runs in each document. An accessible child is
  // called once, never called and then sent the same command as a message.
  const relay = (name, value) => {
    const all = name === 'stopHold' || name === 'pause';
    let handled = false;
    try {
      if (window === window.top || all || (name !== 'previous' && name !== 'next') || activeVideo())
        handled = command(name, value);
    } catch (_) {}
    if (handled && !all) return true;
    const pending = [];
    for (let i = 0; i < window.frames.length; ++i) {
      const frame = window.frames[i];
      let bridge;
      try { bridge = frame.__miniWindowBridge; } catch (_) {}
      if (typeof bridge?.relay !== 'function') { pending.push(frame); continue; }
      try {
        if (bridge.relay(name, value)) {
          handled = true;
          if (!all) return true;
        }
      } catch (_) {}
    }
    for (const frame of pending) {
      try { frame.postMessage({type: frameCommandType, name, value}, '*'); handled = true; } catch (_) {}
    }
    return handled;
  };
  const allowed = new Set(['stopHold', 'pause', 'togglePlay', 'previous', 'next', 'seekForward',
                           'seekBackward', 'holdForward', 'holdBackward']);
  window.addEventListener('message', (event) => {
    const data = event.data;
    if (window.parent === window || event.source !== window.parent ||
        !data || data.type !== frameCommandType || !allowed.has(data.name)) return;
    relay(data.name, Number.isFinite(data.value) ? data.value : 3);
  });

  // On demand only. No URL, page text, playback position or player metadata.
  const diagnostic = () => {
    const video = activeVideo();
    if (!video) return null;
    let quality;
    try { quality = video.getVideoPlaybackQuality?.(); } catch (_) {}
    const total = quality?.totalVideoFrames ?? video.webkitDecodedFrameCount;
    const dropped = quality?.droppedVideoFrames ?? video.webkitDroppedFrameCount;
    const counter = n => Number.isSafeInteger(n) && n >= 0 ? n : -1;
    return [video.videoWidth || 0, video.videoHeight || 0, video.paused ? 1 : 0,
            counter(total), counter(dropped)];
  };

  window.__miniWindowBridge = { command, relay, diagnostic, activeVideo };
})();
)MWBJS";
}

std::wstring MediaBridge::CommandScript(MediaCommand command, int holdRate) {
    holdRate = std::clamp(holdRate, 2, 5);
    const wchar_t* name = L"togglePlay";
    switch (command) {
    case MediaCommand::TogglePlay: name = L"togglePlay"; break;
    case MediaCommand::SeekBackward: name = L"seekBackward"; break;
    case MediaCommand::SeekForward: name = L"seekForward"; break;
    case MediaCommand::HoldBackward: name = L"holdBackward"; break;
    case MediaCommand::HoldForward: name = L"holdForward"; break;
    case MediaCommand::StopHold: name = L"stopHold"; break;
    case MediaCommand::Previous: name = L"previous"; break;
    case MediaCommand::Next: name = L"next"; break;
    case MediaCommand::Pause: name = L"pause"; break;
    }
    const std::wstring commandName(name);
    const std::wstring rate = std::to_wstring(holdRate);
    return L"(() => { const name='" + commandName + L"'; const value=" + rate +
        L"; try { return !!window.__miniWindowBridge?.relay(name,value); } catch (_) { return false; } })();";
}

const wchar_t* MediaBridge::FullscreenAspectScript() {
    // A fullscreen iframe or document may have an unrelated playing video
    // behind it. Never resize the host to that background video's aspect.
    return LR"JS((() => {
      let root = document.fullscreenElement;
      for (let depth = 0; root && depth < 8; ++depth) {
        if (root.tagName === 'IFRAME') {
          try { root = root.contentDocument?.fullscreenElement; } catch (_) { return 0; }
          continue;
        }
        if (root.shadowRoot?.fullscreenElement) {
          root = root.shadowRoot.fullscreenElement;
          continue;
        }
        break;
      }
      if (!root) return 0;
      const ratio = v => v.videoWidth > 0 && v.videoHeight > 0 ? v.videoWidth / v.videoHeight :
        v.clientWidth > 0 && v.clientHeight > 0 ? v.clientWidth / v.clientHeight : 0;
      if (root.tagName === 'VIDEO') return ratio(root);
      let best = 0, bestScore = 0;
      for (const scope of [root, root.shadowRoot]) {
        if (!scope?.querySelectorAll) continue;
        for (const v of scope.querySelectorAll('video')) {
          const box = v.getBoundingClientRect();
          const area = (box.right - box.left) * (box.bottom - box.top);
          if (!(area > 0)) continue;
          const style = getComputedStyle(v);
          if (style.display === 'none' || style.visibility === 'hidden' || Number(style.opacity) === 0) continue;
          const score = area + (!v.paused && !v.ended ? 1e12 : 0);
          const candidate = ratio(v);
          if (score > bestScore && candidate > 0) { bestScore = score; best = candidate; }
        }
      }
      return best;
    })())JS";
}

std::wstring MediaBridge::DiagnosticScript() {
    return L"(() => window.__miniWindowBridge?.diagnostic?.() ?? null)();";
}

} // namespace xiaochuang
