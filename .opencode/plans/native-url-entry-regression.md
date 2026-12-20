# Approved native URL-entry regression investigation

Root approves application-side diagnosis and a demonstrated fix against the
existing CEF SDK. Preserve other edits; no SDK changes or rebuild.

<!-- BEGIN AGENT: native-url-entry-event-trace -->
## AGENT: native-url-entry-event-trace

- Agent type: ui-agent; owner: `src/ephy-location-entry.c` diagnostic logging only.
- Exact scope: `calc_and_set_prefix`, `on_insert_text`, `on_delete_text`, and
  `on_editable_changed`. No behavior or styling changes in this diagnostic step.
- Add temporary opt-in `LOG` traces of completion key/prefix and actual inner
  selection bounds immediately after completion selection. Trace incoming
  inner delegate insert/delete operations with selection, plus changed text.
- Root's actual GUI exact-text baseline `/tmp/jupiter-location-entry-baseline2.log`
  fails at the second URL with an extra `p`; artifacts
  `/tmp/jupiter-location-entry-6kxvwt46`. First URL passes exactly. Earlier
  auth-specific failures retained much longer prior-URL tails.
- Root owns `engine/tools/check-location-entry.py`, fixture URL observations,
  all builds and real runtime checks. Send root the trace format; do not build
  or run. Keep diagnostic edits clearly bounded so they can be removed after
  the actual cause is established. Missing `init_delegate` was checked against
  actual GTK source and does not govern selection forwarding.
- Acceptance for this step is evidence that distinguishes completion insertion,
  subsequent deletion/selection behavior and input delivery. Do not claim a fix.
- You are not alone; preserve all existing port changes.

<!-- END AGENT: native-url-entry-event-trace -->

<!-- BEGIN AGENT: native-url-entry-selection-trace -->
## AGENT: native-url-entry-selection-trace

- Agent type: ui-agent; owner only `src/ephy-location-entry.c`.
- Root approves temporary additional selection-notify instrumentation on the
  actual inner GtkText delegate, connected during instance initialization.
- Track selection-active state per delegate and emit a bounded native backtrace
  only when a previously active selection collapses. Include current selection
  bounds/text. Gate all backtrace output on the existing explicit log-module
  flag. Use execinfo, at most 48 frames, to stderr; no other dependencies.
- This distinguishes the actual setter: current trace proves 1:8 completion
  selection followed by 1:1 before the next insertion, without a delete signal.
  GtkText enter_text has a matching cursor overwrite after its changed signal,
  but reentrant dispatch is not yet proven. Do not change behavior to fit this
  hypothesis. Root owns compilation and execution. Remove temporary trace after
  collecting decisive evidence. Preserve other edits.

<!-- END AGENT: native-url-entry-selection-trace -->

<!-- BEGIN AGENT: native-url-entry-primary-owner-trace -->
## AGENT: native-url-entry-primary-owner-trace

- Agent type: ui-agent; owner only the existing temporary collapse-trace callback
  in `src/ephy-location-entry.c` and its necessary diagnostic includes.
- Root approves querying the actual PRIMARY owner synchronously at each traced
  collapse, only for actual X11 displays and only under the existing explicit
  trace flag. Use `gdk_x11_display_get_xdisplay` and resolve XGetSelectionOwner
  with dlsym(RTLD_DEFAULT) to avoid adding a production link dependency.
- Print hexadecimal owner XID along with the existing trace. Do not claim a
  foreign process merely from SelectionClear: a queued own-clear event could
  still be involved. Root uses isolated XRes evidence for PID attribution.
- No behavior change, build/run owned by root. Remove with the other temporary
  instrumentation after decisive evidence. Preserve all other work.

<!-- END AGENT: native-url-entry-primary-owner-trace -->

<!-- BEGIN AGENT: native-url-entry-idle-order -->
## AGENT: native-url-entry-idle-order

- Agent type: ui-agent; owner only completion scheduling in
  `src/ephy-location-entry.c::on_editable_changed`.
- Root approves changing the completion source priority from G_PRIORITY_HIGH to
  G_PRIORITY_DEFAULT_IDLE. Completion is actual idle work and must not run ahead
  of already-queued GDK events. Preserve the existing source cancellation and
  callback behavior; do not add time delays or disable completion.
- Evidence: exact collapse in `/tmp/jupiter-location-entry-6i3yygua/browser.log`
  records owner 0x600002, XRes verifies that is the same GTK client's owner;
  native stack is GDK SelectionClear processing. Source timestamp equality can
  allow a stale own-clear through. High-priority completion can reclaim before
  that queued clear is processed.
- Initially retain the temporary gated trace for the causal A/B; root owns builds
  and runtime. Once confirmed, remove all temporary tracing but preserve the
  earlier signal-emitter correction. Root will rerun exact typing/committed URL
  tests without logging, and verify inline completion still works after a pause.
- No other behavior or layout changes; preserve all existing port work.

<!-- END AGENT: native-url-entry-idle-order -->

<!-- BEGIN AGENT: native-url-entry-completion-finish -->
## AGENT: native-url-entry-completion-finish

- Agent type: ui-agent; owner `src/ephy-location-entry.c` only.
- Keep the verified DEFAULT_IDLE priority and earlier actual-signal-emitter
  correction. Remove every temporary URL_ENTRY_TRACE callback, connection,
  diagnostic field/include and LOG statement; root archived the trace diff and
  actual runtime evidence before cleanup.
- In compute_prefix, parse the non-null markup subtitle using existing Pango
  `pango_parse_markup(subtitle, -1, 0, NULL, &plain_subtitle, NULL, NULL)` into an
  auto-freed plain string; skip invalid markup and perform the existing prefix
  and domain logic on that plain text. Preserve plain display addresses for tab
  suggestions and existing decoded URI semantics. No new model/API dependency.
- Root's actual GUI `/tmp/jupiter-location-entry-markup-baseline.log` verifies
  the priority-only version fixes exact full typing, then fails the unique
  history completion with literal &amp; instead of raw '&'. This is the causal
  baseline for this presentation-to-URL correction.
- Auto-free the computed completion prefix in calc_and_set_prefix; the old
  owned return value was never freed. No further behavior or styling changes.
- Root owns all builds/checks: rerun exact text + actual navigation + inline
  completion without traces, and packaged portal interaction affected by typed
  URLs. Preserve every other port edit. Send final diff/checkpoint; no build/run.

<!-- END AGENT: native-url-entry-completion-finish -->

<!-- BEGIN AGENT: native-url-entry-upstream-priority -->
## AGENT: native-url-entry-upstream-priority

- Agent type: ui-agent; owner only the completion priority argument in
  src/ephy-location-entry.c::on_editable_changed.
- Restore the upstream G_PRIORITY_HIGH value. The quiet final run proved normal
  idle priority does not fix this GTK ownership race, and its successful traced
  comparison was timing-dependent. Preserve the plain-subtitle, auto-free and
  actual-signal-emitter fixes. No other source changes.
- Root now tests the GTK/X11 ownership guard at the actual shared cause.
  Root owns compilation/runtime; preserve others' work.

<!-- END AGENT: native-url-entry-upstream-priority -->
