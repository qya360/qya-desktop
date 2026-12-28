#include "app/pages/common/weather_detail_panel.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <string>

#include "ext/glass_window_host.h"
#include "render/painter.h"
#include "theme/tokens.h"

namespace app {

namespace {

constexpr const wchar_t* kIconHumidity =
    L"M12 3.3C12 3.3 6.2 10.2 6.2 14.2a5.8 5.8 0 0 0 11.6 0C17.8 10.2 12 3.3 12 3.3z";
constexpr const wchar_t* kIconWind =
    L"M3 9h10.5a2.6 2.6 0 1 0-2.5-3.4 M3 13h15.5a2.2 2.2 0 1 1-2.1 2.8 M3 17h7";
constexpr const wchar_t* kIconFeels =
    L"M10 14.3V5.2a2 2 0 1 1 4 0v9.1a4 4 0 1 1-4 0z M12 8v7";
constexpr const wchar_t* kIconToday =
    L"M12 8.2a3.8 3.8 0 1 0 0 7.6 3.8 3.8 0 1 0 0-7.6z M12 2.8v1.8 M12 19.4v1.8 "
    L"M2.8 12h1.8 M19.4 12h1.8 M5.6 5.6l1.3 1.3 M17.1 17.1l1.3 1.3 M18.4 5.6l-1.3 1.3 M6.9 17.1l-1.3 1.3";

std::wstring roundedText(double value)
{
    return std::to_wstring(static_cast<int>(std::lround(value)));
}

std::wstring windDirectionText(double degrees)
{
    static constexpr const wchar_t* kDirs[8] = { L"北", L"东北", L"东", L"东南",
                                                 L"南", L"西南", L"西", L"西北" };
    const int index = (static_cast<int>((degrees + 22.5) / 45.0) % 8 + 8) % 8;
    return kDirs[index];
}

} // namespace

WeatherDetailPanel::WeatherDetailPanel()
{
    setHitTransparent(true);
}

void WeatherDetailPanel::setData(const WeatherData& data)
{
    data_ = data;
    invalidate();
}

ui::Size WeatherDetailPanel::preferredSize() const
{
    return ui::Size{ kWidth, kHeight };
}

void WeatherDetailPanel::paintSelf(ui::Painter& painter)
{
    using namespace ui;
    const theme::Tokens& t = theme::tokens();
    const bool available = data_.available;
    const Color white = Color::rgba(255, 255, 255, 255);
    const Color soft = Color::rgba(232, 242, 255, 255);
    const float padX = 16.0f;
    const float contentW = width() - padX * 2.0f;

    // Top: location centered, slightly smaller than before.
    const std::wstring location = available && !data_.location.empty() ? data_.location : L"天气";
    painter.drawText(location, Rect{ padX, 10.0f, contentW, 21.0f }, white, 14.0f,
                     FontWeight::SemiBold, TextAlign::Center, TextVAlign::Middle, true);

    // Hero: oversized centered temperature with small air-quality text on the left
    // and condition text on the right, vertically aligned to the temperature block.
    const std::wstring temperature = available ? roundedText(data_.temperature) + L"°" : L"--°";
    painter.drawText(temperature, Rect{ 0.0f, 31.0f, width(), 84.0f }, white, 60.0f, FontWeight::Regular,
                     TextAlign::Center, TextVAlign::Middle, false, L"Segoe UI Light");

    const float sideW = 56.0f;
    const float sideY = 63.0f;
    const float sideH = 20.0f;
    const std::wstring condition = available ? data_.condition : L"--";
    // Air quality sits left of the hero temperature and wraps onto two short lines so
    // longer grades (e.g. 空气中度污染) never crowd the big temperature.
    painter.drawText(L"空气", Rect{ 4.0f, sideY - 10.0f, sideW, 16.0f }, white, 10.0f, FontWeight::Regular,
                     TextAlign::Center, TextVAlign::Middle, true);
    painter.drawText(available && !data_.airQuality.empty() ? data_.airQuality : L"--",
                     Rect{ 4.0f, sideY + 6.0f, sideW, 19.0f }, white, 11.0f, FontWeight::Regular,
                     TextAlign::Center, TextVAlign::Middle, true);
    painter.drawText(condition, Rect{ width() - 4.0f - sideW, sideY, sideW, sideH }, white, 11.5f,
                     FontWeight::Regular, TextAlign::Center, TextVAlign::Middle, true);

    // Today's range and feels-like temperature sit side by side in one horizontal row.
    // Measure both strings and allocate widths by content (shrinking the font only if
    // the row genuinely cannot fit), instead of splitting the row into fixed halves.
    const std::wstring feels = available ? roundedText(data_.apparentTemperature) + L"°C" : L"--°C";
    const std::wstring range = available
                                   ? roundedText(data_.temperatureMin) + L"°C~" + roundedText(data_.temperatureMax) + L"°C"
                                   : L"--°C~--°C";
    const std::wstring rangeLabel = L"今日气温  " + range;
    const std::wstring feelsLabel = L"体感温度  " + feels;
    const float rowY = 109.0f;
    const float rowH = 19.0f;
    const float minGap = 10.0f;
    float rowFont = 11.5f;
    ui::Size rangeSize = painter.measureText(rangeLabel, rowFont, FontWeight::Regular);
    ui::Size feelsSize = painter.measureText(feelsLabel, rowFont, FontWeight::Regular);
    while (rangeSize.width + feelsSize.width + minGap + 4.0f > contentW && rowFont > 9.0f) {
        rowFont -= 0.5f;
        rangeSize = painter.measureText(rangeLabel, rowFont, FontWeight::Regular);
        feelsSize = painter.measureText(feelsLabel, rowFont, FontWeight::Regular);
    }
    const float usedW = rangeSize.width + feelsSize.width;
    const float extraW = std::max(0.0f, contentW - usedW - minGap);
    const float rangeColW = rangeSize.width + extraW * 0.5f;
    const float feelsColW = std::max(feelsSize.width + extraW * 0.5f, contentW - minGap - rangeColW);
    painter.drawText(rangeLabel, Rect{ padX, rowY, rangeColW, rowH }, white, rowFont,
                     FontWeight::Regular, TextAlign::Center, TextVAlign::Middle, false);
    painter.drawText(feelsLabel, Rect{ padX + rangeColW + minGap, rowY, feelsColW, rowH }, white, rowFont,
                     FontWeight::Regular, TextAlign::Center, TextVAlign::Middle, false);

    painter.fillRect(Rect{ padX, 134.0f, contentW, 1.0f }, Color::rgba(255, 255, 255, 54));

    // Metric tiles: equal glass cards, all glyphs and labels bright white.
    const float cardY = 144.0f;
    const float cardW = (contentW - 8.0f) * 0.5f;
    const float cardH = 58.0f;

    auto drawCard = [&](int index, const wchar_t* icon, const std::wstring& label, const std::wstring& value) {
        const float x = padX + static_cast<float>(index) * (cardW + 8.0f);
        const Rect card{ x, cardY, cardW, cardH };
        painter.fillRoundRect(card, 6.0f, t.cardBg);
        painter.drawText(label, Rect{ x + 12.0f, cardY + 8.0f, cardW - 44.0f, 15.0f }, soft, 10.5f,
                         FontWeight::Regular, TextAlign::Left, TextVAlign::Middle, true);
        painter.drawIcon(icon, Rect{ x + cardW - 29.0f, cardY + 10.0f, 16.0f, 16.0f }, white, 1.5f);
        // Keep the same value typography as the humidity card. Decide overflow from the
// measured full text first, and when truncating is genuinely required reserve the
// ellipsis width explicitly before choosing the visible prefix.
        const float valueX = x + 8.0f;
        const float valueW = cardW - 14.0f;
        const float valueFont = 12.5f;
        const ui::Size fullSize = painter.measureText(value, valueFont, FontWeight::SemiBold);
        const Rect valueRect{ valueX, cardY + 27.0f, valueW, 22.0f };
        if (fullSize.width <= valueW - 1.0f) {
            painter.drawText(value, valueRect, white, valueFont, FontWeight::SemiBold, TextAlign::Left,
                             TextVAlign::Middle, false);
        } else {
            const float ellipsisW = painter.measureText(L"…", valueFont, FontWeight::SemiBold).width;
            const float budget = std::max(0.0f, valueW - ellipsisW - 1.0f);
            std::wstring shown = L"…";
            for (std::size_t len = value.size(); len > 0; --len) {
                std::wstring prefix = value.substr(0, len - 1);
                while (!prefix.empty() && prefix.back() == L' ') {
                    prefix.pop_back();
                }
                if (prefix.empty()) {
                    break;
                }
                if (painter.measureText(prefix, valueFont, FontWeight::SemiBold).width <= budget) {
                    shown = prefix + L"…";
                    break;
                }
            }
            painter.drawText(shown, valueRect, white, valueFont, FontWeight::SemiBold, TextAlign::Left,
                             TextVAlign::Middle, false);
        }
    };

    const std::wstring humidity = available ? roundedText(data_.humidity) + L"%" : L"--";
    const std::wstring wind = available
                                  ? windDirectionText(data_.windDirection) + L"风 " +
                                        roundedText(data_.windSpeed) + L"km/h"
                                  : L"--";
    drawCard(0, kIconHumidity, L"湿度", humidity);
    drawCard(1, kIconWind, L"风力", wind);
}

WeatherDetailHost::WeatherDetailHost()
{
    page_ = std::make_unique<ui::Page>();
    panel_ = page_->add<WeatherDetailPanel>();
    panel_->setBounds(ui::Rect{ 0.0f, 0.0f, WeatherDetailPanel::kWidth, WeatherDetailPanel::kHeight });
}

WeatherDetailHost::~WeatherDetailHost()
{
    hide();
}

void WeatherDetailHost::show(const WeatherData& data, const ui::Rect& anchor, float scale,
                             const ui::Rect& panel, bool preferLeft)
{
    if (page_ == nullptr || panel_ == nullptr || scale <= 0.0f) {
        return;
    }
    if (!host_) {
        ui::platform::WindowDesc desc;
        desc.width = WeatherDetailPanel::kWidth;
        desc.height = WeatherDetailPanel::kHeight;
        desc.margin = 0.0f;
        desc.topMost = true;
        desc.noActivate = true;
        desc.toolWindow = true;
        desc.draggable = false;
        desc.snapToWorkArea = false;
        desc.quitOnDestroy = false;
        desc.title.clear();
        host_ = std::make_unique<ui::ext::GlassWindowHost>(desc);
        host_->setRoot(page_.get());
        if (!host_->create()) {
            host_.reset();
            return;
        }
    }
    panel_->setData(data);
    panel_->setBounds(ui::Rect{ 0.0f, 0.0f, WeatherDetailPanel::kWidth, WeatherDetailPanel::kHeight });

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float physicalW = WeatherDetailPanel::kWidth * scale;
    const float physicalH = WeatherDetailPanel::kHeight * scale;
    const float gap = 10.0f * scale;
    float x = preferLeft ? panel.x - physicalW - gap : panel.right() + gap;
    if (preferLeft && x < static_cast<float>(workArea.left)) {
        x = panel.right() + gap;
    } else if (!preferLeft && x + physicalW > static_cast<float>(workArea.right)) {
        x = panel.x - physicalW - gap;
    }
    x = std::clamp(x, static_cast<float>(workArea.left),
                   std::max(static_cast<float>(workArea.left), static_cast<float>(workArea.right) - physicalW));
    float y = anchor.y + (anchor.height - physicalH) * 0.5f;
    y = std::clamp(y, static_cast<float>(workArea.top),
                   std::max(static_cast<float>(workArea.top), static_cast<float>(workArea.bottom) - physicalH));
    host_->moveTo(x, y);
    host_->show();
    visible_ = true;
}

void WeatherDetailHost::hide()
{
    if (host_) {
        host_->hide();
    }
    visible_ = false;
}

} // namespace app