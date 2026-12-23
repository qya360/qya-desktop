#pragma once

#include <functional>

#include "app/pages/common/feature_page.h"

namespace app {

class EyeCarePage : public FeaturePage {
public:
    static constexpr float kWidth = 440.0f;
    static constexpr float kHeight = 500.0f;

    EyeCarePage();

    void setState(bool eyeCare, bool nightMode, int brightness, bool reminder);
    void setOnSettingsChanged(std::function<void(bool eyeCare, bool nightMode, int brightness)> callback);
    void setOnReminderChanged(std::function<void(bool enabled)> callback);

private:
    ui::Icon* eyeIcon_ = nullptr;
    ui::Label* labels_[4] = {};
    ui::Switch* switches_[2] = {};
    ui::Switch* reminderSwitch_ = nullptr;
    ui::Slider* brightnessSlider_ = nullptr;
    ui::Label* brightnessValue_ = nullptr;
    ui::Divider* dividers_[4] = {};

    bool eyeCare_ = true;
    bool nightMode_ = false;
    bool reminder_ = true;
    int brightness_ = 70;
    std::function<void(bool, bool, int)> onSettingsChanged_;
    std::function<void(bool)> onReminderChanged_;
};

} // namespace app