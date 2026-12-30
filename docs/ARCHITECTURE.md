# qBitRelay desktop architecture

**Design and implementation status.** The [M2 local integration](LOCAL_TRANSFERS.md) implements the transfer feed directly in the GUI target, with an explicit constructor binding and a local-only bridge for properties and dialogs. The [M3 client](REMOTE_CONNECTIONS.md) implements profile storage, authentication and version negotiation in `qbt_desktop`. The [M4 implementation](REMOTE_SYNC.md) stages sparse updates on the same worker and waits for consumer acknowledgement. The [M5 desktop](REMOTE_DESKTOP.md) uses SessionPanel, RemoteTransferFeed and the existing native list and filters. The [M6 command path](REMOTE_CONTROLS.md) handles opt-in writes and readback. [M7](REMOTE_MANAGEMENT.md) adds reviewed torrent commands, server-only folder browsing and an editor for four global rate limits. [M8](RELEASE_QUALIFICATION.md) adds per-launch feature restrictions, separate platform identities and release checks. [M9](DAILY_USE.md) adds opt-in QtKeychain storage. [M10](FILE_SELECTION.md) verifies selective uploads. [M11](TRACKERS_AND_LIMITS.md) and [M12](ORGANIZATION.md) add tracker, limit, file and organization tools. [M13](TRANSFER_OPTIONS.md) and [M14](DESKTOP_UX.md) share the destination flow. [M15–M19](BETA_PREVIEW.md) expand the existing desktop feed, settings and command paths with account-specific hints, sequential batch adds, file renames, snapshot expiry and package qualification. Start from the [verified upstream release](UPSTREAM_ANALYSIS.md) and develop the remote client independently. The [reference fork review](REMOTE_FORK_ANALYSIS.md) explains why substituting the global session is unsafe. The [implementation plan](IMPLEMENTATION_PLAN.md) specifies how to introduce this boundary in small steps.

## Planned user experience

Local remains the startup target. One desktop window shows **Local** or one named server at a time. Multiple server profiles can be saved. Selecting a server changes the transfers, filters, details, statistics and available commands together. The local engine keeps running in the background. The title, selector, status and any confirmation identify the target. Closing the desktop still follows local quit rules and never shuts down a remote process.

Start with an opt-in, read-only remote view. Keep the existing Qt Widgets shell, transfer list, proxy, delegates, splitters and property tabs. No changes are required on a qBittorrent or qbittorrent-nox server with its WebUI enabled. Simultaneous multi-server tables, remote-only startup without libtorrent, remote filesystem mounts and remote administration of every upstream feature are deferred. They would require separate routing, lifecycle and security decisions.

## Placement and dependencies

```text
Application (existing process owner)
  ├─ BitTorrent::Session / SessionImpl ── libtorrent, resume storage
  │    └─ existing local clients              RSS, watcher, WebUI, hooks
  └─ desktop session controller (GUI builds only)
       ├─ LocalBackend ──────────────────── borrows the restored Session
       ├─ RemoteBackend ─────────────────── Qt Network → /api/v2/
       └─ active view binding ───────────── models, actions, details, status
```

Names describe responsibilities and can change. The [desktop library](../src/desktop/) builds under `GUI` and can be used by Qt Test without constructing a window. Keep contracts and remote protocol code dependent only on Qt Core/Network and shared build settings. Compile the local adapter with `qbt_base`. Keep Widgets and presentation logic in `qbt_gui`. Let `qbt_app` own construction and inject the controller through the GUI application interface or explicit constructors. Keep `qbt_base`, `qbt_webui` and the nox target independent of desktop code. Do not fork the inbound HTTP controllers into a client library.

| Alternative | Benefit | Cost and decision |
| --- | --- | --- |
| Derive remote objects from `Session` and `Torrent` | Few immediate widget edits | Hundreds of local methods, ambiguous synchronous results, global side effects and future pure virtual changes. Reject. |
| Separate remote windows and models | Isolation at first | Duplicated widgets, translations, fixes, filtering and accessibility work. Reject. |
| Small desktop contracts, shared model and actions | Upfront local extraction can be tested independently. Remote failures are explicit. | Requires auditing all pointer consumers and action entry points before exposure. Recommended. |

