## Current execution constraint (user, 2026-10-23)

Let existing subagents finish their current assignments, then stop using subagents.
All subagents have completed and stopped; root continues solo.
Do not start new agents or reactivate
completed assignments without a later explicit user instruction.

# Native CEF user-content migration plan

<!-- BEGIN AGENT: native-open-uri-dialog -->
## Approved UI extraction: native-open-uri-dialog

- Owner: `ui-agent`; root approves this bounded extraction.
- Files: `src/ephy-window.c`, only the existing `ask_for_permission` UI block,
  a static dialog factory immediately before it, and the error-toast helper
  immediately after that factory. Other sections belong to root.
- Extract GNOME's existing Open in External App alert into
  `static AdwAlertDialog *create_external_uri_dialog (const char *opener_origin,
  const char *target_scheme, gboolean one_time_only, GtkWidget **always_allow_switch)`.
- Preserve the exact translated title/body, Cancel/Open Link responses, suggested
  appearance, preferences group and Always Allow switch in normal windows. The
  output switch is an owned reference, matching existing cleanup. One-time-only
  callers (private windows or requests without an attributed initiator) omit
  the persistent-grant group and return a NULL switch. This renames the original
  is_private parameter without changing the normal dialog's widgets.
- Add `static void show_external_uri_error (EphyWindow *window, const GError *error)`
  using the existing window->toast_overlay, a native AdwToast with concise
  translated Could Not Open Link text plus the actual error, and markup disabled.
  This helper only presents an error supplied by the backend; it performs no
  portal/policy work. Verify title/body/response text and native widget layout
  remain identical to upstream, private/one-time requests omit Always Allow,
  and error text is plain text rather than markup.
- The factory only constructs widgets. Callers own presentation, asynchronous
  response handling, request validity, policy persistence and portal launch.
- Use that factory from the existing legacy `ask_for_permission`, preserving its
  current presentation/response connection; root will wire the native caller.
- No new CSS, layouts, application policy, engine changes, builds or native runs.
- Root owns engine/backend/libportal logic and integrated runtime verification.

<!-- END AGENT: native-open-uri-dialog -->

## Scope and non-negotiable contract

Replace the inert WebKit user-content path with a native CEF implementation while preserving the real Epiphany shell and the full extension/content-script contract. The finished path must cover document-start and document-end execution, top-frame and all-frame selection, URL include/exclude rules, main and isolated worlds, shared DOM with isolated JavaScript globals, exact origin/frame/world identity, manager sharing across views where currently intended, live addition/removal/update behavior, reload behavior, context teardown, and private-profile separation. Migrate native message values and consumers away from JSC/WebKit types; do not install a compatibility `window.webkit` shim. Ordinary browsing must retain the sandbox.

Native execution must use named-world bootstrap and cover local and out-of-process frames. The browser-side DevTools coordinator must auto-attach only eligible iframe/page targets in flattened mode, pause before content resumes, install the correct world/bootstrap state, and resume deterministically. Its command/session identifiers must be globally unique and must not collide with ExtensionHost background-page traffic that uses non-flattened sessions. Native renderer context hooks must preserve the Chromium frame, world, origin, and lifecycle identity rather than inferring these values from URLs or JavaScript globals.

## Hard prerequisite before implementation dispatch

The supplied evidence does not establish a complete Chromium 150 route for USER-origin CSS on all required schemes. `chrome.scripting` USER-origin insertion/removal was runtime-verified for an MV3 fixture, but it does not by itself cover manager-time injection, internal `ephy-about`/`ephy-reader` schemes, private-profile behavior, or execution before page scripts. CDP inspector styles are AUTHOR-origin and therefore cannot substitute. The native `chrome.userScripts` API also has per-extension consent, a 100-world ceiling, scheme exclusions, and incognito world-configuration redirection, so it cannot be treated as the common manager implementation.

Before any worker changes production files, the leader must obtain exact Chromium `150.0.7871.256` and CEF `c1a097e` source evidence for one route that provides all of these properties: Blink USER cascade origin; insertion early enough for the existing manager contract; deterministic removal/update; local-frame and OOPIF coverage; internal Jupiter/Epiphany schemes; off-the-record separation; and no sandbox bypass. The current `/tmp/jupiter-cef-upstream` checkout is Chromium/CEF 156 and is not acceptable evidence for the pinned SDK. If the pinned CEF SDK lacks a public hook, the evidence must name the exact Chromium 150/CEF source symbols and identify a minimal SDK/source patch that exposes both USER-origin stylesheet lifecycle and renderer script-world identity/lifecycle. Such a patch is outside every worker scope below and requires a new leader planning call with exact patch-file ownership before dispatch. Do not narrow URL schemes, timing, frame coverage, origins, extension behavior, or private-mode behavior to make tests pass.

The same prerequisite review must verify how the pinned CEF build exposes the native Chromium `DidCreateScriptContext` world identifier/name and the pre-page-script lifecycle point, because public `CefRenderProcessHandler::OnContextCreated` does not supply `worldName`. If exact world identity cannot be surfaced through the pinned SDK as shipped, include it in the same separately owned SDK patch. No worker may guess world identity or recreate it from an injected marker.

## Execution order

1. Resolve the hard prerequisite and, if necessary, complete and validate the separately planned pinned-SDK patch.
2. Run `manager_core` and `renderer_bridge` as a coordinated first wave. Their public contract must be agreed before either lands: stable manager/content IDs, immutable registration descriptors, lifecycle event names, frame/world identity fields, native message value schema, and teardown acknowledgements.
3. Run `manager_consumers` after that contract is available. It may compile against the agreed interface while first-wave work is finishing, but final integration is sequential after both first-wave outputs.
4. Run `native_validation` last, after all production changes and any separately planned SDK patch are present.

<!-- BEGIN AGENT: manager_core -->
## AGENT: manager_core

- **Agent type:** `worker`
- **Exact file path scope:**
  - `engine/ephy-engine-user-content.h`
  - `engine/ephy-engine-user-content.cpp`
  - `engine/ephy-engine-view.h`
  - `engine/ephy-engine-view.cpp`
