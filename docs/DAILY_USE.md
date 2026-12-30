# M9 · Sign-in and torrent destinations

See [M14](DESKTOP_UX.md) for the current add form and shortcuts. This record describes M9. [M10](FILE_SELECTION.md) adds file selection before upload on supported servers. The [release checks](RELEASE_QUALIFICATION.md#release-decision) still apply. The Linux AppImage uses the same explicit profile as previews M5 through M8. Quit the old instance before opening this one.

## Sign in once

1. From **Local**, choose **Add server…** (under **Servers…** if you have saved profiles). Enter a name, the Web UI base URL with any proxy prefix, username and password. Use **Connect without a password** only for servers that already allow it.
2. Choose **Ask every time** (the default), **Remember until I quit** or **Save in system keychain**. The last choice requires a build with QtKeychain and a working OS keyring. For HTTP, read the warning and check **Allow unencrypted HTTP to this host** before choosing how to remember the password. Prefer HTTPS. A keychain protects the saved copy, while HTTP sends credentials and transfer data over the network without encryption.
3. For a server you manage regularly, check **Enable controls when I connect to this server**. Choose **Save & connect** in the editor. You can also enable controls when entering a password. Existing profiles keep the read-only default. The checkbox in the session bar enables temporary access. Turning it off also clears the stored choice.
4. To update a profile, return to **Local** and open its submenu under **Servers…**. **Edit…** allows saving profile changes without connecting. To replace a password, enter a new one and connect successfully. To clear just the password, set **Remember** to **Ask every time**, leave the password blank and choose **Save only**. **Forget password and control preference** clears both choices.

M19.2 applies these choices in both the editor and the connection prompt. Even a numeric loopback address needs explicit HTTP consent for password reuse. Editing the URL clears HTTP consent. To change to a different storage method, enter the password and choose **Save & connect**. Passwords are remembered after successful login and API negotiation.

The app starts on Local. An explicit connection can apply the saved controls choice once the supported API and initial snapshot are ready. Losing the connection revokes the grant. Background reconnection does not enable writes again. A new explicit connection can restore the preference. The [launch overrides](RELEASE_QUALIFICATION.md#feature-rollback) and per-command checks still take precedence.

## Open a torrent file

With at least one saved server and the interactive add dialog enabled, open a local `.torrent` from the file manager. The **Add to** picker starts on **Local**. Selecting a server connects the desktop to that session, or reuses the active session. It does not submit the torrent. If controls are off, enable them for this session in the dialog. Confirm the named target and click **Add to server**.

- Switching back to Local restores the local form. Selecting a server protects the original file even when local auto-delete is set to Always. Canceling an upload leaves a completed server connection open.
- The server gets the torrent metadata, including any private tracker data it contains. The client sends a generic filename. Only server paths, categories, tags and options from the remote form apply. A local duplicate is checked when you choose to add locally. The server checks its own list independently.
- **Add file** and **Add magnet** on a remote session use the same options for a selected torrent or a magnet. You can rename, choose an existing category, enter comma-separated tags, choose a content layout, request automatic management, set download order or add at the top of an enabled queue. Leaving location and management untouched uses server defaults.
- The M9 file-manager preview shows the original file list and sizes. Stock [multipart uploads](../src/webui/api/torrentscontroller.cpp) reject file priorities. For older servers, leave **Start torrent** unchecked, select the uploaded torrent and set priorities from the **Files** context menu before starting. Check the [M6 controls](REMOTE_CONTROLS.md) for available priorities.
- Direct magnet links and bare info hashes now use the [M13 picker](TRANSFER_OPTIONS.md). Silent adds, watched folders, automation, HTTP downloads and URL redirects stay local. Other open dialogs can block a session switch. Close them and retry in the picker. A failed connection never submits to Local.

The session bar briefly displays the latest result. **History** opens up to 100 recent actions in memory across sessions. A warning icon draws attention to problems. If the result is uncertain, check the target before submitting again. The client never retries a write automatically.

## Storage and packaging

[DesktopSecrets](../src/desktop/desktopsecrets.cpp) uses [QtKeychain](https://github.com/frankosterfeld/qtkeychain) when its Qt 6 CMake package is available at configure time. Install `qtkeychain-qt6-dev` on this Ubuntu build host. To build without it, configure with `-DCMAKE_DISABLE_FIND_PACKAGE_Qt6Keychain=TRUE`. Include the library and its license notice when bundling it. The OS provides the keyring service.

- The existing version 2 server file is unchanged. The separate `qBitRelay/access.ini` holds consent and opaque keychain references. The binding includes the application profile path, server UUID, normalized URL, username, authentication mode and HTTP policy. Renaming a label preserves access. Changing the account or removing it invalidates access.
- Keychain jobs are asynchronous. The provider disables insecure fallback and creates a unique key for each write after authentication and negotiation. A late write can only remove its own obsolete entry. Missing or denied reads lead to a manual prompt. Failed saves report an error and retain only in-process access. If deletion fails, remove the old entry in the OS password manager.
- To roll back, first forget stored passwords in M9, quit and launch the earlier preview. Older versions ignore the separate access file and cannot remove keychain entries.

## Verification

Use the [isolated Linux wrapper](LOCAL_REGRESSION.md) and [server matrix](REMOTE_SYNC.md#reproduction-on-linux). Run from the repository root. These tests use disposable profiles and loopback servers. The keychain tests require a private D-Bus session and a temporary home. Never point them at your desktop keyring.

```sh
out="$HOME/Code/qbitrelay-build"
b="$out/desktop"
cmake --build "$b" --parallel 3
run_qbitrelay_isolated env QBITRELAY_TEST_NOX="$out/nox/qbittorrent-nox" \
    ctest --test-dir "$b/test" --output-on-failure --no-tests=error
run_qbitrelay_isolated dbus-run-session -- bash -ec '
    export XDG_CURRENT_DESKTOP=GNOME XDG_DATA_HOME="$HOME/.local/share"
    mkdir -p "$XDG_DATA_HOME"
    printf "%s" disposable-unlock | gnome-keyring-daemon --unlock --components=secrets >/dev/null
    QBITRELAY_TEST_ISOLATED_KEYCHAIN=1 "$1" desktopAccess desktopKeychain
' sh "$b/test/testremoteconnection"
run_qbitrelay_isolated env QBITRELAY_TEST_ISOLATED_KEYCHAIN=2 \
    DBUS_SESSION_BUS_ADDRESS=unix:path=/nonexistent/qbitrelay-test XDG_CURRENT_DESKTOP=GNOME \
    "$b/test/testremoteconnection" desktopKeychain
```

The [session tests](../test/testlocalsession.cpp) cover a single setup form, saved and revoked consent, preview contents, switching destinations, the local Enter guard and a rejected upload. The [connection tests](../test/testremoteconnection.cpp) cover account isolation, password storage and failure, rejected metadata changes, invalid options, both encodings and stock server readback.

### Linux preview results

On Ubuntu 26.04 with Qt 6.10.2, the following checks used synthetic data and separate profiles.

- The desktop suite passed 27/27 with QtKeychain 0.15.0, 27/27 with assertions enabled and 27/27 with the inbound WebUI and QtKeychain disabled. Headless passed 24/24. The extra `QBITRELAY_SWITCHES=20` run of `testlocalsession testResume` passed for legacy and SQLite resume.
- The separate keyring checks passed against a disposable GNOME Keyring and an unavailable D-Bus service. The first stored and retrieved a random password across provider lifetimes and completed deletion. The other reported the failed save and kept access in memory. KWallet, a locked interactive wallet, Windows and macOS remain unverified.
- The [stock server matrix](REMOTE_SYNC.md#reproduction-on-linux) passed `testremoteconnection localServer` on unmodified nox 5.0.5, 5.1.4, 5.2.4 and 5.3.2 and desktop 5.3.2. The upload check read back the name, category, tag and server path.
- The x86-64 AppImage passed startup and clean exit on headless Weston. Under Xvfb with Openbox, a file argument opened the destination picker. An upload to stock 5.3.2 preserved the input with local auto-delete set to Always and kept the local queue empty. A second run delivered the file through IPC with a local duplicate present. The existing local entry remained and the server received the separate upload.
