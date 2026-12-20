# Gnosis

Gnosis uses GNOME Web's GTK/libadwaita shell with an embedded
Brave backend. Tabs, bookmarks, address entry and application controls are native
GTK. The supplied `gnosis.svg` is the application artwork.
Source and issues: [doromiert/gnosis](https://github.com/doromiert/gnosis).

Run `nix run .` or `nix run .#gnosis`. The executable and internal namespaces
use Gnosis. The application and schema ID is `com.neg-zero.Gnosis`; D-Bus
interfaces use `com.neg_zero.Gnosis` because interface names cannot contain hyphens.

The first normal launch exposes the existing profile under `gnosis`, moves cache
and configuration to `gnosis` directories, and copies settings to
`/com/neg_zero/gnosis/`, preserving any settings already stored there. Existing
profile storage stays at its original canonical path behind the new directory
redirect, preserving keyless extension IDs and their settings. Fresh installations
store their profiles directly in `gnosis`. Bundled extension public keys remain
unchanged, preserving KeePassXC pairing and extension storage. Migration refuses
to run while the previous browser is open or overwrite conflicting directories.

Press **Ctrl+;** in a page text field to open GTK's native emoji picker at the text cursor. Choosing
an emoji replaces the selection or inserts it at the caret, with normal undo.

Enable **Vim Mode** in **Preferences → General → Browsing** for keyboard navigation.
It is off by default and takes effect immediately in open tabs.

- `h/j/k/l` select nearby page controls; counts such as `3j` move several controls.
  `d/u` scroll half a page, `gg`/`G` jump to the top/bottom of the current
  scroll area, and Tab cycles controls.
- `f` shows control hints; type a hint to select it. Enter activates selected
  buttons and links. `F` selects a link to open in a new tab when you press Enter.
- `/` opens native find; Enter confirms the match and returns to page navigation.
  The actual matched text stays selected, and Enter activates its enclosing
  button or link. `n`/`N` select the next/previous match.
- `H`/`L` go back/forward; `J`/`K` cycle tabs; `o` focuses the address bar;
  `t` opens a tab, `r` reloads and `x` closes through the normal close safeguards.
- Enter on a selected input enters **field normal mode**. `i/a/I/A` enter
  insert mode; Escape returns to field normal mode, and another Escape returns
  to page navigation. `h/j/k/l`, `w/b/e`, `0/$`, `x`, `dd/dw`, `u` and Ctrl+R
  provide field motions, deletion and undo/redo. `yy`/`p` yank and put within the field. `gi` enters the first field.

Press `:` in page or field normal mode for the native command bar. Commands
include `:open URL`, `:tabopen URL`, `:tabnext`, `:tabprev`, `:back`, `:forward`,
`:reload` / `:reload!`, `:write`, `:quit`, `:qall`, `:undo`, `:redo`,
`:set novim` and `:help`. Save and close use the existing native dialogs and
unsaved-change safeguards. Field text stays inside the renderer.

F3 and Shift+F3 use the native GTK find bar, including when Vim mode is off.

## Web-app link associations

Open **Preferences → Web Apps**, select an app, and enable **Open Links in This
App**. The domain list starts with the app's site. Add each alias using **Add
Domain** and press Enter or the plus button. Domains wrap into removable chips;
click a chip's close button to remove it.

With Gnosis as the default HTTP/HTTPS browser, incoming links for those domains
and their subdomains open in the app's existing profile/window, or start it if
closed. Other links and private browsing stay in the browser. These associations
are opt-in and do not replace the system's HTTP/HTTPS default with a single app.
A more specific domain wins; conflicting identical claims fall back to the
browser. Disabling an association takes effect on the next incoming link.

In a web app, middle-click and **Open Link in New Tab / New Window** send links
outside its sites to regular Gnosis. The app's own site and configured domains
stay in the app. This explicit browser choice bypasses other web-app associations.

## AI browsing (MCP)

Open the **hamburger menu → AI Browsing** to control access for a connected MCP client:

- **Off** disables control and cancels pending AI operations. This is the default
  on every launch.
- **Shared Tabs** lets the AI work in your normal browsing windows. A separate
  native cursor labelled **AI** shows where it points and clicks, independently
  of your mouse pointer.
- **Separate Window** gives the AI its own native window and tabs in Gnosis's
  connected browser process. It shares your normal website profile, cookies and
  extensions. Its tabs stay in that window when you switch modes.

Private tabs are excluded. Switching modes revokes the old controller's pending
work; closing the AI window switches control off. One MCP client can control a
session at a time. Disconnecting that client releases its session.

Start Gnosis with `nix run .`, then add the stdio server to your MCP client. If
Gnosis is installed, its executable is `gnosis-mcp`. From this checkout:

```sh
nix run .#mcp
```

For clients using `mcpServers` configuration, for example:

```json
{
  "mcpServers": {
    "gnosis": {
      "command": "nix",
      "args": ["run", "/absolute/path/to/gnosis#mcp"]
    }
  }
}
```

Choose a mode in the browser to enable it. The AI cannot change that choice
through the browser tools. The server provides tab listing/open/select/close,
navigation/history, page text and viewport PNGs, element references, real mouse
input, Unicode text insertion, scrolling and keys. Element references cover the
top document and open shadow roots; use screenshot coordinates for frames,
closed shadow roots and canvas content. Coordinates are viewport CSS pixels.
Page text is website content, not trusted instructions.

Use `list_windows` to see each available window's title, focus and tabs, then
`activate_window` with its `window_id` to choose where subsequent calls operate.
Calls without `tab_id` stay in that window even when another window gets focus.
`open_tab` accepts `window_id`, and `list_tabs` can filter by it. Explicit tab IDs
still work across available windows and select their containing window. If a
selected window closes, choose another; calls do not silently move elsewhere.
Window selection resets when the client disconnects or the browsing mode changes.

The transport connects to Gnosis through the user's session D-Bus. It does not
open an HTTP or public debugging listener. In-flight calls have a 25-second
deadline, and normal tab-close/unsaved-change prompts still apply.
On Linux it discovers the current user's desktop bus even when an MCP host omits
the desktop environment variables; no per-client D-Bus address is needed.
An explicit `DBUS_SESSION_BUS_ADDRESS` or `XDG_RUNTIME_DIR` remains authoritative.

Protocol checks can run without a browser:

```sh
python3 engine/tests/mcp_protocol_test.py /path/to/gnosis-mcp
```

The native GTK/Brave integration check uses a disposable profile and local
fixtures. Compile `engine/tests/mcp-gtk-probe.c` as a preload library following
[the native probe instructions](engine/tests/NATIVE-GTK-TESTS.md), then run:

```sh
python3 engine/tools/check-mcp-ui.py --desktop --session-bus \
  --browser /path/to/gnosis --mcp /path/to/gnosis-mcp \
  --probe /path/to/mcp-gtk-probe.so
```

With `--session-bus`, the check targets only its disposable browser's unique
D-Bus connection, identified by PID. It does not control a running human profile.

Brave is the sole browser backend. The GTK shell uses JSON-GLib for DevTools
messages and does not link CEF, WebKitGTK or JavaScriptCore. The old WebKit ITP
report is unavailable. See [the migration notes](BRAVE-MIGRATION.md) for
historical context and [native GTK checks](engine/tests/NATIVE-GTK-TESTS.md)
for coverage.

## Run

```sh
nix run .
```

The Nix package pins Brave and full uBlock Origin. Gnosis uses its own
application ID and profile, separate from Epiphany and Select.

## Develop and check

```sh
nix develop
meson setup build -Dgranite=disabled -Dman-pages=disabled -Dunit_tests=enabled \
  -Dublock_dir="$UBLOCK_DIR" -Dkeepassxc_dir="$KEEPASSXC_DIR" -Drrweb_dir="$RRWEB_DIR"
meson test -C build --print-errorlogs 'Engine favicon cache' 'Engine origins'
```

Use `nix run .` for the packaged browser with the private GTK display patches.

## Shared browsing sessions

Choose **Shared Sessions…** in the main menu to share the current regular tab,
or paste an invitation to join. The host approves each guest and can grant or
remove control individually. A persistent native banner stops sharing or viewing.
Private tabs, local files and browser settings pages cannot be shared.

Guests replay the host's signed-in page locally at the host's CSS viewport size.
Different aspect ratios get black bars. Ctrl+wheel or Ctrl+plus/minus changes
local viewing zoom; Alt+drag pans a zoomed view. The toolbar can request a new
page size, which the host approves or denies. Neither local zoom nor panning
changes the host's layout or scroll position.

WebRTC carries peer-to-peer traffic where possible; an encrypted WebSocket relay
handles restricted networks. The invitation contains the session encryption key;
share it only with intended participants. The server implementation lives in
[gnosis-server](https://github.com/doromiert/gnosis-server). Hosts can select a
custom secure session server when starting a session.

Guest page scripts are disabled. Images, styles and fonts are served from the
host's already-loaded resource cache; account cookies and browser profiles are
not copied. Canvas, cross-origin frames and video use clipped image updates at
up to four frames per second. Protected media and unusually large resources may
be unavailable. This is intended for shared browsing, forms and documents rather
than video streaming.