- **Objective:** Define the engine-owned native user-content manager and make each CEF view consume it, replacing `WebKitUserContentManager` storage with explicit native registrations and lifecycle coordination.
- **Ordered changes:**
  1. Define a native manager API with stable, globally unique registration IDs and immutable descriptors for scripts, styles, and message handlers. Descriptors must carry execution time, top/all-frame policy, include and exclude URL patterns, main/named-isolated world, style origin, private-profile boundary, and manager generation. Keep manager lifetime independent of any one frame/context and permit the existing intended per-view sharing without leaking registrations between normal and off-the-record views.
  2. Implement add, targeted remove, remove-all, update, snapshot, attach-view, detach-view, navigation-reset, and renderer-context-release behavior. Mutations must advance a monotonic generation so a renderer or newly attached OOPIF can reconcile idempotently and discard stale work. Removal must revoke future injections immediately and remove already inserted removable styles through the prerequisite native USER-style hook.
  3. Represent document-start and document-end as native lifecycle phases, not delayed `Runtime.evaluate` timers. Preserve registration order within a phase. Treat reload, same-view navigation, renderer restart, frame deletion, and target reattachment as explicit transitions with no duplicate execution.
  4. Replace `ViewData`'s inert WebKit manager with the native manager reference and lifecycle state. Remove WebKit user-content includes, ownership, and accessors from these files. Keep the existing Protocol evaluation facility only as the transport/control mechanism where it has exact semantics; do not use root-only Page/Runtime commands as a substitute for OOPIF handling or strict-CSP main-world startup.
  5. Add the browser-side reconciliation contract for named-world bootstrap and filtered flattened auto-attach: eligible iframe/page targets start paused, receive manager snapshot/world setup using globally unique DevTools command IDs, then resume; unrelated targets and ExtensionHost background non-flattened sessions remain untouched. Associate every pending command with browser, target, session, frame, generation, and purpose, and cancel it on detach/close.
  6. Expose typed native message dispatch from the view using exact browser/frame/world/origin identity supplied by the renderer. Reject unregistered handler/world pairs and stale/private-crossing events before forwarding them to consumers. Use structured native values with explicit null/bool/number/string/list/dictionary handling; do not depend on JSC values or stringify values that were structured.
  7. Preserve main-world DOM sharing and isolated-global separation by addressing the actual Chromium world ID/name. Release all manager references and callbacks on context/frame/view destruction.
- **Dependencies:** Hard prerequisite resolved; agreed renderer contract with `renderer_bridge`; existing Protocol/named-world facilities and the globally unique DevTools-ID facility in `engine/select/devtools.hpp` are inputs but that file is read-only for this worker. Final consumer integration depends on `manager_consumers`.
- **Inputs:** Supplied current semantics of the WebKit manager; the existing Protocol implementation with root Runtime/Page and isolated-world evaluation; the native message identity fields; the established distinction between flattened iframe/page sessions and ExtensionHost non-flattened background sessions.
- **Outputs:** Native manager declarations/implementation; CEF view ownership and reconciliation integration; no active or stored `WebKitUserContentManager`, `WebKitUserScript`, `WebKitUserStyleSheet`, or JSC value dependency in the owned files.
- **Verification:** Compile-time API consistency with renderer and consumers; deterministic lifecycle traces for add/remove/update/reload/reattach/restart; assertions that DevTools IDs are unique and session-routed; normal/private manager separation; no duplicate phase execution; no callbacks after view/context release. Full executable validation is owned by `native_validation`.
- **Forbidden scope:** Any file not listed above; Chromium/CEF SDK sources; UI layout/templates/styles; WebKit emulation; weakening URL/frame/world/style-origin requirements; disabling the sandbox; changing ExtensionHost background-session topology.

<!-- END AGENT: manager_core -->

<!-- BEGIN AGENT: renderer_bridge -->
## AGENT: renderer_bridge

- **Agent type:** `worker`
- **Exact file path scope:**
  - `engine/select/user-content.hpp`
  - `engine/select/user-content.cpp`
  - `engine/select/page-messages.cpp`
  - `engine/select/browser.hpp`
  - `engine/select/browser.cpp`
- **Objective:** Implement renderer/browser native user-content execution and trusted message bridging with exact Chromium frame, origin, world, and lifecycle identity.
- **Ordered changes:**
  1. Define the renderer-side registration snapshot/delta protocol matching `manager_core`, including generation, registration ID/order, lifecycle phase, frame policy, URL filters, world identity, style origin, private partition, and removal acknowledgements. Make replay idempotent across renderer restart and OOPIF target attach.
  2. Connect the verified pinned-SDK pre-page-script lifecycle/world hook to native script bootstrap. Run document-start at the native start phase and document-end at the native completion phase for every eligible local frame, including OOPIF renderer processes. Resolve match/exclude policy against the authoritative frame URL/origin supplied by Chromium, including about-blank/srcdoc inheritance rules required by existing behavior, rather than a mutable DOM value.
  3. Create or select the exact named isolated world and execute scripts with shared DOM and isolated globals. Use main world only when requested. Preserve per-extension/per-manager world sharing rules and stable world identity across frames while enforcing the configured private boundary. Never infer a world from `CefV8Context::GetWorldName`, because the supplied public context API does not provide the required name.
  4. Integrate the prerequisite USER-origin stylesheet hook for manager styles and runtime extension CSS. Maintain registration order and insertion/removal identity; update existing documents as required by current add/remove semantics and seed new local/OOPIF documents before the required phase. Do not fall back to AUTHOR-origin `<style>`, inspector styles, or JavaScript DOM insertion.
  5. Replace any remaining WebKit/JSC message bridge assumptions in `page-messages.cpp` with the existing trusted native `Jupiter.postMessage(JSON)` route plus structured native payload transport. Bind closure metadata to the actual CEF context and validate browser, frame, origin, world, registration, and private partition at send time. Keep internal main-world messages limited to the trusted Jupiter origin/page set and prevent arbitrary pages from manufacturing privileged identity fields.
  6. Wire browser/render-process lifecycle delivery in `browser.hpp/.cpp`: browser created/closed, frame context created/released, navigation phase, renderer restart, and registration delta. Ensure closures and pending callbacks are invalidated when a context is released. Coordinate paused flattened iframe targets with the manager-side protocol and resume only after bootstrap reconciliation completes or an explicit fail-closed decision is recorded.
  7. Preserve the existing clipboard native handler and other native page messages while moving them onto the same exact identity checks. Do not reintroduce `window.webkit.messageHandlers` or a WebKit-shaped shim.
- **Dependencies:** Hard prerequisite resolved, including any separately planned SDK hook; stable descriptor/message protocol agreed with `manager_core`; consumer handler names and payload schemas supplied by `manager_consumers`.
- **Inputs:** Existing renderer closure model that captures `CefV8Context`; existing trusted main-only `Jupiter.postMessage(JSON)` path and clipboard handler; supplied fact that Chromium native `DidCreateScriptContext` knows the world ID although public CEF context creation lacks `worldName`.
- **Outputs:** Native renderer registration store and lifecycle executor; exact-world native script/style injection; authenticated structured message bridge; browser lifecycle plumbing with deterministic teardown.
- **Verification:** In debug traces/tests, record registration ID, generation, browser/frame, Chromium world ID/name, origin, phase, and renderer process for every execution and message; demonstrate one execution per eligible phase in main frame, same-process iframe, and OOPIF; verify isolated globals and shared DOM; verify strict-CSP main-world document-start; verify spoofed/wrong-world/private-crossing messages are rejected; verify style insertion/removal has USER cascade origin through the prerequisite hook.
- **Forbidden scope:** Any file not listed above; Chromium/CEF SDK sources; consumer behavior in embed/webextension files; UI layout/templates/styles; WebKit/JSC shims; AUTHOR-origin CSS substitutes; delayed document-start; sandbox changes.

<!-- END AGENT: renderer_bridge -->

<!-- BEGIN AGENT: manager_consumers -->
## AGENT: manager_consumers

