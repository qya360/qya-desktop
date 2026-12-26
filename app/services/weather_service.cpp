#include "app/services/weather_service.h"

#include <windows.h>
#include <winhttp.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <condition_variable>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <ctime>
#include <mutex>
#include <thread>
#include <utility>
#include <vector>

namespace app {

namespace {

std::string wideToUtf8(const std::wstring& text)
{
    if (text.empty()) {
        return {};
    }
    const int length = WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0,
                                           nullptr, nullptr);
    if (length <= 0) {
        return {};
    }
    std::string out(static_cast<std::size_t>(length), '\0');
    WideCharToMultiByte(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length, nullptr, nullptr);
    return out;
}

std::wstring utf8ToWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

std::wstring gbkToWide(const std::string& text)
{
    if (text.empty()) {
        return {};
    }
    const int length = MultiByteToWideChar(936, 0, text.data(), static_cast<int>(text.size()), nullptr, 0);
    if (length <= 0) {
        return {};
    }
    std::wstring out(static_cast<std::size_t>(length), L'\0');
    MultiByteToWideChar(936, 0, text.data(), static_cast<int>(text.size()), out.data(), length);
    return out;
}

bool httpGet(const std::wstring& url, std::string& body)
{
    body.clear();
    const std::wstring scheme = L"://";
    const std::size_t schemePos = url.find(scheme);
    if (schemePos == std::wstring::npos) {
        return false;
    }
    const bool secure = _wcsicmp(url.substr(0, schemePos).c_str(), L"https") == 0;
    const std::size_t hostStart = schemePos + scheme.size();
    const std::size_t pathStart = url.find(L'/', hostStart);
    const std::wstring host = url.substr(hostStart, pathStart == std::wstring::npos ? std::wstring::npos : pathStart - hostStart);
    const std::wstring path = pathStart == std::wstring::npos ? L"/" : url.substr(pathStart);
    if (host.empty()) {
        return false;
    }

    HINTERNET session = WinHttpOpen(L"QYaDesktopAssistant/1.0", WINHTTP_ACCESS_TYPE_AUTOMATIC_PROXY,
                                    WINHTTP_NO_PROXY_NAME, WINHTTP_NO_PROXY_BYPASS, 0);
    if (session == nullptr) {
        return false;
    }
    int timeout = 4000;
    WinHttpSetOption(session, WINHTTP_OPTION_CONNECT_TIMEOUT, &timeout, sizeof(timeout));
    timeout = 6000;
    WinHttpSetOption(session, WINHTTP_OPTION_RECEIVE_TIMEOUT, &timeout, sizeof(timeout));
    WinHttpSetOption(session, WINHTTP_OPTION_SEND_TIMEOUT, &timeout, sizeof(timeout));

    bool ok = false;
    HINTERNET connect = WinHttpConnect(session, host.c_str(), secure ? INTERNET_DEFAULT_HTTPS_PORT : INTERNET_DEFAULT_HTTP_PORT, 0);
    if (connect != nullptr) {
        HINTERNET request = WinHttpOpenRequest(connect, L"GET", path.c_str(), nullptr, WINHTTP_NO_REFERER,
                                               WINHTTP_DEFAULT_ACCEPT_TYPES, secure ? WINHTTP_FLAG_SECURE : 0);
        if (request != nullptr) {
            const wchar_t* headers = L"Accept: application/json\r\n";
            if (WinHttpSendRequest(request, headers, static_cast<DWORD>(-1), WINHTTP_NO_REQUEST_DATA, 0, 0, 0) &&
                WinHttpReceiveResponse(request, nullptr)) {
                DWORD status = 0;
                DWORD statusSize = sizeof(status);
                WinHttpQueryHeaders(request, WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                                    WINHTTP_HEADER_NAME_BY_INDEX, &status, &statusSize, WINHTTP_NO_HEADER_INDEX);
                if (status >= 200 && status < 300) {
                    ok = true;
                    for (;;) {
                        DWORD available = 0;
                        if (!WinHttpQueryDataAvailable(request, &available) || available == 0) {
                            break;
                        }
                        std::string chunk;
                        chunk.resize(available);
                        DWORD read = 0;
                        if (!WinHttpReadData(request, chunk.data(), available, &read)) {
                            ok = false;
                            break;
                        }
                        chunk.resize(read);
                        body += chunk;
                        if (body.size() > 512 * 1024) {
                            ok = false;
                            break;
                        }
                    }
                }
            }
            WinHttpCloseHandle(request);
        }
        WinHttpCloseHandle(connect);
    }
    WinHttpCloseHandle(session);
    return ok && !body.empty();
}

bool jsonString(const std::string& text, const char* key, std::string& out)
{
    const std::string needle = std::string("\"") + key + "\"";
    std::size_t pos = text.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    pos = text.find(':', pos + needle.size());
    if (pos == std::string::npos) {
        return false;
    }
    ++pos;
    while (pos < text.size() && (text[pos] == ' ' || text[pos] == '\t' || text[pos] == '\r' || text[pos] == '\n')) {
        ++pos;
    }
    if (pos >= text.size() || text[pos] != '"') {
        return false;
    }
    ++pos;
    out.clear();
    while (pos < text.size()) {
        const char ch = text[pos++];
        if (ch == '"') {
            return true;
        }
        if (ch != '\\') {
            out.push_back(ch);
            continue;
        }
        if (pos >= text.size()) {
            return false;
        }
        const char escaped = text[pos++];
        switch (escaped) {
        case 'n':
            out.push_back('\n');
            break;
        case 'r':
            out.push_back('\r');
            break;
        case 't':
            out.push_back('\t');
            break;
        case 'u': {
            if (pos + 4 > text.size()) {
                return false;
            }
            unsigned code = 0;
            for (int i = 0; i < 4; ++i) {
                const char hex = text[pos + static_cast<std::size_t>(i)];
                code <<= 4;
                if (hex >= '0' && hex <= '9') {
                    code += static_cast<unsigned>(hex - '0');
                } else if (hex >= 'a' && hex <= 'f') {
                    code += static_cast<unsigned>(hex - 'a' + 10);
                } else if (hex >= 'A' && hex <= 'F') {
                    code += static_cast<unsigned>(hex - 'A' + 10);
                }
            }
            pos += 4;
            if (code < 0x80) {
                out.push_back(static_cast<char>(code));
            } else if (code < 0x800) {
                out.push_back(static_cast<char>(0xC0 | (code >> 6)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            } else {
                out.push_back(static_cast<char>(0xE0 | (code >> 12)));
                out.push_back(static_cast<char>(0x80 | ((code >> 6) & 0x3F)));
                out.push_back(static_cast<char>(0x80 | (code & 0x3F)));
            }
            break;
        }
        default:
            out.push_back(escaped);
            break;
        }
    }
    return false;
}

bool jsonNumber(const std::string& text, const char* key, double& out)
{
    const std::string needle = std::string("\"") + key + "\"";
    const std::size_t pos = text.find(needle);
    if (pos == std::string::npos) {
        return false;
    }
    std::size_t valuePos = text.find(':', pos + needle.size());
    if (valuePos == std::string::npos) {
        return false;
    }
    ++valuePos;
    while (valuePos < text.size() &&
           (text[valuePos] == ' ' || text[valuePos] == '\t' || text[valuePos] == '\r' || text[valuePos] == '\n')) {
        ++valuePos;
    }
    if (valuePos < text.size() && text[valuePos] == '[') {
        ++valuePos;
        while (valuePos < text.size() &&
               (text[valuePos] == ' ' || text[valuePos] == '\t' || text[valuePos] == '\r' || text[valuePos] == '\n')) {
            ++valuePos;
        }
    }
    if (valuePos >= text.size()) {
        return false;
    }
    char* end = nullptr;
    const double parsed = std::strtod(text.c_str() + valuePos, &end);
    if (end == text.c_str() + valuePos) {
        return false;
    }
    out = parsed;
    return true;
}

std::wstring conditionText(int code)
{
    switch (code) {
    case 0:
        return L"晴";
    case 1:
        return L"晴间多云";
    case 2:
        return L"多云";
    case 3:
        return L"阴";
    case 45:
    case 48:
        return L"雾";
    case 51:
    case 53:
    case 55:
        return L"毛毛雨";
    case 56:
    case 57:
        return L"冻毛毛雨";
    case 61:
        return L"小雨";
    case 63:
        return L"中雨";
    case 65:
        return L"大雨";
    case 66:
    case 67:
        return L"冻雨";
    case 71:
        return L"小雪";
    case 73:
        return L"中雪";
    case 75:
    case 77:
        return L"大雪";
    case 80:
        return L"阵雨";
    case 81:
        return L"强阵雨";
    case 82:
        return L"暴雨";
    case 85:
    case 86:
        return L"阵雪";
    case 95:
        return L"雷阵雨";
    case 96:
    case 99:
        return L"雷暴冰雹";
    default:
        return L"多云";
    }
}

std::wstring trimSuffix(std::wstring value)
{
    while (!value.empty() && (value.back() == L' ' || value.back() == L'\t')) {
        value.pop_back();
    }
    return value;
}

bool geocode(const std::wstring& rawName, double& latitude, double& longitude)
{
    std::wstring name = trimSuffix(rawName);
    if (name.empty()) {
        return false;
    }
    for (const wchar_t* suffix : { L"维吾尔自治区", L"回族自治区", L"壮族自治区", L"自治区", L"特别行政区", L"自治州", L"地区", L"盟", L"省", L"市" }) {
        const std::size_t length = wcslen(suffix);
        if (name.size() > length + 1 && name.compare(name.size() - length, length, suffix) == 0) {
            name.resize(name.size() - length);
            break;
        }
    }
    if (name.empty()) {
        return false;
    }
    const std::string utf8 = wideToUtf8(name);
    std::wstring encoded;
    static constexpr wchar_t kHex[] = L"0123456789ABCDEF";
    for (const unsigned char byte : utf8) {
        const bool plain = (byte >= 'a' && byte <= 'z') || (byte >= 'A' && byte <= 'Z') ||
                           (byte >= '0' && byte <= '9') || byte == '-' || byte == '_' || byte == '.' || byte == '~';
        if (plain) {
            encoded.push_back(static_cast<wchar_t>(byte));
        } else {
            encoded.push_back(L'%');
            encoded.push_back(kHex[(byte >> 4) & 0x0F]);
            encoded.push_back(kHex[byte & 0x0F]);
        }
    }
    std::wstring url = L"https://geocoding-api.open-meteo.com/v1/search?name=" + encoded +
                       L"&count=1&language=zh&format=json";
    std::string body;
    if (!httpGet(url, body)) {
        return false;
    }
    const bool ok = jsonNumber(body, "latitude", latitude) && jsonNumber(body, "longitude", longitude);
    return ok;
}

bool isIpv4Literal(const std::wstring& ip)
{
    if (ip.empty() || ip.size() > 15) {
        return false;
    }
    int dots = 0;
    for (wchar_t ch : ip) {
        if (ch == L'.') {
            ++dots;
        } else if (ch < L'0' || ch > L'9') {
            return false;
        }
    }
    return dots == 3;
}

// Some IPv4 databases only resolve to prefecture level. Enrich the missing
// district/county from an address lookup that carries "area" (e.g. 襄州区).
bool lookupIpDistrict(const std::wstring& ip, std::wstring& province, std::wstring& city, std::wstring& district)
{
    if (!isIpv4Literal(ip)) {
        return false;
    }
    std::string page;
    if (!httpGet(L"https://www.ip138.com/iplookup.asp?ip=" + ip + L"&action=2", page)) {
        return false;
    }
    const std::size_t resultPos = page.find("ip_result");
    if (resultPos == std::string::npos) {
        return false;
    }
    const std::string json = page.substr(resultPos);
    std::string provRaw, cityRaw, areaRaw;
    const bool hasArea = jsonString(json, "area", areaRaw);
    jsonString(json, "prov", provRaw);
    jsonString(json, "city", cityRaw);
    const std::wstring area = gbkToWide(areaRaw);
    if (hasArea && !area.empty()) {
        district = area;
    }
    if (province.empty()) {
        province = gbkToWide(provRaw);
    }
    if (city.empty()) {
        city = gbkToWide(cityRaw);
    }
    return !district.empty();
}

std::wstring airQualityText(double aqi)
{
    if (aqi <= 50.0) {
        return L"优";
    }
    if (aqi <= 100.0) {
        return L"良";
    }
    if (aqi <= 150.0) {
        return L"轻度污染";
    }
    if (aqi <= 200.0) {
        return L"中度污染";
    }
    if (aqi <= 300.0) {
        return L"重度污染";
    }
    return L"严重污染";
}

std::wstring currentClockText()
{
    const std::time_t now = std::time(nullptr);
    std::tm local{};
    localtime_s(&local, &now);
    wchar_t buffer[16] = {};
    swprintf_s(buffer, L"%02d:%02d", local.tm_hour, local.tm_min);
    return buffer;
}

bool fetchWeather(WeatherData& out)
{
    std::string ipBody;
    if (!httpGet(L"https://whois.pconline.com.cn/ipJson.jsp?json=true", ipBody)) {
        return false;
    }
    const std::wstring ipText = gbkToWide(ipBody);
    std::string proUtf8, cityUtf8, regionUtf8, ipUtf8;
    jsonString(ipBody, "pro", proUtf8);
    jsonString(ipBody, "city", cityUtf8);
    jsonString(ipBody, "region", regionUtf8);
    jsonString(ipBody, "ip", ipUtf8);
    const std::wstring ip = utf8ToWide(ipUtf8);
    std::wstring province = gbkToWide(proUtf8);
    std::wstring city = gbkToWide(cityUtf8);
    std::wstring region = gbkToWide(regionUtf8);
    (void)ipText;
    if (region.empty()) {
        std::wstring district;
        if (lookupIpDistrict(ip, province, city, district)) {
            region = district;
        }
    }
    std::wstring location = !region.empty() ? region : (!city.empty() ? city : province);
    if (location.empty()) {
        return false;
    }
    for (const wchar_t* suffix : { L"省", L"市" }) {
        const std::size_t length = wcslen(suffix);
        if (location.size() > length + 1 && location.compare(location.size() - length, length, suffix) == 0) {
            location.resize(location.size() - length);
            break;
        }
    }

    // Open-Meteo's geocoder accepts short place names; try the finest available
    // district/county first and fall back to city, then province.
    double latitude = 0.0;
    double longitude = 0.0;
    bool located = false;
    if (!region.empty()) {
        located = geocode(region, latitude, longitude);
    }
    if (!located && !city.empty()) {
        located = geocode(city, latitude, longitude);
    }
    if (!located && !province.empty()) {
        located = geocode(province, latitude, longitude);
    }
    if (!located) {
        return false;
    }

    wchar_t url[512] = {};
    swprintf_s(url,
               L"https://api.open-meteo.com/v1/forecast?latitude=%.4f&longitude=%.4f"
               L"&current=temperature_2m,relative_humidity_2m,apparent_temperature,weather_code,wind_speed_10m,"
               L"wind_direction_10m&daily=temperature_2m_max,temperature_2m_min&timezone=auto&forecast_days=1",
               latitude, longitude);
    std::string weatherBody;
    if (!httpGet(url, weatherBody)) {
        return false;
    }
    // Open-Meteo repeats unit strings before the "current" section, so locate the
    // current and daily objects explicitly before reading numeric fields.
    const std::size_t currentPos = weatherBody.find("\"current\":");
    const std::string currentText = currentPos == std::string::npos ? weatherBody : weatherBody.substr(currentPos);
    const std::size_t dailyPos = weatherBody.find("\"daily\":");
    const std::string dailyText = dailyPos == std::string::npos ? std::string() : weatherBody.substr(dailyPos);
    double temperature = 0.0;
    double humidity = 0.0;
    double apparent = 0.0;
    double windSpeed = 0.0;
    double windDirection = 0.0;
    double tempMax = 0.0;
    double tempMin = 0.0;
    if (!jsonNumber(currentText, "temperature_2m", temperature)) {
        return false;
    }
    jsonNumber(currentText, "relative_humidity_2m", humidity);
    jsonNumber(currentText, "apparent_temperature", apparent);
    jsonNumber(currentText, "wind_speed_10m", windSpeed);
    jsonNumber(currentText, "wind_direction_10m", windDirection);
    jsonNumber(dailyText, "temperature_2m_max", tempMax);
    jsonNumber(dailyText, "temperature_2m_min", tempMin);
    double codeValue = 2.0;
    jsonNumber(currentText, "weather_code", codeValue);

    out.available = true;
    out.offline = false;
    out.location = location;
    out.weatherCode = static_cast<int>(std::lround(codeValue));
    out.condition = conditionText(out.weatherCode);
    out.temperature = temperature;
    out.apparentTemperature = apparent;
    out.humidity = humidity;
    out.windSpeed = windSpeed;
    out.windDirection = windDirection;
    out.temperatureMax = tempMax;
    out.temperatureMin = tempMin;
    out.updatedAt = currentClockText();
    out.airQuality.clear();
    swprintf_s(url,
               L"https://air-quality-api.open-meteo.com/v1/air-quality?latitude=%.4f&longitude=%.4f"
               L"&current=us_aqi&timezone=auto",
               latitude, longitude);
    std::string airBody;
    if (httpGet(url, airBody)) {
        const std::size_t airCurrentPos = airBody.find("\"current\":");
        const std::string airCurrent = airCurrentPos == std::string::npos ? airBody : airBody.substr(airCurrentPos);
        double aqi = 0.0;
        if (jsonNumber(airCurrent, "us_aqi", aqi)) {
            out.airQuality = airQualityText(aqi);
        }
    }
    return true;
}

} // namespace

struct WeatherService::Impl {
    Callback callback;
    std::thread worker;
    std::mutex mutex;
    std::condition_variable condition;
    bool running = false;
    bool stopRequested = false;
    bool pending = false;
    WeatherData lastGood;

    void loop()
    {
        for (;;) {
            {
                std::unique_lock<std::mutex> lock(mutex);
                condition.wait(lock, [this] { return stopRequested || pending; });
                if (stopRequested) {
                    return;
                }
                pending = false;
            }
            WeatherData result;
            bool ok = false;
            try {
                ok = fetchWeather(result);
            } catch (...) {
                ok = false;
            }
            Callback cb;
            {
                std::lock_guard<std::mutex> lock(mutex);
                if (ok) {
                    lastGood = result;
                } else if (lastGood.available) {
                    result = lastGood;
                    result.offline = true;
                } else {
                    result = WeatherData{};
                    result.offline = true;
                }
                cb = callback;
                if (stopRequested) {
                    return;
                }
            }
            if (cb) {
                cb(result);
            }
        }
    }
};

WeatherService::WeatherService() : impl_(std::make_unique<Impl>()) {}

WeatherService::~WeatherService()
{
    stop();
}

void WeatherService::start(Callback callback)
{
    if (impl_->worker.joinable()) {
        return;
    }
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->callback = std::move(callback);
        impl_->running = true;
        impl_->stopRequested = false;
        impl_->pending = true;
    }
    impl_->worker = std::thread([this] { impl_->loop(); });
    impl_->condition.notify_all();
}

void WeatherService::refresh()
{
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        if (!impl_->running || impl_->stopRequested) {
            return;
        }
        impl_->pending = true;
    }
    impl_->condition.notify_all();
}

void WeatherService::stop()
{
    {
        std::lock_guard<std::mutex> lock(impl_->mutex);
        impl_->stopRequested = true;
        impl_->running = false;
    }
    impl_->condition.notify_all();
    if (impl_->worker.joinable()) {
        impl_->worker.join();
    }
    std::lock_guard<std::mutex> lock(impl_->mutex);
    impl_->callback = nullptr;
    impl_->pending = false;
}

} // namespace app