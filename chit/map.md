# Map

- `ru.max.Unofficial.bundle.yaml` assembles the package and sets the sandbox permissions. It includes `max-deps.yaml`.
- `max-deps.yaml` builds the libraries the Flatpak runtime does not provide.
- `netlink_stub.c` is the preload used by `run_max.sh`. It covers the `NETLINK_ROUTE` bind and the mutex/file lock workaround and loads `audio.cpp` when Qt assigns an audio output.
- `audio.cpp` uses Qt signals and guarded output pointers. Only headers come from the builder host, the client supplies Qt at runtime.
- `scripts/upstream.py` validates the vendor key, signed repository metadata, checksum and RPM signature. The Flatpak signing and history pins are in `.github/project.yml`.
- `tests/check.sh` runs the synchronization, socket and Qt regression tests. `tests/locks-extra.sh` uses helpers and a local Qt substitute to check lock scope, waits, diagnostics and the loader. `tests/audio-session.sh` isolates the home and sound server. `tests/audio-signal.py` checks real playback and stream release. `tests/launch.sh` verifies the Flatpak window under Xvfb with an isolated Secret Service session. `docs/errors.md` lists diagnostic codes.
- `run_max.sh` starts the messenger, sets that preload, and selects the X11 platform.
- `ru.max.Unofficial.desktop` and `ru.max.Unofficial.metainfo.xml` are the menu entry and the store description.
- `krb5.conf` sets the bundled Kerberos library to a local ticket cache that the sandbox does not run.
- `.github/workflows/update-libs.yml` and `scripts/bump-libs.py` update bundled libraries in `max-deps.yaml` without publishing a release. `tests/pack-libs.c` checks their symbols in the Flatpak runtime.
- `assets/logo.webp` is the project emblem for `README.md` and notifications.
- `README.md` is the install and license text. `chit/lore.md` records decisions that the code does not make obvious; `chit/mirror.md` tracks verified sections of the project skill.
- `.github/project.yml` defines the vendor Flatpak, wrapper inputs, verification pins and local commands. `.github/workflows/build.yml` delegates to `yrmuq/.github` (`flatpak-wrapper.yml`, `ci/wrapper.py`, `desktop/wrapper.sh` and `desktop/wrapper-index.py`) for building, signing, public delivery and recovery.
- `scripts/prepare.sh` extracts and stages the authenticated RPM. `tests/installed.sh` checks media and launch inside the package.
- `renovate.json` uses the shared policy for GitHub Actions only. `.github/workflows/trivy.yml` runs shared validation, scanning and scheduled reporting. `scripts/check.sh` checks the diagnostic catalog and runs the sound, synchronization and offline `tests/packaging.py` suites. `scripts/verify-main.sh` uses a temporary verification tag to check the exact proposed commit before promotion.