- **Agent type:** `worker`
- **Exact file path scope:**
  - `embed/ephy-embed-prefs.c`
  - `embed/ephy-embed-shell.c`
  - `embed/ephy-web-view.c`
  - `embed/ephy-web-view.h`
  - `src/webextension/ephy-web-extension-manager.c`
  - `src/webextension/api/tabs.c`
- **Objective:** Move every current user-content consumer to the native manager and structured message API while preserving shell, preference, MV2, MV3, internal-page, private-mode, and full uBlock Origin behavior.
- **Ordered changes:**
  1. Replace preferences' WebKit script/style construction and add/remove-all calls with native descriptors. Preserve document-start/document-end, top/all-frame selection, URL allow/exclude matching, ordering, live preference updates, and true USER-style origin exactly.
  2. Replace embed-shell registration of private GUID-world overview/history/password message handlers with named native handler registrations. Convert every callback from `JSCValue`/WebKit message access to the agreed structured native values, with explicit schema validation and exact browser/page/frame/origin/world checks before acting. Preserve the distinction between normal and private shell managers and prevent handler reuse across them.
  3. Update web-view ownership/accessors and construction so views receive the intended shared native manager, detach cleanly, and do not retain WebKit user-content objects. Preserve reload/navigation behavior and portal/internal-page integration through the same native lifecycle rather than special JavaScript shims.
  4. Port legacy extension content-script registration to native descriptors without reducing MV2 coverage. Preserve manifest match/exclude patterns, run-at timing, all-frames/top-frame, world selection, ordering, dynamic registration/update/removal, extension unload, and per-profile/private permission behavior.
  5. Route MV3 `chrome.scripting` and `chrome.userScripts` consumer operations through the native manager where that is required for complete semantics, while retaining Chromium-native API behavior when it is demonstrably exact. Do not use the native `chrome.userScripts` API as a universal replacement because of consent, world-count, scheme, and incognito differences. Preserve runtime CSS insertion/removal identity and USER origin for full uBlock Origin.
  6. Update tabs/script execution call sites to use exact target frame/world and native structured results/errors. Preserve frame-specific execution, promise/error propagation, extension origin, and context release behavior; remove JSC/WebKit conversions.
  7. Remove obsolete WebKit user-content/JSC includes, types, signal connections, and cleanup paths from the owned files only after all consumers have native equivalents.
- **Dependencies:** Final manager API from `manager_core`; renderer payload/identity schema from `renderer_bridge`; hard prerequisite USER-style/internal-scheme route; existing extension permission/match infrastructure remains authoritative.
- **Inputs:** Current preference add/remove semantics; embed-shell private GUID-world handlers for overview/history/password; web-view manager sharing; legacy extension content scripts; MV2/MV3 and tabs API behavior; full uBlock Origin as a required compatibility workload.
- **Outputs:** All listed consumers use native manager registrations and native structured values; no live WebKit user-content manager/script/style/JSC message dependency remains in owned files; normal/private ownership is explicit.
- **Verification:** Behavioral fixtures must cover preference changes without restart, internal overview/history/password pages, private and normal windows concurrently, MV2 content scripts, MV3 static/dynamic/user scripts, top/all frames, match/exclude patterns, main/isolated worlds, frame-targeted tabs execution, runtime CSS insert/remove, extension unload/reload, portals, clipboard messaging, and full uBlock Origin startup/use. Confirm wrong schema/origin/world/frame messages fail closed.
- **Forbidden scope:** Any file not listed above; Chromium/CEF SDK sources; UI layout/templates/styles; reducing extension manifest/API support; replacing full uBlock Origin with a reduced fixture as the only acceptance test; internal-scheme exclusions; WebKit-compatible globals; sandbox changes.

<!-- END AGENT: manager_consumers -->

<!-- BEGIN AGENT: native_validation -->
## AGENT: native_validation

- **Agent type:** `worker`
- **Exact file path scope:**
  - `engine/tests/user-content-test.cpp`
  - `engine/tools/check-user-content.py`
  - `engine/CMakeLists.txt`
  - `engine/meson.build`
- **Objective:** Add focused native regression coverage and build integration proving that the migration preserves the complete contract and removes active WebKit user-content dependencies.
- **Ordered changes:**
  1. Add native test cases for immutable registration descriptors, stable ordering/IDs, manager generations, add/update/targeted-remove/remove-all, per-view sharing, normal/private isolation, replay after renderer restart, and cleanup after frame/context/view destruction.
  2. Add browser fixtures for document-start and document-end in the main frame, same-process child frame, and OOPIF; top/all-frame filtering; allow/exclude URL matching; about-blank/srcdoc inheritance; strict CSP; reload and cross-origin navigation; named isolated globals with shared DOM; exact native origin/frame/world identity; and failure on spoofed message metadata.
  3. Add CSS fixtures that can distinguish USER from AUTHOR cascade origin and test manager-time styles plus runtime insert/update/remove in main frame and OOPIF, including required internal schemes and private profiles. These tests must remain failing/blocked until the exact Chromium 150 prerequisite hook exists; do not weaken assertions or substitute inspector/DOM styles.
  4. Add extension fixtures for MV2 legacy content scripts, MV3 static/dynamic/user scripts, `chrome.scripting` execution and USER CSS insertion/removal, extension unload/reload, frame targeting, permission rejection, and the real full-uBlock-Origin smoke path expected by the project.
  5. Add shell fixtures for overview/history/password GUID-world messaging, structured value types, trusted internal main-world `Jupiter.postMessage`, clipboard, portal-related internal navigation, private separation, and context-release rejection.
  6. Extend the static checker to reject active uses of `WebKitUserContentManager`, `WebKitUserScript`, `WebKitUserStyleSheet`, `JSCValue` in migrated message paths, `window.webkit.messageHandlers`, AUTHOR-origin CSS fallbacks, root-only injection assumptions, and sandbox-disable flags in ordinary browsing. Scope allowlists narrowly to unrelated retained WebKit compatibility code only if evidence requires it.
  7. Register the test and checker in both build systems without changing unrelated targets. Provide focused commands for native unit tests, browser/OOPIF integration tests, extension fixtures, full uBlock Origin, and the static migration check.
- **Dependencies:** Production outputs from `manager_core`, `renderer_bridge`, and `manager_consumers`; any separately planned pinned-SDK patch; test assets already available to the project or added only within the exact owned files if expressible inline.
- **Inputs:** The complete contract in this plan; exact Chromium 150/CEF prerequisite evidence; existing project test/build conventions supplied during implementation.
- **Outputs:** Native test suite, migration checker, and CMake/Meson registration with repeatable focused verification commands and actionable failures.
- **Verification:** Run the focused native tests and static checker under both supported build entry points, then the browser/OOPIF, shell, extension, and full-uBlock-Origin fixtures. A passing result requires true USER-origin CSS, pre-page document-start under strict CSP, correct OOPIF behavior, exact identity checks, private isolation, clean teardown, and no sandbox disablement. Record skips as failures unless the platform is explicitly unsupported by existing project policy.
- **Forbidden scope:** Any file not listed above; production implementation; Chromium/CEF SDK sources; UI layout/templates/styles; weakening assertions to fit available hooks; mock-only claims for renderer timing/world/CSS origin; reduced extension contract; sandbox changes.

<!-- END AGENT: native_validation -->


