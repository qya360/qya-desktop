#pragma once

namespace app {

// First-run integration between the desktop assistant and standalone suite products
// installed under the same qingya root. For each standalone product whose data is
// absorbed by the assistant (notes / search / shot / recycle):
//   1. stop the standalone process,
//   2. snapshot its install-directory qingya.db (+wal/shm/assets) to TEMP staging,
//   3. merge staging data into the assistant's qingya.db (dedupe by id/content),
//   4. run the standalone product's normal MSI uninstall silently,
//   5. delete staging only after merge + uninstall succeed.
class SuiteMigrator {
public:
    static void runOnce();
};

} // namespace app