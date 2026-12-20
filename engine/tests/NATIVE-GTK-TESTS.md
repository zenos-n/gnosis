# Packaged Brave and GTK regressions

The Python native probes use inherited pipes and local fixtures. Keep Chromium's
sandbox enabled. Pass the pinned patched Brave launcher from the Gnosis package:

```sh
python3 engine/tests/native-find-test.py --browser "$BRAVE"
python3 engine/tests/native-close-test.py --browser "$BRAVE"
python3 engine/tools/check-context-menu-media.py --browser "$BRAVE"
python3 engine/tools/check-full-ublock-native.py --browser "$BRAVE" --ublock "$UBLOCK"
```

The full uBlock check verifies the loaded native version against the packaged
Manifest V2 archive. It also exercises the actual element picker's transferred
message port: missing and incorrect tokens must be rejected, while the valid
extension-issued token must start the picker (GHSA-cmqw-9r2w-6wv2). This is an
isolated component regression, not a full website exploit. Network, cosmetic,
scriptlet and enable/disable checks still run against the real extension.

`brave-private-profile-test` and `brave-bundled-extension-test` are Meson tests
when `unit_tests` is enabled. They exercise owned-directory cleanup without
following symlinks, stable extension identity, updates, rollback, recovery,
permissions, concurrent updates and downgrade refusal. They need no browser.

The `*-gtk-probe.cpp` sources preload the actual packaged Gnosis executable;
they operate its actual GTK widgets and native browser backend. Use a disposable
`--profile` and `GSETTINGS_BACKEND=memory`; never preload into a human profile.

`bookmarks-gtk-test.py` uses a private bus/Xvfb display and disposable profile to
verify that the hidden sidebar is built only on first open, then exercise it
with fixture bookmarks. Compile
`bookmarks-gtk-probe.cpp` with the normal preload flags, `-Isrc/bookmarks`, and
`gtk4 libadwaita-1 json-glib-1.0` cflags. Run with `--gnosis "$GNOSIS" --probe
"$PROBE" --xvfb "$XVFB"`; optional `--capture-tool /path/to/import` records
whole-window screenshots in `/tmp/gnosis-bookmarks-screen-*.png`.
It checks running forward/back slides, preservation/retirement of outgoing rows,
repeated category navigation, domain subtitles and favicon fallback, search
within/across categories, editing, RTL and disabled animations. Screenshots come
from the isolated X11 window; no desktop focus or user bookmark data is used.

`emoji-gtk-test.py` runs `emoji-gtk-probe.cpp` with real Ctrl+semicolon input,
GTK's emoji chooser, and disposable HTML editors on a private bus/Xvfb display.
Compile with the usual preload flags, `-Iengine/brave`, and
`gtk4 libadwaita-1 json-glib-1.0` cflags. Set `GNOSIS_XDOTOOL` to xdotool and run
with `--gnosis "$GNOSIS" --probe "$PROBE" --xvfb "$XVFB"`. It checks Unicode
selection replacement and undo, textareas/contenteditable/shadow DOM, same-origin
and cross-process frames, Escape, changed-field/tab/navigation cancellation,
read-only controls, and the unchanged native GTK entry shortcut. It also checks
the actual native caret moving within a stationary field, RTL, collapsed rich-text
ranges, scrolled/wrapped inputs, transformed cross-process frames and page zoom,
with cold/warm shortcut-to-visible-popup timing below 400 ms. The backend receives
Chromium's `text-input-v3` cursor rectangles; it does not estimate glyph positions
with hidden DOM mirrors. Optional
`--capture-tool /path/to/import` captures the private display to
`/tmp/gnosis-emoji-anchor.png`.

`web-app-external-gtk-test.py` uses `web-app-external-gtk-probe.cpp` with the same
compile flags and `GNOSIS_XDOTOOL`/`--gnosis`/`--probe`/`--xvfb` arguments.
Real middle-click and GTK context-menu item activation must hand out-of-app
links to a cold/running regular browser, even when another app claims the URL.
It checks New Tab versus New Window, keeps the source app untouched, and retains
same-site and explicitly configured app domains. All windows, input and bus
activation stay on its private display/session.

