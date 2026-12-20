# Approved native HTTP authentication migration

Root approves this application-side migration against the existing CEF SDK.
Do not change or rebuild CEF. Preserve all other worktree edits.

## Engine owner: engine_menu_bridge

Own `engine/ephy-engine-authentication.h/.cpp`, the authentication-specific
sections of `engine/select/browser.hpp/.cpp`, `engine/ephy-engine-view.h/.cpp`,
`engine/CMakeLists.txt`, `engine/meson.build`, and one native integration test.
Read current call sites before editing and send root a short API/lifetime
checkpoint before implementation. Root owns application/window integration.

Implement real CEF password authentication, including Basic, Digest and proxy
challenges. Use GetAuthCredentials and the actual CefAuthCallback; no JavaScript
or WebKit request objects. Copy native challenge metadata on IO and marshal to
UI without reading GTK or UI-owned mutable fields on IO. Keep requesting browser,
session and navigation identity, and reject stale/closed dispatch. Do not invent
frame/initiator metadata absent from CEF. Treat each simultaneous challenge as a
distinct request. Continue or cancel once, on a CEF-supported thread. Cancel on
navigation, hiding, unrooting, close and shutdown, and reject late UI answers.
Inspect the pinned native Chrome login-prompt switch before shipping it; add it
only together with a working native callback handler.

Provide an engine-owned GObject request with immutable origin URL, host, port,
realm, scheme, proxy and private-session metadata; resolved state; authenticate
(username/password) and cancel operations. Emit an `authentication-request`
handled-boolean signal on the actual EphyEngineView. Default unhandled requests
cancel. Prefer the existing permission/certificate lifetime patterns, with no
WebKit API emulation or generic transport framework.

Verify real 401 Basic/Digest and 407 proxy challenge/response exchange, incorrect
credentials and retry, cancellation and duplicate/late answers, concurrent
normal/private contexts and native credential-cache isolation, plus
navigation/hide/unroot/close lifetimes. Use real GTK/CEF and local HTTP servers,
not mocked browser APIs. Register the new native test consistently with existing
build entry points. Root serializes all builds/runtime tests; do not build/run
until it grants the slot. Diagnostic processes must keep core dumps disabled.

<!-- BEGIN AGENT: native-http-auth-dialog -->
## AGENT: native-http-auth-dialog

- Worker label: `native-http-auth-dialog`.
- Agent type: `ui-agent`.
- Visible region: the complete native HTTP-authentication AdwAlertDialog factory.
- Sequence: implement before root integrates the helper into the application build.

Own only new `embed/ephy-authentication-dialog.h/.c`. Build integration belongs
to root. Reuse the actual Epiphany AdwAlertDialog/password-row pattern in
`embed/ephy-client-certificate-manager.c` (PIN dialog), with native username and
password rows, Cancel/Log In responses, suggested/default Log In and activation
from the entries. Use GNOME styling and translated plain text, no custom CSS.
Show the actual challenged server or proxy and realm safely as plain text; do
not represent the displayed page as the credential recipient. Keep proxy/server
wording distinct. Return owned references to the two entry rows; root owns
presentation, response processing, cancellation and native callback completion.
Agree the small constructor signature with root before editing. No saved-password
toggle: there is no verified native successful-authentication signal yet.
No application/backend logic, builds or runtime tests owned by this UI task.

Approved constructor:
`AdwAlertDialog *ephy_authentication_dialog_new (const char *host, guint16 port,
const char *realm, gboolean is_proxy, AdwEntryRow **username_row,
AdwPasswordEntryRow **password_row)`.
Both entry outputs are owned references. Host/port identify the actual native
challenge recipient, and realm text must remain plain text. Root owns response
validation and native credential delivery. Acceptance: review against the actual
GNOME PIN dialog, verify row activation and ownership in source, and have root
inspect the real integrated regular/private/server/proxy dialogs.

<!-- END AGENT: native-http-auth-dialog -->

<!-- BEGIN AGENT: native-url-entry-completion -->
## AGENT: native-url-entry-completion

- Worker label: `native-url-entry-completion`.
- Agent type: `ui-agent`.
- Owner: only `src/ephy-location-entry.c::calc_and_set_prefix`.
- Visible region: URL entry inline-completion event handling; no layout changes.
- Root approves correcting the two `g_signal_handlers_*_by_func` targets from
  `self` to `self->text`, matching the actual template handler connection and the
  existing `ephy_location_entry_set_text` helper. Inspect those exact connections
  first. The current outer-widget calls cannot suppress the inner entry handler.
- Keep insertion, prefix calculation, selection and styling unchanged. No extra
  tracing, waits, application policy, or engine changes.
- Sequence: after HTTP-auth factory completion, before root's next app build.
- Acceptance: source verification of actual signal emitter/closure data;
  `git diff --check`; root reruns actual URL entry/HTTP-auth GUI flow that twice
  appended an old URL suffix, preserving the previous failure evidence. A green
  run alone is not a claim that all startup or OpenURI timing issues are solved.
- You are not alone; preserve all existing port edits. Root owns builds/runtime.

<!-- END AGENT: native-url-entry-completion -->

## Root integration and acceptance

Wire the request from the actual owning view/window into the native dialog using
weak references, asynchronous choose, exact request validity and cancellation.
Never send credentials to a new document/context or unrelated window. Release
UI and callbacks on cancellation or close. Preserve normal/private separation.
Do not claim persistent password integration or client-certificate migration;
those remain separate goal requirements. Inspect real dialogs and verify the
packaged browser without development paths once native integration passes.
Run affected real uBlock/MV2/MV3 and native checks, without concurrent compilation.
