# Map

- `ru.max.Unofficial.bundle.yaml` assembles the package and sets the sandbox permissions. It includes `max-deps.yaml`.
- `max-deps.yaml` builds the libraries the Flatpak runtime does not provide.
- `netlink_stub.c` is the preload used by `run_max.sh`. It covers the `NETLINK_ROUTE` bind and the mutex/file lock workaround and loads `audio.cpp` when Qt assigns an audio output.
- `audio.cpp` uses Qt signals and guarded output pointers. Only headers come from the builder host, the client supplies Qt at runtime.
- `scripts/upstream.py` validates the vendor key, signed repository metadata, checksum and RPM signature. `packaging/update-key.gpg` pins the separate public Flatpak key.
- `tests/check.sh` runs the synchronization, socket and Qt regression tests. `tests/launch.sh` verifies the Flatpak window under Xvfb with an isolated Secret Service session. `docs/errors.md` lists diagnostic codes.
- `run_max.sh` starts the messenger, sets that preload, and selects the X11 platform.
- `.github/workflows/build.yml` builds the official RPM into a Flatpak, checks launch and media, signs in a separate job after importing signed OSTree history, tests clean install and update, and verifies the live Pages repository before a release. It publishes the bundle and install reference with `SHA256SUMS`. Manual runs with `publish=false` check a candidate without deploying or releasing it.
- `.github/workflows/trivy.yml` runs read-only PR and manual scans. `.github/workflows/trivy-scheduled.yml` runs Friday scans and prunes waivers only against the scanned `main` revision.
- `pages-index.py` writes the UTF-8 directory page for the update site.
- `ru.max.Unofficial.desktop` and `ru.max.Unofficial.metainfo.xml` are the menu entry and the store description.
- `krb5.conf` sets the bundled Kerberos library to a local ticket cache that the sandbox does not run.
- `.github/dependabot.yml` groups GitHub Action updates on Fridays. `.github/workflows/merge-updates.yml` merges verified patch and minor action-pin changes at the PR head checked by validation and Trivy.
- `.github/workflows/update-libs.yml` and `scripts/bump-libs.py` update bundled libraries in `max-deps.yaml` without publishing a release.
- `assets/logo.webp` is the project emblem for `README.md` and notifications.
- `README.md` is the install and license text. `chit/lore.md` records decisions that the code does not make obvious; `chit/mirror.md` tracks the `github-core` version.
