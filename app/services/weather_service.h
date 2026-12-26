#pragma once

#include <functional>
#include <memory>
#include <string>

namespace app {

// Current weather resolved from the machine's public IP location down to the
// finest district/county offered by the location service, with parent fallback.
struct WeatherData {
    bool available = false;
    bool offline = false;
    std::wstring location;
    std::wstring condition;
    std::wstring airQuality;
    int weatherCode = -1;
    double temperature = 0.0;
    double apparentTemperature = 0.0;
    double humidity = 0.0;
    double windSpeed = 0.0;
    double windDirection = 0.0;
    double temperatureMax = 0.0;
    double temperatureMin = 0.0;
    std::wstring updatedAt;
};

// Runs network requests on a worker thread; callbacks are invoked from that
// worker thread, so UI callers must marshal back to their window thread.
class WeatherService {
public:
    using Callback = std::function<void(const WeatherData&)>;

    WeatherService();
    ~WeatherService();
    WeatherService(const WeatherService&) = delete;
    WeatherService& operator=(const WeatherService&) = delete;

    void start(Callback callback);
    void refresh();
    void stop();

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace app