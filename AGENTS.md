# Working on qBitRelay

qBitRelay extends the native C++/Qt qBittorrent desktop client. Preserve local BitTorrent behavior and compatibility with unmodified qBittorrent and qbittorrent-nox servers. Support Linux, Windows and macOS.

## Current state

M1 integrates the complete history of qBittorrent `release-5.3.2` and establishes the local regression baseline. M2 routes the desktop list, filters and common commands through a local transfer feed. M3 adds the desktop profile store and asynchronous Web API negotiation. M4 adds acknowledged main-data synchronization, a batch removal path and scale tests. M5 introduces the native read-only selector and visible-selection detail reads. M6 adds opt-in controls for selected torrents and explicit adds. M7 adds reviewed removals, location, category and automatic management changes, server folder browsing and four server rate limits. M8 adds launch overrides, platform packaging and release checks. M9 combines setup and login, supports optional QtKeychain storage, remembers explicit control consent per account and adds a destination picker for interactive torrent files. M10 adds selective stopped uploads on verified metadata APIs with file priority readback. M11 adds reviewed torrent speed limits, single-torrent tracker management and a server queue editor. M12 shares a remote folder tree between uploads and Files, adds reviewed display names, server category and tag management, and expands General. M13 adds a destination picker for direct magnets, remote list paste and transfer options on one torrent. M14 aligns the native add forms, file and tag selection, server folder browsing, toolbar and General tab. M15 adds server preferences and per-account folder history. M16 adds batch destinations, sequential uploads and multi-selection transfer options. M17 adds reviewed content renames. M18 handles stale snapshots and background polling. M19 checks the stable base and packaged builds. M20 adds server column filters, direct navigation to Files, copy actions and a separate server column layout. M21 broadens the native package probe. M22 keeps the server folder visible during add review. M23 exercises TLS proxy loss and recovery. M24 verifies a Linux preview upgrade and rollback. Cancel pending batches on disconnect. Keep file layouts indexed and require fresh validation before renaming content. Keep Start torrent off by default for server adds. Defer local peer discovery in the picker until the user requests it or adds locally. Keep the release in preview until the remaining native checks pass. Start on Local. Preserve read-only defaults, per-action checks, fresh server reads before management and rate changes and the ban on automatic replay.

Read the relevant documents before changing the project.

* [M24 preview, server workflows and release checks](docs/BETA_PREVIEW.md)
* [M17 file and folder renames](docs/CONTENT_MANAGEMENT.md)
* [M16 batch adds](docs/BATCH_ADDS.md)
* [M15 server preferences](docs/SERVER_PREFERENCES.md)
* [M14 desktop controls, folders and add dialog](docs/DESKTOP_UX.md)
* [M13 magnet destinations and transfer options](docs/TRANSFER_OPTIONS.md)
* [M12 remote file tree, torrent names, categories, tags and details](docs/ORGANIZATION.md)
* [M11 tracker management, speed limits and server queueing](docs/TRACKERS_AND_LIMITS.md)
* [M10 file selection and verification](docs/FILE_SELECTION.md)
* [M9 daily use, keychain isolation and upload routing](docs/DAILY_USE.md)
* [M8 release qualification, rollback and outstanding checks](docs/RELEASE_QUALIFICATION.md)
* [M7 server management and safety tests](docs/REMOTE_MANAGEMENT.md)
* [M6 remote control policy, results and tests](docs/REMOTE_CONTROLS.md)
* [M5 desktop switching, details and tests](docs/REMOTE_DESKTOP.md)
* [M4 synchronization contract and verification](docs/REMOTE_SYNC.md)
* [M3 connection policy, ownership and tests](docs/REMOTE_CONNECTIONS.md)
* [M2 transfer feed, action inventory and tests](docs/LOCAL_TRANSFERS.md)
* [Local regression harness and verification record](docs/LOCAL_REGRESSION.md)
* [Upstream analysis and reproducible baseline](docs/UPSTREAM_ANALYSIS.md)
* [Remote fork review](docs/REMOTE_FORK_ANALYSIS.md)
* [Desktop architecture and safety rules](docs/ARCHITECTURE.md)
* [Milestones, dependencies and acceptance tests](docs/IMPLEMENTATION_PLAN.md)

