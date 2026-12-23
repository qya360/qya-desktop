#include "app/partition/partition_overlay.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "category/category_book.h"
#include "desktop/desktop_rules.h"
#include "shell/desktop_icons.h"
#include "qya/ui/ui.h"

namespace app {

namespace {

const wchar_t* const kIconChevronUp = L"M6 15 L12 9 L18 15";
const wchar_t* const kIconChevronDown = L"M6 9 L12 15 L18 9";
const wchar_t* const kIconLockClosed = L"M7 10 V7 a5 5 0 0 1 10 0 v3 M5 10 h14 v10 H5 z";
const wchar_t* const kIconLockOpen = L"M7 10 V7 a5 5 0 0 1 9 -3 M5 10 h14 v10 H5 z";
const wchar_t* const kIconMenu = L"M4 7 h16 M4 12 h16 M4 17 h16";

constexpr float kHeaderHeight = 34.0f;
constexpr float kMinBoxWidth = 140.0f;
constexpr float kMinBoxHeight = 100.0f;
constexpr float kGripSize = 16.0f;
constexpr float kCornerRadius = 10.0f;

float desktopScale()
{
    const UINT dpi = GetDpiForSystem();
    return dpi > 0 ? static_cast<float>(dpi) / 96.0f : 1.0f;
}

RECT primaryWorkArea()
{
    RECT work{};
    if (!SystemParametersInfoW(SPI_GETWORKAREA, 0, &work, 0)) {
        work = RECT{ 0, 0, GetSystemMetrics(SM_CXSCREEN), GetSystemMetrics(SM_CYSCREEN) };
    }
    return work;
}

RECT workAreaForCursor()
{
    POINT cursor{};
    GetCursorPos(&cursor);
    MONITORINFO info{};
    info.cbSize = sizeof(info);
    HMONITOR monitor = MonitorFromPoint(cursor, MONITOR_DEFAULTTONEAREST);
    if (monitor != nullptr && GetMonitorInfoW(monitor, &info)) {
        return info.rcWork;
    }
    return primaryWorkArea();
}

class PartitionPageLayout : public ui::Layout {
public:
    void apply(ui::Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 4) {
            return;
        }
        const float w = host.width();
        const float h = host.height();
        // [0] glass surface, [1] fold, [2] lock, [3] menu — buttons right-aligned.
        kids[0]->setBounds(ui::Rect{ 0.0f, 0.0f, w, h });
        kids[1]->setBounds(ui::Rect{ w - 34.0f, 3.0f, 28.0f, 28.0f });
        kids[2]->setBounds(ui::Rect{ w - 60.0f, 3.0f, 28.0f, 28.0f });
        kids[3]->setBounds(ui::Rect{ w - 86.0f, 3.0f, 28.0f, 28.0f });
    }
    ui::Size measure(const ui::Widget& host) const override { return ui::Size{ host.width(), host.height() }; }
};

struct PartitionCallbacks {
    std::function<void()> stateChanged;   // collapse/lock/view mode changed
    std::function<void(float, float)> resizeTo; // live resize (logical width/height)
    std::function<void()> resizeFinished; // drag-resize finished
    std::function<void()> rename;
    std::function<void()> remove;
    std::function<void()> resetAll;
    std::function<void()> newBox;
};

class PartitionPage : public ui::Page {
public:
    PartitionPage(core::DesktopPartition* box, PartitionCallbacks callbacks)
        : box_(box), callbacks_(std::move(callbacks))
    {
        setLayout(std::make_unique<PartitionPageLayout>());
        panel_ = add<ui::GlassPanel>();
        panel_->setHeaderHeight(kHeaderHeight);
        panel_->setCornerRadius(kCornerRadius);
        fold_ = add<ui::IconButton>(box_->collapsed ? kIconChevronDown : kIconChevronUp, ui::Button::Kind::Ghost);
        fold_->setIconSize(14.0f);
        fold_->setOnClicked([this] {
            box_->collapsed = !box_->collapsed;
            fold_->setIcon(box_->collapsed ? kIconChevronDown : kIconChevronUp);
            if (callbacks_.stateChanged) {
                callbacks_.stateChanged();
            }
        });
        lock_ = add<ui::IconButton>(box_->locked ? kIconLockClosed : kIconLockOpen, ui::Button::Kind::Ghost);
        lock_->setIconSize(14.0f);
        lock_->setOnClicked([this] {
            box_->locked = !box_->locked;
            lock_->setIcon(box_->locked ? kIconLockClosed : kIconLockOpen);
            if (callbacks_.stateChanged) {
                callbacks_.stateChanged();
            }
        });
        menu_ = add<ui::Menu>(kIconMenu, std::vector<ui::Menu::Item>{});
        menu_->setTriggerIconSize(13.0f);
        menu_->setOnSelect([this](const std::wstring& key) { handleMenu(key); });
        refreshChrome();
    }

