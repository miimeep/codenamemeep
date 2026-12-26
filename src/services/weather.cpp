#include "services/weather.h"

#include <algorithm>
#include <cctype>
#include <map>

#include <nlohmann/json.hpp>

#include "foundation/store.h"

namespace codenamemeep {

using json = nlohmann::json;

WeatherConfig WeatherConfig::read(const SettingsStore& config) {
    WeatherConfig c;
    c.city = config.getString("bar.weather.city", "");
    c.useUSCS = config.getBool("bar.weather.useUSCS", false);
    c.fetchIntervalMinutes = std::clamp(config.getInt("bar.weather.fetchInterval", 10), 1, 24 * 60);
    return c;
}

std::string weatherCityPath(const std::string& city) {
    std::string out;
    bool space = false;
    for (unsigned char c : city) {
        if (std::isspace(c)) {
            space = !out.empty();
            continue;
        }
        // Letters (any UTF-8 byte), digits and a few safe marks; nothing that
        // would end the path or start a query.
        const bool keep = c >= 0x80 || std::isalnum(c) || c == '-' || c == '.' || c == ',' || c == '_' || c == '~'
                       || c == '@';
        if (!keep) continue;
        if (space) out += '+';
        space = false;
        out += static_cast<char>(c);
    }
    return out.substr(0, 128);
}

std::vector<std::string> weatherFetchArgv(const std::string& city) {
    return {"curl", "-sf", "--proto", "=http,https", "--proto-redir", "=http,https",
            "--max-time", "20", "--max-filesize", "2000000",
            "https://wttr.in/" + weatherCityPath(city) + "?format=j1"};
}

namespace {

// data?.current?.key || fallback, as text.
std::string field(const json& object, const char* key, const std::string& fallback) {
    if (!object.is_object()) return fallback;
    const auto it = object.find(key);
    if (it == object.end()) return fallback;
    if (it->is_string()) {
        const std::string s = it->get<std::string>();
        return s.empty() ? fallback : s;
    }
    if (it->is_number()) return it->dump();
    return fallback;
}

const json& firstOf(const json& object, const char* key) {
    static const json kNull;
    if (!object.is_object()) return kNull;
    const auto it = object.find(key);
    if (it == object.end() || !it->is_array() || it->empty()) return kNull;
    return (*it)[0];
}

}  // namespace

std::optional<WeatherData> parseWeatherJson(const std::string& text, bool useUSCS, const std::string& lastRefresh) {
    const json root = json::parse(text, nullptr, false);
    if (!root.is_object() || !root.contains("current_condition")) return std::nullopt;
    const json& current = firstOf(root, "current_condition");
    const json& area = firstOf(root, "nearest_area");
    const json& astronomy = firstOf(firstOf(root, "weather"), "astronomy");
    if (!current.is_object()) return std::nullopt;

    WeatherData d;
    d.valid = true;
    d.uv = field(current, "uvIndex", "0");
    d.humidity = field(current, "humidity", "0") + "%";
    d.sunrise = field(astronomy, "sunrise", "0.0");
    d.sunset = field(astronomy, "sunset", "0.0");
    d.windDir = field(current, "winddir16Point", "N");
    d.wCode = field(current, "weatherCode", "113");
    d.city = field(firstOf(area, "areaName"), "value", "City");
    if (useUSCS) {
        d.wind = field(current, "windspeedMiles", "0") + " mph";
        d.precip = field(current, "precipInches", "0") + " in";
        d.visib = field(current, "visibilityMiles", "0") + " m";
        d.press = field(current, "pressureInches", "0") + " psi";
        d.temp = field(current, "temp_F", "0") + "°F";
        d.tempFeelsLike = field(current, "FeelsLikeF", "0") + "°F";
    } else {
        d.wind = field(current, "windspeedKmph", "0") + " km/h";
        d.precip = field(current, "precipMM", "0") + " mm";
        d.visib = field(current, "visibility", "0") + " km";
        d.press = field(current, "pressure", "0") + " hPa";
        d.temp = field(current, "temp_C", "0") + "°C";
        d.tempFeelsLike = field(current, "FeelsLikeC", "0") + "°C";
    }
    d.lastRefresh = lastRefresh;
    return d;
}

std::string weatherSymbol(const std::string& code) {
    static const std::map<std::string, const char*> kMap = {
        {"113", "clear_day"},      {"116", "partly_cloudy_day"}, {"119", "cloud"},          {"122", "cloud"},
        {"143", "foggy"},          {"176", "rainy"},             {"179", "rainy"},          {"182", "rainy"},
        {"185", "rainy"},          {"200", "thunderstorm"},      {"227", "cloudy_snowing"}, {"230", "snowing_heavy"},
        {"248", "foggy"},          {"260", "foggy"},             {"263", "rainy"},          {"266", "rainy"},
        {"281", "rainy"},          {"284", "rainy"},             {"293", "rainy"},          {"296", "rainy"},
        {"299", "rainy"},          {"302", "weather_hail"},      {"305", "rainy"},          {"308", "weather_hail"},
        {"311", "rainy"},          {"314", "rainy"},             {"317", "rainy"},          {"320", "cloudy_snowing"},
        {"323", "cloudy_snowing"}, {"326", "cloudy_snowing"},    {"329", "snowing_heavy"},  {"332", "snowing_heavy"},
        {"335", "snowing"},        {"338", "snowing_heavy"},     {"350", "rainy"},          {"353", "rainy"},
        {"356", "rainy"},          {"359", "weather_hail"},      {"362", "rainy"},          {"365", "rainy"},
        {"368", "cloudy_snowing"}, {"371", "snowing"},           {"374", "rainy"},          {"377", "rainy"},
        {"386", "thunderstorm"},   {"389", "thunderstorm"},      {"392", "thunderstorm"},   {"395", "snowing"},
    };
    const auto it = kMap.find(code);
    return it == kMap.end() ? "cloud" : it->second;
}

void WeatherService::configure(const WeatherConfig& config, bool active, Clock::time_point now) {
    const bool changed = !(config == config_);
    const bool locationChanged = config.city != config_.city || config.useUSCS != config_.useUSCS;
    config_ = config;
    if (!active) {
        active_ = false;
        due_.reset();
        fetch_.reset();  // terminates a running curl
        return;
    }
    if (!active_) {
        active_ = true;
        // triggeredOnStart, unless the last data is still fresh.
        if (!data_.valid || !due_) due_ = now;
        return;
    }
    if (locationChanged) {  // onCityChanged / onUseUSCSChanged: getData()
        fetch_.reset();
        due_ = now;
    } else if (changed && due_) {
        due_ = std::min(*due_, now + std::chrono::minutes(config_.fetchIntervalMinutes));
    }
}

void WeatherService::refresh(Clock::time_point now) {
    if (!active_) return;
    fetch_.reset();
    due_ = now;
}

void WeatherService::start(Clock::time_point now) {
    fetch_ = std::make_unique<ChildProcess>();
    if (!fetch_->start(weatherFetchArgv(config_.city), true)) {
        fetch_.reset();
        due_ = now + kRetry;
        return;
    }
    due_.reset();
}

void WeatherService::tick(Clock::time_point now) {
    if (!active_ || fetching() || !due_ || now < *due_) return;
    start(now);
}

int WeatherService::timeoutMs(Clock::time_point now) const {
    if (!active_ || fetching() || !due_) return -1;
    if (*due_ <= now) return 0;
    return static_cast<int>(std::chrono::duration_cast<std::chrono::milliseconds>(*due_ - now).count()) + 1;
}

void WeatherService::appendPollFds(std::vector<pollfd>& fds) const {
    if (fetch_ && fetch_->running()) fetch_->appendPollFds(fds);
}

bool WeatherService::dispatch(const std::vector<pollfd>& fds, size_t& index) {
    if (!fetch_ || !fetch_->running()) return false;
    if (!fetch_->dispatch(fds, index)) return false;
    const Clock::time_point now = Clock::now();
    const std::string output = fetch_->takeOutput();
    const int code = fetch_->exitCode();
    fetch_.reset();
    std::optional<WeatherData> data;
    if (code == 0) data = parseWeatherJson(output, config_.useUSCS, refreshText_ ? refreshText_() : std::string());
    if (!data) {
        due_ = now + kRetry;
        return false;
    }
    data_ = std::move(*data);
    due_ = now + std::chrono::minutes(config_.fetchIntervalMinutes);
    return true;
}

}  // namespace codenamemeep
