# Map

- `ru.max.Unofficial.bundle.yaml` assembles the package and sets the sandbox permissions. It includes `max-deps.yaml`.
- `max-deps.yaml` builds the libraries the Flatpak runtime does not provide.
- `netlink_stub.c` is the preload used by `run_max.sh`. It covers the `NETLINK_ROUTE` bind and the mutex/file lock workaround.
- `run_max.sh` starts the messenger, sets that preload, and selects the X11 platform.
- `.github/workflows/build.yml` downloads the RPM, preserves prior OSTree history from Pages, builds and signs all Flatpak/appstream refs, deploys Pages, and publishes the release.
- `.github/workflows/trivy.yml` and `.github/workflows/trivy-scheduled.yml` run read-only PR/manual Trivy scans and weekly Friday triage on `main`.
- `pages-index.py` writes the UTF-8 directory page for the update site.
- `ru.max.Unofficial.desktop` and `ru.max.Unofficial.metainfo.xml` are the menu entry and the store description.
- `krb5.conf` sets the bundled Kerberos library to a local ticket cache that the sandbox does not run.
- `.github/dependabot.yml` and `.github/workflows/merge-updates.yml` bring GitHub Action updates into `main` on Fridays after validation and Trivy pass.
- `.github/workflows/update-libs.yml` and `scripts/bump-libs.py` update bundled libraries in `max-deps.yaml` without publishing a release.
- `assets/logo.webp` is the project emblem for `README.md` and notifications.
- `README.md` is the install and license text. `chit/lore.md` records decisions that the code does not make obvious; `chit/mirror.md` tracks the `github-core` version.