    void refreshMenu()
    {
        if (box_ == nullptr || menu_ == nullptr) {
            return;
        }
        const std::wstring viewLabel = box_->viewMode == 1 ? L"切换为图标模式" : L"切换为列表模式";
        menu_->setItems(std::vector<ui::Menu::Item>{
            { L"重命名", L"rename" },
            { viewLabel, L"view" },
            { L"新建分框", L"new" },
            { box_->locked ? L"还原初始分框（已锁定）" : L"还原初始分框", L"reset" },
            { box_->locked ? L"移除分框（已锁定）" : L"移除分框", L"remove" },
        });
    }

    void refreshChrome()
    {
        if (fold_ != nullptr) {
            fold_->setIcon(box_->collapsed ? kIconChevronDown : kIconChevronUp);
        }
        if (lock_ != nullptr) {
            lock_->setIcon(box_->locked ? kIconLockClosed : kIconLockOpen);
        }
        if (panel_ != nullptr) {
            panel_->setTitle(box_->name);
            panel_->setCollapsed(box_->collapsed);
            panel_->setLocked(box_->locked);
        }
        refreshMenu();
        invalidate();
    }

    void onMouseDown(ui::Event& event) override
    {
        if (event.button == ui::MouseButton::Right && event.y <= kHeaderHeight) {
            if (menu_ != nullptr) {
                menu_->open();
            }
            event.handled = true;
            return;
        }
        if (event.button != ui::MouseButton::Left) {
            return;
        }
        if (!box_->locked && box_->collapsed && event.y <= kHeaderHeight) {
            return;
        }
        if (!box_->locked && !box_->collapsed && inGrip(event.x, event.y)) {
            ui::Page::ScreenAnchor anchor{};
            if (locateOnScreen(ui::Rect{ event.x, event.y, 1.0f, 1.0f }, anchor)) {
                resizing_ = true;
                startScreenX_ = anchor.rect.x;
                startScreenY_ = anchor.rect.y;
                startW_ = width();
                startH_ = height();
                event.handled = true;
            }
        }
    }

    void onMouseMove(ui::Event& event) override
    {
        if (!resizing_) {
            return;
        }
        ui::Page::ScreenAnchor anchor{};
        if (!locateOnScreen(ui::Rect{ event.x, event.y, 1.0f, 1.0f }, anchor)) {
            return;
        }
        const float dx = anchor.rect.x - startScreenX_;
        const float dy = anchor.rect.y - startScreenY_;
        const float newW = std::max(kMinBoxWidth, startW_ + dx);
        const float newH = std::max(kMinBoxHeight, startH_ + dy);
        if (callbacks_.resizeTo) {
            callbacks_.resizeTo(newW, newH);
        }
        event.handled = true;
    }

    void onMouseUp(ui::Event& event) override
    {
        if (resizing_) {
            resizing_ = false;
            if (callbacks_.resizeFinished) {
                callbacks_.resizeFinished();
            }
            event.handled = true;
        }
    }

    void onDoubleClick(ui::Event& event) override
    {
        if (event.y <= kHeaderHeight && !box_->locked) {
            if (callbacks_.rename) {
                callbacks_.rename();
            }
            event.handled = true;
        }
    }

    ui::CursorShape cursorAt(const ui::Point& local) const override
    {
        if (resizableAt(local)) {
            return ui::CursorShape::SizeNWSE;
        }
        return ui::Widget::cursorAt(local);
    }

private:
    bool inGrip(float x, float y) const
    {
        return x >= width() - kGripSize && x <= width() && y >= height() - kGripSize && y <= height();
    }

