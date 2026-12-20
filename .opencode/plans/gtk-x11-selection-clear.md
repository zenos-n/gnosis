# Approved GTK X11 stale-selection fix

Application-side work against the existing CEF SDK. Do not rebuild, modify, or
replace CEF. Root approves a package-local GTK 4.22.4 fix and actual GTK/X11 tests.

## Owner: engine_menu_bridge

Own a narrowly scoped GTK source patch under `patches/`, its package.nix wiring,
and a native standalone GTK/X11 regression fixture under engine/tests. No edits
to src/ephy-location-entry.c (UI agent owns it), no other engine/backend changes.
Send root a concise implementation checkpoint before editing.

The actual current server owns PRIMARY for the same GTK leader while the queued
SelectionClear dispatch makes GdkClipboard remote and GtkText collapses its
selection. Exact quiet Jupiter URL regression fails; traced timing concealed it.
Evidence: /tmp/jupiter-location-entry-exact-owner.log and
/tmp/jupiter-location-entry-6i3yygua/browser.log, plus quiet failure
/tmp/jupiter-location-entry-final-dev.log. Pinned source archive:
/nix/store/kf64y6s024nzcynaihhy12h82142g800-gtk-4.22.4.tar.xz.

At gdk_x11_clipboard_xevent SelectionClear, after existing selection/time checks,
ignore the stale event if XGetSelectionOwner still equals the already computed
GTK leader xwindow. Preserve the current foreign-owner/None path; do not disable
PRIMARY, change timestamp semantics, or add reclaim loops/delays.

Wire a GTK override only into Jupiter's package build, without modifying the
user's system GTK or changing all nixpkgs. Replace the actual direct GTK input,
preserve other build inputs, and expose the patched GTK via passthru for the
root-controlled native check. Verify pkg-config/runtime resolution really uses
the patched GTK rather than loading two copies. Do not duplicate the full CEF
or application closure with replaceDependency.

Regression fixture must use real GTK GtkText selection/GdkClipboard and real
X11 clients, no fabricated clipboard state: queued own clear then reclaim before
dispatch must retain local content + selection; another X client taking PRIMARY
must still make GTK remote and clear selection; foreign takeover then GTK reclaim
before old clear dispatch must retain current GTK ownership. Use X server times
and synchronous ownership assertions for deterministic ordering, not sleeps.
Root serializes builds/runtime; do not run or build until given slot. Disable
core dumps for diagnostics. Root owns application GUI exact URL/inline '&'
completion tests, final Nix build and affected portal tests.

You are not alone. Preserve all existing staged/unstaged port changes. Do not
commit, push, modify profiles or install anything system-wide.

## Approved refinement after native comparison

The first built patch protects SelectionClear only. The focused native fixture
fails both old GTK and that partial patch (`/tmp/jupiter-gtk-selection-baseline-focused.log`,
`/tmp/jupiter-gtk-selection-partial-focused.log`). Source review identifies the
same stale-owner transition through XFixesSelectionNotify. Root approves moving
the guard into the shared gdk_x11_clipboard_claim_remote helper. Gate it on
existing `gdk_clipboard_is_local` before querying server ownership so fresh
clipboard initialization keeps its prior remote initialization. If current
server owner is GTK's leader, preserve current local content; otherwise keep
the original remote transition, timestamp and target refresh. Remove the
SelectionClear-only guard to avoid duplicate queries.

For precise native evidence, add clear phase labels/source callsite reporting
around selected() assertions and drain initial focus/startup events before
establishing the first selection. Do not relax any ownership/content/selection
assertions or synthesize events. Root owns all builds and runtime checks.
