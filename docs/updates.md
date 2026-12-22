# Updates

`ui/ViewModels/Updater` looks for a newer version on GitHub. Where it looks
is in one place, `cmake/BuildInfo.h.in` (`kReleasesApi`, `kReleaseDownloads`),
which the installer uses too.

- **When:** three seconds after start (*Preferences > General* turns it off),
  and with *Help > Check for Updates*. In the background; a failure at start is
  only logged. Test runs never go online.
- **What is sent:** a plain request for the latest release, with "SpatialAe" as
  the program's name. Nothing about the user or the project.
- **Newer version:** a notice with *Update Now*, *What Is New* and *Later*.
  Nothing is downloaded unasked. Test versions (`v1.1.0-beta`) are ignored.
- **Update Now:** downloads `SpatialAe-Setup-*.exe` with a progress bar, only from
  this repository's releases, and checks its size and the SHA-256 GitHub
  states. Then SpatialAe closes; with uncommitted edits it asks first, as
  always, and *Cancel* puts the update off. The setup (`/update`) waits for
  it to close, updates the app, plug-in and panel, and starts it again.
- **What still needs the user:** Windows asks for permission to change Program
  Files, and After Effects has to be closed, because it holds the plug-in. The
  setup window says so and offers *Try Again*.
- **Errors** (offline, too many requests, a damaged or interrupted download)
  are shown in the dialog with *Try Again*; SpatialAe goes on working.

Trust: the update is as trustworthy as the GitHub account; the setup is not
signed ([installer.md](installer.md)).

Tests: `tst_updater` (a stand-in for GitHub on this computer), `tst_setup`.