    bool resizableAt(const ui::Point& local) const
    {
        return box_ != nullptr && !box_->locked && !box_->collapsed && inGrip(local.x, local.y);
    }

    void handleMenu(const std::wstring& key)
    {
        if (box_ == nullptr) {
            return;
        }
        if (key == L"rename") {
            if (!box_->locked && callbacks_.rename) {
                callbacks_.rename();
            }
        } else if (key == L"view") {
            box_->viewMode = box_->viewMode == 1 ? 0 : 1;
            refreshMenu();
            if (callbacks_.stateChanged) {
                callbacks_.stateChanged();
            }
        } else if (key == L"new") {
            if (callbacks_.newBox) {
                callbacks_.newBox();
            }
        } else if (key == L"reset") {
            if (!box_->locked && callbacks_.resetAll) {
                callbacks_.resetAll();
            }
        } else if (key == L"remove") {
            if (!box_->locked && callbacks_.remove) {
                callbacks_.remove();
            }
        }
    }

    core::DesktopPartition* box_ = nullptr;
    PartitionCallbacks callbacks_;
    ui::GlassPanel* panel_ = nullptr;
    ui::IconButton* fold_ = nullptr;
    ui::IconButton* lock_ = nullptr;
    ui::Menu* menu_ = nullptr;
    bool resizing_ = false;
    float startScreenX_ = 0.0f;
    float startScreenY_ = 0.0f;
    float startW_ = 0.0f;
    float startH_ = 0.0f;
};

class RenameBoxPopup : public ui::Page {
public:
    RenameBoxPopup(const std::wstring& initial, std::function<void(const std::wstring&)> onConfirm,
                   std::function<void()> onCancel)
        : onConfirm_(std::move(onConfirm)), onCancel_(std::move(onCancel))
    {
        setLayout(std::make_unique<LayoutImpl>());
        title_ = add<ui::Label>(L"重命名分框", ui::Label::TextType::Heading);
        title_->setHitTransparent(true); // drag handle for the dialog
        title_->setFontSize(14.0f);
        input_ = add<ui::Input>(initial);
        input_->setMaxLength(24);
        cancel_ = add<ui::Button>(L"取消", ui::Button::Kind::Default);
        cancel_->setOnClicked([this] {
            if (onCancel_) {
                onCancel_();
            }
        });
        confirm_ = add<ui::Button>(L"确定", ui::Button::Kind::Primary);
        confirm_->setOnClicked([this] {
            const std::wstring value = input_->text();
            if (!value.empty() && onConfirm_) {
                onConfirm_(value);
            }
        });
        input_->setOnSubmit([this](const std::wstring& value) {
            if (!value.empty() && onConfirm_) {
                onConfirm_(value);
            }
        });
    }

    ui::Size preferredSize() const override { return ui::Size{ 300.0f, 146.0f }; }

private:
    class LayoutImpl : public ui::Layout {
    public:
        void apply(ui::Widget& host) const override
        {
            const auto& kids = host.children();
            if (kids.size() != 4) {
                return;
            }
            kids[0]->setBounds(ui::Rect{ 18.0f, 14.0f, 200.0f, 24.0f });
            kids[1]->setBounds(ui::Rect{ 18.0f, 42.0f, 264.0f, 32.0f });
            kids[2]->setBounds(ui::Rect{ 140.0f, 96.0f, 64.0f, 32.0f });
            kids[3]->setBounds(ui::Rect{ 214.0f, 96.0f, 68.0f, 32.0f });
        }
        ui::Size measure(const ui::Widget&) const override { return ui::Size{ 300.0f, 146.0f }; }
    };

    ui::Label* title_ = nullptr;
    ui::Input* input_ = nullptr;
    ui::Button* cancel_ = nullptr;
    ui::Button* confirm_ = nullptr;
    std::function<void(const std::wstring&)> onConfirm_;
    std::function<void()> onCancel_;
};

class NewBoxPopup : public ui::Page {
public:
    using Confirm = std::function<void(const std::wstring&, std::uint32_t)>;