# Native TLS UI verification

Approved by root within the existing Jupiter CEF migration. Native application logic belongs to portal_save_bytes; this worker owns only the UI verification script. The production changes have been integrated into canonical main; this plan authorizes runtime inspection there.

## AGENT: tls-ui-verifier-runtime
<!-- BEGIN AGENT: tls-ui-verifier-runtime -->
- Worker label: tls-ui-verifier-runtime
- Worker type: ui-agent
- Owned file: engine/tools/check-tls-ui.py in /home/doromiert/Projects/jupiter (existing verification script only); disposable logs/screenshots under /tmp are allowed.
- Responsibility: implement and inspect real GUI integration coverage for Epiphany TLS behavior through native CEF.
- Visual regions under test: actual Epiphany TLS error page, technical details expansion, Accept Risk and Proceed action, existing certificate/security details, regular and private browser windows. Preserve existing layouts, icons, labels and templates; no production UI redesign or application-logic changes.
- Inputs: existing engine/tools/check-native.py harness, check-tls.py server wrapper and JUPITER_TLS_FIXTURES JSON URLs; actual Jupiter executable and --schemas path, optional --incognito. Use disposable XDG settings/profile and local certificate fixtures.
- Sequencing: Root owns the exclusive compile/browser slot. Wait for explicit root handoff after the current full app build; then run regular/private UI workflows sequentially. No concurrent native CEF workflows or builds.
- Acceptance: genuine TLS error page renders; real details/Accept Risk UI loads the intended HTTPS page after native acceptance; regular/private cases behave correctly and quit normally; unexpected certificates/hosts do not inherit acceptance where covered; capture failure screenshots and window metadata. No mock browser APIs, test-only production bindings, global certificate bypass, or CA-store modifications.
- Coordination: not alone in the worktree; preserve all others edits. Do not modify native engine code, fixtures, build files, README or TODO. Report implementation, screenshots, executed checks and actual limits to root. No commits/push or further delegation.
<!-- END AGENT: tls-ui-verifier-runtime -->

Runtime fixture command: use check-tls.py --ui before the UI command; native-only accepted-private-subresource assertion remains enabled by default for native unit checks. Root grants runtime slot to tls-ui-verifier-runtime after app build, currently complete. Full regular/private UI runs sequentially; no compile/browser workflows from root while this worker owns it.

<!-- BEGIN AGENT: jupiter-extensions-menu-only-ui -->
## AGENT: jupiter-extensions-menu-only-ui

- Status: approved by the root coordinator under the user's explicit menu-only extension requirement.
- Agent: `/root/menu_only_extension_ui`; type `ui-agent`; worker label `jupiter-extensions-menu-only-ui`.
- Files: `src/ephy-action-bar-end.c`, `src/ephy-action-bar-end.h`, `src/resources/gtk/action-bar-end.blp`. Disposable GTK test/inspection harnesses may live under `/tmp/jupiter-menu-only-ui-*`; no production test bindings. Root owns manager routing/lifetime/application logic and all engine files.
- Objective: keep one existing GNOME Extensions menu, with no per-extension buttons in the top bar or URL entry. Preserve existing browser-action model and popup stack, and expose current selected-tab page-action widgets within the same menu.
- UI changes: add an unbound page-action list alongside the existing bound browser-action list inside the existing popover. Provide clear/add action UI APIs to root. Preserve each action's GtkImage child and existing activation signal, menu styling, title/tooltip updates, visible/hidden state, keyboard activation and accessibility. The shared menu button is visible when either browser actions or visible page actions exist.
- Sequencing: agree API with root before edits. Root wires selected-window/tab population and button ownership. Root grants the exclusive build/browser slot; until then only source edits and read-only inspection. No Git or gh commands, including indirect build hooks. Use only the provided no-VCS build path when the slot is granted.
- Acceptance: no page-action widget has the URL entry/topbar as parent; actions are inside the existing Extensions menu; correct title/icon and show/hide behavior; row activation invokes its existing action; tab/window changes do not invoke a stale other-tab action; disable/removal releases rows/actions and leaves no popup or dangling refs; normal browser-action rows/popups remain usable. Run focused GTK lifecycle/activation checks and inspect actual screenshots. Report runtime limits accurately; native CRUD and previously unsupported page-action popups are outside this UI change.
- Scope exclusions: no engine/CEF changes, no custom CSS or animation, no additional toolbar buttons or pinning, no new page-action popup feature, no application logic rewrite, no changes to others' edits.
<!-- END AGENT: jupiter-extensions-menu-only-ui -->

<!-- BEGIN AGENT: jupiter-native-extension-main-ui -->
## AGENT: jupiter-native-extension-main-ui

- Status: approved by root under the user's request that native CEF extensions appear in the main UI of `nix run .`.
- Agent: `/root/menu_only_extension_ui`; type `ui-agent`; worker label `jupiter-native-extension-main-ui`.
- Scope: `src/ephy-action-bar-end.c/.h`, `src/resources/gtk/action-bar-end.blp`, `src/webextension/ephy-browser-action-row.c`, `src/resources/gtk/browser-action-row.blp`, `src/preferences/prefs-extensions-page.c`, `src/preferences/extension-view.c`, `src/preferences/ephy-prefs-dialog.c`, corresponding existing preference blueprints only if necessary, and a focused real-app GUI check under `engine/tools/` or `/tmp`.
- Root owns native metadata/model/manager logic. Engine worker owns engine APIs and native tab identity. Do not edit these files or revert anyone else's changes. Root does not require a clean checkout or commits; this is authorized ongoing work in the current dirty checkout.
- Reuse the existing GNOME menu, rows, popup stack, preferences. No per-extension toolbar/URLbar buttons or pinning. Native metadata getters supplied by root: `ephy_web_extension_is_native`, `ephy_web_extension_native_is_enabled`, `ephy_web_extension_native_is_builtin`; existing name/version/icon/options getters work for native entries. Manager popup factory will take owner EphyWebView as a third argument. Manager `ephy_web_extension_manager_open_options(self,extension,window)` opens real native options in a GTK tab.
- Make the existing Extensions preferences page discoverable without the old experimental WebKit flag. Add native extension settings access inside the menu, using a gear next to each native extension with options. Native no-popup actions must not emit fabricated legacy clicks; disable their action activation until real dispatch exists, preserving options access. Native enable/remove/install controls must not pretend unsupported live SDK operations work; existing native records are read-only in this step and the UI should accurately indicate that limitation without unnecessary implementation prose.
- Preserve popup ownership/regular/private separation: native popup only for a valid selected normal view. Existing browser-action popup code may derive that view from the action bar's actual root window; do not use a global active view. Native extension actions must not expose regular profile state in private windows.
- Runtime slot is root-owned, request it before any build/native checks. Git/gh restriction lifted by user, but no commits or pushes by agent. Use current app checkout and later actual Nix package for validation, not standalone mocks as final product proof.
- Acceptance: actual main window shows loaded uBlock in its single Extensions menu; opens actual `chrome-extension` popup and dashboard in GTK; matches owning tab, excludes popup from tab results; settings access is in menu; no direct extension topbar icons; captures actual app screenshots and normal quit; accurate reports for remaining runtime management gaps.
<!-- END AGENT: jupiter-native-extension-main-ui -->


