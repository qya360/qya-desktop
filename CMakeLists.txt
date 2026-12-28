cmake_minimum_required(VERSION 3.24)
project(qya_desktop LANGUAGES CXX)

set(CMAKE_CXX_STANDARD 17)
set(CMAKE_CXX_STANDARD_REQUIRED ON)
set(CMAKE_CXX_EXTENSIONS OFF)

set(CMAKE_WINDOWS_EXPORT_ALL_SYMBOLS ON)
set(CMAKE_RUNTIME_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_LIBRARY_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/bin")
set(CMAKE_ARCHIVE_OUTPUT_DIRECTORY "${CMAKE_BINARY_DIR}/lib")

if(MSVC)
    add_compile_options(/utf-8 /W4 /permissive- /Zc:__cplusplus /external:anglebrackets /external:W0)
    add_compile_definitions(UNICODE _UNICODE NOMINMAX WINVER=0x0A00 _WIN32_WINNT=0x0A00)
endif()

if(NOT TARGET qya_ui_ext)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-viewer" "${CMAKE_BINARY_DIR}/_deps/qya-viewer" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_core_base)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-core" "${CMAKE_BINARY_DIR}/_deps/qya-core" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_comm_router)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-common" "${CMAKE_BINARY_DIR}/_deps/qya-common" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_platform_shell)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-platform" "${CMAKE_BINARY_DIR}/_deps/qya-platform" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_shot_ui)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-shot" "${CMAKE_BINARY_DIR}/_deps/qya-shot" EXCLUDE_FROM_ALL)
endif()
if(NOT TARGET qya_recycle_ui)
    add_subdirectory("${CMAKE_CURRENT_SOURCE_DIR}/../qya-recycle" "${CMAKE_BINARY_DIR}/_deps/qya-recycle" EXCLUDE_FROM_ALL)
endif()

set(QYA_DESKTOP_CORE_LIBS
    qya_ui_base qya_ui_theme qya_ui_render qya_ui_layout qya_ui_window qya_ui_controls qya_ui_ext
    qya_core_base qya_core_settings qya_core_desktop qya_core_category qya_core_search
    qya_core_notes qya_core_privacy qya_core_input
    qya_comm_base qya_comm_ipc qya_comm_router
    qya_platform_win32 qya_platform_fs qya_platform_config qya_platform_shell
    qya_platform_input qya_platform_capture qya_platform_ocr
    qya_shot_ui
    qya_recycle_ui
)

set(QYA_DESKTOP_WIN_LIBS
    user32 gdi32 gdiplus imm32 shell32 ole32 oleaut32 advapi32 comctl32
    shlwapi dwmapi uiautomationcore windowsapp comdlg32
)

function(qya_desktop_dll target output_name)
    add_library(${target} SHARED ${ARGN})
    set_target_properties(${target} PROPERTIES OUTPUT_NAME "${output_name}")
    target_include_directories(${target} PUBLIC "${CMAKE_CURRENT_SOURCE_DIR}")
endfunction()

# 搜索客户端 / 图标服务 / 结果模型
qya_desktop_dll(qya_desktop_services "QYaDesktop.Services"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/services/file_icon_service.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/services/file_search_client.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/services/weather_service.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/services/suite_migrator.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/models/file_result_model.cpp"
)
target_link_libraries(qya_desktop_services PUBLIC
    ${QYA_DESKTOP_CORE_LIBS} PRIVATE ${QYA_DESKTOP_WIN_LIBS} winhttp)

# 桌面助手页面（首页 / 分类 / 护眼 / 事项 / 设置 / 文件搜索）
file(GLOB QYA_DESKTOP_PAGE_SOURCES CONFIGURE_DEPENDS
    "${CMAKE_CURRENT_SOURCE_DIR}/app/pages/common/*.cpp"
    "${CMAKE_CURRENT_SOURCE_DIR}/app/pages/*.cpp")
qya_desktop_dll(qya_desktop_pages "QYaDesktop.Pages" ${QYA_DESKTOP_PAGE_SOURCES})
target_link_libraries(qya_desktop_pages PUBLIC qya_desktop_services ${QYA_DESKTOP_CORE_LIBS})

# 桌面整理分区覆盖层
file(GLOB QYA_DESKTOP_PARTITION_SOURCES CONFIGURE_DEPENDS "${CMAKE_CURRENT_SOURCE_DIR}/app/partition/*.cpp")
qya_desktop_dll(qya_desktop_partition "QYaDesktop.Partition" ${QYA_DESKTOP_PARTITION_SOURCES})
target_link_libraries(qya_desktop_partition PUBLIC ${QYA_DESKTOP_CORE_LIBS})

# 常驻外壳：主面板生命周期、托盘、快捷键、截图与长截图、子窗口调度
qya_desktop_dll(qya_desktop_shell "QYaDesktop.Shell" "${CMAKE_CURRENT_SOURCE_DIR}/app/app_host.cpp")
target_link_libraries(qya_desktop_shell PUBLIC
    qya_desktop_pages qya_desktop_partition qya_desktop_services ${QYA_DESKTOP_CORE_LIBS}
    PRIVATE ${QYA_DESKTOP_WIN_LIBS})

set(QYA_APP_ICON "${CMAKE_CURRENT_SOURCE_DIR}/resources/qya-desktop.ico")
configure_file("${CMAKE_CURRENT_SOURCE_DIR}/resources/app.rc.in" "${CMAKE_BINARY_DIR}/resources/app.rc" @ONLY)
set(QYA_APP_RC "${CMAKE_BINARY_DIR}/resources/app.rc")
add_executable(qya_desktop WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/app/main.cpp" "${QYA_APP_RC}")
set_target_properties(qya_desktop PROPERTIES OUTPUT_NAME "QYaDesktop")
target_link_libraries(qya_desktop PRIVATE qya_desktop_shell ${QYA_DESKTOP_CORE_LIBS} ${QYA_DESKTOP_WIN_LIBS})
if(EXISTS "${CMAKE_CURRENT_SOURCE_DIR}/resources/qya-desktop-256.png")
    add_custom_command(TARGET qya_desktop POST_BUILD
        COMMAND ${CMAKE_COMMAND} -E make_directory "$<TARGET_FILE_DIR:qya_desktop>/resources"
        COMMAND ${CMAKE_COMMAND} -E copy_if_different
            "${CMAKE_CURRENT_SOURCE_DIR}/resources/qya-desktop-256.png"
            "$<TARGET_FILE_DIR:qya_desktop>/resources/qya-desktop-256.png")
endif()

# 搜索辅助进程（MFT 扫描 / 索引服务）
add_executable(qya_search_svc WIN32 "${CMAKE_CURRENT_SOURCE_DIR}/app/search_service_main.cpp")
set_target_properties(qya_search_svc PROPERTIES OUTPUT_NAME "QYaSearchSvc")
if(MSVC)
    target_link_options(qya_search_svc PRIVATE /ENTRY:mainCRTStartup)
endif()
target_link_libraries(qya_search_svc PRIVATE ${QYA_DESKTOP_CORE_LIBS} ${QYA_DESKTOP_WIN_LIBS})