`keyboard-layout-gtk-test.py` runs `keyboard-layout-gtk-probe.cpp` on a private
headless Mutter 50.4 display and D-Bus session. It configures only that compositor
with Polish/German layouts, then sends real evdev keycodes through its remote
input session. Check trusted Polish AltGr text (`łŁą`), pointer modifier sync,
Ctrl+A, and switching layout groups in both directions. The old US-only compositor
fails with `lLa`. GTK's Level3 key filtering makes copying the keymap alone
insufficient: the forwarded modifiers must also respect the GDK event level.
Compile the probe with the usual preload flags, `-Iengine/brave`, and the
`gtk4 libadwaita-1 json-glib-1.0 xkbcommon` cflags; no GTK link is needed.
Run `python3 engine/tests/keyboard-layout-gtk-test.py --gnosis "$GNOSIS" \
--probe "$PROBE" --mutter "$MUTTER"`. This uses a separate temporary runtime,
profile and XDG directories; no physical monitor, desktop layout or focus changes.

`native-touch-gtk-probe.cpp` needs a real GNOME/Mutter desktop. Compile it like
the other C++ GTK probes, then run `native-touch-gtk-test.py --gnosis "$GNOSIS"
--probe /tmp/gnosis-touch-probe.so`. The runner serves its local fixture, owns a
temporary profile and process group, and bounds cleanup. The probe temporarily
fullscreens only its own window and uses its own Mutter RemoteDesktop/ScreenCast
session for actual touchscreen events; DevTools only observes fixture state.
It uses DisplayPort by default (`--monitor DP`), or the explicitly selected
connector, e.g. `--monitor HDMI`, without changing display configuration. These
physical-device checks take focus; do not run them while the user is playing. It checks
trusted taps, six contacts, scrolling and post-release momentum, pinch in/out, the 15% edge zones,
back/forward, the live setting, vertical/multi-finger rejection, and unmap cleanup.
It stops its input session before quitting. `--preview` checks actual destination
pixels during back/forward drags, returning a cancelled swipe, and completed
navigation; captures are `/tmp/gnosis-swipe-*.png`. `--trackpad` uses real smooth
pointer-axis events and a finger-source stop to check pixel scaling and momentum.
A physical touchscreen/trackpad and touchpad pinch are not covered by these
virtual-device checks.

`keepassxc-pairing-gtk-probe.cpp` is driven by
`python3 engine/tools/check-keepassxc-pairing.py --browser "$GNOSIS" --probe "$PROBE"`.
Compile it with the same preload flags and `-Iengine/brave`. The driver owns its
profiles, display and fixtures. It blocks the real native host and uses public
fixture keys to check association transfer through the actual extension workers,
live re-pairing/removal, app storage isolation, excluded contexts and launcher
upgrades. It does not establish a live database password/TOTP round trip.

`native-select-gtk-probe.cpp` uses `native-select.html` and its child fixture.
It asserts that the native Wayland popup actually paints (the previous compositor
left it unconfigured), then checks trusted keyboard selection, themed dropdowns,
nested frames, Escape cancellation, listbox preservation, and regular/layered
author overrides under a nonce-only stylesheet CSP. It saves the native,
themed, and viewport-edge menus to `/tmp/gnosis-select-{native,themed,edge}.png`.

From the repository root, serve `engine/tests/fixtures` at 127.0.0.1:18473. The
find fixture includes a same-process frame and an independently hosted localhost
frame. Compile each probe inside the matching Nix development environment:

```sh
cc -std=c++20 -shared -fPIC -fplt -fno-rtti -fno-exceptions -O1 \
  -Iengine/brave engine/tests/native-find-gtk-probe.cpp \
  $(pkg-config --cflags gtk4 libadwaita-1 json-glib-1.0) \
  -ldl -Wl,-z,lazy -o /tmp/gnosis-find-gtk-probe.so
```