<!-- BEGIN AGENT: native_extension_controls -->
## AGENT: native_extension_controls

- Agent type: `code-monkey`; exact worker label `native_extension_controls`.
- Root approves implementation now in the current canonical dirty checkout.
  Root has preserved staged and unstaged binary diffs plus status under
  `/tmp/jupiter-native-controls-checkpoint/`. Do not clean, reset, commit or stash
  existing user/port work. The user explicitly requested continuing this project.
- Exact sole owned logic file: `engine/ephy-engine-extensions.cpp` (new).
  Root owns its header, resources, build integration, application/view wiring,
  extension-host revocation, and manager/model logic. UI worker owns preferences.
- Implement real native management helper with stable privileged extension ID,
  no host permissions, dedicated windowless CEF client in the normal context.
  Use the interface in `engine/ephy-engine-extensions.h`, coordinate with root.
  Actual chrome.management.getAll/setEnabled only, then fresh inventory;
  merge allowed owned metadata with enabled/available native registration state.
- Reject private/mismatched sessions, helper/bridge/non-owned IDs; never persist
  marker-file toggles. Async once-only completion, bounded deadlines, cancellation,
  failed dispatch, execution-context changes, shutdown and helper closure.
- Preserve PageMessages trust boundary and normal sandboxing. No SDK changes.
- Sequence: root supplies header/resources; implement CPP; root integrates/builds.
  Root owns one focused product smoke check, not a new test suite. Acceptance:
  genuine inventory and live enable/disable, actual uBlock behavior, normal quit.
- No builds, native runs, git mutations or edits outside the sole named file.
  You are not alone; preserve others' edits and communicate interface concerns.

### Withdrawn follow-up: native removal

This experiment is withdrawn; the instructions below are historical and no
longer authorize implementation. Stock public management API requires Chromium
confirmation for cross-extension uninstall. Canonical source was restored to
the verified native enable/disable implementation. Defer native uninstall to
the SDK management work.

- Same worker/type/sole owned file: native_extension_controls, code-monkey,
  engine/ephy-engine-extensions.cpp. Root captured a new checkpoint at
  /tmp/jupiter-native-removal-checkpoint; dirty checkout stays intact.
- Add genuine uninstall async/finish API declared by root, same session, ownership,
  once-only, queue, cancellation and shutdown rules. Reject builtins and reserved
  helper/tab bridge IDs even if catalog collisions exist. Use actual native
  helper uninstall(id) -> fresh getAll, verify ID absent before filesystem cleanup.
- Root extends initialize with RemoveOwned = std::function<JsonArray*(const
  std::string&, GError**)>. It removes only app-owned nonbuiltin storage and returns
  an owned refreshed catalog, or an actual error. Invoke only after verified native
  removal (including cancellation after dispatch); replace retained catalog on
  success and publish fresh snapshot. Missing native registration is allowed to
  clean an app-owned unavailable/legacy record after a fresh native absence check.
- JS helper uninstall skips chrome.management.uninstall only when initial getAll
  actually omits the ID, then returns fresh inventory. Do not infer absence from
  legacy metadata. A filesystem failure must publish actual unavailable state and
  return its actual error, preserving retry support.
- Root owns header, helper.js, filesystem class/view integration, manager/model.
  No source beyond CPP, builds, browser runs, git mutations, SDK changes.

### Approved follow-up: staged native catalog reconciliation

- Root approves this follow-up now; it supersedes the historical sole-file
  ownership above only for this task. Exact owned files are
  `src/webextension/ephy-web-extension-manager.c`,
  `src/webextension/ephy-web-extension-manager.h`,
  `src/webextension/ephy-web-extension.c`, and
  `src/webextension/ephy-web-extension.h`.
- Backend worker `extension_backend_scope` owns engine installation; do not edit
  `engine/ephy-engine-extensions.cpp` during this follow-up. Root owns view wiring.
- Add a public manager refresh-native-installed call consuming the engine's real
  owned catalog. Add staged records to the existing model, retain explicit
  restart-required metadata, and emit existing changed signal to refresh prefs.
- Staged means unavailable/unloaded with no menu actions or active toggle. Clear
  restart-required only when authoritative native inventory reports loaded.
- Preserve existing pending/enable/error state, legacy records and normal/private
  boundaries. No fake native registration, no global signal framework.
- Root/UI worker wires a single call after successful staged installation and
  uses the metadata for existing tooltip text. All visible layout belongs to UI.
- No builds, native runs, git operations or changes outside these four files.
  Root owns integrated compilation and real install/restart verification.

<!-- END AGENT: native_extension_controls -->

<!-- BEGIN AGENT: native_extension_controls_ui -->
## AGENT: native_extension_controls_ui

- Agent type: `ui-agent`; exact worker label `native_extension_controls_ui`.
- Approved now by root in this dirty canonical checkout; root captured the
  existing staged/unstaged diff checkpoint in /tmp/jupiter-native-controls-checkpoint.
- Exact owned files: `src/preferences/prefs-extensions-page.c` and
  `src/preferences/extension-view.c`, only native toggle/pending/error wiring and
  existing row update lifecycle. Root owns manager/model application logic.
- Preserve current GNOME widgets/styles/layout, shared menu-only extension actions.
  Both native Read-only controls become enabled when actual native availability
  is true and no mutation is pending. Show actual enabled state, update existing
  list/detail controls on model native-state-changed, block programmatic reentry.
- Root model APIs: native_is_available, native_is_pending, native_is_enabled;
  signal `native-state-changed` on EphyWebExtension. Manager async API:
  ephy_web_extension_manager_set_native_enabled_async(manager,extension,enabled,
  cancellable,callback,data) and gboolean ..._finish(manager,result,error).
  Pending handled by manager; false return surfaces real error through existing
  GNOME alert/toast pattern in preferences with actual owning root.
- Correct list state-set callback signature gboolean. Keep legacy behavior.
  Keep native remove/install/inspector restrictions, no fictitious activation.
- Sequence: wire agreed interfaces while root implements manager/model. No builds
  or runtime runs; root owns one integration build and focused actual UI check.
- Acceptance: actual initial/pending/completed state consistent between list and
  detail, no reentrant mutation, actual error visible, closing preferences safe.
  Preserve others' edits; no git mutations, no files outside exact scope.

### Withdrawn follow-up: native Remove action

The instructions below are historical and no longer authorize implementation.
Keep native Remove unavailable. Retain only the real inherited ButtonRow callback
signature and dialog-lifetime fix; the uninstall experiment was removed.

- Same UI worker/type, now sole edited file src/preferences/extension-view.c.
- Expose existing GNOME remove group for native nonbuiltin records, including
  unavailable owned records. Builtin uBlock remains protected. Disable Remove and
  switch while native mutation is pending. Preserve existing confirmation dialog.
- Root manager API: ephy_web_extension_manager_remove_native_async(manager,
  extension,cancellable,callback,data), gboolean ..._finish(manager,result,error).
