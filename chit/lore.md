# Protected Areas

- Do not add an AppImage build. The repository exists to keep the proprietary messenger inside a Flatpak sandbox, and an AppImage would not provide that isolation.
- Do not change the application id `ru.max.Unofficial`, the Flatpak branch `master`, the remote name `max-unofficial`, the Pages update URL, or the update-signing key without explicit approval. Installed clients use them to receive later versions.

# Required Behavior

- Ship the official MAX RPM inside the Flatpak. Do not publish a build that downloads the messenger onto the user's computer.
- Create the release only after the update repository (including `app`, `appstream`, and `appstream2` refs) is signed and GitHub Pages has deployed. Retry incomplete releases on the next scheduled check.
- Preserve the published OSTree history before replacing the Pages repository. The shared importer and pruning policy retain five parent generations. Stop publication if the existing history cannot be verified or imported so installed clients keep their working update source.
- Check the upstream package once a day. Do not poll more often.
- Do not add `dev` or `deps` branches or weekly dependency prereleases. All packaging work and CI updates go on `main`, and releases track upstream RPM versions.
- A commit that only updates `max-deps.yaml`, `.github/**`, `README.md`, `docs/**`, `chit/**`, `assets/**`, `renovate.json` or `.trivyignore.yaml` must not publish a release. Library and action updates are included in the next build; wrapper code changes (`audio.cpp`, `netlink_stub.c`, `run_max.sh`, `ru.max.Unofficial.bundle.yaml`, `.desktop`, `.metainfo.xml`, `krb5.conf`) trigger a rebuild and republish.
- Only merge compatible Renovate updates after wrapper validation and security checks pass on the proposed commit. Check the same commit before direct promotion to main.
- Never edit or independently upgrade the vendor payload. The separate library updater only manages the libraries added by the wrapper.
- Keep the independent withdrawal reference even after the fallback notes change. After withdrawal, block unattended re-publication of the same upstream version until a verified fix is explicitly released. Never withdraw on a network or CI failure.
- Keep `README.md` in Russian (primary target audience) and keep `<img src="assets/screenshot.webp" alt="screenshot" width="59%">` in place per explicit user request until the screenshot file is uploaded.
- Never commit a new signing key. Derive public verification data in the signing job, validate its digest and use the retired public key only for verified history.
- Keep login data in the application's own data directory and allow both the freedesktop secret service and KWallet, so GNOME and KDE can restore the session.
- Keep access to camera and microphone device nodes. Calls need them, and removing that access breaks a call without opening the user's files.
- License the packaging files as GPL-3. The MAX program itself stays the proprietary upstream binary.

# Compatibility Workarounds

- Try the requested NETLINK_ROUTE subscription first. MAX aborts on denied subscriptions, so retry only permission failures without groups and keep the requested port. The fallback loses interface change notices.
- MAX aborts on same-thread EDEADLK. Count nested locks per thread only for direct x86_64 calls from MAX. Reject condition waits while the mutex is multiply held. Only the first file lock attempt can block, then retry for up to 600 ms. Library callers need native error-checking semantics. Retire this and the file lock retries once upstream tolerates these errors.
- Paused call sounds and finished media can leave a playback stream active. Observe Qt playback state on the player thread, preserve the position and track the output weakly. A new assignment cancels a stale detach or restore. Pass local-only Qt calls to their original setter without installing an observer. Loop count does not identify a notification. Retest against the RPM's Qt before removing this workaround.
- Keep the exact source SHA in release notes because several wrapper builds may share one upstream tag. Compare the signed RPM digest and wrapper inputs to retry missing builds without releasing dependency-only changes.
- `run_max.sh` forces the `xcb` platform and clears `SESSION_MANAGER`. The official package has no Wayland plugin, and the host session manager is outside the sandbox. Drop the `xcb` force if upstream ships a Wayland plugin.
- The build links `libpulsecommon-14.0.so` to the path the call binary expects. Remove the link if upstream ships that file there.
- `max-deps.yaml` builds `libXaw`, `libXmu`, `libXRes`, `libfontenc`, `font-util`, and `krb5` because the binary needs them and the Flatpak runtime does not include them. Drop a library when a newer RPM no longer links it. The Kerberos ticket cache is set to `KCM:`, and that daemon is not running, so Kerberos login is not expected to work.

# External Compatibility Constraints

- Package only the official x86_64 RPM. Upstream publishes no ARM build, so do not add an arm64 Flatpak until that package exists.
- RPM revision 1 is not the fourth version field. Use the build number from the signed filename after matching the other three fields to the package and header.
- Use the upstream package version as the release tag. Do not invent a separate package version.
