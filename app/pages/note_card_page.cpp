#include "app/pages/note_card_page.h"

#include <ctime>
#include <memory>
#include <utility>

#include "notes/rich_text.h"
#include "app/pages/note_palette.h"

namespace app {

namespace {

std::wstring serializeFormats(const std::vector<ui::TextRunFormat>& formats)
{
    std::vector<core::RichTextSpan> spans;
    spans.reserve(formats.size());
    for (const ui::TextRunFormat& run : formats) {
        spans.push_back(core::RichTextSpan{ run.start, run.length, run.flags });
    }
    return core::serializeRichTextFormat(spans);
}

std::vector<ui::TextRunFormat> parseFormats(const std::wstring& encoded)
{
    std::vector<ui::TextRunFormat> out;
    for (const core::RichTextSpan& span : core::parseRichTextFormat(encoded)) {
        out.push_back(ui::TextRunFormat{ span.start, span.length, span.flags });
    }
    return out;
}

class NoteCardLayout : public ui::Layout {
public:
    NoteCardLayout(ui::Input* title, ui::Button* collapse, ui::Button* sleep, ui::TextArea* body, ui::Label* hint)
        : title_(title), collapse_(collapse), sleep_(sleep), body_(body), hint_(hint)
    {
    }

    void apply(ui::Widget& host) const override
    {
        const float w = host.width();
        const float h = host.height();
        const float buttonWidth = 52.0f;
        const float gap = 6.0f;
        const float buttonRight = w - 12.0f;
        sleep_->setBounds(ui::Rect{ buttonRight - buttonWidth, 10.0f, buttonWidth, 30.0f });
        collapse_->setBounds(ui::Rect{ buttonRight - buttonWidth * 2.0f - gap, 10.0f, buttonWidth, 30.0f });
        title_->setBounds(
            ui::Rect{ 12.0f, 10.0f, buttonRight - buttonWidth * 2.0f - gap - gap - 12.0f, 30.0f });
        body_->setBounds(ui::Rect{ 12.0f, 46.0f, w - 24.0f, h - 80.0f });
        hint_->setBounds(ui::Rect{ 12.0f, h - 28.0f, w - 24.0f, 20.0f });
    }

    ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }

private:
    ui::Input* title_ = nullptr;
    ui::Button* collapse_ = nullptr;
    ui::Button* sleep_ = nullptr;
    ui::TextArea* body_ = nullptr;
    ui::Label* hint_ = nullptr;
};

} // namespace

NoteCardPage::NoteCardPage() : FeaturePage(L"桌面便签")
{
    title_ = body()->add<ui::Input>();
    title_->setPlaceholder(L"便签标题");
    title_->setMaxLength(60);
    collapseButton_ = body()->add<ui::Button>(L"收起", ui::Button::Kind::Default);
    collapseButton_->setTextSize(11.0f);
    sleepButton_ = body()->add<ui::Button>(L"睡眠", ui::Button::Kind::Default);
    sleepButton_->setTextSize(11.0f);
    body_ = body()->add<ui::TextArea>();
    body_->setPlaceholder(L"在这里记录内容…");
    hint_ = body()->add<ui::Label>(L"修改自动保存 · 拖动卡片可记忆位置", ui::Label::TextType::Caption);
    hint_->setFontSize(10.5f);
    hint_->setHitTransparent(true);
    body()->setLayout(std::make_unique<NoteCardLayout>(title_, collapseButton_, sleepButton_, body_, hint_));

    title_->setOnChanged([this](const std::wstring& text) {
        if (loading_ || store_ == nullptr) {
            return;
        }
        if (core::NoteItem* note = store_->findNote(noteId_)) {
            note->title = text;
            note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
            if (onChanged_) {
                onChanged_();
            }
        }
    });
    body_->setOnChanged([this](const std::wstring& text) {
        if (loading_ || store_ == nullptr) {
            return;
        }
        if (core::NoteItem* note = store_->findNote(noteId_)) {
            note->body = text;
            note->bodyFormat = serializeFormats(body_->formats());
            note->updatedAt = static_cast<std::int64_t>(std::time(nullptr));
            if (onChanged_) {
                onChanged_();
            }
        }
    });
    collapseButton_->setOnClicked([this] {
        setCollapsed(!collapsed_);
        if (onCollapsedChanged_) {
            onCollapsedChanged_(collapsed_);
        }
    });
    sleepButton_->setOnClicked([this] {
        if (onSleepRequested_) {
            onSleepRequested_();
        }
    });
    body()->applyLayout();
}

void NoteCardPage::setStore(core::ItemsStore* store, std::uint32_t noteId)
{
    store_ = store;
    noteId_ = noteId;
    refresh();
}

void NoteCardPage::refresh()
{
    loading_ = true;
    core::NoteItem* note = store_ != nullptr ? store_->findNote(noteId_) : nullptr;
    title_->setText(note != nullptr ? note->title : L"");
    body_->setText(note != nullptr ? note->body : L"");
    body_->setFormats(parseFormats(note != nullptr ? note->bodyFormat : L""));
    if (note != nullptr && note->color > 0) {
        title_->setSurfaceTint(noteTintBg(note->color), noteTintBorder(note->color));
        body_->setSurfaceTint(noteTintBg(note->color), noteTintBorder(note->color));
    } else {
        title_->clearSurfaceTint();
        body_->clearSurfaceTint();
    }
    if (note != nullptr && !note->images.empty()) {
        hint_->setText(L"含 " + std::to_wstring(note->images.size()) + L" 张图片 · 修改自动保存 · 拖动卡片可记忆位置");
    } else {
        hint_->setText(L"修改自动保存 · 拖动卡片可记忆位置");
    }
    loading_ = false;
    if (note != nullptr && note->stickyCollapsed != collapsed_) {
        setCollapsed(note->stickyCollapsed);
    }
}

void NoteCardPage::setCollapsed(bool collapsed)
{
    collapsed_ = collapsed;
    body_->setVisible(!collapsed_);
    hint_->setVisible(!collapsed_);
    collapseButton_->setText(collapsed_ ? L"展开" : L"收起");
    body()->applyLayout();
    body()->invalidate();
}

void NoteCardPage::relayout()
{
    body()->applyLayout();
    body()->invalidate();
}

void NoteCardPage::setOnChanged(std::function<void()> callback)
{
    onChanged_ = std::move(callback);
}

void NoteCardPage::setOnCollapsedChanged(std::function<void(bool)> callback)
{
    onCollapsedChanged_ = std::move(callback);
}

void NoteCardPage::setOnSleepRequested(std::function<void()> callback)
{
    onSleepRequested_ = std::move(callback);
}

} // namespace app