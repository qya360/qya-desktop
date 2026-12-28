#include "app/app_host.h"

#include "capture_overlay.h"
#include "desktop_layer_host.h"
#include "pin_window_host.h"

#include <windows.h>
#include <shlobj.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <memory>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

#include "privacy/sensitive_detector.h"
#include "app/pages/common/brand_assets.h"
#include "app/pages/note_palette.h"
#include "app/services/suite_migrator.h"
#include "config/config_store.h"
#include "reminder/reminder_toast.h"
#include "reminder/windows_toast.h"
#include "reminder/toast_activation.h"
#include "fs/desktop_files.h"
#include "fs/mft_snapshot.h"
#include "shell/auto_start.h"
#include "win32/clipboard_text.h"
#include "shell/desktop_icons.h"
#include "shell/folder_dialog.h"
#include "win32/gamma.h"
#include "input/global_hotkey.h"
#include "ocr/ocr.h"
#include "capture/screen_capture.h"
#include "shell/search_task.h"
#include "shell/tray_icon.h"
#include "capture/ui_automation.h"

namespace app {

using namespace ui;

namespace {
bool dndActive(const core::ItemsStore& store)
{
    if (store.setting(L"notify_dnd", L"0") != L"1") {
        return false;
    }
    int startHour = 22, startMinute = 0, endHour = 8, endMinute = 0;
    swscanf_s(store.setting(L"notify_dnd_start", L"22:00").c_str(), L"%d:%d", &startHour, &startMinute);
    swscanf_s(store.setting(L"notify_dnd_end", L"08:00").c_str(), L"%d:%d", &endHour, &endMinute);
    SYSTEMTIME st{};
    GetLocalTime(&st);
    const int now = st.wHour * 60 + st.wMinute;
    const int start = startHour * 60 + startMinute;
    const int end = endHour * 60 + endMinute;
    if (start <= end) {
        return now >= start && now < end;
    }
    return now >= start || now < end;
}
} // namespace

struct CaptureOcrJob {
    std::mutex mutex;
    bool done = false;
    infra::OcrOutcome outcome;
};

struct CapturePrivacyJob {
    std::mutex mutex;
    bool done = false;
    int width = 0;
    int height = 0;
    infra::OcrOutcome outcome;
};

struct LongCaptureState {
    int x = 0;
    int y = 0;
    int w = 0;
    int h = 0;
    HWND target = nullptr;
    int scrollX = 0;
    int scrollY = 0;
    int notches = 3;
    std::vector<unsigned char> stitched;
    int stitchedHeight = 0;
    std::vector<unsigned char> lastFrame;
    int holdRows = 0;
    int pendingCount = 0;
    int frames = 1;
    int maxHeight = 12000;
    bool heightLimited = false;
    bool hudExcluded = false;
    bool finishPending = false;
    bool cancelled = false;
};

namespace {

class LongHudLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        const auto& kids = host.children();
        if (kids.size() < 4) {
            return;
        }
        const float w = host.width();
        kids[0]->setBounds(Rect{ 20.0f, 12.0f, std::max(0.0f, w - 40.0f), 24.0f });
        kids[1]->setBounds(Rect{ 20.0f, 42.0f, std::max(0.0f, w - 170.0f), 20.0f });
        kids[2]->setBounds(Rect{ w - 146.0f, 38.0f, 64.0f, 28.0f });
        kids[3]->setBounds(Rect{ w - 74.0f, 38.0f, 58.0f, 28.0f });
    }

    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
};

bool captureRegionBgra(int x, int y, int width, int height, std::vector<unsigned char>& outPixels,
                       int& outWidth, int& outHeight)
{
    infra::ScreenSnapshot snapshot;
    if (!snapshot.capture(x, y, width, height)) {
        return false;
    }
    if (!snapshot.copyBgra(outPixels, outWidth, outHeight)) {
        return false;
    }
    return outWidth == width && outHeight == height;
}

bool longFramesDiffer(const unsigned char* a, const unsigned char* b, int width, int height)
{
    const int xLeft = 3;
    const int xRight = std::max(xLeft + 1, width - std::min(22, width / 8));
    const int stepX = std::max(1, (xRight - xLeft) / 48);
    const int stepY = std::max(1, height / 64);
    long long total = 0;
    int count = 0;
    int differing = 0;
    for (int y = 2; y < height - 2; y += stepY) {
        for (int x = xLeft; x < xRight; x += stepX) {
            const unsigned char* pa = a + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                           static_cast<std::size_t>(x)) *
                                              4u;
            const unsigned char* pb = b + (static_cast<std::size_t>(y) * static_cast<std::size_t>(width) +
                                           static_cast<std::size_t>(x)) *
                                              4u;
            const int diff = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0])) +
                             std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1])) +
                             std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
            total += diff;
            ++count;
            if (diff > 45) {
                ++differing;
            }
        }
    }
    if (count == 0) {
        return true;
    }
    const double average = static_cast<double>(total) / (static_cast<double>(count) * 3.0);
    const double differingFraction = static_cast<double>(differing) / static_cast<double>(count);
    return average > 1.5 || differingFraction > 0.02;
}

int findVerticalOverlap(const unsigned char* stitched, int stitchedHeight,
                        const unsigned char* frame, int width, int height)
{
    const int minOverlap = std::max(24, height / 10);
    const int maxOverlap = std::min(height - 1, stitchedHeight);
    if (maxOverlap < minOverlap) {
        return -1;
    }
    const int xLeft = 3;
    // Skip the right margin where floating page widgets (recommend/share buttons) often sit.
    const int rightGuard = std::min(std::max(22, width / 6), std::max(1, width / 3));
    const int xRight = std::max(xLeft + 1, width - rightGuard);
    const int colStep = std::max(2, (xRight - xLeft) / 160);
    const std::size_t stride = static_cast<std::size_t>(width) * 4u;

    auto rowActivity = [&](const unsigned char* base, int row) {
        const unsigned char* pixels = base + static_cast<std::size_t>(row) * stride;
        int activity = 0;
        for (int x = xLeft; x < xRight; x += colStep) {
            const unsigned char* px = pixels + static_cast<std::size_t>(x) * 4u;
            const int gray = (static_cast<int>(px[2]) * 299 + static_cast<int>(px[1]) * 587 +
                              static_cast<int>(px[0]) * 114) /
                             1000;
            activity += std::max(0, 248 - gray);
        }
        return activity;
    };

    // Row darkness profiles first narrow thousands of shift candidates to a handful;
    // this keeps sparse pages (long white gaps between text rows) from matching on blank rows.
    std::vector<int> prevActivity(static_cast<std::size_t>(stitchedHeight), 0);
    for (int y = 0; y < stitchedHeight; ++y) {
        prevActivity[static_cast<std::size_t>(y)] = rowActivity(stitched, y);
    }
    std::vector<int> frameActivity(static_cast<std::size_t>(maxOverlap), 0);
    for (int y = 0; y < maxOverlap; ++y) {
        frameActivity[static_cast<std::size_t>(y)] = rowActivity(frame, y);
    }

    struct Candidate {
        int k = -1;
        double score = 1e9;
    };
    Candidate top[5];
    for (int k = minOverlap; k <= maxOverlap; ++k) {
        const int prevBase = stitchedHeight - k;
        long long activityDiff = 0;
        for (int r = 0; r < k; ++r) {
            activityDiff += std::abs(frameActivity[static_cast<std::size_t>(r)] -
                                     prevActivity[static_cast<std::size_t>(prevBase + r)]);
        }
        const double score = static_cast<double>(activityDiff) / static_cast<double>(k);
        if (score < top[4].score) {
            top[4] = Candidate{ k, score };
            for (int i = 4; i > 0 && top[i].score < top[i - 1].score; --i) {
                std::swap(top[i], top[i - 1]);
            }
        }
    }

    auto verify = [&](int k, double& average, double& mismatch) {
        long long total = 0;
        int count = 0;
        int mismatched = 0;
        const int prevBase = stitchedHeight - k;
        for (int r = 0; r < k; ++r) {
            const unsigned char* pf = frame + static_cast<std::size_t>(r) * stride;
            const unsigned char* ps = stitched + static_cast<std::size_t>(prevBase + r) * stride;
            for (int x = xLeft; x < xRight; x += colStep) {
                const unsigned char* pa = pf + static_cast<std::size_t>(x) * 4u;
                const unsigned char* pb = ps + static_cast<std::size_t>(x) * 4u;
                const int diff = std::abs(static_cast<int>(pa[0]) - static_cast<int>(pb[0])) +
                                 std::abs(static_cast<int>(pa[1]) - static_cast<int>(pb[1])) +
                                 std::abs(static_cast<int>(pa[2]) - static_cast<int>(pb[2]));
                total += diff;
                ++count;
                if (diff > 60) {
                    ++mismatched;
                }
            }
        }
        if (count == 0) {
            average = 1e9;
            mismatch = 1.0;
            return;
        }
        average = static_cast<double>(total) / (static_cast<double>(count) * 3.0);
        mismatch = static_cast<double>(mismatched) / static_cast<double>(count);
    };

    int bestK = -1;
    double bestScore = 1e9;
    int relaxedK = -1;
    double relaxedScore = 1e9;
    for (const Candidate& candidate : top) {
        if (candidate.k < 0) {
            continue;
        }
        double average = 0.0;
        double mismatch = 0.0;
        verify(candidate.k, average, mismatch);
        const double pixelScore = average + mismatch * 80.0;
        if (average <= 16.0 && mismatch <= 0.10 && pixelScore < bestScore) {
            bestScore = pixelScore;
            bestK = candidate.k;
        } else if (average <= 24.0 && mismatch <= 0.22 && pixelScore < relaxedScore) {
            relaxedScore = pixelScore;
            relaxedK = candidate.k;
        }
    }
    return bestK >= 0 ? bestK : relaxedK;
}

HWND longCaptureTargetAt(const POINT& point)
{
    HWND under = WindowFromPoint(point);
    if (under == nullptr) {
        return nullptr;
    }
    wchar_t cls[128]{};
    GetClassNameW(under, cls, static_cast<int>(std::size(cls)));
    HWND root = GetAncestor(under, GA_ROOT);
    wchar_t rootCls[128]{};
    if (root != nullptr) {
        GetClassNameW(root, rootCls, static_cast<int>(std::size(rootCls)));
    }
    const std::wstring underClass(cls);
    const std::wstring rootClass(rootCls);
    const bool singleSurfaceShell = underClass.find(L"Chrome_WidgetWin") != std::wstring::npos ||
                                    rootClass.find(L"Chrome_WidgetWin") != std::wstring::npos;
    if (singleSurfaceShell && root != nullptr) {
        return root;
    }
    return under;
}

} // namespace

namespace {

using DwmGetWindowAttributeFn = HRESULT(WINAPI*)(HWND, DWORD, void*, DWORD);

DwmGetWindowAttributeFn dwmExtendedBoundsProc()
{
    static DwmGetWindowAttributeFn proc = [] {
        HMODULE module = LoadLibraryW(L"dwmapi.dll");
        if (module == nullptr) {
            return static_cast<DwmGetWindowAttributeFn>(nullptr);
        }
        return reinterpret_cast<DwmGetWindowAttributeFn>(GetProcAddress(module, "DwmGetWindowAttribute"));
    }();
    return proc;
}

bool captureWindowBounds(HWND hwnd, RECT& out)
{
    constexpr DWORD kDwmwaExtendedFrameBounds = 9;
    if (DwmGetWindowAttributeFn proc = dwmExtendedBoundsProc()) {
        RECT extended{};
        if (SUCCEEDED(proc(hwnd, kDwmwaExtendedFrameBounds, &extended, sizeof(extended))) &&
            extended.right > extended.left && extended.bottom > extended.top) {
            out = extended;
            return true;
        }
    }
    return GetWindowRect(hwnd, &out) != FALSE && out.right > out.left && out.bottom > out.top;
}

bool sameWinRect(const RECT& a, const RECT& b)
{
    return a.left == b.left && a.top == b.top && a.right == b.right && a.bottom == b.bottom;
}

class AboutPopupPage : public Page {
public:
    explicit AboutPopupPage(std::function<void()> onClose)
    {
        (void)onClose;
        class AboutLayout : public Layout {
        public:
            void apply(Widget& host) const override
            {
                const auto& kids = host.children();
                if (kids.size() < 8) {
                    return;
                }
                const float w = host.width();
                kids[0]->setBounds(Rect{ w * 0.5f - 29.0f, 22.0f, 58.0f, 58.0f });
                kids[1]->setBounds(Rect{ 0.0f, 88.0f, w, 24.0f });
                kids[2]->setBounds(Rect{ 0.0f, 114.0f, w, 18.0f });
                kids[3]->setBounds(Rect{ 28.0f, 142.0f, w - 56.0f, 40.0f });
                kids[4]->setBounds(Rect{ 0.0f, 190.0f, w, 18.0f });
                kids[5]->setBounds(Rect{ 34.0f, 222.0f, w - 68.0f, 20.0f });
                kids[6]->setBounds(Rect{ 34.0f, 248.0f, w - 68.0f, 20.0f });
                kids[7]->setBounds(Rect{ 34.0f, 274.0f, w - 68.0f, 20.0f });
            }
            Size measure(const Widget&) const override { return Size{ 320.0f, 306.0f }; }
        };
        setLayout(std::make_unique<AboutLayout>());

        auto* logo = add<ImageView>(brand::productIcon());
        logo->setHitTransparent(true);

        auto* name = add<Label>(L"青芽桌面助手", Label::TextType::Title);
        name->setFontSize(16.0f);
        name->setTextAlign(TextAlign::Center);
        name->setHitTransparent(true);

        auto* version = add<Label>(L"版本 1.1.0", Label::TextType::Caption);
        version->setFontSize(11.0f);
        version->setTextAlign(TextAlign::Center);
        version->setHitTransparent(true);

        auto* desc = add<Label>(
            L"桌面整理、文件搜索、截图、便签待办，四个工具集中在一个入口。",
            Label::TextType::Secondary);
        desc->setFontSize(11.5f);
        desc->setTextAlign(TextAlign::Center);
        desc->setHitTransparent(true);

        auto* copyright = add<Label>(L"© 2026 QYa", Label::TextType::Caption);
        copyright->setFontSize(11.0f);
        copyright->setTextAlign(TextAlign::Center);
        copyright->setHitTransparent(true);

        auto addLink = [this](const std::wstring& label, const std::wstring& url) {
            auto* row = add<Label>(label + L"  " + url, Label::TextType::Body);
            row->setFontSize(10.5f);
            row->setColor(Color::rgb(0xB9, 0xD3, 0xF2));
            row->setHitTransparent(true);
            return row;
        };
        addLink(L"Gitee", L"https://gitee.com/qya360/qya-desktop");
        addLink(L"GitHub", L"https://github.com/qya360/qya-desktop");
        addLink(L"官网", L"https://qya360.com");
    }
};

class FullFillLayout : public Layout {
public:
    void apply(Widget& host) const override
    {
        if (!host.children().empty()) {
            host.children().front()->setBounds(Rect{ 0.0f, 0.0f, host.width(), host.height() });
        }
    }
    Size measure(const Widget& host) const override { return Size{ host.width(), host.height() }; }
};

} // namespace

