#pragma once

#include <functional>
#include <string>

#include "qya/ui/ui.h"

namespace app {

// Shared chrome for independent feature windows: 44px title bar with title on the left
// and close button on the right, a divider, and a content host below. Pages only compose
// standard controls; the host window is owned by AppHost.
class FeaturePage : public ui::Page {
public:
    static constexpr float kHeaderHeight = 44.0f;

    explicit FeaturePage(std::wstring title);

    void setOnClose(std::function<void()> callback);

protected:
    ui::Widget* body() const { return body_; }

private:
    ui::Label* title_ = nullptr;
    ui::IconButton* closeButton_ = nullptr;
    ui::Divider* divider_ = nullptr;
    ui::Widget* body_ = nullptr;
    std::function<void()> onClose_;
};

} // namespace app