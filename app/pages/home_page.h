#pragma once

#include <functional>
#include <string>

#include "app/services/weather_service.h"
#include "qya/ui/ui.h"

namespace app {

class HomeLayout;
class WeatherBox;

// Home panel: title bar, clock with lunar date, live weather, 8 feature tiles,
// add-todo row, and a 64px collapsed clock bar. Pure control composition.
class HomePage : public ui::Page {
public:
    enum class Action {
        DesktopOrganize,
        Category,
        FileSearch,
        EyeCare,
        Notes,
        Todo,
        Screenshot,
        Recycle
    };

    static constexpr float kPanelWidth = 264.0f;
    static constexpr float kPanelHeight = 282.0f;
    static constexpr float kCollapsedHeight = 64.0f;
    static constexpr int kTileCount = 8;

    HomePage();

    void setCollapsed(bool collapsed);
    bool collapsed() const { return collapsed_; }
    void refreshClock();
    void refreshDate();
    void setWeather(const WeatherData& data);

    void onClick(ui::Event& event) override;
    void onMouseEnter() override;
    void onMouseLeave() override;

    void setOnAction(std::function<void(Action)> callback);
    void setOnAddTodo(std::function<void()> callback);
    void setOnMenu(std::function<void(const std::wstring& key)> callback);
    void setOnToggleFold(std::function<void(bool collapsed)> callback);
    void setOnScreenshotHover(std::function<void(bool hover, const ui::Rect& tileBounds)> callback);
    void setOnWeatherHover(std::function<void(bool hover, const ui::Rect& anchorBounds)> callback);

private:
    HomeLayout* homeLayout_ = nullptr;
    ui::Widget* titleBox_ = nullptr;
    ui::Label* title_ = nullptr;
    ui::Menu* menu_ = nullptr;
    ui::IconButton* foldButton_ = nullptr;
    ui::Label* clock_ = nullptr;
    WeatherBox* weatherBox_ = nullptr;
    ui::Label* date_ = nullptr;
    ui::Divider* dividerTop_ = nullptr;
    ui::Widget* grid_ = nullptr;
    ui::Button* tiles_[kTileCount] = {};
    ui::Divider* dividerBottom_ = nullptr;
    ui::Button* addTodo_ = nullptr;

    bool collapsed_ = false;
    WeatherData weather_;
    std::function<void(Action)> onAction_;
    std::function<void()> onAddTodo_;
    std::function<void(const std::wstring&)> onMenu_;
    std::function<void(bool)> onToggleFold_;
    std::function<void(bool, const ui::Rect&)> onScreenshotHover_;
    std::function<void(bool, const ui::Rect&)> onWeatherHover_;
};

} // namespace app