#pragma once

#include <cstdint>
#include <functional>

#include "app/pages/common/feature_page.h"
#include "notes/items_store.h"

namespace app {

// Always-on-top desktop sticky card for a single note. Edits are written back to the
// shared ItemsStore immediately and the owner persists the database via onChanged.
class NoteCardPage : public FeaturePage {
public:
    static constexpr float kWidth = 300.0f;
    static constexpr float kHeight = 220.0f;
    static constexpr float kCollapsedHeight = 100.0f;

    NoteCardPage();

    void setStore(core::ItemsStore* store, std::uint32_t noteId);
    void refresh();
    void setCollapsed(bool collapsed);
    bool collapsed() const { return collapsed_; }
    void relayout();
    void setOnChanged(std::function<void()> callback);
    void setOnCollapsedChanged(std::function<void(bool)> callback);
    void setOnSleepRequested(std::function<void()> callback);

private:
    core::ItemsStore* store_ = nullptr;
    std::uint32_t noteId_ = 0;
    bool loading_ = false;
    bool collapsed_ = false;

    ui::Input* title_ = nullptr;
    ui::TextArea* body_ = nullptr;
    ui::Label* hint_ = nullptr;
    ui::Button* collapseButton_ = nullptr;
    ui::Button* sleepButton_ = nullptr;
    std::function<void()> onChanged_;
    std::function<void(bool)> onCollapsedChanged_;
    std::function<void()> onSleepRequested_;
};

} // namespace app