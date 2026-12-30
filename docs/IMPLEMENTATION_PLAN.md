# Implementation plan

**[M24](BETA_PREVIEW.md) is the current preview.** M15–M18 build on the [M14 desktop controls](DESKTOP_UX.md). [M13](TRANSFER_OPTIONS.md) covers magnet routing and transfer options. [M12](ORGANIZATION.md) covers folders, names, categories, tags and details. [M11](TRACKERS_AND_LIMITS.md) covers trackers, speed limits and server queueing. [M10](FILE_SELECTION.md) covers file selection before upload. [M9](DAILY_USE.md) covers sign-in, keychain integration and destinations. The [M8 record](RELEASE_QUALIFICATION.md) distinguishes the tested Linux preview from the remaining native release gates. The [M1 baseline](LOCAL_REGRESSION.md) preserves the [upstream release](UPSTREAM_ANALYSIS.md) and its history. The [M2 implementation record](LOCAL_TRANSFERS.md) covers the feed, action inventory, verification and outstanding platform checks. The [M3 connection record](REMOTE_CONNECTIONS.md) covers profiles, authentication and API negotiation. The [M4 synchronization record](REMOTE_SYNC.md) covers cursor handling, stock servers and scale measurements. The [M5 record](REMOTE_DESKTOP.md) covers read-only switching and the six detail tabs. The [M6 record](REMOTE_CONTROLS.md) covers controls, adds, connection safety and confirmation. The [M7 record](REMOTE_MANAGEMENT.md) covers reviewed file operations and server preferences. The [fork review](REMOTE_FORK_ANALYSIS.md) provides regression cases.

## Decisions for review

| Decision | Proposed default | Reason to revisit |
| --- | --- | --- |
| Source line | Preserve upstream Git ancestry from `release-5.3.2`. Track newer stable tags and test master separately. | Re-evaluate the pin if a newer supported release is available at integration. Re-run the baseline first. |
| Session lifetime | Keep one local engine running. Show one active target. Save multiple profiles. | A remote-only startup mode would need an audit of every startup service that assumes `Session::restored`. |
| Compatibility | Validate Web API 2.11.2 through 2.16.2 using the 5.x samples below. Newer untested 2.x is read-only where validated. | Add other versions only with a tested endpoint and payload matrix. |
| Credential storage | Start with session-only credentials. Evaluate optional QtKeychain before enabling "Remember". | Require a working secure provider on each supported platform where persistence is offered. |
| Shipping order | Local parity, remote read-only, bounded writes, then destructive and administrative features. | A capability may ship later if its result cannot be represented safely. |

## Milestones and dependencies

The order reflects technical dependencies. M3 and M4 can be developed independently of each other and of M2 once M1 is in place. M5 is the first point at which a remote view may be shown. Keep every intermediate revision usable locally.

### M0 · Research and unmodified baseline — Phase 1

**Evidence.** [Upstream build and dependency inventory](UPSTREAM_ANALYSIS.md), [fork history and trial merge](REMOTE_FORK_ANALYSIS.md), [proposed contracts](ARCHITECTURE.md) and [repository guidance](../AGENTS.md).

**Exit.** A pinned, unmodified native Linux desktop build links and reports its version, the upstream tests actually run, and the checkout remains clean. Document observed API behavior and clearly separate untested platforms and proposals. No implementation until review.

### M1 · Establish the source line and local regression harness

**Depends on** review of M0.