Do not link GTK into the preload library; the packaged process supplies it.
If the Nix compiler wrapper enables immediate binding, clear its inherited
`NIX_LDFLAGS` for this test-only compilation. Run with a real desktop display,
or an isolated Xvfb display with `GDK_BACKEND=x11 GSK_RENDERER=cairo`:

```sh
GSETTINGS_BACKEND=memory LD_PRELOAD=/tmp/gnosis-find-gtk-probe.so \
  dbus-run-session -- "$GNOSIS" --profile=/tmp/gnosis-find-test \
  http://127.0.0.1:18473/native-find.html
```

The find probe checks counts/ordinals, next/previous, case sensitivity, hidden
unsupported options, empty queries, reopening and Unicode. It saves only the
GTK toolbar to `/tmp/gnosis-find-toolbar.png`.

`web-theme-gtk-probe.cpp` uses the same compile flags and `web-theme.html`.
Run it with the fixture server above, `about:blank`, a disposable profile and
`GSETTINGS_BACKEND=memory`. It forces GTK dark/light/dark transitions inside the
test process and checks initial inline-script values, CSS media queries and
`matchMedia` change events in regular/private tabs and cross-process iframes.
A new regular tab must inherit light after switching. `GNOSIS_THEME_FIXTURE`
can override the default `http://127.0.0.1:18473/web-theme.html` URL.

`extension-popup-gtk-probe.cpp` opens the real Extensions menu and uBlock action
twice, checking its native browser session, owning hostname, background readiness,
visible sizing and Back/reopen behavior. Start the disposable browser on an HTTP
fixture at `127.0.0.1`. Optionally set `GNOSIS_POPUP_TEST_EXTENSION` to a disposable
copy of Consent-O-Matic's extension files (exclude `_metadata`) under the test
profile's `brave/Default/Extensions/<id>/<version>_0` to run the same open/reopen
checks and verify its owning site. No extension profile/storage files are needed.
Popup captures are saved as `/tmp/gnosis-extension-popup-{0,1,2,3}.png`.
`node engine/tests/popup-owner-test.js` checks native query forwarding, unchanged
filters/results/errors, callback/promise support and excluded/private contexts.

`native-cursor-gtk-probe.cpp` needs an HTTP fixture (any local document). It
checks text/link/autoscroll cursors and actual middle-click scrolling, then
opens real GTK tabs through middle-click, noopener and target-blank links.
Repeated links to the same URL must each open exactly one tab, while the source
page stays in place. It instantiates the actual General preferences page and
checks that the switch defaults off, then toggles it on and off between clicks:
background links preserve the selected source, and foreground links select the
new tab immediately without restarting. Run it with both a regular disposable profile and
`--incognito-mode` to check routing within the private browser process.
On an isolated X11 display, set `GNOSIS_XDOTOOL` to exercise actual GTK input
instead of injecting mouse events into Brave. To check upgrades, first run the
probe against the previous package with `GNOSIS_SEED_PROFILE=1`, then run the
current package with the same disposable profile. Cached workers must acquire
the new navigation listener without registering it twice.
For the initial-load regression, serve `fixtures/native-cursor-loading.py`
with Python 3 and run the probe at its root URL with `GNOSIS_CURSOR_LOADING=1`.
The fixture holds an image response open for 90 seconds. The probe requires a
native tab identity and exactly one GTK tab per click before the source finishes
loading; the destination pages load normally. Run this in regular and private
profiles too. Previously, the tab lookup waited for post-load zoom and silently
lost every middle-click while this usable source was still loading.

`keyboard-navigation-gtk-probe.cpp` uses actual XTest events through xdotool;
set `GNOSIS_XDOTOOL` to its executable and run on an isolated X11 display with
`keyboard-navigation.html` and `keyboard-child.html` served on localhost:18473.
It dismisses only its disposable window's startup dialog so it cannot intercept
the test's physical keys. It checks F3/Shift+F3 against native match ordinals and last-query retention,
enables Vim through the real Preferences switch, and checks spatial selection of
buttons/inputs, Enter entering field normal mode, i entering insert mode, the two
Escape steps, motions/deletion, trusted input events, Unicode graphemes, undo/redo,
and Ctrl+R/Ctrl+W remaining field operations. The native colon entry tests help,
unknown commands, undo/redo, tabopen and set novim. Open and closed shadow-DOM
inputs and forced cross-process frames are covered; no renderer field values
are sent through the native binding. Default page-world code cannot access the
adapter's globals. Only this test adds the site-isolation flag.