## Contracts and state ownership

Use QObject signals for ongoing streams and typed, asynchronous results for discrete operations. Keep pure value types independent of Qt Widgets, wire JSON and libtorrent. Introduce each interface only with its first consumer.

| Boundary | Inputs and outputs | Rules |
| --- | --- | --- |
| Session controller | Selected profile, connection state, current binding, capabilities | One command target. Owns connection attempts and switch cancellation. No writable global "current session". |
| Transfer feed | Initial snapshot followed by ordered batches of upserts, removals, collection changes and session stats | A row carries typed values, optional fields and identifiers. Synchronous render, sort and filter reads only touch local memory. |
| Detail provider | Target, torrent key, tab, selection revision → data, unavailable or error | Properties, files, peers, trackers, web seeds and pieces have separate lifetimes. No background per-row subscriptions. |
| Command service | Frozen targets, typed parameters, unique request ID → pending, accepted, confirmed, rejected, cancelled before dispatch or outcome unknown | Check policy in both UI and dispatch. HTTP success can mean accepted only. Keep partial results per target. |
| Server preferences | Allowlisted fields, baseline values, explicit edits → patch and readback | Scope by server and connection. No remote writes via `Preferences::instance()`. |

**Identity.** A stable profile UUID (or reserved local ID) plus a backend torrent ID identifies a transfer. For remote data use the validated map key exactly as received. Keep `infohash_v1` and `infohash_v2` as independent metadata. Do not derive the command key from the name, row number, full v2 digest or a magnet. Include a binding generation and row incarnation in asynchronous requests and dialogs. A remove and re-add of the same key invalidates the old incarnation. A local `torrentInfoHashChanged` supplies an explicit old/new mapping. Treat uncorrelated remote rekeys as removal and insertion. Never transfer a pending destructive command to a new key.

**Values.** Map local getters and the [Web API serializer](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/serialize/serialize_torrent.cpp#L90-L187) to the same presentation values. Store 64-bit byte counters, rates in bytes per second, progress as a fraction, timestamps with explicit units, typed states and independent queue, category, tag and tracker data. Preserve missing, null, empty, zero, false, unlimited and unknown values where the endpoint distinguishes them. For example, `size` is wanted size and `total_size` includes unselected files. Apply unit conversion and translation at the existing column boundary. Keep raw tokens for unrecognized states and render a neutral state.

### Local adapter and migration

- Construct after `Session::restored`. Subscribe and seed from `torrents()` on the owning thread. Translate `torrentsLoaded`, `torrentsUpdated`, changes to metadata, trackers, categories, tags and state, and removal signals. Capture IDs before pointers expire. Coalesce duplicate notifications. While inactive, detach the expensive list projection and reseed on return.
- Preserve `Application` ownership of `SessionImpl`. Local commands resolve a fresh live object on the owning thread, call existing implementations and keep local dialogs and confirmation policies. Never send local control through HTTP. Keep libtorrent handles and pointer lifetimes behind the adapter or existing local-only components.
- Migrate the list one group of roles at a time. Compare local values with existing output before removing each pointer dependency. Keep `UnderlyingDataRole`, `AdditionalUnderlyingDataRole`, column IDs and persisted sort order. Share predicate logic with `TorrentFilter` through a small value accessor or overload, retaining its local callers. Unmigrated pointer-only handlers may run solely in the local binding.
- Keep silent command-line and IPC adds, watched folders, RSS automation, local search plugins, inbound WebUI, suspend inhibition, exit checks and external completion programs local. Label background local events. Route interactive torrent files and direct magnets through the [destination picker](TRANSFER_OPTIONS.md). Start on Local and require an explicit server choice and submission. Defer local peer discovery until the user requests it.

### Switching and shutdown

Prepare a candidate connection while the existing target remains clearly identified. Authenticate, negotiate and validate its first full snapshot before committing. A cancelled or failed attempt leaves the previous view intact. On commit, suspend dispatch, invalidate the old generation, disconnect view subscriptions, close or invalidate target-bound dialogs, clear selection and detail caches, bind the new snapshot and capabilities, then resume allowed actions. Never allow a late success from an older attempt to win.

On established connection loss, keep the last values visibly stale with timestamp and disable remote writes. Never silently reroute to Local. On disconnect, switching or shutdown, stop timers, abort obsolete reads, invalidate callbacks, classify in-flight writes, attempt bounded logout for cookie sessions and destroy the jar and worker in their owning threads. Drain asynchronously before final application teardown. Keep the existing order of local cleanup. Closing a window must never wait for a server to respond.

## Remote transport and authentication

Use one [QNetworkAccessManager](https://doc.qt.io/qt-6/qnetworkaccessmanager.html) and an in-memory cookie jar per live connection, created and used on its worker event loop. Keep it separate from downloads, tracker requests, browser cookies and other profiles. Use a GUI-thread façade with queued signals containing immutable values. Parse and validate JSON on the worker, then apply batches on the [model's GUI thread](https://doc.qt.io/qt-6/qabstractitemmodel.html#thread-safety). Never use nested event loops, blocking waits or a network call inside `data()`. Guard callbacks with QObject contexts and request generations. Consume or abort replies, clear pending state on every exit and use `deleteLater()`.

1. Parse an absolute server URL. Require HTTPS by default, verified host and certificate chain. Permit HTTP on explicit loopback test profiles. For other plain HTTP servers, require an explicit per-profile warning and opt-in. Default to asking every time. As of M19.2, reusing an HTTP password requires both explicit HTTP permission and a separate storage choice, even on loopback. Bind the credential to the exact account, scheme and transport permission. Reject userinfo, query, fragment and ambiguous traversal. Normalize the trailing slash and append relative `api/v2/...` paths so `https://host/qbt/` retains `/qbt/`. Use [manual redirect handling](https://doc.qt.io/qt-6/qnetworkrequest.html#RedirectPolicy-enum) and reject redirects in the first implementation. Never ignore TLS errors or suggest disabling server protections.
2. POST `auth/login` using UTF-8 form encoding with escaped literal `+`, `&`, `=` and percent signs. Supply an Origin matching the request scheme, host and effective port. Let Qt process the server's cookie name, scope, refresh and expiry. Treat legacy `200 Ok.` or modern empty `204` as provisional success. Reject `Fails.`, login 401/403, unexpected HTML and invalid payloads. Validate access with a protected version request. An explicitly configured auth-bypassed server can be probed without credentials. Never retry by silently changing authentication modes.
3. GET `app/webapiVersion` and `app/version`. Parse numeric components, retaining the application version for diagnostics. `app/buildInfo` is optional. Determine capabilities from tested version ranges, available fields, safe reads and current connection or selection state. Never probe a write. Recompute on reconnect. Keep bearer-key support separate and deferred. [5.3.2 associates a session with the key](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/webapplication.cpp#L818-L842), so multiple clients sharing a key can interfere with per-session sync state.
4. Prime `sync/maindata?rid=0`. Transition to ready only after the first snapshot is committed. Never require preferences just to list torrents. Use one authentication attempt per connection attempt and POST `auth/logout` on a deliberate cookie disconnect when possible.

### Initial capability policy

These are proposed validation targets, not a shipped support promise. API versions below are from tagged `webapplication.h` files. The [official guide](https://github.com/qbittorrent/qBittorrent/wiki/WebUI-API-%28qBittorrent-5.0%29) and [versioned changelog](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/WebAPI_Changelog.md) complement the source.

| Server sample | Web API | Behavior to test |
| --- | --- | --- |
| [5.0.5](https://github.com/qbittorrent/qBittorrent/blob/release-5.0.5/src/webui/webapplication.h) and [5.1.4](https://github.com/qbittorrent/qBittorrent/blob/release-5.1.4/src/webui/webapplication.h) | 2.11.2 and 2.11.4 | Proposed 5.x floor. Legacy login text, customizable cookie name, missing optional fields, per-torrent `start` and `stop`. |
| [5.2.4](https://github.com/qbittorrent/qBittorrent/blob/release-5.2.4/src/webui/webapplication.h) | 2.15.1 | Empty login success, port-specific cookie, new add result counts and pending jobs. API 2.14 changed add and login errors. |
| [5.3.2](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/webapplication.h#L61) | 2.16.2 | Validate `server_state.session_state` and `transfer/pauseSession` or `resumeSession` separately from per-torrent commands. |
| [Development branch](https://github.com/qbittorrent/qBittorrent/blob/5bb766141be56ac2597f5457b99c6129b32514ee/src/webui/webapplication.h) | 2.17.0 | Read compatibility canary. Do not write unverified share-limit schemas or fill in omitted credential fields. |

Start with 2.11.2 through tested 2.x versions, gating each feature independently. For a newer untested 2.x version allow a validated read-only core and disable unverified writes. Refuse an unsupported major, missing core endpoint or incompatible snapshot with a diagnostic. Treat 4.x support as a separate compatibility decision with fixtures for legacy action and state names. A torrent-level 404 can mean a vanished torrent. Avoid globally disabling a capability on that evidence alone.

### Failures and reconnect

| Observation | Response |
| --- | --- |
| DNS failure, dropped connection, deadline, 5xx, rate limit | Mark stale, cancel obsolete details, back off safe reads with jitter (initially 1 s, doubling to 60 s). Honor `Retry-After`. Reset after a valid snapshot. Provide Retry and Disconnect. |
| Protected read returns 401/403 | Check a protected read once if ambiguous. Permit at most one coordinated reauthentication for plausible cookie expiry with available credentials. Stop for rejected credentials, ban, host or CSRF errors. Prompt without retry loops. |
| TLS failure, redirect, incompatible payload or proxy login page | Fail closed with a sanitized cause. Require correction for trust/configuration failures. Never send credentials to a redirected origin. |
| Timeout or lost reply after write dispatch | Mark outcome unknown, reconcile via fresh reads and show remaining uncertainty. Never replay a mutation on reconnect. |

Set both inactivity timeout and a wall-clock deadline with `QTimer`. Bound decoded response sizes, queues and outstanding requests. Stop reading an oversized reply before parsing it. Reopening a profile starts a new generation. An automatic reconnect increments the transport attempt within the same generation, negotiates fresh capabilities and restarts at `rid=0`. A stale response must fail the generation check even if its profile UUID is current again.

## Incremental synchronization

The protocol uses an acknowledgement cursor. [The server tracks sent and accepted IDs](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L520-L547) and can wrap them. Never compute the next ID or compare it numerically with the previous one.

1. Issue one main request with the last **committed** `rid`. Use a completion-driven timer, initially around 1.5 s, clamping any server refresh hint. Slow down when hidden or idle. Allow only one outstanding main request through parse and GUI acknowledgement.
2. Verify connection generation, request sequence, content shape and positive integer `rid`. Require a full response on bootstrap. A malformed response must leave the store and cursor intact. Request a clean snapshot on loss of continuity and stop repeated failures with a visible error.
3. For `full_update=true` build a replacement snapshot from empty collections. Missing collections are empty. Clear caches for absent rows and stale optional fields. On a delta, absent fields are unchanged. Merge supplied torrent, category and server-state fields. Add tags as set members. Replace each supplied tracker's membership list. Process `torrents_removed`, `categories_removed`, `tags_removed` and `trackers_removed` independently, including when there are no upserts. Reject contradictory or unusable new rows and resync. A cursor-only delta is valid.
4. Deliver one validated change set. Remove invalid selections, apply changes, update indexes and filter counts and acknowledge the new cursor only on successful application. Discard work from old generations. If the GUI falls behind, delay the next poll. Dropping an intermediate delta breaks the chain.
5. For [`sync/torrentPeers`](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/src/webui/api/synccontroller.cpp#L805-L902) keep a separate cursor for the current selection. Restart at zero when changing torrents. Never interleave multiple peer streams on one session. Fetch `torrents/properties`, `files`, `trackers`, `webseeds` or `pieceStates` only for visible tabs. Deduplicate requests, bound the detail cache and cancel on selection changes. Piece state cannot supply swarm availability.

**Example for tests.** After a full snapshot of A and B at `rid=7`, a delta at 8 reporting only A's speed preserves its name and B. A response at 9 containing only `torrents_removed=[B]` removes B. A full update at 1 with no `torrents` key empties the list. A delayed detail reply for B is ignored throughout.

## Storage, paths and command safety

| Scope | Policy |
| --- | --- |
| Desktop | Existing window layout, theme, shortcuts and local engine settings stay in their normal stores. Namespace optional per-server view state by UUID. Keep local WebUI hosting settings explicitly local. |
| Server profiles | Versioned non-secret records under a separate qBitRelay group in the local application profile. Store UUID, label, canonical URL including prefix, auth method, optional username and secret reference. Validate on load and migrate atomically. Changing origin, prefix, user or auth method invalidates credentials and connection state. |
| Secrets | Prompt by default. Offer opt-in persistence through an asynchronous secret-store adapter. The [M9 desktop](DAILY_USE.md) uses [QtKeychain](https://github.com/frankosterfeld/qtkeychain) as an optional dependency for Linux Secret Service/KWallet, Windows Credential Manager and macOS Keychain. Disable insecure fallback. Bind entries to app, local profile, server UUID and endpoint/account identity. Handle locked, missing and denied vaults with session-only use. Delete associated entries on forget or removal and report cleanup failures. Never persist cookies or log passwords, tokens, response bodies, magnets, tracker passkeys or sensitive paths. |
| Server preferences | Load `app/preferences` on demand. Retain only allowlisted non-secret keys. Compare edited fields against a fresh baseline, flag conflicts, POST only explicit changes in the `json` form field to `app/setPreferences` and read back. Omitted fields never imply defaults. Exclude credentials, WebUI binding/auth, shell hooks and shutdown from the initial editor. |

Treat server paths as opaque remote text, preserving separators, drive letters, UNC roots, case and Unicode. Use a distinct remote path value with no implicit conversion to `Path`, `QFileInfo` or a local URL. Offer text input and, when supported, server-side `app/getDirectoryContent`. Never stat, create, open, preview, reveal or execute a server path on the desktop. Escape remote strings, disable automatic external link handling and avoid client-side DNS or favicon fetches from server metadata. A local file picker is appropriate only for a deliberate local input such as a `.torrent` upload. Send its bytes via multipart, never a local path as a server destination.

**Every command** captures its target, generation, explicit deduplicated IDs, row incarnations and payload before dispatch. Gate menu, keyboard, inline editing, drag/drop, tray and context actions via the same policy. Reject empty, malformed, missing or wildcard targets at the dispatch boundary. Disable conflicting actions while pending. Reconcile results using subsequent state, with a bounded confirmation deadline. Avoid optimistic success when an operation cannot be observed.

For removal, show server name and address, count, affected names and paths. Default to keeping content. Require a separate, explicit confirmation for deleting server files, independent of local "don't ask again" preferences. Freeze the original set and revalidate it, including changed paths, before sending `torrents/delete` with explicit `hashes` and `deleteFiles`. Invalidate the prompt on a switch, loss of freshness or target change. Never serialize `all`. A disappeared row confirms removal from the list only. The API cannot prove the filesystem outcome or atomically exclude another client's edit. Report that limit. Treat relocation and auto-management changes as consequential operations too.

## Scale and observability

Use an indexed row store with stable IDs, O(1) average lookup and a compact row order. Keep formatted text out of the transport. Reserve capacity on full load. Use grouped inserts and descending removal ranges, updating affected indexes in batches. Emit role-specific `dataChanged` ranges for ordinary patches. Avoid repeated whole-model sorts or resets, coalesce filter and sort invalidation, and restore selection by key after a necessary rebuild. Derive tracker membership from main data. There must be zero detail calls solely because the list has many rows.

Measure bytes, parse/apply times, queue depth, retries, model notifications and GUI responsiveness using synthetic data and redacted counters. Keep instrumentation free of server payloads. The [scale and correctness gates](IMPLEMENTATION_PLAN.md) define the initial workloads and release checks.