- Preserve the starter files, staged work and project history. Begin the integration line at the agreed upstream commit. Bring over project material deliberately, resolving the README and AGENTS file collisions and retaining upstream notices, contribution guidance and licenses. Record the upstream remote, tag and SHA. Avoid a squashed source dump or a history rewrite.
- Reproduce the baseline. Add native CI jobs using upstream [Linux](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/.github/workflows/ci_ubuntu.yaml), [Windows](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/.github/workflows/ci_windows.yaml) and [macOS](https://github.com/qbittorrent/qBittorrent/blob/63f379494f2a95a49a977b235e5f48f06e883877/.github/workflows/ci_macos.yaml) recipes. Use test-only profiles and isolated synthetic torrents. Capture role values, selection, filter counts, engine signals, startup, clean quit and restart.
- Give tests a disposable data root and prohibit use of a developer's real resume files. Keep fixtures offline, with no public trackers, peers or DHT required.

**Exit.** Desktop builds and tests pass on all three platforms. Linux also builds `GUI=OFF, WEBUI=ON` and `GUI=ON, WEBUI=OFF`. A stopped fixture can be added, restarted, resumed, stopped and removed while keeping content. Check legacy and SQLite resume storage independently. No branding or engine behavior changes in this milestone.

### M2 · Extract the local list and action boundaries

**Depends on** M1.

1. Characterize `TransferListModel` and `TransferListSortModel` with Qt Test before changing them. Add a desktop-only row value and local projection for name, status and progress. Compare old and new role outputs, then move the remaining columns in reviewable groups.
2. Introduce the feed and local adapter. Test startup seeding, batch notifications, rekeying, row removal and stale selections. Adapt status/category/tag/tracker filters and counts. Keep pointer resolution inside a local-only bridge during migration.
3. Inventory every action invoked by menu, context menu, keyboard, double click, drop, inline edit and tray. Route common commands by ID and explicitly gate local-only operations. Add a deterministic fake feed. Keep the target selector disabled.

**Exit.** The same native widgets support a fake feed with no live torrent pointers. `QAbstractItemModelTester` reports no invariant violations. Existing display, sort, filtering, local detail and action behavior match M1. Running local-only performs no remote requests. Test local watcher, RSS and completion hooks with harmless test doubles. No changes to the libtorrent session ownership or inbound API.

### M3 · Profiles, Qt Network and connection state

**Depends on** M1 and the agreed profile/authentication policy. See the [implementation and Linux verification record](REMOTE_CONNECTIONS.md).

- Build a versioned profile store and asynchronous secret-provider interface with an in-memory implementation. Test switching, editing, removing, migration and a locked vault. Evaluate provider support, packaging and license cost separately. Never silently persist credentials.
- Create a private Qt Network worker, scoped cookie jar, request limits, reply cleanup and typed errors. Add a loopback fake HTTP service using Qt Network with deterministic delays, disconnects, malformed payloads and an isolated TLS fixture.
- Implement form login, authenticated version reads, capability calculation, cancellation, bounded reauthentication and backoff. Preserve reverse-proxy prefixes. Keep the client independent of the built-in server target.

**Exit.** Tests cover legacy `Ok.` and `Fails.` bodies, modern 204, custom cookie names, 401/403, banned login, 429, 5xx, HTML, redirects, certificate failure, special characters, timeout and disconnect during login. No cross-profile cookies, credential leakage, infinite retries or GUI-thread blocking. A client with no secure store can still connect using a prompt.

### M4 · Synchronization and scale tests

**Depends on** M1. The [implementation and verification record](REMOTE_SYNC.md) covers generated streams and the integration with M3.

- Implement validated snapshots and patches, server-state fields, category options, tag sets, tracker membership, row identities, cursor acknowledgement and recovery. Keep parsing on a worker and send bounded batches to the GUI.
- Replay real response shapes from the [isolated baseline](UPSTREAM_ANALYSIS.md#build-and-smoke-results). Add generated streams with wraparound, cursor-only replies, lost responses, changed IDs, out-of-order completion, empty full updates, removals without additions, nulls, unknown fields and counters above 32 bits.
- Compare each incremental result to a simple full-state oracle. Measure requests, parse time, model updates, proxy sorting and memory under the scale workload below.

**Exit.** Full and incremental state agree after every accepted step. Rejected frames never advance the cursor. Only one main poll is outstanding, old generations have no effect and full resync converges after interruption. List-only loading makes zero per-torrent requests. Record performance against the stated budgets.

### M5 · Read-only desktop preview

**Depends on** M2, M3 and M4. See the [implementation and Linux verification](REMOTE_DESKTOP.md).

- Wire the selector and active binding into the existing window. Prime a candidate connection before replacing the view. Switch rows, filter counts, stats, details and command policy as one operation. Show profile, connection state and last successful refresh. Keep remote writes disabled at dispatch, including shortcuts and automatic paths.
- Add visible-selection reads for general properties, files, trackers, peers, web seeds and piece states one tab at a time. Cancel obsolete requests, isolate peer cursors and render missing features as unavailable. Do not fetch a tracker icon or open a remote path locally.
- Exercise local → A → B → local with identical torrent IDs on both servers, a local active transfer and delayed A replies. Repeat while dialogs are open, while disconnected and during quit.

**Exit.** Lists and counts converge with unmodified desktop and nox instances. Switching leaves the local session and its resume data intact. Local automation never targets the remote. Failed candidate login preserves the previous binding. Stale data is labeled and inert. The fake server observes no application mutations in read-only mode. Login and logout remain permitted.

### M6 · Non-destructive control and adding

**Depends on** M5 and per-action capability tests. See [M6 behavior and verification](REMOTE_CONTROLS.md).

- Start with explicit-ID start/stop, then queue changes, recheck, reannounce, limits, tags and file priorities. Group requests by compatible parameters and bound batch sizes. Validate file indexes against selected torrent metadata. Separate session pause from torrent stop.
- Adapt existing add controls for magnet submission and deliberate multipart upload. Keep local metadata and priority logic local. Support server-selected save paths, stopped adds, duplicates, partial failures and pending results. Avoid automatically forwarding local source URLs or deleting local input files.
- Keep a visible command result per operation. For varying server versions verify request parameters, status, body and eventual state. Label any action with consequential side effects, such as a category reassignment that moves files, and defer it to M7.

**Exit.** Every enabled action has positive, rejected, timeout and wrong-generation tests. The server sees only intended IDs. Interruption after dispatch never causes a second write. An accepted but unconfirmed add remains visible as pending or unknown. Unsupported operations are unavailable with a reason.

### M7 · Destructive actions, locations and server preferences

**Depends on** M6, the safety test matrix and a review of the affected server contracts. See [M7 behavior and verification](REMOTE_MANAGEMENT.md).

- Deliver remove-only first, then a separate delete-content option with additional confirmation. Freeze selection and profile, validate row incarnation and paths, never send `all`, and handle missing or partially processed targets. Test only with expendable files inside an isolated server data root.
- Offer server path entry and capability-gated server browsing. Validate Windows/UNC and POSIX strings from a different client OS. Explain relocation, automatic management and category side effects before dispatch.
- Introduce an allowlisted server preferences editor with conflict detection, changed-field-only writes and readback. Exclude credentials, service binding, shell hooks and server shutdown. Keep desktop and local engine settings separate.

**Exit.** Cancel, selection change, rekey, profile switch, stale data and reconnect never broaden the target set. Verify keep-content and delete-content outcomes by inspecting disposable server files independently. A client-side sentinel file at a matching path is untouched. Editing one server field changes only that field and no local preference. Simulated lost responses produce no automatic retry.

### M8 · Release qualification and upstream maintenance

**Depends on** M5 for a read-only release, or all earlier functional milestones included in a writable release.

- Rehearse a stable upstream merge and run the matrix below. Check installer, translations, native dialogs, keyboard navigation, accessibility, HiDPI, tray behavior, sleep/wake, close and shutdown. Test optional secret storage on real supported desktops, including locked and unavailable providers.
- Review dependency licenses, retain notices, prepare corresponding source and document the support matrix, security defaults and exclusions. Decide packaging identity and profile isolation before public distribution. Keep any rebranding separate from backend work.
- Run a prolonged reconnect and switching test, sanitizer builds where supported, and compare CPU, memory and model latency with M1. Keep remote features individually disableable without breaking local startup or deleting profiles.

**Exit.** All claimed OS/server combinations pass the required gates. No open wrong-target, data-loss, secret-disclosure, local-regression or shutdown defects. Every excluded capability is visibly unavailable. Record residual limitations and rollback instructions for the release.

### M9 · Daily use

**Depends on** the M3 account lifecycle, M5 session binding, M6 add commands and M7 remote paths. Keep the M8 release checks open.

- Combine sign-in and profile creation. Remember control access only on request and scope it to an account. Test an unlocked and an unavailable keychain and a build without the library.
- Route interactive torrent files through the native add dialog. Test local and remote choices, a rejected upload, duplicate detection, changed metadata, retained input files and isolated local resume.
- Use one form for server add options and one session row for activity. Exercise the stock server matrix and both local resume formats.

**Exit.** One explicit sign-in can activate controls on a supported endpoint. Remote submissions require a named destination and an explicit upload. No password reaches the profile files. See the [M9 verification record](DAILY_USE.md#verification).

### M10 · File selection before starting

**Depends on** M9 and version-specific Web API metadata support. The [M10 record](FILE_SELECTION.md) covers the implemented workflow, compatibility boundaries and test results. Verify which stock versions can accept metadata, return stable file indices and apply priorities before starting. Check private torrents, v1, v2, hybrid metadata, cache expiry, duplicate torrents, selection changes and disconnects between requests. Never start automatically following an uncertain response. Preserve the stopped-first route on older servers.

**Exit.** A user can choose files before payload transfer on each claimed server version. Test that the server acknowledges the intended priorities for the intended torrent, and that failures leave the torrent stopped or absent.

### M11 · Tracker management, speed limits and queueing

**Depends on** M5 selection and detail reads, M6 control consent and command dispatch, M7 preflight checks and preference patches, and M8 launch overrides.

- Review download and upload limits for up to 100 selected torrents. Show mixed values without silently applying zero. Refuse stale batches and verify the resulting rates through sync.
- Add, replace or remove one tracker for one selected torrent. Preserve host-only display, protect discovery rows and validate both versions of the edit API. Treat uncertain replies as unconfirmed.
- Extend the server settings allowlist with bandwidth options, queue limits and slow-torrent thresholds. Test strict JSON types, missing values, conflicts and local isolation.

**Exit.** Stock servers retain the expected tracker set, rate and preference values. A stale selection or changed baseline prevents dispatch. Lost replies never cause a second write. See [M11 verification](TRACKERS_AND_LIMITS.md#verification).

### M12 · Folder selection, names, categories, tags and torrent properties

**Depends on** M4 acknowledged sync, M5 detail reads, M6 commands, M7 reviews and server paths, M8 feature switches and M10 ordered file selection.

- Share one Qt tree model between remote upload and Files. Keep the original API order, deduplicate overlapping selections and update progress without rebuilding unchanged paths. Test filtering, partial folders, missing indexes and 20,000 upload files.
- Review one display name against the current server record. Create category and tag definitions. Prevent changes to occupied categories, parent categories or used tags. Recheck membership and existing settings before dispatch.
- Show a fixed set of torrent properties with native units. Keep local sessions, profiles and filesystem operations unchanged.

**Exit.** Confirm the new commands on all four supported Web API versions and verify a remote upload against the server's stored priorities. A stale review, a changed definition or a new assignment blocks the affected write. Verify cancellation, response loss and local isolation. See [M12 verification](ORGANIZATION.md#verification).

### M13 · Magnet destinations and transfer options

Build on M9's destination picker, the M6 add command and the reviewed writes introduced in M7.

- Route direct magnet links and bare hashes through the interactive picker. Require an explicit action to fetch local metadata. Keep automation local. Accept one pasted magnet or hash in a writable remote list and review before submission.
- Change force start and piece ordering for one selected torrent. Read the relevant flag from sync and verify it against a fresh server record before dispatch. Confirm from a later sync. Disable unavailable settings.
- Exercise cancellation, server switching, missing flags, conflicting updates, response loss and both directions on each supported API.

**Exit.** A server-bound magnet creates no local torrent. Local preview is optional and cancelable. A pasted link requires confirmation. No stale or incomplete review writes to the server. No uncertain request is replayed. See [M13 verification](TRANSFER_OPTIONS.md#verification).

### M14 · Consistent desktop controls

Use the M9–M13 add and management commands. Keep local settings and active server state separate.

- Put the file tree beside the settings for remote uploads. Use the same Start torrent wording, tag picker and file controls as Local. Preserve the stopped default and the selective upload lock.
- Let users drop or paste one item to open a review. Make folder selection reversible until confirmation. Move server preferences to the settings gear and group torrent details like Local.
- Exercise narrow windows, keyboard access, explicit destinations, read-only and disconnected sessions, stale results, cancellation and server-to-local switching.

**Exit.** An add requires explicit confirmation. Custom selections stay stopped and retain their original file order. Canceling a folder choice preserves the previous path. Local tools return when the user selects Local. See [desktop verification](DESKTOP_UX.md#verification).

### M15 · Preferences and add defaults

Use the M7 settings allowlist and M14 native form. Show supported server settings, including defaults for new transfers, connection limits and discovery. Keep path history isolated by account and opt in to persistence. Avoid modifying live save locations indirectly.

**Exit.** Check [server preferences](SERVER_PREFERENCES.md) against stock servers. Reject a stale edit. Preserve typed values while hints arrive and clear remembered folders on account changes.

### M16 · Batch destinations and transfer options

Use the M9 and M13 destination picker rules and M10 metadata checks. Review up to 100 inputs at once. Serialize submissions, track results per entry and change only the torrents that need a selected option.

**Exit.** [Batch tests](BATCH_ADDS.md) cover duplicates, invalid input, cancellation and uncertain writes. Verify mixed options with fresh reads and unchanged local automation. No queued submission survives a disconnect.

### M17 · Remote content management

Extend the M12 file tree and M7 reviewed commands with availability, piece ranges and [file and folder renaming](CONTENT_MANAGEMENT.md). Distinguish renames on disk from changing the display name.

**Exit.** Exercise changing selections, collisions, stale paths and ambiguous replies. Match every indexed path and size on readback. Verify the resulting file names and bytes with disposable stock servers.

### M18 · Foreground recovery and large lists

Use the M4 acknowledgement path to expire old snapshots, refresh on return, reduce background reads and suppress redundant row updates. Keep the one-poll limit and invalidate reviews on recovery.

**Exit.** Exercise delayed reads, stale commands, repeated refresh, reconnection, background transitions, incremental frames, large sorted lists and session replacement. Record [scale results](BETA_PREVIEW.md#linux-verification) separately from long-duration qualification.

### M19 · Stable base and beta qualification

Check the latest stable ancestry before integrating upstream changes. Run all configurations and the stock matrix. Smoke-test the packaged binaries, create checksums and verify the corresponding source. Follow the [preview checklist](BETA_PREVIEW.md) and [release gates](RELEASE_QUALIFICATION.md#release-decision).

**Exit.** Publish preview evidence and outstanding checks with the exact source. Promote binaries only after clean native CI, installed client checks, signing and dependency review. Keep the last working package available for rollback.

### M20 · Find and inspect server torrents

Use the shared transfer list, filter input and detail reader from M2, M5 and M14. Add field selection, keyboard navigation to Files and a Copy menu that works without control permissions. Keep one server column layout separate from Local. Preserve the [preview gates](BETA_PREVIEW.md#before-wider-distribution).

**Exit.** Check [server list navigation](BETA_PREVIEW.md#find-and-inspect-torrents) on a fresh profile and across server switches. Exercise the clipboard with missing values and changed selections. Verify that only tracker hosts are searchable, that viewing files never opens a local path and that the server receives only reads while browsing. Repeat the two macOS timing failures under load and check native CI separately.

### M21 · Verify native packages

Run the installed Windows desktop and the macOS bundle copied from its disk image. Check read-only access and one stopped upload of test data with explicit controls. On each OS, repeat against stock qBittorrent 5.0.5 and 5.3.2 and check the available password storage. Verify a Windows reinstall and uninstall preserve an unrelated file.

**Exit.** Record native package job results and on-device launch, sign-in and switching results before claiming support. A local Linux smoke test also covers the installation test's stopped upload.

### M22 · Review the server destination

Keep the server and folder in view while the add options scroll. Tell the user when category rules or automatic management determine the folder. Show when the server does not report queueing or has it turned off. Reuse the same form for file-manager opens, magnets and batches.

**Exit.** Exercise explicit manual paths, inherited settings, canceled folder selection and late settings replies. Verify local and remote routing on an interactive file open.

### M23 · Recover through a reverse proxy

Use the oldest and newest stock test servers behind a TLS reverse proxy. Drop a successful upload reply and restart the proxy. Use the existing History menu for uncertain outcomes and show when the stale snapshot was last updated.

**Exit.** Observe a fresh full snapshot after reconnect. Confirm the dropped write reached the server once, controls stay off after recovery and TLS verification remains active. Run separate physical sleep, wake and network-change checks before public distribution.

### M24 · Prepare the release candidate

Exercise upgrade and rollback with a closed preview profile, archive the corresponding source, and verify checksums and dependency notices. Retain the previous package. Complete the [release gates](BETA_PREVIEW.md#before-wider-distribution) before publishing signed packages.

**Exit.** Package one verified preview and record outstanding platform, signing and dependency source checks. Release publicly once those checks pass.

### M25 · Qualify the native packages

Start with one macOS GUI job and verify the app copied from its disk image. Run the full native matrix after that smoke test. Use pinned official qBittorrent 5.0.5 and 5.3.2 binaries for the stock server probes. Check the installed desktop on each supported platform, including sign-in and sleep and wake.

**Exit.** Record package, stock server and installed client results on all claimed platforms. A canceled or skipped job leaves that configuration unverified.

### M26 · Package and update the stable release

Complete the source and license inventory for every shipped dependency. Sign the installers, notarize the macOS image, and keep the previous package available for rollback. Exercise the [AppImageLauncher replacement and GitHub update flows](APPIMAGE_UPDATES.md) with the signed release pair.

**Exit.** Verify the signed assets and checksums, upgrade on each claimed platform, and confirm one active launcher entry after updating the integrated AppImage. Publish only after the [release checks](BETA_PREVIEW.md#before-wider-distribution) pass.

## Test matrix and proposed performance gates

| Layer | Required coverage |
| --- | --- |
| Deterministic unit tests | Qt Test, `QSignalSpy`, model tester, fake clock and seeded patch sequences. Check cursor commits, role parity, lifetime, capability masks, exact form encoding and error classification. |
| Transport integration | Fake Qt HTTP(S) server with latency, expiry, malformed/truncated/oversized data, redirects, proxy prefix, cancellation, server restart and response loss after applying a command. Verify headers, request counts and redacted logs. |
| Stock server integration | On Linux test 5.0.5, 5.1.4, 5.2.4 and 5.3.2 nox in isolated environments. Include WebUI-enabled desktop 5.3.2. Run the oldest and newest supported API cases from Windows and macOS clients too. Use master as a compatibility warning, never as the only oracle. |
| Local regression | Native desktop on Linux, Windows and macOS, with WebUI on and off as applicable. Preserve nox compilation and upstream tests. Exercise supported libtorrent 1.2 and 2.0 lines where the upstream matrix allows. Test profile migrations with copies of generated data. |
| Safety and lifetime | Same hash on distinct servers, edited profile during login, delayed detail after removal/re-add, cancel before dispatch, unknown outcome after dispatch, local IPC during remote use, drops, shortcuts, automated local events and shutdown with work outstanding. |

**Provisional budgets for M4–M8.** These are review targets, not measurements from Phase 1. Use a fixed release build and document machine, Qt version, display backend and fixture seed. Run with a visible sorted table, a category filter and 10,000 synthetic rows. Apply 100 changed rows per second for 10 minutes, then a 5,000-row burst, removals and a full resync. Repeat with a slow network and a 50,000-row stress fixture.

- At 10,000 rows, target first usable list within 2 seconds after the full response arrives. Target p95 GUI batch processing under 16 ms for ordinary patches and p95 input-to-event delay under 50 ms. Report full-load and burst stalls separately.
- Count at most one main poll in flight and initially at most four concurrent detail reads. Expect no full model resets for ordinary deltas and no detail fan-out proportional to total rows.
- Measure peak and steady memory, CPU and outstanding QObject/reply counts. After 100 switches and a 30-minute failure/recovery run, verify bounded caches and no accumulating live replies, workers or retired model objects. Compare local steady-state costs with M1 on the same host. Investigate regressions before enabling the affected feature.

## Risk controls and rollback

| Risk | Early signal | Containment |
| --- | --- | --- |
| A hidden local action targets the wrong machine | Fake server sees a write during read-only tests | Fail closed at dispatch. Disable the capability until every entry point is covered. |
| Local engine behavior changes during extraction | Changed signal trace, resume data or sort output | Revert the small adapter change and keep the original local path. No storage migration for the backend. |
| API or authentication drift | Unexpected status, fields or cookie behavior | Reject invalid frames, stop authentication loops, downgrade to tested reads and add a versioned fixture. |
| Server or desktop overload | Poll overlap, backlog, repeated full updates, growing object count | Apply backpressure, bound details, slow polling, profile decode and batch notifications. |
| Upstream merge cost | Growing changes in application lifecycle, session headers or copied forms | Keep integration points narrow. Recheck the GUI inventory and replay the local and protocol suites at each stable update. |

**Next review.** Complete the [remaining M8 checks](RELEASE_QUALIFICATION.md#release-decision) before signing a release. Keep unverified Web API versions read-only.
