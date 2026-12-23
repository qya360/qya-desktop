#pragma once

#include <functional>
#include <memory>

#include "desktop/partition_book.h"

namespace app {

// Owns the desktop partition overlays (one layered window per partition) and keeps
// them in sync with PartitionBook. Used only while organizeMode == CustomPartition.
class PartitionController {
public:
    explicit PartitionController(core::PartitionBook* book);
    ~PartitionController();

    PartitionController(const PartitionController&) = delete;
    PartitionController& operator=(const PartitionController&) = delete;

    // Called after any partition change (move, resize, rename, lock, add, remove,
    // reset) so the app can persist the book and re-run desktop organization.
    void setOnChanged(std::function<void()> callback);

    // Ensures the book has valid default boxes/geometry for the work area.
    void ensureDefaults();

    // Shows the overlays when active, destroys them otherwise. Rebuilds from book.
    void sync(bool active);
    void rebuild();

    bool active() const;

    // Opens the "新建分框" popup near the cursor (used by the settings page and by the
    // desktop background context-menu command).
    void openNewBoxPopup();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace app