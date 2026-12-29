# Working on qBitRelay

qBitRelay extends the native C++/Qt qBittorrent desktop client. Preserve local BitTorrent behavior and compatibility with unmodified qBittorrent and qbittorrent-nox servers. Support Linux, Windows and macOS.

## Current state

Phase 1 is research and build verification. This checkout began with a README and icon. The reference sources and build products live outside it. The proposed architecture is awaiting review. No upstream import, remote implementation, deployment or rebranding is part of Phase 1.

Read the relevant documents before changing the project.

- [Upstream analysis and reproducible baseline](docs/UPSTREAM_ANALYSIS.md)
- [Remote fork review](docs/REMOTE_FORK_ANALYSIS.md)
- [Desktop architecture and safety rules](docs/ARCHITECTURE.md)
- [Milestones, dependencies and acceptance tests](docs/IMPLEMENTATION_PLAN.md)

The first integration should preserve upstream history, the project's existing work and both sets of contributor guidance. Resolve the root README and AGENTS file collisions deliberately. Keep the upstream remote separate from the project's publishing remote. Never overwrite staged files or rewrite history as part of initialization.

## Engineering rules

- Follow the upstream [coding guidelines](https://github.com/qbittorrent/qBittorrent/blob/release-5.3.2/CODING_GUIDELINES.md), local file conventions, EditorConfig and build flags. Use C++20, Qt Widgets, typed signals, receiver contexts, explicit ownership and the existing translation system. Leave generated files and translation catalogs to their normal tooling.
- Keep patches small and reviewable. Separate upstream merges, functional changes, renames and formatting. Avoid new dependencies unless their cost and cross-platform packaging are justified. No Electron, embedded WebViews, forked copies of whole dialogs or custom server extensions.
- Keep `BitTorrent::Session` and its lifecycle local. Use the desktop binding for user-selected targets. Never pass live torrent pointers through asynchronous boundaries. Keep local automation, IPC, inbound WebUI, resume storage, completion hooks and power decisions isolated from remote selections.
- Keep models on the GUI thread. Never block it on networking or secret storage. Respect QObject thread affinity. Bound work, cancel obsolete requests and reject old connection or selection generations. Test removal-only sync, empty full updates and identical IDs on different servers.
- Scope all writes to explicit targets and check capabilities at dispatch. Never replay a mutation with an uncertain result. Default to keeping content. Require separate confirmation to delete server files. Do not interpret remote paths as local files.
- Keep credentials in memory or an approved OS secret store. Never put secrets, cookies, tracker passkeys, private payloads or real profiles into settings, diagnostics, commits or fixtures. Preserve TLS and server security checks.

## Build and verification

Until the source integration, run the [baseline instructions](docs/UPSTREAM_ANALYSIS.md#reproduction-on-a-fresh-ubuntu-build-host) in a separate checkout. After integration, run from the source root using a dedicated build directory. For example, on Linux with the development packages installed, use the following commands.

```sh
cmake -S . -B ../build-qbitrelay -G Ninja -DCMAKE_BUILD_TYPE=Release -DGUI=ON -DWEBUI=ON -DTESTING=ON
cmake --build ../build-qbitrelay --parallel 4
env -u DISPLAY QT_QPA_PLATFORM=offscreen ctest --test-dir ../build-qbitrelay/test --output-on-failure --no-tests=error
```

Verify the test count. Adjust parallelism for available memory and use the test location from the actual upstream revision. Run focused Qt tests for changed behavior, then the relevant [platform and protocol matrix](docs/IMPLEMENTATION_PLAN.md#test-matrix-and-proposed-performance-gates). Use isolated temporary profiles, loopback test servers and synthetic data. Never exercise destructive actions against user data. Report exact commands, outcomes and untested configurations.

## Contribution and operations

Preserve copyright notices, AUTHORS, COPYING, both GPL texts, the OpenSSL exception and third-party attributions. Record provenance for reused work. Follow [upstream contribution guidance](https://github.com/qbittorrent/qBittorrent/blob/release-5.3.2/AGENTS.md) when working with that project. Leave upstream issue and pull request submission to a human contributor.

Stay local for development and tests. The user's VPS rules require explicit task-specific permission before any VPS, SSH or SFTP access, including read-only checks, aliases, scripts and delegated work. Identify the project or path, account and intended actions first. Wait for clear approval of that scope, then read the applicable local operations guide before connecting. Read, upload, deploy and restart permissions are distinct. Never bypass these rules, carry approval into another task or put credentials in chat or logs. Close sessions when done.
