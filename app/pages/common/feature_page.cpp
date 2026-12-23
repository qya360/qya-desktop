#include "app/pages/common/feature_page.h"

#include <algorithm>
#include <memory>
#include <utility>

namespace app {

using namespace ui;

namespace {

const wchar_t* const kIconClose = L"M6 6 L18 18 M18 6 L6 18";

class FeaturePageLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 4) {
            return;
        }
        const float w = host.width();
        const float h = host.height();
        kids[0]->setBounds(Rect{ 20.0f, 0.0f, std::max(60.0f, w - 96.0f), FeaturePage::kHeaderHeight });
        kids[1]->setBounds(Rect{ w - 44.0f, 6.0f, 32.0f, 32.0f });
        kids[2]->setBounds(Rect{ 0.0f, FeaturePage::kHeaderHeight, w, 1.0f });
        kids[3]->setBounds(Rect{ 0.0f, FeaturePage::kHeaderHeight + 1.0f, w,
                                 std::max(0.0f, h - FeaturePage::kHeaderHeight - 1.0f) });
    }

    Size measure(const Widget& host) const override
    {
        return Size{ host.width(), host.height() };
    }
};

} // namespace

FeaturePage::FeaturePage(std::wstring title)
{
    setLayout(std::make_unique<FeaturePageLayout>());

    title_ = add<Label>(std::move(title), Label::TextType::Heading);
    title_->setFontSize(14.0f);
    title_->setHitTransparent(true); // header title acts as the window drag handle

    closeButton_ = add<IconButton>(kIconClose, Button::Kind::Ghost);
    closeButton_->setIconSize(14.0f);
    closeButton_->setOnClicked([this] {
        if (onClose_) {
            onClose_();
        }
    });

    divider_ = add<Divider>();

    body_ = add<Widget>();
}

void FeaturePage::setOnClose(std::function<void()> callback)
{
    onClose_ = std::move(callback);
}

} // namespace app