The close probe checks the real native beforeunload handler, last-tab Keep Open,
two-tab transactional cancellation, Leave on both tabs and absence of duplicate
form warnings. It waits for distinct dialogs so an exit animation cannot cause
an extra simulated click. The close-failure probe deliberately drops only
native close-result packets, testing the real timeout and explicit Keep Open /
Close Anyway recovery. It does not disable the sandbox or replace page handlers.

The quit probe repeats cancellation/approval across two real shell windows using
application-wide Quit. Its weak set tracks all answered dialogs independently,
including the case where two windows have prompts open simultaneously.

The frame-pacing probe runs on the real desktop with `GNOSIS_FRAME_MONITOR=60`
or `120`, using `/perf-native.html`. It waits fifteen seconds after loading to
exclude startup/fullscreen-placement transitions, then prints six seconds of
rAF timing, GTK ticks, compositor invalidations and buffer imports. It measures
the shipping command line without adding browser feature flags. To obtain the
explicit uncapped diagnostic baseline, use `GNOSIS_UNCAP_FRAMES=1` separately.
`mixed-frame-pacing-gtk-probe.cpp` opens two actual shell windows sharing the
browser process on separate 60/120 Hz monitors. It measures each window's rAF
and GTK ticks independently. This does not diagnose the separate severe GPU stall.

`native-resize-gtk-probe.cpp` verifies ordinary resize/maximize/restore and can
suppress backend allocation callbacks to test active-frame reconciliation.
`oopif-gtk-probe.cpp` uses forced site isolation only in the test. Parent, child
and nested child fixtures verify real GTK image copying, frame-local audio,
custom CSS, private-world isolation, stale navigation rejection and close
approval invalidation without replacing the parent title or URI.

Compile `webauthn-accounts-gtk-probe.cpp` with `c++`, rather than `cc`, because its
preload has global C++ objects. Run incognito to keep KeePassXC's content-script
interception out of this browser-owned WebAuthn test, using localhost and
`webauthn-accounts.html`. The public synthetic fixture keys are only for testing.
It uses a real virtual CTAP authenticator, checks both account rows and Cancel
fit, chooses Bob and verifies the real ECDSA assertion, UV and counter. It then
tests account cancellation and switching to the genuine native phone QR flow.
Automatic virtual USB touches are paused before switching devices, so they
cannot immediately answer the restarted request again. No pairing QR is logged.
This is a UI/request-lifetime regression: Chromium's virtual discovery factory
does not listen for physical phones. Do not use that QR for a phone round trip.
Manual phone checks must run without `WebAuthn.enable` or a virtual authenticator
and use an actual passkey registered for the test RP.

The private-profile probe adds `--incognito-mode`; it verifies that the owned
Brave profile disappears after the browser and background filesystem workers
exit. The startup probe checks that the retired browser libraries are absent
from the GTK process.

The adblock-settings probe waits for the official extension's first-install
reload, configures only local fixture filters, and changes real GSettings.
It checks native enablement plus actual cosmetic/scriptlet filtering off/on.
A timeout or `_FAIL` output is a failed check. Isolated portal startup may take
25 seconds; allow at least two minutes for a whole GTK process.


`native-external-gtk-probe.cpp` and `native-external-gtk-test.py` exercise the
actual Chromium external-protocol dialog through the GTK shell on an isolated
Xvfb display and private session bus. Compile with the standard preload flags,
then run `native-external-gtk-test.py --gnosis "$GNOSIS" --probe "$PROBE"
--xvfb /path/to/Xvfb`. The runner registers a log-only custom URI handler inside
its temporary XDG directories. It checks Cancel, Open once, an initially unchecked
remember checkbox, per-origin grants, private-context isolation, exact URI delivery and navigation cleanup.
No desktop input, physical monitor or human protocol-handler registration is
used. This does not launch Prism or exercise a real OAuth account.


