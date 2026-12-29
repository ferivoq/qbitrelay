# M3 remote connections

The desktop can now build and test an outbound qBittorrent Web API client. The application still starts locally and opens no remote connection. Only the test harness constructs a client at M3. [M4](REMOTE_SYNC.md) adds main-data synchronization and extends the real-server checks. The [M5 selector](REMOTE_DESKTOP.md) starts a connection when the user chooses a server.

## Ownership and use

The [desktop library](../src/desktop/CMakeLists.txt) builds under `GUI` with Qt Core and Network. The inbound WebUI, libtorrent session and headless executable remain independent of it. The [connection interface](../src/desktop/connection.h) exposes values to the caller. A private worker creates and uses its [network manager](https://doc.qt.io/qt-6/qnetworkaccessmanager.html) on a dedicated Qt event loop.

1. Own a secret provider, a [profile store](../src/desktop/profiles.h) and a connection, in that lifetime order. Pass the current local profile's configuration directory to the store. Require `load()` to succeed before editing or connecting. Handle local file errors separately from server errors.
2. Connect `changed` to a receiver on the caller's event loop. Call `open(id)` for an explicit target. For password profiles, `PasswordRequired` distinguishes missing, locked and denied secrets. A future dialog can supply a password through `open(id, password)` or cancel with `close()`. Supplying a password never opts into storage.
3. Treat `Negotiated` as successful authentication or anonymous access plus two version reads. The server has supplied no torrent list yet. `refresh()` repeats the probes on an established session. No background polling runs at M3.
4. Switching or closing immediately invalidates the caller's generation. A fresh attempt gets its own manager and cookie jar. A deliberate close attempts logout for an idle password session with a one-second limit. Switching can cancel this request. At application exit, request `shutdown()` and handle `drained` asynchronously before ending the event loop.

## Profiles and credentials

[ProfileStore](../src/desktop/profiles.cpp) uses `qBitRelay/servers.json` under the supplied directory, separate from local preferences and the server's own settings. The file contains a schema version and up to 256 profiles in 1 MiB. Version 2 records contain `id`, `label`, `url`, `username`, `authentication` and `allowInsecureHttp`. Version 1 lacks the final two fields and migrates to password authentication with insecure HTTP disabled. Validate the entire file before atomic replacement with `QSaveFile`. A failed load prevents edits. Future versions, unknown fields, duplicate IDs and invalid endpoints fail validation.

- Prefer HTTPS. A numeric loopback address permits HTTP for tests. Other HTTP endpoints require explicit per-profile opt-in. The future editor must warn that credentials and cookies can be intercepted. Passwords on HTTP require manual entry on each open.
- Preserve reverse-proxy prefixes and normalize the trailing slash. Reject URL credentials, queries, fragments, ambiguous separators and traversal. Keep secrets out of the URL and profile label.
- A label edit preserves the account. Changing the endpoint, username, authentication or HTTP policy invalidates the old connection and forgets its secret. Removal and explicit forget also invalidate it. Each provider must scope secrets to one local profile.
- `MemorySecrets` offers opt-in, process-only reuse for HTTPS password profiles. It matches the UUID and account. A connection retains its supplied password in memory for bounded reauthentication. The asynchronous lookup callback runs on the receiver's event loop and expires with its context. Cookies, passwords and response bodies stay out of profile files and status events.

### Persistent storage decision

Defer persistent passwords. [QtKeychain](https://github.com/frankosterfeld/qtkeychain) offers a modified BSD-licensed Qt integration for Linux Secret Service or KWallet, Windows Credential Store and macOS Keychain. Adoption would add a library to package and license notices to preserve. Linux packaging needs backend availability checks, Windows needs deployment tests, and macOS needs signed builds with stable keychain access.

Before offering persistence, disable insecure fallback, scope entries to the local profile and remote account, and extend the provider to report asynchronous write and deletion failures. Test locked, unavailable and denied stores, account changes, removal and upgrades on each platform. Keep one-time entry available even when the store fails.

## Protocol and recovery

The [worker](../src/desktop/connection.cpp) resolves relative routes under the configured prefix. It verifies TLS peers, rejects [redirects](https://doc.qt.io/qt-6/qnetworkrequest.html#RedirectPolicy-enum), sends a matching Origin and bounds each negotiation body to 4 KiB. Both inactivity and total request time default to ten seconds.

| Step | Acceptance or recovery rule |
| --- | --- |
| Password login | POST UTF-8 form data to `api/v2/auth/login`. Accept `200 Ok.` or empty 204 provisionally. Require a cookie applicable to the protected probe, whatever its name. Reject `Fails.`, HTML and malformed responses. |
| Anonymous profile | Skip login only when explicitly configured. A failed password attempt never changes the authentication mode. |
| Protected probes | GET `api/v2/app/webapiVersion` followed by `api/v2/app/version`. Validate both. Require API major 2 and a minimum of 2.11.2. Only 2.16.2 advertises the session-state capability at M3. Newer 2.x versions allow the basic read probe and carry a warning flag. |
| Expired cookie | A protected 401 or empty 403 permits one fresh login before successful negotiation. A second rejection, nonempty 403 or rejected login stops the attempt. |
| Temporary failure | Retry eligible reads, explicit rate limits and connection failures known to precede login dispatch. Default to four retries with exponential delay starting at one second, jitter and a 60-second ceiling. Respect `Retry-After` on 429 and server errors. Stop if the delay exceeds the ceiling. |
| Uncertain login | Stop on a lost login response, timeout or login server error. A session may already exist. Never automatically replay this POST after an uncertain result. |

[M4](REMOTE_SYNC.md#consumer-contract) reuses the negotiated worker and cookie jar. Associate every result with the profile, generation and attempt. Start with one `sync/maindata?rid=0` request, validate the full response, and acknowledge the cursor only after applying it. Discard old results after a switch or reconnect. Give synchronization its own response and memory budgets. The small negotiation limit would reject ordinary torrent lists.

## Linux verification

On 2026-12-29, implementation `84a60d807` and tests `2e81b5338` ran on Ubuntu 26.04.1 x86-64 with the [M1 toolchain](LOCAL_REGRESSION.md). Each test ran in a disposable environment restricted to loopback.

| Configuration | Passed CTest entries | Real server negotiation |
| --- | --- | --- |
| Desktop with WebUI | 25/25 | Passed |
| Desktop with assertions and warnings as errors | 25/25 | Passed |
| Desktop without WebUI | 25/25 | Passed |
| Headless with WebUI | 24/24 | Provides the server binary |

The [connection suite](../test/testremoteconnection.cpp) passed five consecutive runs in the assertion build. Its [loopback fixture](../test/remotehttpserver.h) covers encoding, custom cookies, prefixes, switching, delays, disconnects, invalid replies, rejection of an untrusted TLS certificate, retries and shutdown. Tests also cover profile migration, invalidation and unavailable secrets. The Linux integration case starts the freshly built `qbittorrent-nox` in a temporary profile, uses its temporary password in memory and verifies application v5.3.2 and API 2.16.2. With the server path supplied, Qt Test reported 30 passes and zero skips. Omitting the variable skips that case.

Use the [baseline configurations](LOCAL_REGRESSION.md#linux-reproduction), [assertion configuration](LOCAL_TRANSFERS.md#local-build-record) and [isolation function](LOCAL_REGRESSION.md#additional-network-isolation) before running these commands from the repository root.

```sh
set -eu
out="$HOME/Code/qbitrelay-build"
for name in nox desktop-asserts desktop-no-webui desktop; do
    b="$out/$name"
    cmake --build "$b" --parallel 3
    run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
        ctest --test-dir "$b/test" --output-on-failure --no-tests=error
done
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
    ctest --test-dir "$out/desktop-asserts/test" -L '^remote-connection$' \
        --repeat until-fail:5 --output-on-failure --no-tests=error
```

Windows, macOS, interactive desktop use, trusted HTTPS through a real reverse proxy and other server releases remain unverified at this revision. Legacy and newer API cases use synthetic responses.