- Native on_remove_confirmed uses async API and weak lifetime; navigate.pop only
  after actual success. Cancellation on UI close is safe; show actual noncancelled
  error in the existing native plain-text GNOME error dialog. Legacy path unchanged.
- No styles/layout redesign, tests/runs/builds/git. Root owns integration.

<!-- END AGENT: native_extension_controls_ui -->


<!-- BEGIN AGENT: native_popup_backend -->
## AGENT: native_popup_backend

- Agent type: worker. Approved in canonical dirty checkout; root saved
  /tmp/jupiter-native-popup-checkpoint. No reset, stash, commit or broad staging.
- Sole owned files: engine/select/browser.hpp and engine/select/browser.cpp.
- Implement genuine CEF popup creation callbacks; root owns view API/integration,
  ui-agent owns src/ephy-window.c. You are not alone: preserve all other changes.
- New callbacks: std::function<CefRefPtr<Browser>(const std::string&,
  const CefPopupFeatures&)> on_create_popup; std::function<void()> on_ready;
  std::function<void(const CefRect&)> on_contents_bounds_change.
- OnBeforePopup copies real features through on_create_popup when set; no fabricated
  toolbar metadata. Retain existing owner()->open fallback for non-view harnesses.
  Preserve external URI routing and source ownership. Reject closed, already-started,
  browser-bound or mismatched-context returned children. Bind before returning CEF
  client, prevent map/start duplicate creation; mark an actual native popup child.
- OnAfterCreated invokes on_ready only after real browser setup; callback can dispose
  the view so no later raw owner access. OnContentsBoundsChange forwards only for
  owned actual native popup children (not normal tabs or extension popovers).
- detach_callbacks clears all new callbacks; close/lifetime checks remain intact.
- No builds/browser runs/SDK changes. Root serializes integration and acceptance.
<!-- END AGENT: native_popup_backend -->

<!-- BEGIN AGENT: native_popup_shell -->
## AGENT: native_popup_shell

- Agent type: ui-agent. Root approves dirty canonical checkout checkpoint above.
  Sole edited file src/ephy-window.c. Preserve all other edits; no builds/runs/git.
- Replace inert WebKitWindowProperties usage with real engine popup metadata and
  create-popup signal; preserve Epiphany's existing new-windows-in-tabs/lockdown/
  application policy and related-view creation. Root owns engine API/behavior.
- API: const EphyEnginePopupProperties *ephy_engine_web_view_get_popup_properties(view).
  Struct has GdkRectangle geometry; gboolean x_set,y_set,width_set,height_set,is_popup.
  create-popup signal carries const EphyEnginePopupProperties* (synchronous borrowed)
  and returns GtkWidget*. popup-geometry-changed carries no args; ready-to-show remains.
- Use actual is_popup only to configure popup chrome/read-only URL behavior; regular
  window.open tabs/new windows keep existing regular chrome. No invented individual
  toolbar/menu/resizable fields. GTK defaults retained for unavailable CEF fields.
- Honor width/height independently and subsequent native bounds changes only for
  actual separate popup windows; never resize main window when policy opens tabs.
  No arbitrary placement claim on Wayland. Existing GNOME widgets/layout/styles.
- Connect geometry with g_signal_connect_object to owning window lifetime. Root
  handles actual native-browser-ready emission and opener lifetime safety.
- Approved correctness followup: CEF OSR bounds request content size. Convert to
  GTK outer default size using actual owning view/root allocated chrome delta.
  At initial ready before allocation use one lifetime-safe tick until root/view
  allocation valid, remove it after applying; subsequent native resizes use current
  allocation delta. No permanent minimum size request, placement workaround or loop.
<!-- END AGENT: native_popup_shell -->


<!-- BEGIN AGENT: native_popup_check -->
## AGENT: native_popup_check

- Agent type: worker. Sole owned files engine/tests/popup-test.cpp and
  engine/CMakeLists.txt (only register popup-test). Preserve others' changes.
  Root saved dirty checkout checkpoint /tmp/jupiter-native-popup-checkpoint.
- One focused real-native acceptance check, reuse existing engine tests' helpers,
  diagnostic dump prevention and existing check-native.py HTTP/display runner.
  No new harness or broad suite. No builds/runs/git; root serializes these.
- API in engine/ephy-engine-view.h: create-popup signal borrows native
  EphyEnginePopupProperties*, returns GtkWidget*. Child created with related-view
  during callback is deferred before GTK map, ready-to-show after actual CEF create.
  getter returns metadata; popup-geometry-changed on actual native popup resize.
- Exercise actual trusted-click window.open with requested width/height, same-origin
  opener relationship and retained child DOM; real resizeTo child bounds callback;
  normal main view cannot emit popup bounds. Create child in owning GtkWindow or
  separate root as fixture policy, verify session/request context inherited. Private
  session popup must remain ephemeral and separate from regular session. JS close
  closes the right native child. Test uses current stock SDK, normal sandbox.
- Existing tests use ephy_engine_view_browser and native mouse events for trusted
  click. CMake builds current jupiter-engine; do not duplicate library wiring.
<!-- END AGENT: native_popup_check -->


<!-- BEGIN AGENT: overview_transport -->
## AGENT: overview_transport
- Type worker. Sole files engine/select/page-messages.hpp/.cpp and
  engine/tests/page-messages-test.cpp. Root owns view API/controller; other workers
  own shell/UI. Preserve all edits. Dirty canonical checkpoint approved:
  /tmp/jupiter-native-overview-checkpoint. No git/build/runtime/SDK changes.
- Implement bool PageMessages::send(Browser&,const std::string& expected_uri,
  const std::string& name,const std::string& json). Must target actual default main
  frame/current captured URL/document UUID/context, not presentation aliases.
  Validate source PID_BROWSER on renderer side, exact live context/token/URL/browser.
  Apply existing name128/payload1MiB bounds both directions, release on context/browser
  destruction. Preserve inbound bridge security, alternate error pages and clipboard.
- Native bootstrap adds Jupiter.addEventListener/removeEventListener via private
  EventTarget; native reply dispatches CustomEvent(name,{detail:parsedJSON}). Keep
  dispatch function in native renderer state, not page global. No window.webkit shim,
  password/site traffic or remote debugging. Public API is explicitly internal-only.
- Extend existing real native test with actual reply, wrong URI/web/foreign context
  rejection and stale navigation/close. No broad new test framework. Root runs checks.
<!-- END AGENT: overview_transport -->

<!-- BEGIN AGENT: overview_native_data -->
## AGENT: overview_native_data
- Type worker. Sole files embed/ephy-embed-shell.c/.h. Preserve all other edits.
  Dirty checkpoint /tmp/jupiter-native-overview-checkpoint approved; no git/build/run/SDK.
- Replace six History.* WebKit broadcasts with actual overview native updates. Remove
  now obsolete overview UCM/JSC callbacks/registration only; passwords remain separate.
- Root API gboolean ephy_engine_web_view_send_page_message(view,expected_uri,name,
  JsonNode* borrowed). Event name overview; data shapes:
  {type:'urls',urls:[{url,title,pinned,thumbnail:URI-or-null}]},
  {type:'title',url,title}, {type:'thumbnail',url,thumbnail:URI-or-null}.
  List/delete/host/clear query actual native history; preserve sorting/pin/hide/undo.
  Protect async query generation/cancellation against stale results.
