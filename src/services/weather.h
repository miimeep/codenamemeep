// services/Weather.qml: wttr.in's current conditions for the bar's weather
// group, its popup and the background weather widget. One `curl` child per
// fetch, run from the main loop on a timer (bar.weather.fetchInterval
// minutes) and only while something shows the weather; nothing is polled in
// between. The rice pipes curl into jq; the JSON is read here instead.
//
// enableGPS: the rice asks Qt Positioning (GeoClue) for coordinates and falls
// back to the city when there is no position source. There is no GeoClue
// client here, so the city is always used; an empty city lets wttr.in place
// the request by its IP address, which is what the rice ends up doing too
// without a position.
#pragma once

#include <chrono>
#include <functional>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <poll.h>

#include "bar/process.h"

namespace codenamemeep {

class SettingsStore;

struct WeatherData {
    bool valid = false;  // a fetch has succeeded
    std::string uv = "0";
    std::string humidity = "0%";
    std::string sunrise = "0.0";
    std::string sunset = "0.0";
    std::string windDir = "N";
    std::string wCode = "113";
    std::string city = "City";
    std::string wind;
    std::string precip;
    std::string visib;
    std::string press;
    std::string temp = "--°";
    std::string tempFeelsLike = "--°";
    std::string lastRefresh;
};

struct WeatherConfig {
    std::string city;  // bar.weather.city
    bool useUSCS = false;
    int fetchIntervalMinutes = 10;
    static WeatherConfig read(const SettingsStore& config);
    bool operator==(const WeatherConfig&) const = default;
};

// Weather.formatCityName: words joined with '+'; '/', '?', '#' and other
// characters that would change the URL are dropped.
std::string weatherCityPath(const std::string& city);
std::vector<std::string> weatherFetchArgv(const std::string& city);

// Weather.refineData over wttr.in's `format=j1` document. nullopt when it is
// not one (an error page, a cut-off download).
std::optional<WeatherData> parseWeatherJson(const std::string& text, bool useUSCS, const std::string& lastRefresh);

// Icons.getWeatherIcon: the Material Symbol for a wttr.in weather code
// ("cloud" for an unknown one).
std::string weatherSymbol(const std::string& code);

class WeatherService {
public:
    using Clock = std::chrono::steady_clock;
    // `refreshText`: DateTime.time + " • " + DateTime.date for lastRefresh.
    explicit WeatherService(std::function<std::string()> refreshText) : refreshText_(std::move(refreshText)) {}

    // `active`: something shows the weather. Starts fetching (at once the
    // first time, or when the city or the units change), or stops.
    void configure(const WeatherConfig& config, bool active, Clock::time_point now);
    // The bar's right click: fetch now.
    void refresh(Clock::time_point now);
    void tick(Clock::time_point now);
    int timeoutMs(Clock::time_point now) const;
    void appendPollFds(std::vector<pollfd>& fds) const;
    // True when data() changed.
    bool dispatch(const std::vector<pollfd>& fds, size_t& index);

    const WeatherData& data() const { return data_; }
    bool active() const { return active_; }
    bool fetching() const { return fetch_ && fetch_->running(); }

    static constexpr auto kRetry = std::chrono::seconds(60);  // after a failed fetch

private:
    void start(Clock::time_point now);

    std::function<std::string()> refreshText_;
    WeatherConfig config_;
    bool active_ = false;
    std::optional<Clock::time_point> due_;
    std::unique_ptr<ChildProcess> fetch_;
    WeatherData data_;
};

}  // namespace codenamemeep
