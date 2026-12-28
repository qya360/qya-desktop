#include <windows.h>

#include <cwchar>
#include <string>

#include "app/app_host.h"
#include "qya/ui/ui.h"
#include "reminder/toast_activation.h"

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int)
{
    SetProcessDpiAwarenessContext(DPI_AWARENESS_CONTEXT_PER_MONITOR_AWARE_V2);
    const bool openNewPartition = commandLine != nullptr && std::wcsstr(commandLine, L"--new-partition") != nullptr;
    const std::wstring activationUri = infra::extractActivationUri(commandLine);
    if (!activationUri.empty()) {
        infra::writeToastActivation(infra::toastPendingPath(L"qingya_desktop_toast.txt"), activationUri);
    }

    // Single resident instance: a second launch (e.g. from the desktop context menu
    // "新建青芽分框") forwards its request to the running shell instead of starting a
    // duplicate assistant.
    HANDLE mutex = CreateMutexW(nullptr, TRUE, L"Local\\QingyaDesktopAssistant.SingleInstance");
    const bool alreadyRunning = mutex != nullptr && GetLastError() == ERROR_ALREADY_EXISTS;
    if (alreadyRunning) {
        // The resident process may still be creating its home window right after
        // login/autostart; wait briefly so the activation request is not dropped.
        HWND home = nullptr;
        for (int attempt = 0; attempt < 40 && home == nullptr; ++attempt) {
            home = FindWindowW(L"DesktopAssistantUiWindowHost", L"桌面助手");
            if (home == nullptr) {
                Sleep(50);
            }
        }
        if (home != nullptr) {
            if (openNewPartition) {
                const UINT message = RegisterWindowMessageW(L"QingyaDesktopAssistant.NewPartition");
                POINT cursor{};
                GetCursorPos(&cursor);
                SendMessageTimeoutW(home, message, static_cast<WPARAM>(cursor.x), static_cast<LPARAM>(cursor.y),
                                    SMTO_ABORTIFHUNG, 1500, nullptr);
            } else {
                const UINT showMessage = RegisterWindowMessageW(L"QingyaDesktopAssistant.ShowHome");
                SendMessageTimeoutW(home, showMessage, 0, 0, SMTO_ABORTIFHUNG, 1500, nullptr);
            }
        }
        if (mutex != nullptr) {
            CloseHandle(mutex);
        }
        return 0;
    }

    ui::platform::GdiplusSession session;
    if (!session.ok()) {
        if (mutex != nullptr) {
            CloseHandle(mutex);
        }
        return 1;
    }

    app::AppHost host;
    if (!host.start(openNewPartition)) {
        if (mutex != nullptr) {
            CloseHandle(mutex);
        }
        return 2;
    }

    MSG msg{};
    while (GetMessageW(&msg, nullptr, 0, 0) > 0) {
        TranslateMessage(&msg);
        DispatchMessageW(&msg);
    }
    host.shutdown();
    if (mutex != nullptr) {
        ReleaseMutex(mutex);
        CloseHandle(mutex);
    }
    return 0;
}