- Expose gboolean ephy_embed_shell_can_show_overview(shell,view): exact current
  ephy-about:overview, owning normal native session, never PRIVATE/INCOGNITO/AUTOMATION/
  ephemeral/mismatched. Broadcast only actual owning application-window embeds. No
  global active-window fallback. Initial HTML and thumbnails use same policy.
- Expose void ephy_embed_shell_handle_overview_message(shell,view,JsonNode*): strictly
  validate object action ready/remove/pin, URL string and pinned bool. Root per-load
  registry forwards only actual native messages. Ready sends fresh snapshot. Remove/
  pin use native history; undo toast on actual owning root. Reject private/stale calls.
- Expose char* ephy_embed_shell_get_overview_thumbnail_uri(shell,url), allocated native
  ephy-about:overview-thumbnail?url=<escaped> URI for cached known history JPEG, no file path.
- Expose void ephy_embed_shell_handle_overview_thumbnail_request(shell,request): real
  authorized overview view/session only, URL parameter through native snapshot cache
  lookup then stream image/jpeg or actual error. No renderer-chosen filesystem paths.
  UI agent adds thin dispatch route. Preserve snapshot scheduling/native history.
<!-- END AGENT: overview_native_data -->

<!-- BEGIN AGENT: overview_ui -->
## AGENT: overview_ui
- Type ui-agent. Sole files src/resources/overview.js(new),
  src/resources/epiphany.gresource.xml.in and embed/ephy-about-handler.c (overview
  presentation + thin thumbnail route only). Preserve others' edits. Dirty checkpoint
  /tmp/jupiter-native-overview-checkpoint approved; no git/build/run/SDK changes.
- Reuse upstream overview.js DOM/classes/placeholders/animation/pin/remove behavior,
  native about.css/layout. Native script has real Overview/model, no WebKit/Ephy shim.
- Subscribe Jupiter.addEventListener('overview',fn) and consume event.detail shapes
  urls/title/thumbnail above. Post Jupiter.postMessage('overview',{action:'ready'|
  'remove'|'pin',url?,pinned?}). DOM-ready initial cards/model, then fresh ready snapshot.
  Preserve localized labels via escaped HTML config; never innerHTML user URL/title.
  Handle empty/populated transitions, order/pinned tooltips, live title/thumbnail.
- Include deferred ephy-resource:///org/gnome/epiphany/overview.js in generated overview
  HTML. Script runs only exact ephy-about:overview and real Jupiter API. No reload workaround.
- Data worker APIs can_show_overview(shell,view), get_overview_thumbnail_uri(shell,url),
  handle_overview_thumbnail_request(shell,request), prefixed ephy_embed_shell_. Initial
  handler checks policy (disallowed/private uses existing blank newtab handler), registers
  EPHY_WEB_VIEW_OVERVIEW_MESSAGE_HANDLER FOR_CURRENT_PAGE (root implements). Route path
  overview-thumbnail via data helper. Initial thumbnails use native URI, not file://.
  Keep native localized empty state/icon; notify root if resource/icon needs wiring.
<!-- END AGENT: overview_ui -->

<!-- BEGIN AGENT: native_install_ui -->
## AGENT: native_install_ui

- Owner: `ui-agent`; root approves this bounded GTK integration.
- Exact files: `src/preferences/prefs-extensions-page.c` and
  `src/resources/gtk/prefs-extensions-page.blp` only.
- UI region: existing extension installation preferences group/action row and
  native-mode visibility; use upstream GNOME widgets/styles, no new CSS.
- C region: native unpacked folder chooser, async callback/cancellable lifetime,
  plain-text native error/restart-required presentation, and refresh connection.
  Preserve existing legacy installer behavior where legacy mode is still used.
- Dependency: coordinate with `extension_backend_scope` on the real asynchronous
  native owned-store installation API before wiring the call. Installation is
  staged for browser restart; never claim it is loaded or enabled beforehand.
- Native mode shows an Install Unpacked Extension action selecting a directory.
  Successful staging shows the real name and restart requirement; failures show
  actual backend errors with markup disabled. Preserve authoritative enable /
  pending / unavailable states and menu-only extension placement.
- Verify statically API/callback/cancellable lifetime, selected native folder,
  translated text, no topbar actions, and unchanged existing enable controls.
  Root owns compilation and actual normal/private GTK validation.
- You are not alone: preserve all unrelated edits. No builds, native browser
  runs, git operations, SDK changes, or changes outside these exact files.

<!-- END AGENT: native_install_ui -->


<!-- BEGIN AGENT: native_client_certificate_backend -->
## AGENT: native_client_certificate_backend

- Root approves worker `extension_backend_scope` for this new bounded task in the
  canonical dirty checkout. Checkpoint: `/tmp/jupiter-native-client-certificate-checkpoint/`.
- Exact owned files: new `engine/ephy-engine-client-certificate.h` and `.cpp`;
  `engine/select/browser.hpp` and `.cpp` only native certificate callback,
  request storage, and shared authentication cancellation/teardown integration.
- Root owns engine view signal wiring, build integration, old WebKit manager
  removal, and runtime verification. UI agent owns all GTK dialog surfaces.
- Model: `EphyEngineClientCertificate` final GObject, native recipient host/port,
  proxy/ephemeral/resolved getters, borrowed cancellable, immutable candidate
  count/subject/issuer/GTlsCertificate getters by index, select(index)/cancel.
  Constructor takes actual server-pruned CefX509Certificate vector, native
  session and a once-only reply carrying only an original candidate or null.
- Agree header signatures with root/UI first. Reuse HTTP authentication lifecycle
  patterns: native browser/context identity, navigation generation, mapped view,
  hide/unroot/navigation/close cancellation, callback exactly once, weak/lifetime
  safe queued work. Always handle native selection manually; never fall back to
  Chromium's implicit first-certificate selection. No auto-selection or persistence.
- Use pinned SDK OnSelectClientCertificate; no SDK rebuild, NSS import, custom
  private-key injection, token/PIN claims, synthetic native certificate candidates
  or relaxed TLS enforcement. Empty candidate list must resolve safely.
- No builds, browser runs, git changes or unrelated source edits. You are not
  alone; preserve existing changes and communicate interface concerns.

<!-- END AGENT: native_client_certificate_backend -->

<!-- BEGIN AGENT: native_client_certificate_ui -->
## AGENT: native_client_certificate_ui

- Root approves existing `native_install_ui` agent (type `ui-agent`) for this
  task. Exact owned files: new `embed/ephy-client-certificate-dialog.c` and `.h`;
  `src/ephy-window.c` only presenter/data/cancellation callbacks beside existing
  native HTTP authentication presenter and its web-view signal connection.
- Root owns all build integration and removal of old WebKit client-cert manager.
  Backend worker owns `engine/ephy-engine-client-certificate.h` model API; agree
  header before wiring. Root exposes view signal `client-certificate-request`
  with EphyEngineClientCertificate argument and boolean handled return.