    NewBoxPopup(Confirm onConfirm, std::function<void()> onCancel)
        : onConfirm_(std::move(onConfirm)), onCancel_(std::move(onCancel))
    {
        setLayout(std::make_unique<LayoutImpl>());
        title_ = add<ui::Label>(L"新建分框", ui::Label::TextType::Heading);
        title_->setHitTransparent(true); // drag handle for the dialog
        title_->setFontSize(14.0f);
        nameInput_ = add<ui::Input>();
        nameInput_->setPlaceholder(L"分框名称");
        for (int i = 0; i < 9; ++i) {
            checks_[i] = add<ui::Checkbox>(core::fileKindLabel(static_cast<core::FileKind>(i)), i == 1 || i == 3);
        }
        cancel_ = add<ui::Button>(L"取消", ui::Button::Kind::Default);
        cancel_->setOnClicked([this] {
            if (onCancel_) {
                onCancel_();
            }
        });
        confirm_ = add<ui::Button>(L"创建", ui::Button::Kind::Primary);
        confirm_->setOnClicked([this] {
            const std::wstring name = nameInput_->text();
            if (name.empty()) {
                return;
            }
            std::uint32_t mask = 0;
            for (int i = 0; i < 9; ++i) {
                if (checks_[i]->checked()) {
                    mask |= core::kindBit(static_cast<core::FileKind>(i));
                }
            }
            if (mask == 0) {
                return;
            }
            if (onConfirm_) {
                onConfirm_(name, mask);
            }
        });
    }

    ui::Size preferredSize() const override { return ui::Size{ 320.0f, 356.0f }; }

private:
    class LayoutImpl : public ui::Layout {
    public:
        void apply(ui::Widget& host) const override
        {
            const auto& kids = host.children();
            if (kids.size() != 13) {
                return;
            }
            kids[0]->setBounds(ui::Rect{ 18.0f, 14.0f, 200.0f, 24.0f });
            kids[1]->setBounds(ui::Rect{ 18.0f, 44.0f, 284.0f, 32.0f });
            for (int i = 0; i < 9; ++i) {
                const int col = i % 3;
                const int row = i / 3;
                kids[2 + i]->setBounds(ui::Rect{ 18.0f + static_cast<float>(col) * 96.0f,
                                                 86.0f + static_cast<float>(row) * 30.0f, 92.0f, 26.0f });
            }
            kids[11]->setBounds(ui::Rect{ 160.0f, 304.0f, 64.0f, 32.0f });
            kids[12]->setBounds(ui::Rect{ 234.0f, 304.0f, 68.0f, 32.0f });
        }
        ui::Size measure(const ui::Widget&) const override { return ui::Size{ 320.0f, 356.0f }; }
    };

    ui::Label* title_ = nullptr;
    ui::Input* nameInput_ = nullptr;
    ui::Checkbox* checks_[9] = {};
    ui::Button* cancel_ = nullptr;
    ui::Button* confirm_ = nullptr;
    Confirm onConfirm_;
    std::function<void()> onCancel_;
};

} // namespace

struct PartitionController::Impl {
    struct Overlay {
        std::unique_ptr<ui::Page> page;
        std::unique_ptr<ui::platform::WindowHost> window;
    };

    explicit Impl(core::PartitionBook* book) : book(book) {}

    core::PartitionBook* book = nullptr;
    bool active = false;
    float scale = 1.0f;
    std::function<void()> onChanged;
    std::vector<Overlay> overlays;
    ui::platform::PopupHost renamePopup_;
    std::unique_ptr<ui::Page> renamePage_;
    ui::platform::PopupHost newPopup_;
    std::unique_ptr<ui::Page> newPage_;

    void notifyChanged()
    {
        if (onChanged) {
            onChanged();
        }
    }

