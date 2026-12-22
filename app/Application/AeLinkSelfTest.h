#pragma once

namespace spatialae::ae {
class AeLink;
}

namespace spatialae::app {

struct AeLinkSelfTestOptions
{
    int connectTimeoutMs = 20000;
    int sequentialCount = 200;   // test.echo one after another
    int burstCount = 500;        // test.echo all at once
    int soakSeconds = 0;         // then keep sending for this long (reconnection testing)
};

// Exchanges test messages with a running After Effects through `link` and
// logs the results (spatialae.app). Returns 0 when every check passed.
// Runs nested event loops; call it from the main thread before the UI exists.
int runAeLinkSelfTest(ae::AeLink &link, const AeLinkSelfTestOptions &options);

} // namespace spatialae::app