`web-app-links-gtk-probe.cpp` and `web-app-links-gtk-test.py` exercise native
link-association controls and the real default-browser/app activation path on
Xvfb with a private bus and disposable XDG directories. Compile with the usual
preload flags plus `-Iengine -Isrc/preferences -Ilib` and `gio-unix-2.0` cflags.
Run `web-app-links-gtk-test.py --gnosis "$GNOSIS" --probe "$PROBE" --xvfb "$XVFB"`.
Optionally pass `--legacy-gnosis /path/to/older/gnosis` to check incoming URLs
forwarded by an older installed desktop launcher to an updated running browser.
The native editor check covers AdwWrapBox domain chips, Enter/plus additions,
duplicate prevention, invalid input, removal, wrapping and pending input on Save.
The fixture checks a closed app, an already-running app receiving a deep link,
ordinary launcher activation, exact encoded URLs, browser fallback, private
isolation, disabled associations and ambiguous claims. No human XDG defaults,
browser profile, physical display or desktop focus are changed.

`native-popup-opener-gtk-probe.cpp` checks the actual Brave backend, including
native surface painting, original WindowProxy/opener and cloned sessionStorage,
postMessage, script-driven close, and about:blank/document.write followed by a
POST and cross-origin redirect, including an immediate POST before attachment.
No Google account or real authentication is used.
Compile with the preload flags above, then run `native-popup-opener-gtk-test.py`
with `--browser`, `--probe`, `--xvfb` and `--xdotool` paths. Repeat with `--private`.
The driver isolates HOME, all XDG directories, profiles, X11 and D-Bus; it asserts
the exact POST body and records GTK popup feedback latency (under 400 ms).
The native popup capture is `/tmp/gnosis-popup-opener.png`.

`native-download-gtk-probe.cpp` and `native-download-gtk-test.py` exercise attachment
links through the actual Brave backend and GTK download manager. Compile with the
usual preload flags and `-Iengine/brave`, then run the driver with `--browser`,
`--probe` and `--xvfb`; repeat with `--private`. All profiles, destinations, input
and D-Bus state are disposable. The probe supplies the destination instead of
opening a file chooser and verifies completed file bytes for same-origin,
cross-origin, redirect, `target=_blank`/noopener, iframe and blob downloads.
Optionally pass `--public-url URL` to check a real ZIP response as well; it is
saved only inside the temporary HOME and validated as a complete ZIP archive.
The new-tab case reproduces the missing-frame cancellation; download-only targets
must retain their opener ownership before any document commits. Their empty
initial document URL must also remain safe for the GTK shell.

`fractional-scale-gtk-test.py` uses a private headless Mutter 50.4 display with
a virtual 3840×2160 monitor, private HOME/XDG directories and session bus. Compile
`fractional-scale-gtk-probe.cpp` with the standard preload flags and
`gtk4 libadwaita-1 json-glib-1.0` cflags, then pass `--gnosis`, `--probe` and
`--mutter`. It changes only its private virtual monitor through 100%, 166.67%,
200%, 125% and back to 100%. It checks devicePixelRatio, the unchanged logical
viewport and actual imported texture density through the GTK snapshot tree,
including oversized GPU allocations and live transitions under 400ms. It does
not alter the desktop's monitor configuration, focus, or running browser.

`native-tab-close-focus-gtk-test.py` runs `native-tab-close-focus-gtk-probe.cpp`
with the usual preload flags, `-Iengine/brave`, and
`gtk4 libadwaita-1 json-glib-1.0` cflags. Pass `--browser "$GNOSIS" --probe
"$PROBE" --xvfb "$XVFB" --xdotool "$XDOTOOL"`. Its private Xvfb/bus/profile
exercise real middle-click closes on both sides and on the selected tab, the
new default-on native preference and its disabled behavior, selection changes
while closure is pending, and canceling a background native beforeunload warning.
Background closure must not emit a selected-page change, including while its
warning is visible. Tab removal feedback must arrive within 400 ms.