AppHost::AppHost() = default;

AppHost::~AppHost()
{
    shutdown();
}

bool AppHost::start(bool openNewPartition)
{
    if (started_) {
        return true;
    }
    // Merge standalone suite databases before loading any configuration or items.
    SuiteMigrator::runOnce();
    settings_ = infra::ConfigStore::loadSettings();
    // One-time migration for existing profiles: turn on startup by default and
    // move the panel to the new initial spot (top edge, 100px right clearance).
    if (settings_.configRevision < 2) {
        settings_.configRevision = 2;
        settings_.autoStart = true;
        settings_.homeX = INT_MIN;
        settings_.homeY = INT_MIN;
        infra::ConfigStore::saveSettings(settings_);
    }
    const std::wstring categoriesText = infra::ConfigStore::loadText(infra::ConfigStore::categoriesPath());
    if (!categoriesText.empty()) {
        categoryBook_.parse(categoriesText);
    }
    const bool dbOpened = itemsStore_.openDatabase(infra::ConfigStore::databasePath());
    if (!dbOpened || !itemsStore_.databaseHadContent()) {
        bool migrated = false;
        const std::wstring todosText = infra::ConfigStore::loadText(infra::ConfigStore::todosPath());
        if (!todosText.empty()) {
            itemsStore_.parseTodos(todosText);
            migrated = true;
        }
        const std::wstring notesText = infra::ConfigStore::loadText(infra::ConfigStore::notesPath());
        if (!notesText.empty()) {
            itemsStore_.parseNotes(notesText);
            migrated = true;
        }
        if (migrated && dbOpened) {
            itemsStore_.saveDatabase();
        }
    }
    const std::wstring partitionsText = infra::ConfigStore::loadText(infra::ConfigStore::partitionsPath());
    if (!partitionsText.empty()) {
        partitionBook_.parse(partitionsText);
    }
    partitions_.ensureDefaults();
    if (partitionsText.empty()) {
        persistPartitions();
    }
    partitions_.setOnChanged([this] {
        persistPartitions();
        runOrganizeNow(false);
    });

    infra::setAutoStartEnabled(settings_.autoStart);
    refreshEyeFromSystem();

    const theme::Tokens& t = theme::tokens();
    platform::WindowDesc desc;
    desc.width = HomePage::kPanelWidth;
    desc.height = HomePage::kPanelHeight;
    desc.margin = t.windowMargin;
    desc.topMost = false;
    desc.stayOnBottom = true; // desktop widget: sits below normal application windows, above the desktop layer
    desc.noActivate = true;
    desc.toolWindow = true;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.snapThreshold = 28.0f;
    desc.snapInset = 0.0f; // snapped edges sit flush against the work-area edge
    desc.quitOnDestroy = true;
    desc.title = L"桌面助手";

    homeWindow_ = std::make_unique<ext::GlassWindowHost>(desc);
    home_.setOnToggleFold([this](bool collapsed) {
        if (homeWindow_) {
            homeWindow_->resize(HomePage::kPanelWidth,
                                collapsed ? HomePage::kCollapsedHeight : HomePage::kPanelHeight);
        }
    });
    home_.setOnAction([this](HomePage::Action action) { handleHomeAction(action); });
    home_.setOnMenu([this](const std::wstring& key) { handleHomeMenu(key); });
    home_.setOnAddTodo([this] { openItems(0); });
    home_.setOnScreenshotHover([this](bool hover, const Rect& tileBounds) {
        if (!hover || !homeWindow_) {
            if (hoverTip_) {
                hoverTip_->hide();
            }
            return;
        }
        if (!hoverTip_) {
            hoverTip_ = std::make_unique<ext::HoverTipHost>();
        }
        const float scale = homeWindow_->dpiScale();
        const Point origin = homeWindow_->position();
        const Rect anchor{ origin.x + tileBounds.x * scale, origin.y + tileBounds.y * scale,
                           tileBounds.width * scale, tileBounds.height * scale };
        hoverTip_->show(L"截图  " + settings_.screenshotHotkey, anchor, scale);
    });
    home_.setOnWeatherHover([this](bool hover, const Rect& anchorBounds) {
        weatherHovering_ = hover;
        weatherHoverAnchor_ = anchorBounds;
        if (!hover || !homeWindow_) {
            if (hoverTip_) {
                hoverTip_->hide();
            }
            onWeatherHover(false, anchorBounds);
            return;
        }
        onWeatherHover(true, anchorBounds);
    });
    homeWindow_->setRoot(&home_);
    if (!homeWindow_->create()) {
        homeWindow_.reset();
        return false;
    }
    windows_.registerWindow(kHomeWindowId, homeWindow_.get());
    const UINT newPartitionMessage = RegisterWindowMessageW(L"QingyaDesktopAssistant.NewPartition");
    const UINT showHomeMessage = RegisterWindowMessageW(L"QingyaDesktopAssistant.ShowHome");
    const UINT exitForUninstallMessage = RegisterWindowMessageW(L"QingyaDesktopAssistant.ExitForUninstall");
    featureClosedMessage_ = RegisterWindowMessageW(L"QingyaDesktopAssistant.FeatureClosed");
    weatherMessage_ = RegisterWindowMessageW(L"QingyaDesktopAssistant.WeatherResult");
    constexpr UINT kDesktopChangedMessage = WM_APP + 0x2D;
    homeWindow_->setMessageHook([this, newPartitionMessage, showHomeMessage, exitForUninstallMessage, kDesktopChangedMessage](
                                    unsigned message, std::uintptr_t wParam, std::intptr_t lParam) {
        if (message == newPartitionMessage) {
            partitions_.openNewBoxPopup();
            return true;
        }
        if (message == showHomeMessage) {
            handleHomeMenu(L"show");
            return true;
        }
        if (message == exitForUninstallMessage) {
            // Uninstall is driven from msiexec's embedded UI thread; let the normal
            // message pump unwind so shutdown() removes the tray icon and all windows.
            PostQuitMessage(0);
            return true;
        }
        if (featureClosedMessage_ != 0 && message == featureClosedMessage_) {
            handleFeatureClosed(reinterpret_cast<const wchar_t*>(wParam));
            return true;
        }
        if (weatherMessage_ != 0 && message == weatherMessage_) {
            std::unique_ptr<WeatherData> data(reinterpret_cast<WeatherData*>(lParam));
            if (data) {
                applyWeather(*data);
            }
            return true;
        }
        if (message == kDesktopChangedMessage) {
            // Ignore notifications generated by our own placement pass.
            if (GetTickCount64() - lastOrganizeTick_ < 1500) {
                return true;
            }
            if (desktopWatchTimer_.running()) {
                desktopWatchTimer_.stop();
            }
            desktopWatchTimer_.start(450, [this] {
                desktopWatchTimer_.stop();
                if (started_ && !exiting_ && settings_.autoOrganize) {
                    runOrganizeNow(false);
                }
            });
            return true;
        }
        return false;
    });

    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = homeWindow_->dpiScale();
    const float physicalW = (desc.width + desc.margin * 2.0f) * scale;
    const float physicalH = (desc.height + desc.margin * 2.0f) * scale;
    // Default position: snapped to the top edge (no gap), with 100 logical px free
    // space between the visible panel's right edge and the work-area right edge.
    const float defaultRightGap = 100.0f * scale;
    const float marginPx = desc.margin * scale;
    float homeX = static_cast<float>(workArea.right) - defaultRightGap - desc.width * scale - marginPx;
    float homeY = static_cast<float>(workArea.top) - marginPx;
    if (settings_.homeX != INT_MIN && settings_.homeY != INT_MIN) {
        const float savedX = static_cast<float>(settings_.homeX);
        const float savedY = static_cast<float>(settings_.homeY);
        // Restore the saved spot only if a usable part is still on the work area.
        const bool visible = savedX + physicalW > static_cast<float>(workArea.left) + 40.0f &&
                             savedX < static_cast<float>(workArea.right) - 40.0f &&
                             savedY + physicalH > static_cast<float>(workArea.top) + 40.0f &&
                             savedY < static_cast<float>(workArea.bottom) - 40.0f;
        if (visible) {
            homeX = savedX;
            homeY = savedY;
        }
    }
    // The visible panel may touch any work-area edge; only the transparent shadow
    // margin is allowed to extend past the screen.
    homeX = std::clamp(homeX, static_cast<float>(workArea.left) - marginPx,
                       static_cast<float>(workArea.right) - desc.width * scale - marginPx);
    homeY = std::clamp(homeY, static_cast<float>(workArea.top) - marginPx,
                       static_cast<float>(workArea.bottom) - desc.height * scale - marginPx);
    homeWindow_->moveTo(homeX, homeY);
    homeWindow_->setOnMoved([this](Point pos) {
        settings_.homeX = static_cast<int>(std::lround(pos.x));
        settings_.homeY = static_cast<int>(std::lround(pos.y));
        persistSettings();
    });
    homeWindow_->show();
    if (!settings_.showDesktopWidget) {
        homeWindow_->hide();
    }

    tray_ = std::make_unique<infra::TrayIcon>();
    tray_->install(L"青芽桌面助手", [this](const std::wstring& key) { handleTrayAction(key); });
    hotkey_ = std::make_unique<infra::GlobalHotkey>();
    hotkey_->bind(settings_.screenshotHotkey, [this] { startScreenshot(); });
    quickNoteHotkey_ = std::make_unique<infra::GlobalHotkey>();
    quickNoteHotkey_->bind(L"Ctrl+Alt+N", [this] {
        openItems(1);
        if (itemsPage_ != nullptr) {
            itemsPage_->beginQuickNote();
            if (itemsWindow_ != nullptr) {
                itemsWindow_->activate();
            }
        }
    });

    weatherService_ = std::make_unique<WeatherService>();
    weatherService_->start([this](const WeatherData& data) {
        if (exiting_ || !homeWindow_) {
            return;
        }
        if (HWND hwnd = static_cast<HWND>(homeWindow_->nativeHandle())) {
            auto* copy = new WeatherData(data);
            if (!PostMessageW(hwnd, weatherMessage_, 0, reinterpret_cast<LPARAM>(copy))) {
                delete copy;
            }
        }
    });
    weatherTimer_.start(60000, [this] {
        ++weatherTicks_;
        if (weatherService_ && (weatherTicks_ % 15 == 0 || !weather_.available || weather_.offline)) {
            weatherService_->refresh();
        }
    });

    clockTimer_.start(1000, [this] {
        if (started_) {
            home_.refreshClock();
        }
    });
    itemsReminderTimer_.start(5000, [this] { checkItemReminders(); });
    pollToastActivation();
    for (const core::NoteItem& note : itemsStore_.notes()) {
        if (note.sticky && note.deletedAt == 0) {
            syncStickyCard(note.id);
        }
    }
    updateReminderTimer();
    started_ = true;

    // Startup desktop organization (user requirement): run silently once at launch.
    if (settings_.organizeMode == static_cast<int>(core::OrganizeMode::CustomPartition)) {
        partitions_.sync(true);
    }
    if (settings_.autoOrganize) {
        runOrganizeNow(false);
    }
    infra::registerDesktopContextMenu();
    if (homeWindow_ && homeWindow_->nativeHandle() != nullptr) {
        PIDLIST_ABSOLUTE desktopPidl = nullptr;
        if (SUCCEEDED(SHGetSpecialFolderLocation(nullptr, CSIDL_DESKTOP, &desktopPidl)) && desktopPidl != nullptr) {
            SHChangeNotifyEntry entry{};
            entry.pidl = desktopPidl;
            entry.fRecursive = TRUE;
            desktopWatchPidl_ = desktopPidl;
            desktopWatchRegistration_ = SHChangeNotifyRegister(
                static_cast<HWND>(homeWindow_->nativeHandle()),
                SHCNRF_ShellLevel | SHCNRF_InterruptLevel,
                SHCNE_CREATE | SHCNE_DELETE | SHCNE_RENAMEITEM | SHCNE_RENAMEFOLDER | SHCNE_MKDIR | SHCNE_RMDIR |
                    SHCNE_UPDATEDIR,
                kDesktopChangedMessage, 1, &entry);
        }
    }
    if (openNewPartition) {
        partitions_.openNewBoxPopup();
    }
    return true;
}

