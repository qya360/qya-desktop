#pragma once

#include <memory>

#include "app/services/weather_service.h"
#include "qya/ui/ui.h"

namespace app {

// Read-only weather card shown beside the home panel. Painted on the same glass
// surface as the home panel with a visual hierarchy: condition header, hero
// temperature, and metric tiles.
class WeatherDetailPanel : public ui::Widget {
public:
    static constexpr float kWidth = 264.0f;
    static constexpr float kHeight = 220.0f;

    WeatherDetailPanel();

    void setData(const WeatherData& data);
    ui::Size preferredSize() const override;

protected:
    void paintSelf(ui::Painter& painter) override;

private:
    WeatherData data_;
};

// Owns the top-level glass window that renders WeatherDetailPanel. It never
// activates and matches its visible card bounds (no outer margin).
class WeatherDetailHost {
public:
    WeatherDetailHost();
    ~WeatherDetailHost();
    WeatherDetailHost(const WeatherDetailHost&) = delete;
    WeatherDetailHost& operator=(const WeatherDetailHost&) = delete;

    void show(const WeatherData& data, const ui::Rect& anchor, float scale, const ui::Rect& panel, bool preferLeft);
    void hide();
    bool visible() const { return visible_; }

private:
    std::unique_ptr<ui::Page> page_;
    WeatherDetailPanel* panel_ = nullptr;
    std::unique_ptr<ui::ext::GlassWindowHost> host_;
    bool visible_ = false;
};

} // namespace app