    void layoutOverlay(Overlay& overlay, int index)
    {
        if (index < 0 || index >= static_cast<int>(book->boxes.size()) || overlay.window == nullptr ||
            overlay.page == nullptr) {
            return;
        }
        const core::DesktopPartition& box = book->boxes[static_cast<std::size_t>(index)];
        const float logicalW = std::max(kMinBoxWidth, static_cast<float>(box.width) / scale);
        const float logicalH = box.collapsed ? kHeaderHeight
                                             : std::max(kMinBoxHeight, static_cast<float>(box.height) / scale);
        overlay.window->resize(logicalW, logicalH);
        overlay.page->applyLayout();
        overlay.window->setDraggable(!box.locked);
        overlay.window->setHitTestFilter([this, index](float x, float y) {
            if (index < 0 || index >= static_cast<int>(book->boxes.size())) {
                return false;
            }
            const core::DesktopPartition& b = book->boxes[static_cast<std::size_t>(index)];
            const float w = std::max(kMinBoxWidth, static_cast<float>(b.width) / scale);
            const float h = b.collapsed ? kHeaderHeight : std::max(kMinBoxHeight, static_cast<float>(b.height) / scale);
            if (x < 0.0f || y < 0.0f || x > w || y > h) {
                return false;
            }
            if (y <= kHeaderHeight) {
                return true;
            }
            if (!b.collapsed && !b.locked && x >= w - kGripSize && y >= h - kGripSize) {
                return true;
            }
            return false;
        });
        overlay.window->requestRepaint();
    }

    void resizeOverlayLive(int index, float logicalW, float logicalH)
    {
        if (index < 0 || index >= static_cast<int>(overlays.size()) ||
            index >= static_cast<int>(book->boxes.size())) {
            return;
        }
        core::DesktopPartition& box = book->boxes[static_cast<std::size_t>(index)];
        box.width = static_cast<int>(std::lround(logicalW * scale));
        box.height = static_cast<int>(std::lround(logicalH * scale));
        overlays[static_cast<std::size_t>(index)].window->resize(logicalW, logicalH);
        overlays[static_cast<std::size_t>(index)].page->applyLayout();
        overlays[static_cast<std::size_t>(index)].page->invalidate();
    }

    void destroyOverlays()
    {
        renamePopup_.close();
        renamePage_.reset();
        overlays.clear();
    }