`native-hdr-gtk-test.py` runs Gnosis on its own headless Mutter display, private
D-Bus and temporary HOME/profile. It never moves, resizes or changes the mode of
a physical display. Compile `native-display-feedback-probe.c` with
`gtk4 wlroots-0.19 wayland-server` cflags into an object (generate and include
the pinned color-management server protocol header), then link that object
into `native-hdr-gtk-probe.cpp` using the normal C++ preload flags and
`-Iengine/brave`. Pass `--gnosis`, `--probe`, `--mutter` and `--ffmpeg` (FFmpeg
8.1.2 with libvpx); run once with `--scale 1` and once with
`--scale 1.6666666666666667`. A separate `--real-feedback` run retains the
actual presentation events and requires at least90fps on the120Hz virtual output.

The fixture injects SDR/PQ output descriptions at the GTK-to-nested-display
boundary. Chromium must update its actual HDR media query, preserve highlights
in a generated PQ PNG and playing 10-bit VP9 video, and attach PQ native
subsurfaces in windowed and fullscreen modes. The driver checks actual GTK
offload attachment logs, rather than accepting a tagged render node alone.
Presentation checks require real outer feedback plus injected variable and
unknown refresh values; nested feedback must preserve those values while
removing hardware/direct-scanout claims. Injected P3 target primaries and
MaxCLL/MaxFALL must reach the nested surfaces, and the extended float16 canvas
API must be available. These tests do not establish physical
monitor brightness or that GNOME has enabled hardware VRR.

The display patches are app-local and version-checked against GTK 4.22.4 and
wlroots 0.19.3. The shell stays sRGB/8-bit; browser content retains its negotiated
color state on native subsurfaces. Unsupported transforms, transparency or
occluding effects use GTK's normal rendering fallback. Actual HDR and adaptive
sync still depend on the outer compositor, display configuration and driver.

`native-tabs-gtk-test.py` preloads `native-tabs-gtk-probe.cpp` into an isolated
Xvfb display, bus, temporary HOME and reusable profile. Pass `--browser`,
`--probe`, `--xvfb` and `--xdotool`. Real middle clicks cover ordinary,
noopener and opener links: new tabs must open without even a temporary selection
change, while the explicit foreground preference still works. The runner
restarts twice with the same profile and requires exactly one GTK/native tab on
startup. It checks the actual default-off restore row and its explicit opt-in.
`brave-session-preferences-test` checks that backend startup restoration is
disabled while unrelated profile data survives, including malformed input.

The popup-opener regression now seeds an unmanaged native browser window before
opening real popups. Adopted pages must get their own native window, with no
browser toolbar in the captured content; existing opener, session storage,
named-window POST, redirects, postMessage and script-close checks still apply.

`native-image-copy-gtk-test.py` preloads `native-image-copy-gtk-probe.cpp` on a
private Xvfb display/bus with temporary HOME/profile. Compile with the normal
C++ preload flags and `-Iengine/brave`; pass `--browser`, `--probe`, `--xvfb`
and `--xdotool`. Real right clicks and the native Copy Image action must produce
original 64x48 clipboard pixels for a directly opened WebP with a `.jpeg`
filename, a scaled cross-origin WebP without CORS headers, and an SVG. Copy must
become available within 400 ms. The package merges the base/SVG Pixbuf cache
with the WebP loader cache; merely adding the dependency does not register it.

The HDR regression additionally reads real completed GTK display metadata before
fixture injection, compares a five-step SDR ramp on SDR and a 267-nit HDR output,
and uses a 1920x1080 video with the DOM fullscreen API. Build
`native-offload-crop-test.c` against the packaged patched GTK with `-Iengine/brave`
and pass it through `--crop-probe` (its GTK library must match the package).
It reproduces a 455-logical-pixel crop of a 1920-pixel texture: floating-point
rounding previously exceeded the right edge and triggered the same fatal
`gdk_subsurface_attach` assertion as fullscreen YouTube. Both checks fail on the
old GTK build. All displays, profiles and clipboard state remain isolated.