void AppHost::shutdown()
{
    if (!started_ && homeWindow_ == nullptr && tray_ == nullptr) {
        return;
    }
    exiting_ = true;
    started_ = false;
    clockTimer_.stop();
    itemsReminderTimer_.stop();
    stickyCloseTimer_.stop();
    stickyCards_.clear();
    weatherTimer_.stop();
    desktopWatchTimer_.stop();
    if (desktopWatchRegistration_ != 0) {
        SHChangeNotifyDeregister(desktopWatchRegistration_);
        desktopWatchRegistration_ = 0;
    }
    if (desktopWatchPidl_ != nullptr) {
        CoTaskMemFree(desktopWatchPidl_);
        desktopWatchPidl_ = nullptr;
    }
    if (weatherService_) {
        weatherService_->stop();
        weatherService_.reset();
    }
    reminderTimer_.stop();
    reminderHideTimer_.stop();
    longCaptureTimer_.stop();
    longCaptureFinishTimer_.stop();
    if (longEscHotkey_) {
        longEscHotkey_->unbind();
        longEscHotkey_.reset();
    }
    destroyLongHud();
    longCapture_.reset();
    captureOcrPollTimer_.stop();
    captureOcrJob_.reset();
    capturePrivacyPollTimer_.stop();
    capturePrivacyJob_.reset();
    if (tray_) {
        tray_->remove();
        tray_.reset();
    }
    if (hotkey_) {
        hotkey_->unbind();
        hotkey_.reset();
    }
    if (quickNoteHotkey_) {
        quickNoteHotkey_->unbind();
        quickNoteHotkey_.reset();
    }
    aboutPopup_.close();
    aboutPage_.reset();
    partitions_.sync(false);
    for (auto& pin : pinWindows_) {
        if (pin) {
            pin->closePinned();
        }
    }
    pinWindows_.clear();
    if (captureLayer_) {
        captureLayer_->dismiss();
        captureLayer_.reset();
    }
    capturePage_.reset();
    captureOverlay_ = nullptr;
    windows_.closeAll();
    searchWindow_.reset();
    searchPage_.reset();
    categoryWindow_.reset();
    categoryPage_.reset();
    eyeWindow_.reset();
    eyePage_.reset();
    itemsWindow_.reset();
    itemsPage_.reset();
    settingsWindow_.reset();
    settingsPage_.reset();
    recycleWindow_.reset();
    recyclePage_.reset();
    reminderWindow_.reset();
    reminderPage_.reset();
    reminderLabel_ = nullptr;
    weatherPanel_.reset();
    homeWindow_.reset();
    infra::GammaController::instance().restore();
    exiting_ = false;
}

void AppHost::persistSettings()
{
    infra::ConfigStore::saveSettings(settings_);
    if (hotkey_) {
        hotkey_->bind(settings_.screenshotHotkey, [this] { startScreenshot(); });
    }
    const bool custom = settings_.organizeMode == static_cast<int>(core::OrganizeMode::CustomPartition);
    if (partitions_.active() != custom) {
        partitions_.sync(custom);
    }
}

void AppHost::persistPartitions()
{
    infra::ConfigStore::saveText(infra::ConfigStore::partitionsPath(), partitionBook_.serialize());
}

void AppHost::persistCategories()
{
    infra::ConfigStore::saveText(infra::ConfigStore::categoriesPath(), categoryBook_.serialize());
}

void AppHost::persistTodos()
{
    itemsStore_.saveDatabase();
}

void AppHost::persistNotes()
{
    itemsStore_.saveDatabase();
}

void AppHost::checkItemReminders()
{
    if (exiting_) {
        return;
    }
    pollToastActivation();
    const std::vector<core::DueReminder> due = itemsStore_.dueReminders();
    if (due.empty()) {
        return;
    }
    if (dndActive(itemsStore_)) {
        bool any = false;
        for (const core::DueReminder& reminder : due) {
            any = itemsStore_.markReminderNotified(reminder) || any;
        }
        if (any) {
            itemsStore_.saveDatabase();
        }
        return;
    }
    const bool soundOn = itemsStore_.setting(L"notify_sound", L"1") != L"0";
    int shown = 0;
    bool changed = false;
    for (const core::DueReminder& reminder : due) {
        if (shown >= 3) {
            break;
        }
        if (!itemsStore_.markReminderNotified(reminder)) {
            continue;
        }
        changed = true;
        ++shown;
        const core::DueReminder captured = reminder;
        const std::wstring title = (captured.note ? L"便签提醒 · " : L"待办提醒 · ") + captured.title;
        std::wstring body = captured.subtitle;
        if (!captured.timeText.empty()) {
            body += (body.empty() ? L"" : L" · ") + captured.timeText;
        }
        const wchar_t* kind = captured.note ? L"note" : L"todo";
        const std::wstring idText = std::to_wstring(captured.id);
        const std::wstring basePath = std::wstring(kind) + L"/" + idText;
        std::vector<infra::ToastAction> actions;
        if (captured.note) {
            actions.push_back(infra::ToastAction{ L"知道了", L"dismiss/" + basePath });
        } else {
            actions.push_back(infra::ToastAction{ L"完成", L"complete/" + basePath });
        }
        actions.push_back(infra::ToastAction{ L"10分钟后", L"snooze/" + basePath + L"/10" });
        actions.push_back(infra::ToastAction{ L"1小时后", L"snooze/" + basePath + L"/60" });
        itemsStore_.addNotificationHistory(title, body);
        const bool systemShown = infra::WindowsToast::show(L"QYa.DesktopAssistant", L"青芽桌面助手", title, body,
                                                           L"qya-desktop", L"open/" + basePath, actions,
                                                           !soundOn);
        if (!systemShown) {
            infra::ReminderToast::show(title, captured.subtitle, captured.timeText, [this, captured](int minutes) {
                if (itemsStore_.snoozeReminder(captured.note, captured.id, minutes)) {
                    itemsStore_.saveDatabase();
                    if (itemsPage_ != nullptr) {
                        itemsPage_->refreshAll();
                    }
                }
            }, [this, captured] {
                openItems(captured.note ? 1 : 0);
                if (itemsPage_ != nullptr) {
                    if (captured.note) {
                        itemsPage_->openNoteById(captured.id);
                    } else {
                        itemsPage_->openTodoById(captured.id);
                    }
                }
            });
        }
    }
    if (changed) {
        itemsStore_.saveDatabase();
    }
}

void AppHost::pollToastActivation()
{
    const std::wstring uri =
        infra::takeToastActivation(infra::toastPendingPath(L"qingya_desktop_toast.txt"));
    infra::ToastActivation activation;
    if (!infra::parseToastActivation(uri, activation)) {
        return;
    }
    if (activation.action == L"open") {
        openItems(activation.kind == L"note" ? 1 : 0);
        if (itemsPage_ != nullptr) {
            if (activation.kind == L"note") {
                itemsPage_->openNoteById(activation.id);
            } else {
                itemsPage_->openTodoById(activation.id);
            }
        }
        return;
    }
    if (activation.action == L"complete" && activation.kind == L"todo") {
        core::TodoItem* todo = itemsStore_.findTodo(activation.id);
        if (todo != nullptr && !todo->done && todo->deletedAt == 0) {
            itemsStore_.toggleTodoDone(activation.id);
            itemsStore_.saveDatabase();
            if (itemsPage_ != nullptr) {
                itemsPage_->refreshAll();
            }
        }
        return;
    }
    if (activation.action == L"snooze") {
        if (itemsStore_.snoozeReminder(activation.kind == L"note", activation.id, activation.minutes)) {
            itemsStore_.saveDatabase();
            if (itemsPage_ != nullptr) {
                itemsPage_->refreshAll();
            }
        }
        return;
    }
    if (activation.action == L"dismiss" && activation.kind == L"note") {
        core::NoteItem* note = itemsStore_.findNote(activation.id);
        if (note != nullptr) {
            note->reminderDate = 0;
            note->reminder.clear();
            note->remindedFor.clear();
            itemsStore_.saveDatabase();
            if (itemsPage_ != nullptr) {
                itemsPage_->refreshAll();
            }
        }
    }
}

AppHost::StickyCard* AppHost::findStickyCard(std::uint32_t noteId)
{
    for (auto& card : stickyCards_) {
        if (card != nullptr && card->noteId == noteId) {
            return card.get();
        }
    }
    return nullptr;
}

namespace {
void applyStickyBackdrop(ui::ext::GlassWindowHost* window, int color)
{
    if (window == nullptr) {
        return;
    }
    if (color > 0) {
        const ui::Color bg = noteTintBg(color);
        const ui::Color border = noteTintBorder(color);
        window->setBackdrop([bg, border](ui::Painter& painter, const ui::Rect& rect) {
            const ui::theme::Tokens& t = ui::theme::tokens();
            painter.fillRoundRect(rect, t.glassRadius, bg);
            painter.strokeRoundRect(ui::Rect::fromLTRB(rect.x + 0.75f, rect.y + 0.75f, rect.right() - 0.75f,
                                                       rect.bottom() - 0.75f),
                                    t.glassRadius, border, 1.5f);
        });
    } else {
        window->setBackdrop([](ui::Painter& painter, const ui::Rect& rect) {
            const ui::theme::Tokens& t = ui::theme::tokens();
            painter.fillRoundRectGradient(rect, t.glassRadius, t.pageGlassTop, t.pageGlassBot);
        });
    }
    window->requestRepaint();
}
} // namespace

void AppHost::refreshStickyCards()
{
    for (auto& card : stickyCards_) {
        if (card != nullptr && card->page != nullptr) {
            card->page->refresh();
            if (card->window != nullptr) {
                core::NoteItem* note = itemsStore_.findNote(card->noteId);
                applyStickyBackdrop(card->window.get(), note != nullptr ? note->color : 0);
            }
        }
    }
}

void AppHost::syncStickyCard(std::uint32_t noteId)
{
    core::NoteItem* note = itemsStore_.findNote(noteId);
    StickyCard* existing = findStickyCard(noteId);
    if (note == nullptr || !note->sticky || note->deletedAt != 0) {
        if (existing != nullptr) {
            closeStickyCard(noteId, false);
        }
        return;
    }
    if (note->stickySleep) {
        if (existing != nullptr) {
            existing->page->refresh();
            existing->window->hide();
        }
        return;
    }
    const float height = note->stickyCollapsed ? NoteCardPage::kCollapsedHeight : NoteCardPage::kHeight;
    if (existing != nullptr) {
        existing->page->refresh();
        applyStickyBackdrop(existing->window.get(), note->color);
        existing->window->resize(NoteCardPage::kWidth, height);
        existing->page->relayout();
        existing->window->show();
        return;
    }

    auto card = std::make_unique<StickyCard>();
    card->noteId = noteId;
    card->page = std::make_unique<NoteCardPage>();
    card->page->setStore(&itemsStore_, noteId);
    card->page->setOnChanged([this] {
        itemsStore_.saveDatabase();
        if (itemsPage_ != nullptr) {
            itemsPage_->refreshAll();
        }
    });
    card->page->setOnCollapsedChanged([this, noteId](bool collapsed) {
        if (core::NoteItem* current = itemsStore_.findNote(noteId)) {
            current->stickyCollapsed = collapsed;
            itemsStore_.saveDatabase();
        }
        if (StickyCard* current = findStickyCard(noteId)) {
            current->window->resize(NoteCardPage::kWidth,
                                    collapsed ? NoteCardPage::kCollapsedHeight : NoteCardPage::kHeight);
            current->page->relayout();
        }
    });
    card->page->setOnClose([this, noteId] {
        stickyCloseTimer_.start(1, [this, noteId] { closeStickyCard(noteId, true); });
    });
    card->page->setOnSleepRequested([this, noteId] {
        if (core::NoteItem* current = itemsStore_.findNote(noteId)) {
            current->stickySleep = true;
            itemsStore_.saveDatabase();
        }
        if (StickyCard* current = findStickyCard(noteId)) {
            current->window->hide();
        }
        if (itemsPage_ != nullptr) {
            itemsPage_->refreshAll();
        }
    });

    ui::platform::WindowDesc desc;
    desc.width = NoteCardPage::kWidth;
    desc.height = height;
    desc.margin = 0.0f;
    desc.topMost = true;
    desc.toolWindow = true;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.snapThreshold = 20.0f;
    desc.quitOnDestroy = false;
    desc.title = L"桌面便签";
    card->window = std::make_unique<ui::ext::GlassWindowHost>(desc);
    card->window->usePageGlass(true);
    applyStickyBackdrop(card->window.get(), note->color);
    card->window->setRoot(card->page.get());
    if (!card->window->create()) {
        return;
    }
    card->page->setCollapsed(note->stickyCollapsed);
    card->page->relayout();
    card->window->setOnMoved([this, noteId](Point pos) {
        if (core::NoteItem* current = itemsStore_.findNote(noteId)) {
            current->stickyX = static_cast<int>(std::lround(pos.x));
            current->stickyY = static_cast<int>(std::lround(pos.y));
            itemsStore_.saveDatabase();
        }
    });
    card->window->setOnClosed([this, noteId] {
        stickyCloseTimer_.start(1, [this, noteId] { closeStickyCard(noteId, true); });
    });

    int x = note->stickyX;
    int y = note->stickyY;
    if (x != 0 || y != 0) {
        const float savedScale = card->window->dpiScale();
        RECT cardRect{ x, y, x + static_cast<int>(NoteCardPage::kWidth * savedScale),
                       y + static_cast<int>(height * savedScale) };
        if (MonitorFromRect(&cardRect, MONITOR_DEFAULTTONULL) == nullptr) {
            x = 0;
            y = 0;
        }
    }
    if (x == 0 && y == 0) {
        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const float scale = card->window->dpiScale();
        const int index = static_cast<int>(stickyCards_.size());
        const int cascade = (index % 4) * 26;
        x = workArea.right - static_cast<int>((NoteCardPage::kWidth + 12.0f) * scale) - cascade;
        y = workArea.bottom - static_cast<int>((NoteCardPage::kHeight + 96.0f) * scale) - cascade;
        if (x < workArea.left) x = workArea.left;
        if (y < workArea.top) y = workArea.top;
    }
    card->window->moveTo(static_cast<float>(x), static_cast<float>(y));
    card->window->show();
    stickyCards_.push_back(std::move(card));
    if (itemsPage_ != nullptr) {
        itemsPage_->refreshAll();
    }
}

