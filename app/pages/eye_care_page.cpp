#include "app/pages/eye_care_page.h"

#include <memory>
#include <string>

namespace app {

using namespace ui;

namespace {

const wchar_t* const kEyePath =
    L"M2 12s3.6-6.5 10-6.5 10 6.5 10 6.5-3.6 6.5-10 6.5S2 12 2 12z M12 9.4a2.6 2.6 0 1 0 0 5.2 2.6 2.6 0 1 0 0-5.2z";
constexpr float kRowStart = 120.0f;
constexpr float kRowGap = 90.0f;

// Children order: [0] eye, [1..4] row labels, [5] eye switch, [6] night switch,
// [7] reminder switch, [8] brightness value, [9..12] dividers, [13] slider.
class EyeCareLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() != 14) {
            return;
        }
        const float w = host.width();
        kids[0]->setBounds(Rect{ w * 0.5f - 14.0f, 54.0f, 28.0f, 28.0f });
        for (int i = 0; i < 4; ++i) {
            const float rowY = kRowStart + static_cast<float>(i) * kRowGap;
            kids[1 + i]->setBounds(Rect{ 24.0f, rowY, 200.0f, 24.0f });
            kids[9 + i]->setBounds(Rect{ 18.0f, rowY + 30.0f, w - 36.0f, 1.0f });
        }
        const float toggleX = w - 92.0f;
        kids[5]->setBounds(Rect{ toggleX, kRowStart + 1.0f, 44.0f, 22.0f });
        kids[6]->setBounds(Rect{ toggleX, kRowStart + kRowGap + 1.0f, 44.0f, 22.0f });
        kids[7]->setBounds(Rect{ toggleX, kRowStart + 3.0f * kRowGap + 1.0f, 44.0f, 22.0f });
        // Brightness value and slider share the switches' right edge (w - 48).
        kids[8]->setBounds(Rect{ w - 92.0f, kRowStart + 2.0f * kRowGap, 44.0f, 24.0f });
        kids[13]->setBounds(Rect{ 24.0f, kRowStart + 2.0f * kRowGap + 10.0f, w - 72.0f, 22.0f });
    }

    Size measure(const Widget& host) const override
    {
        return Size{ host.width(), EyeCarePage::kHeight - FeaturePage::kHeaderHeight - 1.0f };
    }
};

} // namespace

EyeCarePage::EyeCarePage() : FeaturePage(L"护眼管理")
{
    body()->setLayout(std::make_unique<EyeCareLayout>());

    eyeIcon_ = body()->add<Icon>(kEyePath, theme::tokens().textSecondary);
    eyeIcon_->setStrokeWidth(1.6f);
    eyeIcon_->setHitTransparent(true);

    const wchar_t* names[4] = { L"护眼模式", L"夜间模式", L"屏幕亮度", L"定时提醒" };
    for (int i = 0; i < 4; ++i) {
        labels_[i] = body()->add<Label>(names[i], Label::TextType::Body);
        labels_[i]->setFontSize(13.0f);
        labels_[i]->setHitTransparent(true);
    }

    switches_[0] = body()->add<Switch>(eyeCare_);
    switches_[0]->setOnChanged([this](bool checked) {
        if (checked) {
            eyeCare_ = true;
            nightMode_ = false;
            switches_[1]->setChecked(false);
        } else {
            eyeCare_ = false;
        }
        if (onSettingsChanged_) {
            onSettingsChanged_(eyeCare_, nightMode_, brightness_);
        }
    });

    switches_[1] = body()->add<Switch>(nightMode_);
    switches_[1]->setOnChanged([this](bool checked) {
        if (checked) {
            nightMode_ = true;
            eyeCare_ = false;
            switches_[0]->setChecked(false);
        } else {
            nightMode_ = false;
        }
        if (onSettingsChanged_) {
            onSettingsChanged_(eyeCare_, nightMode_, brightness_);
        }
    });

    reminderSwitch_ = body()->add<Switch>(reminder_);
    reminderSwitch_->setOnChanged([this](bool checked) {
        reminder_ = checked;
        if (onReminderChanged_) {
            onReminderChanged_(checked);
        }
    });

    brightnessValue_ = body()->add<Label>(L"70%", Label::TextType::Secondary);
    brightnessValue_->setTextAlign(TextAlign::Right);
    brightnessValue_->setFontSize(12.0f);
    brightnessValue_->setHitTransparent(true);

    for (int i = 0; i < 4; ++i) {
        dividers_[i] = body()->add<Divider>();
    }

    brightnessSlider_ = body()->add<Slider>(20.0f, 100.0f, static_cast<float>(brightness_));
    brightnessSlider_->setStep(1.0f);
    brightnessSlider_->setOnChanged([this](float value) {
        brightness_ = static_cast<int>(value + 0.5f);
        brightnessValue_->setText(std::to_wstring(brightness_) + L"%");
        if (onSettingsChanged_) {
            onSettingsChanged_(eyeCare_, nightMode_, brightness_);
        }
    });

    body()->applyLayout();
}

void EyeCarePage::setState(bool eyeCare, bool nightMode, int brightness, bool reminder)
{
    eyeCare_ = eyeCare;
    nightMode_ = nightMode;
    brightness_ = brightness;
    reminder_ = reminder;
    switches_[0]->setChecked(eyeCare_);
    switches_[1]->setChecked(nightMode_);
    reminderSwitch_->setChecked(reminder_);
    brightnessSlider_->setValue(static_cast<float>(brightness_));
    brightnessValue_->setText(std::to_wstring(brightness_) + L"%");
}

void EyeCarePage::setOnSettingsChanged(std::function<void(bool eyeCare, bool nightMode, int brightness)> callback)
{
    onSettingsChanged_ = std::move(callback);
}

void EyeCarePage::setOnReminderChanged(std::function<void(bool enabled)> callback)
{
    onReminderChanged_ = std::move(callback);
}

} // namespace app