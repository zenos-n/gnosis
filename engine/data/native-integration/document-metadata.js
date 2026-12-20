// SPDX-License-Identifier: GPL-3.0-or-later
// Top-frame metadata and trusted interaction invalidation. Installed in its own isolated world; pages
// cannot call the private binding or replace this world's DOM prototypes.
(() => {
    const send = globalThis.__gnosisDocumentMetadata;
    if (typeof send !== 'function') return;
    if (window === top) {
        const updateMedia = () => {
            const playing = [...document.querySelectorAll('audio,video')].some(media => !media.paused && !media.ended);
            send(JSON.stringify({kind:'media', playing}));
        };
        for (const type of ['playing', 'pause', 'ended', 'emptied'])
            document.addEventListener(type, updateMedia, true);
    }
    for (const type of ['pointerdown', 'keydown', 'input'])
        addEventListener(type, event => {
            if (event.isTrusted) send(JSON.stringify({kind:'activity'}));
        }, {capture:true});
    // Register during capture so existing window handlers run before this
    // fallback, even when the site installed them after document startup.
    // Zoom and editing already have cancelable defaults in Chromium.
    const shortcuts = new Map([
        ['f', 'win.find'], ['g', 'win.find-next'], ['shift+g', 'win.find-prev'],
        ['s', 'win.save-as'], ['p', 'win.print'], ['d', 'win.bookmark-page'],
        ['k', 'win.location-search']
    ]);
    const fallback = event => {
        if (!event.isTrusted || event.defaultPrevented || !event.cancelable ||
            !event.ctrlKey || event.altKey || event.metaKey || event.isComposing) return;
        const action = shortcuts.get((event.shiftKey ? 'shift+' : '') + event.key.toLowerCase());
        if (!action) return;
        event.preventDefault();
        send(JSON.stringify({kind:'shortcut', action}));
    };
    addEventListener('keydown', event => {
        if (!event.isTrusted || !event.ctrlKey) return;
        // A previous event may have stopped propagation before reaching window.
        removeEventListener('keydown', fallback);
        addEventListener('keydown', fallback, {once:true});
    }, {capture:true});
    if (window !== top) return;
    let previous = '', timer = 0;
    const update = () => {
        timer = 0;
        const message = JSON.stringify({ url: location.href, title: document.title,
            icon: document.querySelector('link[rel~=icon]')?.href || '' });
        if (message !== previous) { previous = message; send(message); }
    };
    const install = () => {
        update();
        if (!document.head) return;
        new MutationObserver(() => {
            if (!timer) timer = setTimeout(update, 50);
        }).observe(document.head, { childList: true, subtree: true,
            characterData: true, attributes: true, attributeFilter: ['href', 'rel'] });
    };
    if (document.readyState === 'loading')
        addEventListener('DOMContentLoaded', install, { once: true });
    else install();
})();