void AppHost::closeStickyCard(std::uint32_t noteId, bool clearStickyFlag)
{
    for (auto it = stickyCards_.begin(); it != stickyCards_.end(); ++it) {
        if (*it != nullptr && (*it)->noteId == noteId) {
            stickyCards_.erase(it);
            break;
        }
    }
    if (clearStickyFlag) {
        if (core::NoteItem* note = itemsStore_.findNote(noteId)) {
            if (note->sticky || note->stickySleep) {
                note->sticky = false;
                note->stickySleep = false;
                itemsStore_.saveDatabase();
            }
        }
    }
    if (itemsPage_ != nullptr) {
        itemsPage_->refreshAll();
    }
}
void AppHost::applyEyeSettings()
{
    infra::GammaController::instance().apply(settings_.eyeCareEnabled, settings_.nightModeEnabled,
                                             settings_.brightness);
}

void AppHost::refreshEyeFromSystem()
{
    bool eyeCare = settings_.eyeCareEnabled;
    bool nightMode = settings_.nightModeEnabled;
    int brightness = settings_.brightness;
    if (!infra::GammaController::instance().detectSystem(eyeCare, nightMode, brightness)) {
        return;
    }
    const bool changed = settings_.eyeCareEnabled != eyeCare || settings_.nightModeEnabled != nightMode ||
                         settings_.brightness != brightness;
    settings_.eyeCareEnabled = eyeCare;
    settings_.nightModeEnabled = nightMode;
    settings_.brightness = brightness;
    if (changed) {
        infra::ConfigStore::saveSettings(settings_);
    }
    if (eyePage_ != nullptr) {
        eyePage_->setState(settings_.eyeCareEnabled, settings_.nightModeEnabled, settings_.brightness,
                           settings_.restReminderEnabled);
    }
    if (settingsPage_ != nullptr) {
        settingsPage_->refreshFromSettings();
    }
}

void AppHost::refreshCategoryFiles()
{
    if (categoryPage_ == nullptr) {
        return;
    }
    categoryPage_->setFiles(infra::enumerateDesktopItems());
}

void AppHost::runOrganizeNow(bool manual)
{
    const bool custom = settings_.organizeMode == static_cast<int>(core::OrganizeMode::CustomPartition);
    if (custom) {
        partitions_.ensureDefaults();
        if (!partitions_.active()) {
            partitions_.sync(true);
        }
    }
    std::wstring error;
    const core::PartitionBook* partitionArg = custom ? &partitionBook_ : nullptr;
    bool autoArrangeDisabled = false;
    lastOrganizeTick_ = GetTickCount64();
    const int moved = infra::organizeDesktopIcons(settings_.organizeMode, settings_.typeRules, partitionArg, &error,
                                                  &autoArrangeDisabled);
    lastOrganizeTick_ = GetTickCount64();
    std::wstring message;
    if (error.empty()) {
        if (moved < 0) {
            message = L"未找到可整理的桌面图标区域。";
        } else if (custom) {
            message = L"已按自定义分区整理 " + std::to_wstring(moved) + L" 个桌面图标。";
        } else {
            message = L"已按当前模式整理 " + std::to_wstring(moved) + L" 个桌面图标。";
        }
        // The auto-arrange state is an implementation detail and stays out of user copy.
        if (autoArrangeDisabled) {
            (void)autoArrangeDisabled;
        }
    } else {
        message = L"桌面整理失败：" + error;
    }
    if (settingsPage_ != nullptr) {
        settingsPage_->setOrganizeStatus(message);
    }
    if (manual) {
        showToast(message, 4000);
    }
}

void AppHost::copyTextToClipboard(const std::wstring& text)
{
    if (!OpenClipboard(nullptr)) {
        return;
    }
    EmptyClipboard();
    const std::size_t bytes = (text.size() + 1) * sizeof(wchar_t);
    HGLOBAL memory = GlobalAlloc(GMEM_MOVEABLE, bytes);
    if (memory != nullptr) {
        void* target = GlobalLock(memory);
        if (target != nullptr) {
            memcpy(target, text.c_str(), bytes);
            GlobalUnlock(memory);
            if (SetClipboardData(CF_UNICODETEXT, memory) == nullptr) {
                GlobalFree(memory);
            }
        } else {
            GlobalFree(memory);
        }
    }
    CloseClipboard();
}

std::unique_ptr<ext::GlassWindowHost> AppHost::createFeatureWindow(const wchar_t* id, float width, float height,
                                                                   const std::wstring& title, Page* page)
{
    const theme::Tokens& t = theme::tokens();
    platform::WindowDesc desc;
    desc.width = width;
    desc.height = height;
    desc.margin = t.windowMargin;
    desc.topMost = true; // feature windows stay visible until explicitly closed; opening another app must not hide them
    desc.noActivate = false;
    desc.toolWindow = true;
    desc.draggable = true;
    desc.snapToWorkArea = true;
    desc.snapThreshold = 28.0f;
    desc.snapInset = 0.0f;
    desc.quitOnDestroy = false;
    desc.title = title;

    auto window = std::make_unique<ext::GlassWindowHost>(desc);
    window->usePageGlass(true);
    window->setRoot(page);
    window->setOnClosed([this, id] {
        windows_.unregisterWindow(id);
        postFeatureClosed(id);
    });
    if (!window->create()) {
        return nullptr;
    }
    windows_.registerWindow(id, window.get());
    centerOnWorkArea(*window, width, height, desc.margin);
    // Cascade relative to other open feature windows so newly opened pages never
    // completely cover an older page that is still open.
    const int otherFeatures = std::max(0, windows_.openCount() - 2); // minus home and this window
    if (otherFeatures > 0) {
        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        const float offset = static_cast<float>(otherFeatures % 6) * 28.0f * window->dpiScale();
        const Point pos = window->position();
        RECT rect{};
        if (void* handle = window->nativeHandle()) {
            GetWindowRect(static_cast<HWND>(handle), &rect);
        }
        const float widthPx = static_cast<float>(rect.right - rect.left);
        const float heightPx = static_cast<float>(rect.bottom - rect.top);
        const float maxX = static_cast<float>(workArea.right) - widthPx - 8.0f;
        const float maxY = static_cast<float>(workArea.bottom) - heightPx - 8.0f;
        window->moveTo(std::min(pos.x + offset, maxX), std::min(pos.y + offset, maxY));
    }
    window->show();
    if (void* handle = window->nativeHandle()) {
        SetForegroundWindow(static_cast<HWND>(handle));
    }
    return window;
}

void AppHost::centerOnWorkArea(platform::WindowHost& window, float width, float height, float margin)
{
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = window.dpiScale();
    const float physicalW = (width + margin * 2.0f) * scale;
    const float physicalH = (height + margin * 2.0f) * scale;
    const float left = static_cast<float>(workArea.left);
    const float top = static_cast<float>(workArea.top);
    const float workW = static_cast<float>(workArea.right - workArea.left);
    const float workH = static_cast<float>(workArea.bottom - workArea.top);
    window.moveTo(left + std::max(0.0f, (workW - physicalW) * 0.5f),
                  top + std::max(0.0f, (workH - physicalH) * 0.5f));
}

// Feature windows have no taskbar button, so an open window may sit behind other
// apps or have been hidden. Re-clicking its home tile restores and raises it.
void AppHost::postFeatureClosed(const wchar_t* id)
{
    if (exiting_ || homeWindow_ == nullptr || featureClosedMessage_ == 0) {
        return;
    }
    if (void* handle = homeWindow_->nativeHandle()) {
        PostMessageW(static_cast<HWND>(handle), featureClosedMessage_, reinterpret_cast<std::uintptr_t>(id), 0);
    }
}

void AppHost::handleFeatureClosed(const wchar_t* id)
{
    if (id == nullptr || exiting_) {
        return;
    }
    const std::wstring key(id);
    // If the window is still alive (closed through the page's own close button),
    // destroy the host window first; its WM_DESTROY callback queues a harmless
    // duplicate of this message. Then release the page and any owned resources.
    windows_.closeWindow(key.c_str());
    if (key == kSearchWindowId) {
        searchWindow_.reset();
        // Destroying the page terminates the search service child process,
        // releasing all index memory back to the OS.
        searchPage_.reset();
        fileIcons_.clear();
    } else if (key == kCategoryWindowId) {
        categoryWindow_.reset();
        categoryPage_.reset();
    } else if (key == kEyeWindowId) {
        eyeWindow_.reset();
        eyePage_.reset();
    } else if (key == kItemsWindowId) {
        itemsWindow_.reset();
        itemsPage_.reset();
    } else if (key == kSettingsWindowId) {
        settingsWindow_.reset();
        settingsPage_.reset();
    } else if (key == kRecycleWindowId) {
        recycleWindow_.reset();
        recyclePage_.reset();
    }
}

bool AppHost::activateExisting(const wchar_t* id)
{
    if (!windows_.isOpen(id)) {
        return false;
    }
    if (platform::WindowHost* window = windows_.find(id)) {
        window->activate();
        return true;
    }
    return false;
}

void AppHost::handleHomeAction(HomePage::Action action)
{
    if (hoverTip_) {
        hoverTip_->hide();
    }
    if (weatherPanel_) {
        weatherPanel_->hide();
    }
    switch (action) {
    case HomePage::Action::DesktopOrganize:
        // One-click organize: apply the current rules immediately, no settings window.
        runOrganizeNow(true);
        break;
    case HomePage::Action::Category:
        openCategory();
        break;
    case HomePage::Action::FileSearch:
        openFileSearch();
        break;
    case HomePage::Action::EyeCare:
        openEyeCare();
        break;
    case HomePage::Action::Notes:
        openItems(1);
        break;
    case HomePage::Action::Todo:
        openItems(0);
        break;
    case HomePage::Action::Screenshot:
        startScreenshot();
        break;
    case HomePage::Action::Recycle:
        openRecycle();
        break;
    }
}