The video regression repeats DOM fullscreen entry and exit three times, waiting
for restored window geometry and retained HDR pixels after each exit. SDR ramp
checks snapshot the current compositor-view surfaces directly; a widget
paintable may still contain an empty or stale render node during color changes.

The fixture also sends twelve real F11 key presses via its private Mutter
RemoteDesktop session: maximize → fullscreen → maximize → unmaximize →
fullscreen → unmaximize, repeated three times. Every state must preserve the
five SDR gray bands. Nested PQ uses GTK's 203-nit reference; a simulated
267-nit physical white level changes target headroom/light values proportionally,
not the page's encoded SDR grays. This keeps native PQ planes and GTK's sRGB
fallback consistent when GNOME applies the display's white-level adjustment.


Content-color checks now additionally require that an SDR-only document stays
an sRGB native surface even while the output advertises HDR. A real Display-P3
2D canvas must produce a P3-tagged SDR surface with out-of-sRGB red pixels.
The static HDR image must negotiate its new description without any later DOM
change, and both the image and video must preserve the surrounding five SDR
gray bands. The old all-PQ mapping fails the SDR-surface requirement; a mapping
change without committing asynchronous descriptions fails the static image.


`native-startup-a11y-gtk-test.py` uses a refused private AT-SPI socket, a private
D-Bus/display and temporary HOME/XDG directories. Compile
`native-startup-a11y-gtk-probe.cpp` with GTK4 cflags and
`-shared -fPIC -nodefaultlibs -fno-rtti -fno-exceptions -Wl,-z,lazy` so the
launcher does not load GTK a second time. Pass `--browser`, `--probe` and `--log`.
The probe measures from process launch through first paint and editing the
visible location entry. Both must take under 400 ms. It also checks main loop
responsiveness during engine startup despite the accessibility error.
Pass `--mutter /path/to/mutter --new-tab` to exercise the default Wayland
renderer and normal launch without a URL. Check the paint and repaint renderer
names and that the typed address survives the transition. Use `--renderer cairo`
as a control for an explicit renderer override. Each run uses a fresh process
and profile. Filesystem caches are shared with other processes.
Use `--expect-abort` against the previous release as the negative control;
`--fatal-criticals --expect-abort` verifies explicit GLib diagnostics still abort.
Developer builds retain their fatal-critical policy. Accessibility is not disabled.

`native-form-confirmation-gtk-test.py` uses a private bus/Xvfb and HOME/XDG/profile.
Compile `native-form-confirmation-gtk-probe.cpp` with `-Iengine/brave`, GTK4,
libadwaita and json-glib cflags, `-shared -fPIC -nodefaultlibs -fno-rtti -fno-exceptions -Wl,-z,lazy`; no GTK
DT_NEEDED libraries are needed. Run with `--browser "$GNOSIS" --probe "$PROBE"
--xvfb "$XVFB"`. It checks that populated/hidden fields do not produce browser
form heuristics on reload, same-tab navigation, tab close or window close, even
with the retired preference enabled. Real Chromium beforeunload dialogs must
still preserve the document on Keep Open and navigate on Leave. Removing the
site handler (saved state) permits reload. Warm feedback and GTK heartbeat stay
below 400 ms. Also run the existing native close/quit probes for transactional
multi-tab/multi-window cancellation. Sites without a beforeunload handler now
behave like ordinary Chromium: Gnosis does not guess whether their data is saved.

`native-tab-destroy-gtk-test.py` uses `native-tab-destroy-gtk-probe.cpp` with the
same no-default-libraries preload flags as the form-confirmation test. Run with
`--browser "$GNOSIS" --probe "$PROBE" --xvfb "$XVFB"`. It keeps a strong GTK embed
reference after closing a background tab, then checks Chromium's real target list:
the closed target must disappear within 400 ms while the other tab remains alive.
This catches audio/worker documents surviving a closed GTK tab because asynchronous
work retained its widget. Native Keep Open and multi-tab/window quit cancellation
remain covered by the existing close and quit probes. All profiles, HOME/XDG paths,
D-Bus traffic and display input belong to disposable private fixtures.