    void createOverlay(int index)
    {
        core::DesktopPartition* box = &book->boxes[static_cast<std::size_t>(index)];
        const float logicalW = std::max(kMinBoxWidth, static_cast<float>(box->width) / scale);
        const float logicalH = box->collapsed ? kHeaderHeight
                                              : std::max(kMinBoxHeight, static_cast<float>(box->height) / scale);
        ui::platform::WindowDesc desc;
        desc.width = logicalW;
        desc.height = logicalH;
        desc.margin = 0.0f;
        desc.topMost = false;
        desc.noActivate = true;
        desc.toolWindow = true;
        desc.draggable = !box->locked;
        desc.snapToWorkArea = false;
        desc.quitOnDestroy = false;
        desc.title = L"青芽桌面分框";

        PartitionCallbacks callbacks;
        callbacks.stateChanged = [this, index] {
            if (index < 0 || index >= static_cast<int>(overlays.size())) {
                return;
            }
            Overlay& overlay = overlays[static_cast<std::size_t>(index)];
            if (auto* page = dynamic_cast<PartitionPage*>(overlay.page.get())) {
                page->refreshChrome();
            }
            layoutOverlay(overlay, index);
            notifyChanged();
        };
        callbacks.resizeTo = [this, index](float w, float h) { resizeOverlayLive(index, w, h); };
        callbacks.resizeFinished = [this] { notifyChanged(); };
        callbacks.rename = [this, index] { openRenamePopup(index); };
        callbacks.remove = [this, index] {
            if (book->removeBox(index)) {
                rebuild();
                notifyChanged();
            }
        };
        callbacks.resetAll = [this] {
            const RECT work = primaryWorkArea();
            book->resetGeometry(work.left, work.top, work.right - work.left, work.bottom - work.top, scale);
            rebuild();
            notifyChanged();
        };
        callbacks.newBox = [this] { openNewBoxPopup(); };

        auto page = std::make_unique<PartitionPage>(box, std::move(callbacks));
        auto window = std::make_unique<ui::platform::WindowHost>(desc);
        window->setRoot(page.get());
        if (window->create()) {
            if (void* host = infra::desktopHostHandle()) {
                SetWindowLongPtrW(static_cast<HWND>(window->nativeHandle()), GWLP_HWNDPARENT,
                                  reinterpret_cast<LONG_PTR>(host));
            }
            window->moveTo(static_cast<float>(box->x), static_cast<float>(box->y));
            window->setOnMoved([this, index](ui::Point pos) {
                if (index < 0 || index >= static_cast<int>(book->boxes.size())) {
                    return;
                }
                book->boxes[static_cast<std::size_t>(index)].x = static_cast<int>(std::lround(pos.x));
                book->boxes[static_cast<std::size_t>(index)].y = static_cast<int>(std::lround(pos.y));
                notifyChanged();
            });
            layoutOverlay(overlays.emplace_back(Overlay{ std::move(page), std::move(window) }), index);
            overlays.back().window->show();
            // Keep the fence above desktop icons (its owner is the desktop host) yet at
            // the bottom of the normal z-order so regular app windows cover it.
            if (HWND hwnd = static_cast<HWND>(overlays.back().window->nativeHandle())) {
                SetWindowPos(hwnd, HWND_BOTTOM, 0, 0, 0, 0, SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
    }

    void rebuild()
    {
        destroyOverlays();
        if (!active) {
            return;
        }
        scale = desktopScale();
        if (book == nullptr) {
            return;
        }
        overlays.reserve(book->boxes.size());
        for (int i = 0; i < static_cast<int>(book->boxes.size()); ++i) {
            createOverlay(i);
        }
    }

    void openRenamePopup(int index)
    {
        if (index < 0 || index >= static_cast<int>(book->boxes.size())) {
            return;
        }
        const core::DesktopPartition& box = book->boxes[static_cast<std::size_t>(index)];
        if (box.locked) {
            return;
        }
        auto page = std::make_unique<RenameBoxPopup>(
            box.name,
            [this, index](const std::wstring& name) {
                if (book->renameBox(index, name)) {
                    renamePopup_.close();
                    rebuild();
                    notifyChanged();
                }
            },
            [this] { renamePopup_.close(); });
        renamePage_ = std::move(page);
        const ui::Rect anchor{ static_cast<float>(box.x) / scale + 12.0f, static_cast<float>(box.y) / scale,
                               140.0f, kHeaderHeight };
        renamePopup_.open(renamePage_.get(), anchor, scale, ui::platform::PopupHost::HorizontalAlign::Start, 6.0f, true);
    }

    void openNewBoxPopup()
    {
        if (book == nullptr) {
            return;
        }
        auto page = std::make_unique<NewBoxPopup>(
            [this](const std::wstring& name, std::uint32_t mask) {
                const RECT work = workAreaForCursor();
                if (book->addBox(name, mask, work.left, work.top, work.right - work.left, work.bottom - work.top,
                                 scale)) {
                    newPopup_.close();
                    rebuild();
                    notifyChanged();
                }
            },
            [this] { newPopup_.close(); });
        newPage_ = std::move(page);
        POINT cursor{};
        GetCursorPos(&cursor);
        const ui::Rect anchor{ static_cast<float>(cursor.x) / scale, static_cast<float>(cursor.y) / scale, 1.0f, 1.0f };
        newPopup_.open(newPage_.get(), anchor, scale, ui::platform::PopupHost::HorizontalAlign::Start, 0.0f, true);
    }
};

PartitionController::PartitionController(core::PartitionBook* book) : impl_(std::make_unique<Impl>(book)) {}

PartitionController::~PartitionController()
{
    impl_->destroyOverlays();
}

void PartitionController::setOnChanged(std::function<void()> callback)
{
    impl_->onChanged = std::move(callback);
}

void PartitionController::ensureDefaults()
{
    if (impl_->book == nullptr) {
        return;
    }
    impl_->scale = desktopScale();
    const RECT work = primaryWorkArea();
    impl_->book->ensureDefaults(work.left, work.top, work.right - work.left, work.bottom - work.top, impl_->scale);
}

void PartitionController::sync(bool active)
{
    impl_->active = active;
    impl_->rebuild();
}

void PartitionController::rebuild()
{
    impl_->rebuild();
}

bool PartitionController::active() const
{
    return impl_->active;
}

void PartitionController::openNewBoxPopup()
{
    impl_->openNewBoxPopup();
}

} // namespace app