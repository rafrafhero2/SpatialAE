# Feedback

Help > Send Feedback, or the speech bubble in the status bar. The dialog sends
one HTTPS POST (JSON) to a form service, which forwards it to the SpatialAe inbox.
No browser or mail program is involved.

## Changing the address

`kFeedbackEndpoint` in `ui/ViewModels/Feedback.h`. It is a public form address,
not a secret: anyone who reads the program can find it and post to it, so spam
protection is set up at the service. No password or key is in the program.

## What is sent

Nothing until **Send Feedback** is pressed. Then: category, message, and the name
and email if given. With "Include diagnostic info" ticked, also exactly the text
under "Show what is sent":

- SpatialAe version and build type, After Effects version or "Not connected",
  Windows version, Qt version, graphics device
- for a Bug Report, the last 20 lines of the log. The home folder is replaced by
  `%USERPROFILE%`; file, project and layer names can remain, and the dialog says so
- for a Bug Report after a crash, also how the last session ended (reason, place in
  the program, version, time) and the last 20 lines of its log

The service also sees the sender's IP address, as any web server does. Feedback
text, names and addresses are never written to the log.

## Behaviour

- Asynchronous (`QNetworkAccessManager`); gives up after 20 s without progress.
- The message is required, at most 5000 characters. An email address is only
  checked for its general form.
- After a failure the dialog stays open with the text and says why. Closing it
  while sending stops the request; if it had already arrived, it stays sent.
- Redirects are treated as failures: following one would drop the message.
- The system's proxy settings are not used.

HTTPS uses Windows' own TLS (`tls/qschannelbackend.dll`), which deployment must
keep (`cmake/PruneQtDeployment.cmake`).

Tests: `tests/unit/tst_feedback.cpp`, against a local HTTP server; they never
contact the real address.