void AppHost::handleHomeMenu(const std::wstring& key)
{
    if (key == L"exit") {
        requestExit();
    } else if (key == L"about") {
        showAbout();
    } else if (key == L"settings") {
        openSettings();
    } else if (key == L"show") {
        if (homeWindow_) {
            homeWindow_->show();
            if (void* handle = homeWindow_->nativeHandle()) {
                // Keep the desktop widget in the desktop layer: never activate or raise it
                // over the currently foreground application window.
                SetWindowPos(static_cast<HWND>(handle), HWND_BOTTOM, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
        if (!settings_.showDesktopWidget) {
            settings_.showDesktopWidget = true;
            persistSettings();
            if (settingsPage_ != nullptr) {
                settingsPage_->refreshFromSettings();
            }
        }
    }
}

void AppHost::handleTrayAction(const std::wstring& key)
{
    if (key == L"exit") {
        requestExit();
    } else if (key == L"about") {
        showAbout();
    } else if (key == L"settings") {
        openSettings();
    } else if (key == L"show") {
        handleHomeMenu(L"show");
    }
}

void AppHost::onWeatherHover(bool hover, const Rect& anchorBounds)
{
    if (!hover || !homeWindow_) {
        if (weatherPanel_) {
            weatherPanel_->hide();
        }
        return;
    }
    if (!weatherPanel_) {
        weatherPanel_ = std::make_unique<WeatherDetailHost>();
    }
    const float scale = homeWindow_->dpiScale();
    const Point origin = homeWindow_->position();
    const float panelHeight = home_.collapsed() ? HomePage::kCollapsedHeight : HomePage::kPanelHeight;
    const Rect panel{ origin.x, origin.y, HomePage::kPanelWidth * scale, panelHeight * scale };
    const Rect anchor{ origin.x + anchorBounds.x * scale, origin.y + anchorBounds.y * scale,
                       anchorBounds.width * scale, anchorBounds.height * scale };
    weatherPanel_->show(weather_, anchor, scale, panel, true);
}

namespace {

std::wstring formatWeatherLine(const WeatherData& data)
{
    if (!data.available) {
        return {};
    }
    std::wstring line;
    if (!data.location.empty()) {
        line += data.location + L" ";
    }
    if (!data.condition.empty()) {
        line += data.condition + L" ";
    }
    line += std::to_wstring(static_cast<int>(std::lround(data.temperature))) + L"°C";
    if (!data.airQuality.empty()) {
        line += L" · " + data.airQuality;
    }
    return line;
}

} // namespace

void AppHost::applyWeather(const WeatherData& data)
{
    weather_ = data;
    home_.setWeather(data);
    if (itemsPage_ != nullptr) {
        itemsPage_->setWeatherText(formatWeatherLine(data));
    }
    if (weatherHovering_) {
        onWeatherHover(true, weatherHoverAnchor_);
    }
}

void AppHost::requestExit()
{
    if (exiting_) {
        return;
    }
    shutdown();
    PostQuitMessage(0);
}

void AppHost::openCategory()
{
    if (activateExisting(kCategoryWindowId)) {
        refreshCategoryFiles();
        return;
    }
    if (categoryWindow_) {
        categoryWindow_.reset();
    }
    categoryPage_.reset();
    categoryPage_ = std::make_unique<CategoryPage>();
    categoryPage_->setIconService(&fileIcons_);
    categoryPage_->setBook(&categoryBook_);
    categoryPage_->setDisplayOptions(settings_.categoryShowEmpty, settings_.categoryShowUnclassifiedAsOther,
                                     settings_.categorySortMode);
    categoryPage_->setFiles(infra::enumerateDesktopItems());
    categoryPage_->setOnPersist([this] { persistCategories(); });
    categoryPage_->setOnOpenFile([](const std::wstring& path) { infra::openWithShell(path); });
    categoryPage_->setOnRevealFile([](const std::wstring& path) { infra::revealInExplorer(path); });
    categoryPage_->setOnCopyPath([this](const std::wstring& path) { copyTextToClipboard(path); });
    categoryPage_->setOnClose([this] { closeCategory(); });
    categoryWindow_ = createFeatureWindow(kCategoryWindowId, CategoryPage::kWidth, CategoryPage::kHeight,
                                          L"分类管理", categoryPage_.get());
    if (!categoryWindow_) {
        categoryPage_.reset();
    }
}

void AppHost::closeCategory()
{
    postFeatureClosed(kCategoryWindowId);
}

void AppHost::openEyeCare()
{
    refreshEyeFromSystem();
    if (activateExisting(kEyeWindowId)) {
        return;
    }
    if (eyeWindow_) {
        eyeWindow_.reset();
    }
    eyePage_.reset();
    eyePage_ = std::make_unique<EyeCarePage>();
    eyePage_->setState(settings_.eyeCareEnabled, settings_.nightModeEnabled, settings_.brightness,
                       settings_.restReminderEnabled);
    eyePage_->setOnSettingsChanged([this](bool eyeCare, bool nightMode, int brightness) {
        settings_.eyeCareEnabled = eyeCare;
        settings_.nightModeEnabled = nightMode;
        settings_.brightness = brightness;
        applyEyeSettings();
        persistSettings();
        if (settingsPage_ != nullptr) {
            settingsPage_->refreshFromSettings();
        }
    });
    eyePage_->setOnReminderChanged([this](bool enabled) {
        settings_.restReminderEnabled = enabled;
        updateReminderTimer();
        persistSettings();
    });
    eyePage_->setOnClose([this] { closeEyeCare(); });
    eyeWindow_ = createFeatureWindow(kEyeWindowId, EyeCarePage::kWidth, EyeCarePage::kHeight, L"护眼管理",
                                     eyePage_.get());
    if (!eyeWindow_) {
        eyePage_.reset();
    }
}

void AppHost::closeEyeCare()
{
    postFeatureClosed(kEyeWindowId);
}

void AppHost::openItems(int tab)
{
    if (activateExisting(kItemsWindowId)) {
        if (itemsPage_ != nullptr) {
            itemsPage_->showTab(tab);
        }
        return;
    }
    if (itemsWindow_) {
        itemsWindow_.reset();
    }
    itemsPage_.reset();
    itemsPage_ = std::make_unique<ItemsPage>();
    itemsPage_->setStore(&itemsStore_);
    itemsPage_->setOnTodosChanged([this] { persistTodos(); });
    itemsPage_->setOnNotesChanged([this] {
        persistNotes();
        refreshStickyCards();
    });
    itemsPage_->setOnStickyRequested([this](std::uint32_t noteId) { syncStickyCard(noteId); });
    itemsPage_->setOnClose([this] { closeItems(); });
    itemsPage_->setWeatherText(formatWeatherLine(weather_));
    itemsWindow_ = createFeatureWindow(kItemsWindowId, ItemsPage::kWidth, ItemsPage::kHeight,
                                       L"便签 / 待办", itemsPage_.get());
    if (!itemsWindow_) {
        itemsPage_.reset();
        return;
    }
    itemsPage_->showTab(tab);
}

void AppHost::closeItems()
{
    postFeatureClosed(kItemsWindowId);
}

void AppHost::refreshSearchSettingsStatus()
{
    if (settingsPage_ == nullptr) {
        return;
    }
    std::wstring taskError;
    const bool elevatedReady = infra::querySearchServiceTaskReady(&taskError);
    settingsPage_->setSearchElevationStatus(elevatedReady, taskError);

    const std::wstring databaseDirectory =
        settings_.searchIndexDir.empty() ? infra::mftDatabaseDirectory() : settings_.searchIndexDir;
    const std::wstring dbPath = infra::mftDatabasePathInDirectory(settings_.searchIndexDir);
    WIN32_FILE_ATTRIBUTE_DATA data{};
    if (!dbPath.empty() && GetFileAttributesExW(dbPath.c_str(), GetFileExInfoStandard, &data) != FALSE) {
        ULARGE_INTEGER bytes{};
        bytes.LowPart = data.nFileSizeLow;
        bytes.HighPart = data.nFileSizeHigh;
        wchar_t buffer[512]{};
        swprintf_s(buffer, L"当前目录：%s · %.1f MB", databaseDirectory.c_str(),
                   static_cast<double>(bytes.QuadPart) / (1024.0 * 1024.0));
        settingsPage_->setSearchDatabaseStatus(buffer);
    } else {
        wchar_t buffer[512]{};
        swprintf_s(buffer, L"当前目录：%s · 尚未建立（打开搜索时生成）", databaseDirectory.c_str());
        settingsPage_->setSearchDatabaseStatus(buffer);
    }
}

void AppHost::openSettings(int section)
{
    if (activateExisting(kSettingsWindowId)) {
        if (settingsPage_ != nullptr) {
            settingsPage_->refreshFromSettings();
            if (section >= 0) {
                settingsPage_->selectSection(section);
            }
            refreshSearchSettingsStatus();
        }
        return;
    }
    if (settingsWindow_) {
        settingsWindow_.reset();
    }
    settingsPage_.reset();
    settingsPage_ = std::make_unique<SettingsPage>();
    settingsPage_->bind(&settings_);
    settingsPage_->setOnPersist([this] { persistSettings(); });
    settingsPage_->setOnAutoStartChanged([this](bool enabled) { infra::setAutoStartEnabled(enabled); });
    settingsPage_->setOnHomeVisibleChanged([this](bool visible) {
        if (homeWindow_) {
            if (visible) {
                homeWindow_->show();
            } else {
                if (hoverTip_) {
                    hoverTip_->hide();
                }
                if (weatherPanel_) {
                    weatherPanel_->hide();
                }
                homeWindow_->hide();
            }
        }
    });
    settingsPage_->setOnEyeChanged([this] {
        applyEyeSettings();
        if (eyePage_ != nullptr) {
            eyePage_->setState(settings_.eyeCareEnabled, settings_.nightModeEnabled, settings_.brightness,
                               settings_.restReminderEnabled);
        }
    });
    settingsPage_->setOnOrganizeRequested([this] { runOrganizeNow(true); });
    settingsPage_->setOnNewPartitionRequested([this] { partitions_.openNewBoxPopup(); });
    settingsPage_->setOnCategoryDisplayChanged([this] {
        persistSettings();
        if (categoryPage_ != nullptr) {
            categoryPage_->setDisplayOptions(settings_.categoryShowEmpty, settings_.categoryShowUnclassifiedAsOther,
                                             settings_.categorySortMode);
        }
    });
    settingsPage_->setOnChangeScreenshotDir([this] {
        const std::wstring currentDir =
            settings_.screenshotDir.empty() ? infra::defaultScreenshotDirectory() : settings_.screenshotDir;
        std::wstring selected;
        void* owner = settingsWindow_ ? settingsWindow_->nativeHandle() : nullptr;
        if (!infra::pickFolder(owner, L"选择截图保存位置", currentDir, selected) || selected.empty()) {
            return;
        }
        auto normalizeDir = [](std::wstring path) {
            while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
                path.pop_back();
            }
            return path;
        };
        selected = normalizeDir(selected);
        const std::wstring defaultDir = normalizeDir(infra::defaultScreenshotDirectory());
        if (_wcsicmp(selected.c_str(), defaultDir.c_str()) == 0) {
            selected.clear();
        }
        settings_.screenshotDir = selected;
        persistSettings();
        if (settingsPage_ != nullptr) {
            settingsPage_->refreshFromSettings();
        }
    });
    settingsPage_->setOnScreenshotHotkeyChanged([this](const std::wstring& hotkey) -> bool {
        const std::wstring previous = settings_.screenshotHotkey;
        if (hotkey_ == nullptr) {
            settings_.screenshotHotkey = hotkey;
            persistSettings();
            return true;
        }
        if (!hotkey_->bind(hotkey, [this] { startScreenshot(); })) {
            hotkey_->bind(previous, [this] { startScreenshot(); });
            return false;
        }
        settings_.screenshotHotkey = hotkey;
        persistSettings();
        if (hoverTip_) {
            hoverTip_->hide();
        }
        return true;
    });
    settingsPage_->setOnEnableElevatedSearch([this] {
        std::wstring error;
        const bool ok =
            infra::registerSearchServiceTaskElevated(infra::searchServiceHelperPath(), error);
        if (settingsPage_ != nullptr) {
            settingsPage_->setSearchActionStatus(
                ok ? L"极速索引已启用，下次打开搜索将使用 NTFS USN 全盘索引。" : error);
        }
        refreshSearchSettingsStatus();
    });
    settingsPage_->setOnChangeSearchDatabaseDir([this] {
        const std::wstring currentDir =
            settings_.searchIndexDir.empty() ? infra::mftDatabaseDirectory() : settings_.searchIndexDir;
        std::wstring selected;
        void* owner = settingsWindow_ ? settingsWindow_->nativeHandle() : nullptr;
        if (!infra::pickFolder(owner, L"选择索引数据库目录", currentDir, selected) || selected.empty()) {
            return;
        }
        auto normalizeDir = [](std::wstring path) {
            while (path.size() > 3 && (path.back() == L'\\' || path.back() == L'/')) {
                path.pop_back();
            }
            return path;
        };
        selected = normalizeDir(selected);
        const std::wstring defaultDir = normalizeDir(infra::mftDatabaseDirectory());
        if (_wcsicmp(selected.c_str(), defaultDir.c_str()) == 0) {
            selected.clear();
        }
        const std::wstring oldPath = infra::mftDatabasePathInDirectory(settings_.searchIndexDir);
        settings_.searchIndexDir = selected;
        const std::wstring newPath = infra::mftDatabasePathInDirectory(settings_.searchIndexDir);
        std::wstring message;
        if (oldPath == newPath) {
            message = L"索引数据库目录未变化。";
        } else {
            const bool oldExists = GetFileAttributesW(oldPath.c_str()) != INVALID_FILE_ATTRIBUTES;
            const bool newExists = GetFileAttributesW(newPath.c_str()) != INVALID_FILE_ATTRIBUTES;
            if (newExists) {
                message = L"已更改数据库目录：目标目录已有索引数据库，下次打开搜索将直接使用。";
            } else if (oldExists) {
                if (MoveFileExW(oldPath.c_str(), newPath.c_str(), MOVEFILE_COPY_ALLOWED) != FALSE) {
                    message = L"已更改数据库目录，并已把现有索引数据库迁移到新目录。";
                } else {
                    message = L"已更改数据库目录；旧数据库正被搜索窗口使用，下次打开搜索将在新目录建立。";
                }
            } else {
                message = L"已更改数据库目录，下次打开搜索将在新目录建立数据库。";
            }
        }
        persistSettings();
        refreshSearchSettingsStatus();
        if (settingsPage_ != nullptr) {
            settingsPage_->setSearchActionStatus(message);
        }
    });
    settingsPage_->setOnSearchHistoryEnabledChanged([this](bool enabled) {
        if (searchPage_) {
            searchPage_->setHistoryEnabled(enabled);
        }
    });
    settingsPage_->setOnRecycleChanged([this] {
        if (recyclePage_) {
            recyclePage_->reloadSettings();
        }
    });
    settingsPage_->setOnClose([this] { closeSettings(); });
    refreshSearchSettingsStatus();
    settingsWindow_ = createFeatureWindow(kSettingsWindowId, SettingsPage::kWidth, SettingsPage::kHeight,
                                          L"设置中心", settingsPage_.get());
    if (!settingsWindow_) {
        settingsPage_.reset();
    } else {
        if (section >= 0) {
            settingsPage_->selectSection(section);
        }
        settingsWindow_->setKeyHook([this](unsigned key) {
            if (key == ui::Key::Escape && settingsPage_ != nullptr && settingsPage_->isHotkeyEditing()) {
                settingsPage_->cancelHotkeyEdit();
                return true;
            }
            return false;
        });
    }
}

void AppHost::closeSettings()
{
    postFeatureClosed(kSettingsWindowId);
}

void AppHost::openFileSearch()
{
    // The page is already open: bring it to the front without rebuilding the
    // index or restarting the search service. Indexing restarts only when the
    // page is freshly opened (i.e. after it was closed).
    if (activateExisting(kSearchWindowId)) {
        return;
    }
    if (searchWindow_) {
        searchWindow_.reset();
    }
    searchPage_.reset();
    searchPage_ = std::make_unique<FileSearchPage>();
    searchPage_->setIconService(&fileIcons_);
    searchPage_->setDefaultView(settings_.searchDefaultView);
    searchPage_->setMaxResults(settings_.searchMaxResults);
    searchPage_->setExcludeHiddenSystem(settings_.searchExcludeHiddenSystem);
    searchPage_->setDatabasePath(infra::mftDatabasePathInDirectory(settings_.searchIndexDir));
    searchPage_->setHistoryEnabled(settings_.searchHistoryEnabled);
    searchPage_->setSearchHistory(settings_.searchHistory);
    searchPage_->setOnHistoryChanged([this](const std::vector<std::wstring>& history) {
        settings_.searchHistory = history;
        persistSettings();
    });
    searchPage_->setOnClose([this] { closeFileSearch(); });
    auto releaseSearchTopMost = [this] {
        if (searchWindow_ != nullptr) {
            if (void* handle = searchWindow_->nativeHandle()) {
                SetWindowPos(static_cast<HWND>(handle), HWND_NOTOPMOST, 0, 0, 0, 0,
                             SWP_NOMOVE | SWP_NOSIZE | SWP_NOACTIVATE);
            }
        }
    };
    searchPage_->setOnOpenFile([releaseSearchTopMost](const std::wstring& path) {
        releaseSearchTopMost();
        infra::openWithShell(path);
    });
    searchPage_->setOnRevealFile([releaseSearchTopMost](const std::wstring& path) {
        releaseSearchTopMost();
        infra::revealInExplorer(path);
    });
    searchPage_->setOnOpenWith([releaseSearchTopMost](const std::wstring& path) {
        releaseSearchTopMost();
        infra::openWithDialog(path);
    });
    searchPage_->setOnShowProperties([releaseSearchTopMost](const std::wstring& path) {
        releaseSearchTopMost();
        infra::showFileProperties(path);
    });
    searchWindow_ = createFeatureWindow(kSearchWindowId, FileSearchPage::kDefaultWidth,
                                        FileSearchPage::kDefaultHeight, L"文件搜索", searchPage_.get());
    if (!searchWindow_) {
        searchPage_.reset();
        return;
    }
    searchPage_->activate();
}

void AppHost::closeFileSearch()
{
    postFeatureClosed(kSearchWindowId);
}

void AppHost::openRecycle()
{
    if (activateExisting(kRecycleWindowId)) {
        if (recyclePage_ != nullptr) {
            recyclePage_->reloadSettings();
            recyclePage_->activate();
        }
        return;
    }
    if (recycleWindow_) {
        recycleWindow_.reset();
    }
    recyclePage_.reset();
    recyclePage_ = std::make_unique<recycleui::RecycleMainPage>();
    recyclePage_->setOnClose([this] { closeRecycle(); });
    recyclePage_->setOnOpenSettings([this] { openSettings(6); });
    recycleWindow_ = createFeatureWindow(kRecycleWindowId, recycleui::RecycleMainPage::kDefaultWidth,
                                         recycleui::RecycleMainPage::kDefaultHeight, L"青芽回收站清理",
                                         recyclePage_.get());
    if (!recycleWindow_) {
        recyclePage_.reset();
        return;
    }
    recyclePage_->activate();
}

void AppHost::closeRecycle()
{
    postFeatureClosed(kRecycleWindowId);
}

void AppHost::showAbout()
{
    if (homeWindow_ == nullptr) {
        return;
    }
    Page::ScreenAnchor anchor{};
    if (!home_.locateOnScreen(Rect{ 0.0f, 0.0f, HomePage::kPanelWidth, HomePage::kPanelHeight }, anchor)) {
        return;
    }
    if (aboutPage_ == nullptr) {
        aboutPage_ = std::make_unique<AboutPopupPage>([this] { aboutPopup_.close(); });
    }
    aboutPopup_.open(aboutPage_.get(), anchor.rect, anchor.scale, platform::PopupHost::HorizontalAlign::Center, 0.0f,
                     true);
}

void AppHost::updateReminderTimer()
{
    reminderTimer_.stop();
    if (!settings_.restReminderEnabled || settings_.restIntervalMinutes <= 0) {
        return;
    }
    const int minutes = settings_.restIntervalMinutes;
    const int intervalMs = std::min(minutes, 180) * 60 * 1000;
    reminderTimer_.start(intervalMs, [this, minutes] {
        const std::wstring body = L"已连续用眼 " + std::to_wstring(minutes) + L" 分钟，休息一下，看看远处吧";
        infra::ReminderToast::showNotice(L"护眼提醒", body, L"护眼模式 · 定时休息提醒", 12000);
    });
}

void AppHost::showReminder()
{
    infra::ReminderToast::showNotice(L"护眼提醒", L"已连续用眼一段时间，休息一下，看看远处吧",
                                     L"护眼模式 · 定时休息提醒", 12000);
}

void AppHost::showToast(const std::wstring& text, int durationMs)
{
    if (reminderWindow_ == nullptr) {
        const theme::Tokens& t = theme::tokens();
        platform::WindowDesc desc;
        desc.width = 320.0f;
        desc.height = 76.0f;
        desc.margin = t.windowMargin;
        desc.topMost = true;
        desc.noActivate = true;
        desc.toolWindow = true;
        desc.draggable = false;
        desc.quitOnDestroy = false;
        desc.title = L"提示";

        reminderWindow_ = std::make_unique<ext::GlassWindowHost>(desc);
        reminderPage_ = std::make_unique<Page>();
        reminderPage_->setLayout(std::make_unique<FullFillLayout>());
        reminderLabel_ = reminderPage_->add<Label>(L"", Label::TextType::Body);
        reminderLabel_->setFontSize(12.5f);
        reminderLabel_->setTextAlign(TextAlign::Center);
        reminderLabel_->setHitTransparent(true);
        reminderWindow_->setRoot(reminderPage_.get());
        if (!reminderWindow_->create()) {
            reminderWindow_.reset();
            reminderPage_.reset();
            reminderLabel_ = nullptr;
            return;
        }
    }
    if (reminderLabel_ != nullptr) {
        reminderLabel_->setText(text);
    }
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = reminderWindow_->dpiScale();
    const float physicalW = (320.0f + theme::tokens().windowMargin * 2.0f) * scale;
    // Centered at the top of the work area so toasts never cover the home panel (top-right).
    reminderWindow_->moveTo(static_cast<float>(workArea.left) +
                                std::max(0.0f, (static_cast<float>(workArea.right - workArea.left) - physicalW) * 0.5f),
                            static_cast<float>(workArea.top) + 28.0f);
    reminderWindow_->show();
    reminderHideTimer_.stop();
    reminderHideTimer_.start(durationMs, [this] {
        if (reminderWindow_) {
            reminderWindow_->hide();
        }
        reminderHideTimer_.stop();
    });
}

std::vector<Rect> AppHost::collectCaptureTargets(const Point& local) const
{
    std::vector<Rect> targets;
    const HWND overlay = captureLayer_ != nullptr ? static_cast<HWND>(captureLayer_->nativeHandle()) : nullptr;
    const float scale = captureScale_ > 0.0f ? captureScale_ : 1.0f;
    const int physX = captureOriginX_ + static_cast<int>(std::lround(local.x * scale));
    const int physY = captureOriginY_ + static_cast<int>(std::lround(local.y * scale));

    auto toLogical = [this, scale](const RECT& r) {
        return Rect{ (static_cast<float>(r.left) - static_cast<float>(captureOriginX_)) / scale,
                     (static_cast<float>(r.top) - static_cast<float>(captureOriginY_)) / scale,
                     static_cast<float>(r.right - r.left) / scale,
                     static_cast<float>(r.bottom - r.top) / scale };
    };

    auto appendRect = [&targets, &toLogical](const RECT& physical, float minWidth, float minHeight) {
        if (targets.size() >= 8) {
            return;
        }
        const Rect rect = toLogical(physical);
        if (rect.width < minWidth || rect.height < minHeight) {
            return;
        }
        for (const Rect& existing : targets) {
            if (std::fabs(existing.x - rect.x) <= 1.5f && std::fabs(existing.y - rect.y) <= 1.5f &&
                std::fabs(existing.width - rect.width) <= 1.5f &&
                std::fabs(existing.height - rect.height) <= 1.5f) {
                return;
            }
        }
        targets.push_back(rect);
    };

    HWND targetHwnd = nullptr;
    std::vector<RECT> nativeChain;
    for (HWND hwnd = GetTopWindow(nullptr); hwnd != nullptr; hwnd = GetWindow(hwnd, GW_HWNDNEXT)) {
        if (hwnd == overlay || !IsWindowVisible(hwnd) || IsIconic(hwnd)) {
            continue;
        }
        RECT windowRect{};
        if (!captureWindowBounds(hwnd, windowRect)) {
            continue;
        }
        if (physX < windowRect.left || physX >= windowRect.right || physY < windowRect.top ||
            physY >= windowRect.bottom) {
            continue;
        }
        targetHwnd = hwnd;
        nativeChain.push_back(windowRect);
        HWND current = hwnd;
        for (int depth = 0; depth < 6; ++depth) {
            POINT point{ physX, physY };
            if (!ScreenToClient(current, &point)) {
                break;
            }
            HWND child = ChildWindowFromPointEx(current, point,
                                                CWP_SKIPINVISIBLE | CWP_SKIPDISABLED | CWP_SKIPTRANSPARENT);
            if (child == nullptr || child == current) {
                break;
            }
            RECT childRect{};
            if (!captureWindowBounds(child, childRect)) {
                break;
            }
            if (physX < childRect.left || physX >= childRect.right || physY < childRect.top ||
                physY >= childRect.bottom) {
                break;
            }
            if (!sameWinRect(childRect, nativeChain.back())) {
                nativeChain.push_back(childRect);
            }
            current = child;
        }
        break;
    }

    // Single-render-HWND shells expose their internal
    // regions only through UI Automation. Query the deepest semantic element under the
    // pointer and keep its ancestor chain, caching while the pointer stays inside the
    // innermost region so mouse moves do not pay a tree walk on every event.
    if (targetHwnd != nullptr) {
        static HWND cachedRoot = nullptr;
        static RECT cachedInner{};
        static std::vector<infra::AutomationRect> cachedChain;
        static bool cacheHasInner = false;
        POINT cursor{ physX, physY };
        const bool cacheHit = cacheHasInner && cachedRoot == targetHwnd &&
                              PtInRect(&cachedInner, cursor) != FALSE;
        if (!cacheHit) {
            cachedChain = infra::queryAutomationChainAtPoint(overlay, physX, physY, 10);
            cachedRoot = targetHwnd;
            cacheHasInner = false;
            if (!cachedChain.empty()) {
                const infra::AutomationRect& inner = cachedChain.front();
                if (cachedChain.size() > 1 ||
                    (inner.right - inner.left) < (nativeChain.front().right - nativeChain.front().left - 2) ||
                    (inner.bottom - inner.top) < (nativeChain.front().bottom - nativeChain.front().top - 2)) {
                    cachedInner = RECT{ inner.left, inner.top, inner.right, inner.bottom };
                    cacheHasInner = true;
                }
            }
        }
        for (const infra::AutomationRect& rect : cachedChain) {
            RECT physical{ rect.left, rect.top, rect.right, rect.bottom };
            appendRect(physical, 16.0f, 12.0f);
        }
    }
    for (auto it = nativeChain.rbegin(); it != nativeChain.rend() && targets.size() < 8; ++it) {
        appendRect(*it, 4.0f, 4.0f);
    }
    if (targets.empty()) {
        targets.push_back(Rect{ 0.0f, 0.0f, static_cast<float>(GetSystemMetrics(SM_CXVIRTUALSCREEN)) / scale,
                                static_cast<float>(GetSystemMetrics(SM_CYVIRTUALSCREEN)) / scale });
    }
    return targets;
}

void AppHost::startScreenshot()
{
    if (captureLayer_) {
        return;
    }
    if (hoverTip_) {
        hoverTip_->hide();
    }
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    if (vw <= 0 || vh <= 0) {
        return;
    }
    const float scale = homeWindow_ != nullptr ? homeWindow_->dpiScale() : 1.0f;
    captureOriginX_ = vx;
    captureOriginY_ = vy;
    captureScale_ = scale;

    // Snapshot the desktop before the dim layer appears so the result is the real screen.
    captureSnapshot_ = std::make_unique<infra::ScreenSnapshot>();
    if (!captureSnapshot_->capture(vx, vy, vw, vh)) {
        captureSnapshot_.reset();
        return;
    }
    std::vector<unsigned char> pixels;
    int snapW = 0;
    int snapH = 0;
    std::shared_ptr<const Image> snapshotImage;
    if (captureSnapshot_->copyBgra(pixels, snapW, snapH) && snapW > 0 && snapH > 0) {
        snapshotImage = Image::fromBgra(pixels.data(), snapW, snapH, true);
    }
    if (!snapshotImage) {
        captureSnapshot_.reset();
        return;
    }

    // Previous overlay page is released here, outside its own event callback.
    capturePage_.reset();
    captureOverlay_ = nullptr;
    capturePage_ = std::make_unique<Page>();
    capturePage_->setLayout(std::make_unique<FullFillLayout>());
    captureOverlay_ = capturePage_->add<ext::CaptureOverlay>();
    captureOverlay_->setBackground(snapshotImage, scale, vx, vy);
    captureOverlay_->setAutoTargetProvider([this](const Point& local) { return collectCaptureTargets(local); });
    captureOverlay_->setSaveEnabled(settings_.screenshotSaveEnabled);
    captureOverlay_->setOnFinish(
        [this](std::shared_ptr<const Image> image, ext::CaptureAction action) {
            handleCaptureFinish(std::move(image), action);
        });
    captureOverlay_->setOnCancel([this] { finishScreenshot(true); });
    captureOverlay_->setOnPrivacyRequest(
        [this](std::shared_ptr<const Image> image) { startPrivacyScan(std::move(image)); });
    capturePage_->setFocus(captureOverlay_);

    captureLayer_ = std::make_unique<ext::DesktopLayerHost>();
    captureOverlay_->setOnTextEditingChanged([this](bool editing) {
        if (captureLayer_ != nullptr) {
            captureLayer_->setImeEnabled(editing);
        }
    });
    captureLayer_->setRoot(capturePage_.get());
    captureLayer_->setMessageHook([](unsigned message, std::uintptr_t, std::intptr_t) {
        // The capture surface owns right-click: never let the system context menu
        // appear or pass through to the window below.
        return message == WM_CONTEXTMENU || message == WM_NCRBUTTONUP;
    });
    captureLayer_->setKeyHook([this](unsigned key) {
        if (key == Key::Tab && captureOverlay_ != nullptr && captureOverlay_->cycleAutoTarget()) {
            return true;
        }
        return false;
    });
    if (!captureLayer_->cover(Rect{ static_cast<float>(vx), static_cast<float>(vy), static_cast<float>(vw),
                                    static_cast<float>(vh) },
                              scale)) {
        captureLayer_.reset();
        capturePage_.reset();
        captureOverlay_ = nullptr;
        captureSnapshot_.reset();
    } else {
        // The capture layer is not a text surface until a text annotation starts:
        // keep the system IME off so single-key tool shortcuts reach the overlay.
        captureLayer_->setImeEnabled(false);
    }
}

void AppHost::handleCaptureFinish(std::shared_ptr<const Image> image, ext::CaptureAction action)
{
    Point physicalTopLeft{};
    Rect physicalRegion{};
    bool hasPhysicalRegion = false;
    if (captureOverlay_ != nullptr) {
        const Rect selection = captureOverlay_->selection();
        physicalTopLeft = Point{ static_cast<float>(captureOriginX_) + selection.x * captureScale_,
                                 static_cast<float>(captureOriginY_) + selection.y * captureScale_ };
        physicalRegion = Rect{ physicalTopLeft.x, physicalTopLeft.y, selection.width * captureScale_,
                               selection.height * captureScale_ };
        hasPhysicalRegion = selection.width >= 4.0f && selection.height >= 4.0f;
    }
    const float pinScale = captureScale_;
    finishScreenshot(false);
    if (action == ext::CaptureAction::Long) {
        if (hasPhysicalRegion) {
            startLongCapture(physicalRegion);
        } else {
            showToast(L"长截图区域无效", 3000);
        }
        return;
    }
    if (!image) {
        showToast(L"截图生成失败", 3500);
        return;
    }
    if (action == ext::CaptureAction::Ocr) {
        std::vector<unsigned char> pixels;
        int width = 0;
        int height = 0;
        if (!image->copyBgra(pixels, width, height) || width <= 0 || height <= 0) {
            showToast(L"文字识别失败：无法读取截图", 3500);
            return;
        }
        auto job = std::make_shared<CaptureOcrJob>();
        captureOcrJob_ = job;
        std::thread([job, pixels = std::move(pixels), width, height]() {
            infra::OcrOutcome outcome = infra::recognizeTextBgra(pixels.data(), width, height);
            std::lock_guard<std::mutex> lock(job->mutex);
            job->outcome = std::move(outcome);
            job->done = true;
        }).detach();
        captureOcrPollTimer_.stop();
        captureOcrPollTimer_.start(60, [this]() {
            if (!captureOcrJob_) {
                captureOcrPollTimer_.stop();
                return;
            }
            std::shared_ptr<CaptureOcrJob> job = captureOcrJob_;
            bool done = false;
            infra::OcrOutcome outcome;
            {
                std::lock_guard<std::mutex> lock(job->mutex);
                done = job->done;
                if (done) {
                    outcome = job->outcome;
                }
            }
            if (!done) {
                return;
            }
            captureOcrPollTimer_.stop();
            captureOcrJob_.reset();
            if (!outcome.ok) {
                showToast(L"文字识别失败：" + outcome.error, 4000);
                return;
            }
            if (outcome.text.empty()) {
                showToast(L"未识别到文字，可框选更清晰区域重试", 3500);
                return;
            }
            const bool copied = infra::setSystemClipboardText(outcome.text);
            if (copied) {
                showToast(L"已识别并复制文字（" + std::to_wstring(outcome.lines.size()) + L" 行）", 3200);
            } else {
                showToast(L"文字已识别，但写入剪贴板失败", 3500);
            }
        });
        return;
    }
    if (action == ext::CaptureAction::Pin) {
        RECT workArea{};
        SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
        pinWindows_.erase(
            std::remove_if(pinWindows_.begin(), pinWindows_.end(),
                           [](const std::unique_ptr<ext::PinWindowHost>& pin) {
                               return pin == nullptr || pin->nativeHandle() == nullptr;
                           }),
            pinWindows_.end());
        auto pin = std::make_unique<ext::PinWindowHost>();
        const Rect workRect{ static_cast<float>(workArea.left), static_cast<float>(workArea.top),
                             static_cast<float>(workArea.right - workArea.left),
                             static_cast<float>(workArea.bottom - workArea.top) };
        if (pin->showImage(image, physicalTopLeft, pinScale, workRect)) {
            pinWindows_.push_back(std::move(pin));
            showToast(L"已钉到最前，可自由拖动", 3000);
        } else {
            showToast(L"贴图窗口创建失败", 3500);
        }
        return;
    }

    std::vector<unsigned char> pixels;
    int width = 0;
    int height = 0;
    if (!image->copyBgra(pixels, width, height) || width <= 0 || height <= 0) {
        showToast(L"截图处理失败", 3500);
        return;
    }
    if (action == ext::CaptureAction::Copy) {
        if (!infra::copyBgraImageToClipboard(pixels.data(), width, height)) {
            showToast(L"复制到剪贴板失败", 3000);
        }
        return;
    }
    const infra::CaptureResult result =
        infra::saveBgraImage(pixels.data(), width, height, settings_.screenshotDir, 0, true);
    if (!result.saved) {
        showToast(result.copied ? L"已复制到剪贴板，但保存失败，请检查保存位置" : L"截图保存失败，请检查保存位置",
                  4000);
    }
}

void AppHost::startPrivacyScan(std::shared_ptr<const Image> image)
{
    std::vector<unsigned char> pixels;
    int width = 0;
    int height = 0;
    if (!image || !image->copyBgra(pixels, width, height) || width <= 0 || height <= 0) {
        if (captureOverlay_ != nullptr && captureLayer_ != nullptr) {
            captureOverlay_->completePrivacyScan({}, 0, 0, L"无法读取截图区域");
        }
        return;
    }
    auto job = std::make_shared<CapturePrivacyJob>();
    job->width = width;
    job->height = height;
    capturePrivacyJob_ = job;
    std::thread([job, pixels = std::move(pixels), width, height]() {
        infra::OcrOutcome outcome = infra::recognizeTextBgra(pixels.data(), width, height);
        std::lock_guard<std::mutex> lock(job->mutex);
        job->outcome = std::move(outcome);
        job->done = true;
    }).detach();
    capturePrivacyPollTimer_.stop();
    capturePrivacyPollTimer_.start(60, [this]() {
        if (!capturePrivacyJob_) {
            capturePrivacyPollTimer_.stop();
            return;
        }
        std::shared_ptr<CapturePrivacyJob> job = capturePrivacyJob_;
        bool done = false;
        infra::OcrOutcome outcome;
        int imageWidth = 0;
        int imageHeight = 0;
        {
            std::lock_guard<std::mutex> lock(job->mutex);
            done = job->done;
            if (done) {
                outcome = job->outcome;
                imageWidth = job->width;
                imageHeight = job->height;
            }
        }
        if (!done) {
            return;
        }
        capturePrivacyPollTimer_.stop();
        capturePrivacyJob_.reset();
        if (captureOverlay_ == nullptr || captureLayer_ == nullptr) {
            return;
        }
        if (!outcome.ok) {
            captureOverlay_->completePrivacyScan({}, imageWidth, imageHeight,
                                                 outcome.error.empty() ? L"系统文字识别不可用" : outcome.error);
            return;
        }
        std::vector<std::vector<core::SensitiveWordBox>> lines;
        for (const infra::OcrTextLine& line : outcome.lines) {
            std::vector<core::SensitiveWordBox> words;
            for (const infra::OcrWordBox& word : line.words) {
                core::SensitiveWordBox box;
                box.text = word.text;
                box.left = word.left;
                box.top = word.top;
                box.right = word.right;
                box.bottom = word.bottom;
                words.push_back(std::move(box));
            }
            if (words.empty() && line.right > line.left && line.bottom > line.top) {
                core::SensitiveWordBox box;
                box.text = line.text;
                box.left = line.left;
                box.top = line.top;
                box.right = line.right;
                box.bottom = line.bottom;
                words.push_back(std::move(box));
            }
            if (!words.empty()) {
                lines.push_back(std::move(words));
            }
        }
        const std::vector<core::SensitiveRect> sensitive = core::detectSensitiveRegions(lines);
        std::vector<Rect> rects;
        rects.reserve(sensitive.size());
        for (const core::SensitiveRect& r : sensitive) {
            rects.push_back(Rect{ static_cast<float>(r.left), static_cast<float>(r.top),
                                  static_cast<float>(r.right - r.left), static_cast<float>(r.bottom - r.top) });
        }
        captureOverlay_->completePrivacyScan(rects, imageWidth, imageHeight, L"");
    });
}

void AppHost::showLongHud()
{
    const theme::Tokens& t = theme::tokens();
    platform::WindowDesc desc;
    desc.width = 460.0f;
    desc.height = 78.0f;
    desc.margin = t.windowMargin;
    desc.topMost = true;
    desc.noActivate = true;
    desc.toolWindow = true;
    desc.draggable = false;
    desc.quitOnDestroy = false;
    desc.title = L"长截图";

    longHudWindow_ = std::make_unique<ext::GlassWindowHost>(desc);
    longHudWindow_->usePageGlass(true);
    longHudPage_ = std::make_unique<Page>();
    longHudPage_->setLayout(std::make_unique<LongHudLayout>());
    longHudStatus_ = longHudPage_->add<Label>(L"正在滚动长截图…", Label::TextType::Body);
    longHudStatus_->setFontSize(13.0f);
    longHudStatus_->setHitTransparent(true);
    longHudHint_ = longHudPage_->add<Label>(L"自动滚动中 · 按 Esc 取消", Label::TextType::Caption);
    longHudHint_->setFontSize(11.5f);
    longHudHint_->setHitTransparent(true);
    auto* cancel = longHudPage_->add<Button>(L"取消", Button::Kind::Ghost);
    cancel->setTextSize(12.0f);
    cancel->setOnClicked([this] { requestLongFinish(true); });
    auto* finish = longHudPage_->add<Button>(L"完成", Button::Kind::Primary);
    finish->setTextSize(12.0f);
    finish->setOnClicked([this] { requestLongFinish(false); });

    longHudWindow_->setRoot(longHudPage_.get());
    if (!longHudWindow_->create()) {
        longHudWindow_.reset();
        longHudPage_.reset();
        longHudStatus_ = nullptr;
        longHudHint_ = nullptr;
        return;
    }
    if (void* handle = longHudWindow_->nativeHandle()) {
        // WDA_EXCLUDEFROMCAPTURE hides the HUD from BitBlt-based frames while it stays
        // visible to the user, so overlapping the selected region is harmless.
        if (longCapture_) {
            longCapture_->hudExcluded = SetWindowDisplayAffinity(static_cast<HWND>(handle), 0x00000011u) != FALSE;
        }
    }
    RECT workArea{};
    SystemParametersInfoW(SPI_GETWORKAREA, 0, &workArea, 0);
    const float scale = longHudWindow_->dpiScale();
    const float physicalW = (desc.width + desc.margin * 2.0f) * scale;
    longHudWindow_->moveTo(static_cast<float>(workArea.left) +
                               std::max(0.0f, (static_cast<float>(workArea.right - workArea.left) - physicalW) * 0.5f),
                           static_cast<float>(workArea.top) + 20.0f);
    longHudWindow_->show();
}

void AppHost::destroyLongHud()
{
    if (longHudWindow_) {
        longHudWindow_->hide();
        longHudWindow_.reset();
    }
    longHudPage_.reset();
    longHudStatus_ = nullptr;
    longHudHint_ = nullptr;
}

void AppHost::startLongCapture(const Rect& physicalRegion)
{
    if (longCapture_) {
        longCaptureTimer_.stop();
        longCaptureFinishTimer_.stop();
        if (longEscHotkey_) {
            longEscHotkey_->unbind();
            longEscHotkey_.reset();
        }
        destroyLongHud();
        longCapture_.reset();
    }
    const int vx = GetSystemMetrics(SM_XVIRTUALSCREEN);
    const int vy = GetSystemMetrics(SM_YVIRTUALSCREEN);
    const int vw = GetSystemMetrics(SM_CXVIRTUALSCREEN);
    const int vh = GetSystemMetrics(SM_CYVIRTUALSCREEN);
    const int left = std::clamp(static_cast<int>(std::lround(physicalRegion.x)), vx, vx + vw);
    const int top = std::clamp(static_cast<int>(std::lround(physicalRegion.y)), vy, vy + vh);
    const int right = std::clamp(static_cast<int>(std::lround(physicalRegion.right())), vx, vx + vw);
    const int bottom = std::clamp(static_cast<int>(std::lround(physicalRegion.bottom())), vy, vy + vh);
    const int width = right - left;
    const int height = bottom - top;
    if (width < 32 || height < 32) {
        showToast(L"长截图区域太小，请框选更大的内容区域", 3200);
        return;
    }
    const POINT center{ left + width / 2, top + height / 2 };
    const HWND target = longCaptureTargetAt(center);
    if (target == nullptr) {
        showToast(L"长截图启动失败：找不到可滚动的窗口", 3200);
        return;
    }
    std::vector<unsigned char> firstFrame;
    int frameW = 0;
    int frameH = 0;
    if (!captureRegionBgra(left, top, width, height, firstFrame, frameW, frameH) || frameW != width ||
        frameH != height) {
        showToast(L"长截图启动失败：无法捕获屏幕区域", 3200);
        return;
    }

    auto state = std::make_shared<LongCaptureState>();
    state->x = left;
    state->y = top;
    state->w = width;
    state->h = height;
    state->target = target;
    state->scrollX = center.x;
    state->scrollY = center.y;
    state->maxHeight = std::clamp(24000000 / std::max(1, width), 2400, 36000);
    state->notches = std::clamp(static_cast<int>(std::lround(static_cast<double>(height) * 0.55 / 110.0)), 1, 6);
    state->holdRows = std::min(height - 1, std::clamp(height / 3, 48, 180));
    const int initialCommit = height - state->holdRows;
    const std::size_t rowBytes = static_cast<std::size_t>(width) * 4u;
    state->stitched.resize(static_cast<std::size_t>(initialCommit) * rowBytes);
    std::memcpy(state->stitched.data(), firstFrame.data(), static_cast<std::size_t>(initialCommit) * rowBytes);
    state->stitchedHeight = initialCommit;
    state->pendingCount = state->holdRows;
    state->frames = 1;
    state->lastFrame = std::move(firstFrame);
    state->stitched.reserve(static_cast<std::size_t>(std::min(state->maxHeight, 3000)) *
                            static_cast<std::size_t>(width) * 4u);
    longCapture_ = state;
    longEscHotkey_ = std::make_unique<infra::GlobalHotkey>();
    longEscHotkey_->bindKey(VK_ESCAPE, 0, [this]() { requestLongFinish(true); });
    showLongHud();
    if (longHudStatus_ != nullptr) {
        longHudStatus_->setText(L"正在滚动长截图 · 第 1 屏 · " + std::to_wstring(width) + L" × " +
                                std::to_wstring(height));
    }
    sendLongScroll();
    longCaptureTimer_.start(380, [this]() { tickLongCapture(); });
}

void AppHost::sendLongScroll()
{
    if (!longCapture_ || longCapture_->target == nullptr) {
        return;
    }
    const int delta = -120 * std::clamp(longCapture_->notches, 1, 6);
    const WPARAM wParam = static_cast<WPARAM>(static_cast<WORD>(static_cast<short>(delta))) << 16;
    const LPARAM lParam = MAKELPARAM(static_cast<short>(longCapture_->scrollX), static_cast<short>(longCapture_->scrollY));
    DWORD_PTR result = 0;
    SendMessageTimeoutW(longCapture_->target, WM_MOUSEWHEEL, wParam, lParam,
                        SMTO_ABORTIFHUNG | SMTO_BLOCK, 180, &result);
}

void AppHost::tickLongCapture()
{
    if (!longCapture_ || longCapture_->finishPending) {
        return;
    }
    std::shared_ptr<LongCaptureState> state = longCapture_;
    std::vector<unsigned char> frame;
    int frameW = 0;
    int frameH = 0;
    if (!state->hudExcluded && longHudWindow_) {
        longHudWindow_->hide();
    }
    const bool captured = captureRegionBgra(state->x, state->y, state->w, state->h, frame, frameW, frameH);
    if (!state->hudExcluded && longHudWindow_) {
        longHudWindow_->show();
    }
    if (!captured || frameW != state->w || frameH != state->h) {
        requestLongFinish(true);
        return;
    }
    if (!longFramesDiffer(state->lastFrame.data(), frame.data(), state->w, state->h)) {
        requestLongFinish(false);
        return;
    }
    const int overlap = findVerticalOverlap(state->lastFrame.data(), state->h, frame.data(), state->w, state->h);
    const int startRow = overlap >= 0 ? overlap : 0;
    const int scrollDelta = state->h - startRow;
    const std::size_t rowBytes = static_cast<std::size_t>(state->w) * 4u;
    auto appendRows = [&state, rowBytes](const unsigned char* source, int count) {
        if (count <= 0) {
            return true;
        }
        const int room = state->maxHeight - state->stitchedHeight;
        const int take = std::min(count, std::max(0, room));
        if (take > 0) {
            state->stitched.resize(static_cast<std::size_t>(state->stitchedHeight + take) * rowBytes);
            std::memcpy(state->stitched.data() + static_cast<std::size_t>(state->stitchedHeight) * rowBytes,
                        source, static_cast<std::size_t>(take) * rowBytes);
            state->stitchedHeight += take;
        }
        if (take < count) {
            state->heightLimited = true;
            return false;
        }
        return true;
    };

    // Finalize the previous frame's held bottom band using this frame's clean upper copy.
    // This prevents fixed bottom-right widgets (e.g. floating "recommend" buttons) from
    // repeating down the stitched image. Only rows that moved above this frame's dirty
    // bottom band are resolved; near the page bottom a small final scroll leaves the
    // rest pending for the one-time flush.
    const int pendingStart = state->h - state->pendingCount;
    const int cleanLimit = state->h - state->holdRows;
    int resolvedPending = 0;
    for (int r = 0; r < state->pendingCount; ++r) {
        const int oldY = pendingStart + r;
        const int srcY = oldY - scrollDelta;
        if (scrollDelta > 0 && srcY >= cleanLimit) {
            break;
        }
        const unsigned char* source = nullptr;
        if (scrollDelta > 0 && srcY >= 0) {
            source = frame.data() + static_cast<std::size_t>(srcY) * rowBytes;
        } else {
            source = state->lastFrame.data() + static_cast<std::size_t>(oldY) * rowBytes;
        }
        if (!appendRows(source, 1)) {
            state->pendingCount = 0;
            requestLongFinish(false);
            return;
        }
        ++resolvedPending;
    }
    int immediateStart = startRow;
    if (state->pendingCount > 0) {
        immediateStart = pendingStart + resolvedPending - scrollDelta;
        immediateStart = std::clamp(immediateStart, startRow, state->h);
    }
    if (cleanLimit > immediateStart &&
        !appendRows(frame.data() + static_cast<std::size_t>(immediateStart) * rowBytes,
                    cleanLimit - immediateStart)) {
        state->pendingCount = 0;
        requestLongFinish(false);
        return;
    }
    const int newPendingStart = std::max(immediateStart, cleanLimit);
    state->pendingCount = state->h - newPendingStart;
    state->lastFrame.swap(frame);
    ++state->frames;
    if (longHudStatus_ != nullptr) {
        const int covered = state->stitchedHeight + state->pendingCount;
        longHudStatus_->setText(L"正在滚动长截图 · 第 " + std::to_wstring(state->frames) + L" 屏 · " +
                                std::to_wstring(state->w) + L" × " + std::to_wstring(covered));
    }
    if (state->stitchedHeight >= state->maxHeight || state->frames >= 120) {
        requestLongFinish(false);
        return;
    }
    sendLongScroll();
}

void AppHost::requestLongFinish(bool cancelled)
{
    if (!longCapture_ || longCapture_->finishPending) {
        return;
    }
    longCapture_->finishPending = true;
    longCapture_->cancelled = cancelled;
    if (longEscHotkey_) {
        longEscHotkey_->unbind();
    }
    longCaptureTimer_.stop();
    longCaptureFinishTimer_.stop();
    longCaptureFinishTimer_.start(1, [this]() {
        longCaptureFinishTimer_.stop();
        const bool wasCancelled = longCapture_ ? longCapture_->cancelled : true;
        finishLongCapture(wasCancelled);
    });
}

void AppHost::finishLongCapture(bool cancelled)
{
    std::shared_ptr<LongCaptureState> state = std::move(longCapture_);
    longCapture_.reset();
    longCaptureTimer_.stop();
    if (longEscHotkey_) {
        longEscHotkey_->unbind();
        longEscHotkey_.reset();
    }
    destroyLongHud();
    if (!state) {
        return;
    }
    if (cancelled) {
        showToast(L"已取消长截图", 2200);
        return;
    }
    if (state->stitchedHeight < state->maxHeight && state->pendingCount > 0 && !state->lastFrame.empty()) {
        const int pendingStart = state->h - state->pendingCount;
        const int room = state->maxHeight - state->stitchedHeight;
        const int take = std::min(state->pendingCount, std::max(0, room));
        const std::size_t rowBytes = static_cast<std::size_t>(state->w) * 4u;
        if (take > 0) {
            state->stitched.resize(static_cast<std::size_t>(state->stitchedHeight + take) * rowBytes);
            std::memcpy(state->stitched.data() + static_cast<std::size_t>(state->stitchedHeight) * rowBytes,
                        state->lastFrame.data() + static_cast<std::size_t>(pendingStart) * rowBytes,
                        static_cast<std::size_t>(take) * rowBytes);
            state->stitchedHeight += take;
        }
        state->pendingCount = 0;
    }
    if (state->stitched.empty() || state->stitchedHeight <= 0) {
        showToast(L"长截图未生成有效内容", 3000);
        return;
    }
    const int width = state->w;
    const int height = state->stitchedHeight;
    if (settings_.screenshotSaveEnabled) {
        const infra::CaptureResult result =
            infra::saveBgraImage(state->stitched.data(), width, height, settings_.screenshotDir, 0, true);
        if (!result.saved) {
            showToast(result.copied ? L"已复制到剪贴板，但保存失败，请检查保存位置"
                                    : L"长截图保存失败，请检查保存位置",
                      4000);
        }
    } else if (!infra::copyBgraImageToClipboard(state->stitched.data(), width, height)) {
        showToast(L"长截图复制失败，请检查剪贴板", 4000);
    }
}

void AppHost::finishScreenshot(bool cancelled)
{
    (void)cancelled;
    captureOcrPollTimer_.stop();
    captureOcrJob_.reset();
    capturePrivacyPollTimer_.stop();
    capturePrivacyJob_.reset();
    if (captureLayer_) {
        captureLayer_->dismiss();
        captureLayer_.reset();
    }
    captureSnapshot_.reset();
}

} // namespace app