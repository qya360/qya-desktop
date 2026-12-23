#include "app/models/file_result_model.h"

#include "app/services/file_icon_service.h"
#include "search/search_query.h"

#include <windows.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <ctime>
#include <cwchar>
#include <utility>

namespace app {

void FileResultModel::setFiles(std::vector<core::FileEntry> files)
{
    files_ = std::move(files);
    resolvedSizes_.assign(files_.size(), 0);
}

void FileResultModel::appendFiles(std::vector<core::FileEntry> files)
{
    if (files.empty()) {
        return;
    }
    files_.reserve(files_.size() + files.size());
    for (core::FileEntry& file : files) {
        files_.push_back(std::move(file));
    }
    resolvedSizes_.resize(files_.size(), 0);
}

void FileResultModel::clear()
{
    files_.clear();
    resolvedSizes_.clear();
}

void FileResultModel::setHighlightLiterals(std::vector<std::wstring> literals)
{
    highlightLiterals_.clear();
    highlightLiterals_.reserve(literals.size());
    for (const std::wstring& literal : literals) {
        if (literal.empty()) {
            continue;
        }
        std::wstring lowered;
        core::appendLowerSearch(lowered, literal);
        highlightLiterals_.push_back(std::move(lowered));
    }
}

std::vector<ui::TextRange> FileResultModel::highlightRanges(int row, int column) const
{
    if ((column != 0 && column != 1) || highlightLiterals_.empty()) {
        return {};
    }
    const core::FileEntry* entry = fileAt(row);
    if (entry == nullptr) {
        return {};
    }
    const std::wstring& text = column == 0 ? entry->name : entry->path;
    if (text.empty()) {
        return {};
    }
    std::wstring lower;
    core::appendLowerSearch(lower, text);
    std::vector<ui::TextRange> ranges;
    for (const std::wstring& literal : highlightLiterals_) {
        // Ordinary keywords only match names; only explicit path terms (containing a
        // separator) should paint the path column.
        if (column == 1 && literal.find(L'\\') == std::wstring::npos && literal.find(L'/') == std::wstring::npos) {
            continue;
        }
        std::size_t pos = 0;
        while (pos < lower.size()) {
            const std::size_t found = lower.find(literal, pos);
            if (found == std::wstring::npos) {
                break;
            }
            ranges.push_back(ui::TextRange{ static_cast<int>(found), static_cast<int>(literal.size()) });
            pos = found + literal.size();
        }
    }
    if (ranges.empty()) {
        return {};
    }
    std::sort(ranges.begin(), ranges.end(), [](const ui::TextRange& a, const ui::TextRange& b) {
        return a.start < b.start;
    });
    std::vector<ui::TextRange> merged;
    for (const ui::TextRange& range : ranges) {
        if (!merged.empty() && range.start <= merged.back().start + merged.back().length) {
            const int end = std::max(merged.back().start + merged.back().length, range.start + range.length);
            merged.back().length = end - merged.back().start;
        } else {
            merged.push_back(range);
        }
    }
    return merged;
}

const core::FileEntry* FileResultModel::fileAt(int row) const
{
    if (row < 0 || row >= static_cast<int>(files_.size())) {
        return nullptr;
    }
    return &files_[static_cast<std::size_t>(row)];
}

int FileResultModel::rowCount() const
{
    return static_cast<int>(files_.size());
}

unsigned long long FileResultModel::resolveSize(int row, const core::FileEntry& entry) const
{
    if (entry.isDirectory) {
        return 0;
    }
    if (entry.sizeBytes != core::kUnknownFileSize) {
        return entry.sizeBytes;
    }
    if (row < 0 || static_cast<std::size_t>(row) >= resolvedSizes_.size()) {
        return 0;
    }
    unsigned long long& cached = resolvedSizes_[static_cast<std::size_t>(row)];
    if (cached != 0) {
        return cached - 1;
    }
    // NTFS USN records omit data size: fetch only the visible rows on demand.
    WIN32_FILE_ATTRIBUTE_DATA data{};
    unsigned long long size = 0;
    if (GetFileAttributesExW(entry.path.c_str(), GetFileExInfoStandard, &data) != FALSE) {
        size = (static_cast<unsigned long long>(data.nFileSizeHigh) << 32) |
               static_cast<unsigned long long>(data.nFileSizeLow);
    }
    cached = size + 1; // 0 means "not resolved yet"
    return size;
}

std::wstring FileResultModel::formatSize(const core::FileEntry& entry)
{
    if (entry.isDirectory) {
        return std::wstring();
    }
    const unsigned long long sizeBytes =
        entry.sizeBytes == core::kUnknownFileSize ? 0ULL : entry.sizeBytes;
    const double bytes = static_cast<double>(sizeBytes);
    wchar_t buffer[48] = {};
    if (sizeBytes < 1024ULL) {
        std::swprintf(buffer, 48, L"%llu B", sizeBytes);
    } else if (sizeBytes < 1024ULL * 1024ULL) {
        std::swprintf(buffer, 48, L"%.1f KB", bytes / 1024.0);
    } else if (sizeBytes < 1024ULL * 1024ULL * 1024ULL) {
        std::swprintf(buffer, 48, L"%.2f MB", bytes / (1024.0 * 1024.0));
    } else {
        std::swprintf(buffer, 48, L"%.2f GB", bytes / (1024.0 * 1024.0 * 1024.0));
    }
    return buffer;
}

std::wstring FileResultModel::formatModified(long long modifiedSinceEpoch)
{
    if (modifiedSinceEpoch <= 0) {
        return std::wstring();
    }
    const std::time_t seconds = static_cast<std::time_t>(modifiedSinceEpoch);
    std::tm local{};
    if (localtime_s(&local, &seconds) != 0) {
        return std::wstring();
    }
    wchar_t buffer[32] = {};
    std::swprintf(buffer, 32, L"%04d-%02d-%02d %02d:%02d", local.tm_year + 1900, local.tm_mon + 1, local.tm_mday,
                  local.tm_hour, local.tm_min);
    return buffer;
}

namespace {

const wchar_t* const kIconFolder = L"M3 7 a2 2 0 0 1 2 -2 h4 l2 2 h8 a2 2 0 0 1 2 2 v8 a2 2 0 0 1 -2 2 H5 a2 2 0 0 1 -2 -2 Z";
const wchar_t* const kIconDocument =
    L"M6 2 h8 l5 5 v15 H6 Z M14 2 v5 h5 M9 12 h7 M9 16 h7";
const wchar_t* const kIconImage =
    L"M4 4 h16 v16 H4 Z M8 10 a2 2 0 1 0 0 -4 2 2 0 1 0 0 4 M4 17 l5 -5 l4 4 l3 -3 l4 4";
const wchar_t* const kIconArchive = L"M4 4 h16 v5 H4 Z M6 9 h12 v11 H6 Z M10 12 h4";
const wchar_t* const kIconVideo = L"M3 6 h12 v12 H3 Z M15 10 l6 -3 v10 l-6 -3";
const wchar_t* const kIconAudio =
    L"M9 18 V5 l10 -2 v13 M9 18 a3 3 0 1 1 -6 0 a3 3 0 0 1 6 0 M19 16 a3 3 0 1 1 -6 0 a3 3 0 0 1 6 0";
const wchar_t* const kIconOther = L"M6 3 h9 l4 4 v14 H6 Z M15 3 v4 h4";

std::wstring lowerExtension(const std::wstring& name)
{
    const std::size_t dot = name.find_last_of(L'.');
    if (dot == std::wstring::npos || dot + 1 >= name.size()) {
        return {};
    }
    std::wstring ext = name.substr(dot + 1);
    for (auto& ch : ext) {
        if (ch >= L'A' && ch <= L'Z') {
            ch = static_cast<wchar_t>(ch - L'A' + L'a');
        }
    }
    return ext;
}

const wchar_t* iconForEntry(const core::FileEntry& entry)
{
    if (entry.isDirectory) {
        return kIconFolder;
    }
    const std::wstring ext = lowerExtension(entry.name);
    if (ext == L"png" || ext == L"jpg" || ext == L"jpeg" || ext == L"bmp" || ext == L"gif" || ext == L"webp" ||
        ext == L"ico" || ext == L"psd") {
        return kIconImage;
    }
    if (ext == L"zip" || ext == L"rar" || ext == L"7z" || ext == L"tar" || ext == L"gz") {
        return kIconArchive;
    }
    if (ext == L"mp4" || ext == L"avi" || ext == L"mkv" || ext == L"mov" || ext == L"wmv" || ext == L"flv") {
        return kIconVideo;
    }
    if (ext == L"mp3" || ext == L"wav" || ext == L"flac" || ext == L"aac" || ext == L"ogg") {
        return kIconAudio;
    }
    if (ext == L"doc" || ext == L"docx" || ext == L"xls" || ext == L"xlsx" || ext == L"ppt" || ext == L"pptx" ||
        ext == L"pdf" || ext == L"txt" || ext == L"md") {
        return kIconDocument;
    }
    return kIconOther;
}

} // namespace

std::wstring FileResultModel::data(int row, int column, ui::ItemRole role) const
{
    const core::FileEntry* entry = fileAt(row);
    if (entry == nullptr) {
        return std::wstring();
    }
    if (role == ui::ItemRole::Tooltip) {
        return entry->path;
    }
    if (role == ui::ItemRole::IconPath) {
        // Real shell icons are provided through image(); the SVG path stays as a
        // generic fallback for models without an icon service.
        return column == 0 && iconService_ == nullptr ? iconForEntry(*entry) : std::wstring();
    }
    if (role == ui::ItemRole::SortKey) {
        switch (column) {
        case 0:
            return entry->name;
        case 1:
            return entry->path;
        case 2: {
            const unsigned long long size = entry->isDirectory ? 0ULL : resolveSize(row, *entry);
            wchar_t buffer[32] = {};
            std::swprintf(buffer, 32, L"%020llu", size);
            return buffer;
        }
        case 3: {
            const long long epoch = entry->modifiedSinceEpoch > 0 ? entry->modifiedSinceEpoch : 0;
            wchar_t buffer[32] = {};
            std::swprintf(buffer, 32, L"%020lld", epoch);
            return buffer;
        }
        default:
            return std::wstring();
        }
    }
    if (role != ui::ItemRole::Display) {
        return std::wstring();
    }
    switch (column) {
    case 0:
        return entry->name;
    case 1:
        return entry->path;
    case 2: {
        const unsigned long long size = resolveSize(row, *entry);
        core::FileEntry sized = *entry;
        sized.sizeBytes = size;
        return formatSize(sized);
    }
    case 3:
        return formatModified(entry->modifiedSinceEpoch);
    default:
        return std::wstring();
    }
}

std::shared_ptr<const ui::Image> FileResultModel::image(int row, int column, float sizePx) const
{
    if (column != 0 || iconService_ == nullptr) {
        return nullptr;
    }
    const core::FileEntry* entry = fileAt(row);
    if (entry == nullptr) {
        return nullptr;
    }
    return iconService_->get(entry->path, entry->isDirectory, static_cast<int>(sizePx + 0.5f));
}

} // namespace app