The Linux GUI target produces `qbitrelay`. Preserve the [desktop identity and profile layout](docs/REMOTE_DESKTOP.md#desktop-identity-and-profiles), including existing custom profiles.

Keep the upstream remote separate from the project publishing remote. Preserve both sets of contributor guidance and upstream notices when merging new releases. Never overwrite staged files or rewrite history as part of an update.

## Engineering rules

* Follow the upstream [coding guidelines](https://github.com/qbittorrent/qBittorrent/blob/release-5.3.2/CODING_GUIDELINES.md), local file conventions, EditorConfig and build flags. Use C++20, Qt Widgets, typed signals, receiver contexts, explicit ownership and the existing translation system. Leave generated files and translation catalogs to their normal tooling.
* Keep patches small and reviewable. Separate upstream merges, functional changes, renames and formatting. Avoid new dependencies unless their cost and cross-platform packaging are justified. No Electron, embedded WebViews, forked copies of whole dialogs or custom server extensions.
* Keep `BitTorrent::Session` and its lifecycle local. Use the desktop binding for user-selected targets. Never pass live torrent pointers through asynchronous boundaries. Keep local automation, silent IPC adds, inbound WebUI, resume storage, completion hooks and power decisions isolated from remote selections. Interactive file and magnet opens require an explicit destination choice before any remote submission.
* Keep models on the GUI thread. Never block it on networking or secret storage. Respect QObject thread affinity. Bound work, cancel obsolete requests and reject old connection or selection generations. Test removal-only sync, empty full updates and identical IDs on different servers.
* Scope all writes to explicit targets and check capabilities at dispatch. Never replay a mutation with an uncertain result. Default to keeping content. Require separate confirmation to delete server files. Do not interpret remote paths as local files. Preserve API file order through grouping and filtering. Limit category path edits and deletion to empty leaves, and tag deletion to unused tags.
* Keep credentials in memory or an approved OS secret store. Never put secrets, cookies, tracker passkeys, private payloads or real profiles into settings, diagnostics, commits or fixtures. Preserve TLS and server security checks.

## Build and verification

Run from the source root using a dedicated build directory. See the [baseline instructions](docs/UPSTREAM_ANALYSIS.md#reproduction-on-a-fresh-ubuntu-build-host) for the development packages.

```sh
cmake -S . -B ../build-qbitrelay -G Ninja -DCMAKE_BUILD_TYPE=Release -DGUI=ON -DWEBUI=ON -DTESTING=ON
cmake --build ../build-qbitrelay --parallel 4
env -u DISPLAY QT_QPA_PLATFORM=offscreen ctest --test-dir ../build-qbitrelay/test --output-on-failure --no-tests=error
```

Expect 27 CTest entries on desktop and 24 on headless builds. Run `-L '^remote-(connection|sync)$'` with the [isolated server fixture](docs/REMOTE_SYNC.md#reproduction-on-linux) for authentication and sync checks. Run the local suite alone with `ctest --test-dir ../build-qbitrelay/test -L local-session --output-on-failure --no-tests=error`. CTest locates the actual application for the Linux restart test. Adjust parallelism for available memory and use the test location from the actual upstream revision. Run focused Qt tests for changed behavior, then the relevant [platform and protocol matrix](docs/IMPLEMENTATION_PLAN.md#test-matrix-and-proposed-performance-gates). Use isolated temporary profiles, loopback test servers and synthetic data. Never exercise destructive actions against user data. Report exact commands, outcomes and untested configurations.

## Contribution and operations

Preserve copyright notices, AUTHORS, COPYING, both GPL texts, the OpenSSL exception and third-party attributions. Record provenance for reused work. Follow [upstream contribution guidance](https://github.com/qbittorrent/qBittorrent/blob/release-5.3.2/AGENTS.md) when working with that project. Leave upstream issue and pull request submission to a human contributor.

Stay local for development and tests. The user's VPS rules require explicit task-specific permission before any VPS, SSH or SFTP access, including read-only checks, aliases, scripts and delegated work. Identify the project or path, account and intended actions first. Wait for clear approval of that scope, then read the applicable local operations guide before connecting. Read, upload, deploy and restart permissions are distinct. Never bypass these rules, carry approval into another task or put credentials in chat or logs. Close sessions when done.

---

The following guidance comes from the upstream qBittorrent project.

## Policy and Guidelines for AI Operations

### Project Background

Read [README.md] first if you need a project overview. \
For BitTorrent protocol, consult [Wikipedia article] for a high-level overview and [bittorrent.org] for protocol specification.

[bittorrent.org]: https://www.bittorrent.org/beps/bep_0000.html
[README.md]: README.md
[Wikipedia article]: https://en.wikipedia.org/wiki/BitTorrent

### Communication

Use clear, appropriate English for non-native readers.

### Code Review Guidelines

* Respect project configuration. Avoid reading excluded files unless it is strictly necessary to complete the
  task. Do not review or suggest changes for files/directories excluded in:
  * .editorconfig
  * .gitignore
  * .pre-commit-config.yaml

* Prioritize review metrics in this order:
  * Correctness
    * Logic errors and edge cases
    * Memory leaks and unsafe memory access
    * Security vulnerabilities
    * API misuse
    * Incorrect error handling
  * Performance
  * Coding style
    * Follow the rules defined in [CODING_GUIDELINES.md]
    * Prefer idiomatic expressions
    * Check for English grammar issues

* For each issue found, explain impact clearly and provide concrete, actionable fixes.

[CODING_GUIDELINES.md]: CODING_GUIDELINES.md

### Contribution Policy

This project strongly discourages issue reports and pull requests authored or submitted by AI agents. \
All issue reports and pull requests should be created and submitted by a human contributor. \
Do not create/submit issues, pull requests or any engagement to the community on behalf of the user. \
AI may be used for assistance, but a human must review, take responsibility for, and submit the final changes.

### Document Purpose

This document provides policy and guidelines for AI operations. \
Do not expect this file to contain detailed instructions for compilation and testing.