- Reuse actual Epiphany client-certificate dialog widget/text/style patterns from
  embed/ephy-client-certificate-manager.c wherever possible. Native Adw widgets,
  no CSS or web UI. Show actual TLS recipient host/port (proxy explicitly) and
  actual candidate subject/issuer, with manual single selection and Cancel.
  Empty list states no matching certificates and has only Cancel/Close.
- UI contains no invented candidates, first-item auto-submit, import/PIN promise,
  stored choices or topbar additions. Values are plain text, no markup injection.
- Lifetime: request ref + weak owning view/window, check exact active embed/root
  and mapped view before presenting/selecting; request cancellable closes dialog
  on navigation/hide/close. Keep GTK async callback signatures correct. Handle
  certificate conversion/metadata absence safely, default close is cancellation.
- No builds, native runs, git changes, engine/backend changes or edits outside
  exact owned files. Root verifies actual dialog and native callback lifetime.
  You are not alone; preserve all unrelated edits.

<!-- END AGENT: native_client_certificate_ui -->

<!-- BEGIN AGENT: extension_menu_polish -->
## AGENT: extension_menu_polish

- Root approves UI-agent implementation of the user's extension-menu complaint.
- Own src/ephy-action-bar-end.c, src/resources/gtk/action-bar-end.blp,
  src/webextension/ephy-browser-action-row.c/.h and
  src/resources/gtk/browser-action-row.blp only.
- Use actual GTK/libadwaita/vanilla Epiphany patterns and native theme styling;
  a properly sized menu, clear row action/settings separation and focus/hover
  behavior. Preserve all current native popup ownership, loading/pending,
  enabled and settings callbacks. No extension topbar embedding or pinning.
- Read applicable interface-polish skill. No backend APIs, custom CSS workaround,
  builds, native/browser runs, Nix, staging/commits, or subagents. Root verifies.
- Other workers own the extension manager/model; preserve their interfaces and
  coordinate any required API changes through root. You are not alone.
<!-- END AGENT: extension_menu_polish -->

<!-- BEGIN AGENT: select_tab_system -->
## AGENT: select_tab_system

- Root approves UI-agent VISUAL-ONLY implementation. Named preceding logic worker
  is /root/tab_cycle_logic, which supplies src/ephy-tab-switcher-model.h and owns
  MRU/order/persistence, key handling, commit/cancel, selection and lifetime.
- Exact visual ownership: NEW src/ephy-tab-switcher.c/.h and corresponding GTK
  Blueprint/resource; additionally ONLY an Adw.SwitchRow id tab_switcher_mru
  immediately after Switch Immediately to New Tabs in the existing Browsing
  group of src/resources/gtk/prefs-general-page.blp. Logic worker owns its C
  binding/schema. Do not edit shared window/tab-view, preference C or schema files.
- Supplied model contract: immutable EphyTabSwitcherItem id/title/thumbnail
  getters; EphyTabSwitcherModel frozen GListModel; active and selected-index
  properties; begin(direction), move(delta), commit(), cancel(), activate(index).
  Agree exact presenter API directly with logic worker before wiring.
- Acceptance: native Adwaita 3-column thumbnail grid, 160x100 previews, ONLY
  ellipsized tab-name text, visible keyboard selection, pointer activation,
  8px gaps, 12px surface padding, 24px viewport margin, maximum 560px width,
  bounded scrolling. No replacement of AdwTabBar or custom tab strip.
- Ctrl release/Escape/page-close behavior is supplied by logic worker; call its
  callbacks and reflect supplied state. Preserve focus/accessibility.
- No backend logic, preference persistence, builds/browser/Nix runs, git commits,
  staging, subagents or closing user windows. Root integrates build/resources.
- You are not alone; preserve other edits and coordinate only through contracts.
<!-- END AGENT: select_tab_system -->

<!-- BEGIN AGENT: extension_detail_native_cleanup -->
## AGENT: extension_detail_native_cleanup

- Root approves worker extension_detail_native_cleanup (type ui-agent) for exact files:
  src/preferences/extension-view.c, src/resources/gtk/extension-view.blp, and
  only the unreachable non-native state-set fallback in
  src/preferences/prefs-extensions-page.c.
- Preceding logic worker native_provider_cleanup supplied native-only manager and
  metadata model. Preserve native async set_native_enabled_async/finish,
  native_* flags, open_options and real metadata/permissions display contracts.
- Remove retired non-native uninstall/inspector/set_active callbacks and template
  bindings/buttons/capability branches. No fake supported operations, new theme
  styling, backend work or native behavior regression. Confirm any missing
  metadata getter with native_provider_cleanup before changing its model.
- Acceptance: native details still show true metadata, native toggle/pending and
  restart-required state remain honest, native options works; retired controls
  cannot appear through old fallback. No build/run/Nix/git/subagents.
- You are not alone; preserve other source edits. Root verifies final UI.
<!-- END AGENT: extension_detail_native_cleanup -->

<!-- BEGIN AGENT: webstore_install_notice -->
## AGENT: webstore_install_notice

- Root approves worker webstore_install_notice (type ui-agent) for exact visual
  presenter regions in src/ephy-window.c: one callback beside native HTTP-auth /
  client-certificate presenters, and its active-view signal connect/disconnect.
- Preceding logic worker /root/webstore_install_crash owns a verified-origin
  temporary unsupported-install guard and provides EphyEngineView signal
  webstore-install-blocked, void with zero arguments. Do not implement guard or
  origin/business logic; the event is informational and never grants install.
- Native AdwAlertDialog: title and body explicitly state Chrome Web Store
  installation is currently unavailable; point to Preferences > Extensions >
  Install Unpacked Extension. Plain text, no markup/CSS, one Close response.
  No fake success, no claim Store install is supported. Avoid stacked duplicates.
- Validate mapped view/root/current active embed before presenting, and preserve
  window/dialog lifetimes with native weak-object signal patterns. Existing tabs
  and browser windows remain untouched; no closing user app during development.
- Acceptance: actual denied install produces clear native information and app
  remains alive; unrelated pages/extension contexts cannot show it via this
  presenter. No builds/runs/Nix/git/subagents; root verifies after guard build.
<!-- END AGENT: webstore_install_notice -->

<!-- BEGIN AGENT: native_about_identity -->
## AGENT: native_about_identity

- Root approves native_about_identity (type ui-agent) to edit only
  embed/ephy-about-handler.c, handle_about identity and engine property row.
- Existing implemented backend API ephy_engine_dup_version_info supplies actual
  CEF/Chromium versions; no preceding logic change is required. Follow current
  Jupiter product/version branding in src/window-commands.c.
- Replace WebKitGTK/webkit_get_* version presentation with HTML-escaped native
  engine information. Preserve upstream layout and temporary GNOME icon.
- Acceptance: accurate Jupiter/CEF/Chromium identity, correct printf placeholders,
  safe HTML escaping, correct allocation ownership; no webkit_get_* calls remain
  in this file. Static checks only; root owns builds and GUI verification.
- No backend logic, other files, TODO, builds, runs, commits, or subagents.
  Preserve all preexisting worktree changes.
<!-- END AGENT: native_about_identity -->
