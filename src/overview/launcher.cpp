#include "overview/launcher.h"

#include "overlay/floatingimage.h"
#include "services/http.h"

#include <algorithm>
#include <cctype>
#include <fstream>
#include <regex>
#include <sstream>
#include <system_error>
#include <utility>

#include "foundation/store.h"
#include "overlay/fuzzysort.h"

namespace codenamemeep {
namespace {

namespace fs = std::filesystem;

constexpr size_t kMaxClipLines = 2000;  // cliphist keeps 750 by default
constexpr size_t kMaxEmojiBytes = 2 * 1024 * 1024;
constexpr size_t kMaxUserActions = 128;

bool startsWith(const std::string& s, const std::string& p) {
    return !p.empty() && s.compare(0, p.size(), p) == 0;
}

std::vector<std::string> stringList(const SettingsStore& config, std::string_view key) {
    std::vector<std::string> out;
    if (const json* v = config.find(key); v && v->is_array()) {
        for (const json& item : *v) {
            if (item.is_string()) out.push_back(item.get<std::string>());
        }
    }
    return out;
}

// `str.replace(/^\s*\S+\s+/, "")`
std::string dropFirstWord(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    const size_t wordStart = i;
    while (i < s.size() && !std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    if (i == wordStart || i >= s.size()) return s;  // needs \s+ after the word
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    return s.substr(i);
}

// `entry.match(/^\s*(\S+)/)?.[1] || ""`
std::string firstWord(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && std::isspace(static_cast<unsigned char>(s[i]))) ++i;
    size_t j = i;
    while (j < s.size() && !std::isspace(static_cast<unsigned char>(s[j]))) ++j;
    return s.substr(i, j - i);
}

bool containsAny(const std::string& s, const std::vector<std::string>& subs) {
    for (const std::string& sub : subs) {
        if (s.find(sub) != std::string::npos) return true;
    }
    return false;
}

std::string lowerAscii(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

std::string joinArgs(const std::vector<std::string>& v) {
    std::string out;
    for (size_t i = 0; i < v.size(); ++i) {
        if (i) out += ' ';
        out += v[i];
    }
    return out;
}

// `cleanCliphistEntry`: str.replace(/^\d+\t/, "")
std::string cleanCliphistEntry(const std::string& s) {
    size_t i = 0;
    while (i < s.size() && std::isdigit(static_cast<unsigned char>(s[i]))) ++i;
    if (i > 0 && i < s.size() && s[i] == '\t') return s.substr(i + 1);
    return s;
}

}  // namespace

std::string cleanPrefix(const std::string& s, const std::string& prefix) {
    return startsWith(s, prefix) ? s.substr(prefix.size()) : s;
}

std::string cleanOnePrefix(const std::string& s, const std::vector<std::string>& prefixes) {
    for (const std::string& p : prefixes) {
        if (startsWith(s, p)) return s.substr(p.size());
    }
    return s;
}

std::vector<bool> highlightedBytes(const std::string& content, const std::string& query) {
    std::vector<bool> out(content.size(), false);
    if (query.empty() || content == query) return out;
    const std::string c = lowerAscii(content);
    const std::string q = lowerAscii(query);
    size_t qi = 0;
    for (size_t i = 0; i < c.size() && qi < q.size(); ++i) {
        if (c[i] == q[qi]) {
            out[i] = true;
            ++qi;
        }
    }
    return out;
}

bool cliphistEntryIsImage(const std::string& entry) {
    static const std::regex re(R"(^\d+\t\[\[.*binary data.*\d+x\d+.*\]\]$)");
    return std::regex_match(entry, re);
}


LauncherConfig LauncherConfig::read(const SettingsStore& config) {
    LauncherConfig c;
    LauncherPrefixes& p = c.prefix;
    p.action = config.getString("search.prefix.action", p.action);
    p.app = config.getString("search.prefix.app", p.app);
    p.clipboard = config.getString("search.prefix.clipboard", p.clipboard);
    p.emojis = config.getString("search.prefix.emojis", p.emojis);
    p.math = config.getString("search.prefix.math", p.math);
    p.shellCommand = config.getString("search.prefix.shellCommand", p.shellCommand);
    p.webSearch = config.getString("search.prefix.webSearch", p.webSearch);
    p.showDefaultActionsWithoutPrefix =
        config.getBool("search.prefix.showDefaultActionsWithoutPrefix", p.showDefaultActionsWithoutPrefix);
    c.nonAppResultDelay = config.getInt("search.nonAppResultDelay", c.nonAppResultDelay);
    c.engineBaseUrl = config.getString("search.engineBaseUrl", c.engineBaseUrl);
    if (config.find("search.excludedSites")) c.excludedSites = stringList(config, "search.excludedSites");
    c.terminal = config.getString("apps.terminal", c.terminal);
    c.clipboardWorkSafety = config.getBool("workSafety.enable.clipboard", false);
    c.networkNameKeywords = stringList(config, "workSafety.triggerCondition.networkNameKeywords");
    c.linkKeywords = stringList(config, "workSafety.triggerCondition.linkKeywords");
    return c;
}

LauncherSearch::LauncherSearch(LauncherConfig config, LauncherEnv env)
    : config_(std::move(config)), env_(std::move(env)) {}

void LauncherSearch::setQuery(const std::string& query, Clock::time_point now) {
    if (query == query_) return;
    query_ = query;
    queuePackages(now);
    rebuild(now);
}

void LauncherSearch::loadApps() {
    if (apps_) return;
    apps_ = loadDesktopApps(env_.dataDirs, env_.locale);
    appTargets_.clear();
    appTargets_.reserve(apps_->size());
    for (const DesktopApp& a : *apps_) appTargets_.push_back(a.name + " ");
}

void LauncherSearch::loadEmojis() {
    if (emojis_) return;
    emojis_.emplace();
    std::error_code ec;
    if (fs::file_size(env_.emojiScript, ec) > kMaxEmojiBytes || ec) return;
    std::ifstream in(env_.emojiScript);
    std::string line;
    bool data = false;
    while (std::getline(in, line)) {
        if (!data) {
            data = line == "### DATA ###";
            continue;
        }
        // line.trim() !== "", then trimmed
        size_t a = 0;
        size_t b = line.size();
        while (a < b && std::isspace(static_cast<unsigned char>(line[a]))) ++a;
        while (b > a && std::isspace(static_cast<unsigned char>(line[b - 1]))) --b;
        if (a < b) emojis_->push_back(line.substr(a, b - a));
    }
}

void LauncherSearch::refreshClipboard() {
    if (clipList_) return;
    clipList_ = std::make_unique<ChildProcess>();
    if (!clipList_->start({"cliphist", "list"}, true)) clipList_.reset();
}

std::vector<LauncherSearch::Action> LauncherSearch::actions() {
    const std::string switchwall = (env_.shellDir / "scripts/colors/switchwall.sh").string();
    std::vector<Action> list;
    list.push_back({"accentcolor", [this, switchwall](const std::string& args) {
                        std::vector<std::string> argv{switchwall, "--noswitch", "--color"};
                        if (!args.empty()) argv.push_back(args);
                        env_.spawn(argv, {});
                    }});
    list.push_back({"dark", [this, switchwall](const std::string&) {
                        env_.spawn({switchwall, "--mode", "dark", "--noswitch"}, {});
                    }});
    list.push_back({"konachanwallpaper", [this](const std::string&) {
                        env_.spawn({(env_.shellDir / "scripts/colors/random/random_konachan_wall.sh").string()}, {});
                    }});
    list.push_back({"light", [this, switchwall](const std::string&) {
                        env_.spawn({switchwall, "--mode", "light", "--noswitch"}, {});
                    }});
    list.push_back({"superpaste", [this](const std::string& args) {
                        static const std::regex re(R"(^(\d+)(i)?)");
                        std::string trimmed = args;
                        trimmed.erase(0, trimmed.find_first_not_of(" \t\n"));
                        while (!trimmed.empty() && std::isspace(static_cast<unsigned char>(trimmed.back()))) {
                            trimmed.pop_back();
                        }
                        std::smatch m;
                        if (!std::regex_search(trimmed, m, re)) {
                            const std::string& a = config_.prefix.action;
                            env_.spawn({"notify-send", "Superpaste",
                                        "Usage: <tt>" + a + "superpaste NUM_OF_ENTRIES[i]</tt>\nSupply <tt>i</tt> when you want images\nExamples:\n<tt>" + a +
                                            "superpaste 4i</tt> for the last 4 images\n<tt>" + a +
                                            "superpaste 7</tt> for the last 7 entries",
                                        "-a", "Shell"},
                                       {});
                            return;
                        }
                        superpaste(std::stoi(m[1].str()), m[2].matched);
                    }});
    list.push_back({"todo", [this](const std::string& args) { env_.addTodo(args); }});
    list.push_back({"wallpaper", [this](const std::string&) {
                        env_.dispatch("hl.dsp.global(\"quickshell:wallpaperSelectorToggle\")");
                    }});
    list.push_back({"wipeclipboard", [this](const std::string&) { cliphistWipe(); }});
    // ~/.config/illogical-impulse/actions/, by name (FolderListModel: files only, no hidden ones).
    std::error_code ec;
    std::vector<fs::path> files;
    for (const auto& e : fs::directory_iterator(env_.userActions, ec)) {
        if (files.size() >= kMaxUserActions) break;
        const std::string name = e.path().filename().string();
        if (name.empty() || name[0] == '.' || !e.is_regular_file(ec)) continue;
        files.push_back(e.path());
    }
    std::sort(files.begin(), files.end());
    for (const fs::path& f : files) {
        std::string name = f.filename().string();
        if (const size_t dot = name.rfind('.'); dot != std::string::npos && dot > 0) name.resize(dot);
        const std::string path = f.string();
        list.push_back({name, [this, path](const std::string& args) {
                            std::vector<std::string> argv{path};
                            if (!args.empty()) {
                                size_t start = 0;
                                while (true) {  // args.split(" ")
                                    const size_t sp = args.find(' ', start);
                                    argv.push_back(args.substr(start, sp == std::string::npos ? std::string::npos : sp - start));
                                    if (sp == std::string::npos) break;
                                    start = sp + 1;
                                }
                            }
                            env_.spawn(argv, {});
                        }});
    }
    return list;
}

std::vector<LauncherResult> LauncherSearch::appResults(const std::string& search) {
    loadApps();
    std::vector<int> order;
    if (search.empty()) {
        order.resize(apps_->size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    } else {
        order = fuzzyGo(search, appTargets_);
    }
    std::vector<LauncherResult> out;
    out.reserve(order.size());
    const std::string terminal = config_.terminal;
    for (int index : order) {
        const DesktopApp& app = (*apps_)[static_cast<size_t>(index)];
        LauncherResult r;
        r.id = app.id;
        r.type = "App";
        r.name = app.name;
        r.iconName = app.icon;
        r.iconType = ResultIcon::System;
        r.verb = "Open";
        const auto run = [this, terminal](const std::vector<std::string>& command, bool inTerminal,
                                          const std::string& cwd) {
            if (!inTerminal) {
                env_.spawn(command, cwd);
            } else {
                env_.spawn({"bash", "-c", terminal + " -e '" + shellSingleQuoteEscape(joinArgs(command)) + "'"}, {});
            }
        };
        r.execute = [run, command = app.command, terminalApp = app.runInTerminal, cwd = app.workingDirectory] {
            run(command, terminalApp, cwd);
        };
        for (const DesktopAction& action : app.actions) {
            LauncherResult a;
            a.name = action.name;
            a.iconName = action.icon;
            a.iconType = ResultIcon::System;
            // DesktopAction has no Terminal key in Quickshell: its runInTerminal is false.
            a.execute = [run, command = action.command] { run(command, false, {}); };
            r.actions.push_back(std::move(a));
        }
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<LauncherResult> LauncherSearch::clipboardResults(const std::string& search) {
    std::vector<LauncherResult> out;
    if (!clips_) {
        refreshClipboard();
        return out;
    }
    std::vector<int> order;
    const bool blank = search.find_first_not_of(" \t\n\r") == std::string::npos;
    if (blank) {
        order.resize(clips_->size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    } else {
        order = fuzzyGo(search, clipTargets_);
    }
    std::vector<std::string> matched;
    matched.reserve(order.size());
    for (int i : order) matched.push_back((*clips_)[static_cast<size_t>(i)]);
    bool safety = false;
    if (config_.clipboardWorkSafety && env_.networkName) {
        safety = containsAny(lowerAscii(env_.networkName()), config_.networkNameKeywords);
    }
    const auto unsafe = [this](const std::string* e) {
        return e && containsAny(lowerAscii(*e), config_.linkKeywords);
    };
    for (size_t i = 0; i < matched.size(); ++i) {
        const std::string& entry = matched[i];
        LauncherResult r;
        r.rawValue = entry;
        r.name = cleanCliphistEntry(entry);
        r.type = "#" + firstWord(entry);
        const bool mightBlur = cliphistEntryIsImage(entry) && safety;
        r.blurImage = mightBlur && (unsafe(i > 0 ? &matched[i - 1] : nullptr) ||
                                    unsafe(i + 1 < matched.size() ? &matched[i + 1] : nullptr));
        r.execute = [this, entry] { cliphistCopy(entry); };
        LauncherResult copy;
        copy.name = "Copy";
        copy.iconName = "content_copy";
        copy.iconType = ResultIcon::Material;
        copy.execute = r.execute;
        LauncherResult del;
        del.name = "Delete";
        del.iconName = "delete";
        del.iconType = ResultIcon::Material;
        del.execute = [this, entry] { cliphistDelete(entry); };
        r.actions.push_back(std::move(copy));
        r.actions.push_back(std::move(del));
        out.push_back(std::move(r));
    }
    return out;
}

std::vector<LauncherResult> LauncherSearch::emojiResults(const std::string& search) {
    loadEmojis();
    std::vector<int> order;
    if (search.empty()) {
        order.resize(emojis_->size());
        for (size_t i = 0; i < order.size(); ++i) order[i] = static_cast<int>(i);
    } else {
        order = fuzzyGo(search, *emojis_);
    }
    std::vector<LauncherResult> out;
    out.reserve(order.size());
    for (int i : order) {
        const std::string& entry = (*emojis_)[static_cast<size_t>(i)];
        LauncherResult r;
        r.rawValue = entry;
        r.name = dropFirstWord(entry);
        r.iconName = firstWord(entry);
        r.iconType = ResultIcon::Text;
        r.verb = "Copy";
        r.type = "Emoji";
        r.execute = [this, emoji = r.iconName] { env_.setClipboard(emoji); };
        out.push_back(std::move(r));
    }
    return out;
}

void LauncherSearch::rebuild(Clock::time_point now) {
    ++generation_;
    results_.clear();
    const LauncherPrefixes& p = config_.prefix;
    const std::string& q = query_;
    if (q.empty()) return;
    if (startsWith(q, kInstallPrefix)) {
        mathDue_.reset();
        results_ = packageResults();
        return;
    }
    if (startsWith(q, p.clipboard)) {
        results_ = clipboardResults(cleanPrefix(q, p.clipboard));
        return;
    }
    if (startsWith(q, p.emojis)) {
        results_ = emojiResults(cleanPrefix(q, p.emojis));
        return;
    }
    mathDue_ = now + std::chrono::milliseconds(std::max(0, config_.nonAppResultDelay));

    LauncherResult math;
    math.name = mathResult_;
    math.verb = "Copy";
    math.type = "Math result";
    math.monospace = true;
    math.iconName = "calculate";
    math.iconType = ResultIcon::Material;
    math.execute = [this, value = mathResult_] { env_.setClipboard(value); };

    std::vector<LauncherResult> apps = appResults(cleanPrefix(q, p.app));

    std::string commandName = cleanPrefix(q, p.shellCommand);
    if (const size_t at = commandName.find("file://"); at != std::string::npos) commandName.erase(at, 7);
    LauncherResult command;
    command.name = commandName;
    command.verb = "Run";
    command.type = "Command";
    command.monospace = true;
    command.iconName = "terminal";
    command.iconType = ResultIcon::Material;
    command.execute = [this, query = q] {
        std::string cleaned = query;
        if (const size_t at = cleaned.find("file://"); at != std::string::npos) cleaned.erase(at, 7);
        cleaned = cleanPrefix(cleaned, config_.prefix.shellCommand);
        if (startsWith(cleaned, config_.prefix.shellCommand)) cleaned = cleaned.substr(config_.prefix.shellCommand.size());
        const bool sudo = query.rfind("sudo", 0) == 0;
        env_.spawn({"bash", "-c", sudo ? config_.terminal + " fish -C '" + cleaned + "'" : cleaned}, {});
    };

    LauncherResult web;
    web.name = cleanPrefix(q, p.webSearch);
    web.verb = "Search";
    web.type = "Web search";
    web.iconName = "travel_explore";
    web.iconType = ResultIcon::Material;
    web.execute = [this, query = web.name] {
        std::string url = config_.engineBaseUrl + query;
        for (const std::string& site : config_.excludedSites) url += " -site:" + site;
        env_.openUrl(tolerantUrl(url));
    };

    std::vector<LauncherResult> launcherActions;
    for (Action& action : actions()) {
        const std::string actionString = p.action + action.name;
        const bool matches = actionString.rfind(q, 0) == 0 || q.rfind(actionString, 0) == 0;
        if (!matches) continue;
        LauncherResult r;
        r.name = q.rfind(actionString, 0) == 0 ? q : actionString;
        r.verb = "Run";
        r.type = "Action";
        r.iconName = "settings_suggest";
        r.iconType = ResultIcon::Material;
        // root.query.split(" ").slice(1).join(" ")
        const size_t sp = q.find(' ');
        const std::string args = sp == std::string::npos ? std::string() : q.substr(sp + 1);
        r.execute = [fn = std::move(action.execute), args] { fn(args); };
        launcherActions.push_back(std::move(r));
    }

    const bool startsWithNumber = std::isdigit(static_cast<unsigned char>(q[0])) != 0;
    const bool mathPrefix = startsWith(q, p.math);
    const bool shellPrefix = startsWith(q, p.shellCommand);
    const bool webPrefix = startsWith(q, p.webSearch);
    if (startsWithNumber || mathPrefix) results_.push_back(math);
    else if (shellPrefix) results_.push_back(command);
    else if (webPrefix) results_.push_back(web);
    for (auto& r : apps) results_.push_back(std::move(r));
    for (auto& r : launcherActions) results_.push_back(std::move(r));
    if (p.showDefaultActionsWithoutPrefix) {
        if (!shellPrefix) results_.push_back(command);
        if (!startsWithNumber && !mathPrefix) results_.push_back(math);
        if (!webPrefix) results_.push_back(web);
    }
}

void LauncherSearch::runMath() {
    std::string expr = query_;
    if (startsWith(expr, config_.prefix.math)) expr = expr.substr(config_.prefix.math.size());
    if (math_) math_->terminate();  // mathProc.running = false
    auto proc = std::make_unique<ChildProcess>();
    mathBuffer_.clear();
    proc->onOutput = [this](std::string_view data) {
        mathBuffer_.append(data);
        if (mathBuffer_.size() > 64 * 1024) mathBuffer_.erase(0, mathBuffer_.size() - 64 * 1024);
    };
    if (proc->start({"qalc", "-t", expr}, true)) math_ = std::move(proc);
}

std::string LauncherSearch::installTerm() const {
    if (!startsWith(query_, kInstallPrefix)) return {};
    const size_t from = query_.find_first_not_of(' ', std::string(kInstallPrefix).size());
    if (from == std::string::npos) return {};
    return query_.substr(from, query_.find_last_not_of(' ') - from + 1);
}

void LauncherSearch::queuePackages(Clock::time_point now) {
    if (installTerm().empty()) {  // nothing to list, and nothing old to show later
        packagesDue_.reset();
        packages_.clear();
        foundTerm_.clear();
        return;
    }
    packagesDue_ = now + std::chrono::milliseconds(kPackageDebounceMs);
}

void LauncherSearch::searchPackages() {
    const std::string term = installTerm();
    if (term.empty() || packageSearch_ || term == foundTerm_) return;  // dispatch() asks again
    if (!system_ && env_.packageSystem) system_ = env_.packageSystem();
    if (!system_ || system_->family.empty()) return;
    auto proc = std::make_unique<ChildProcess>();
    searchedTerm_ = term;
    if (proc->start({"bash", env_.packageScript.string(), system_->family,
                     system_->helper.empty() ? "-" : system_->helper, term},
                    true)) {
        packageSearch_ = std::move(proc);
    }
}

std::vector<LauncherResult> LauncherSearch::packageResults() {
    std::vector<LauncherResult> out;
    if (installTerm().empty()) return out;
    if (!system_ && env_.packageSystem) system_ = env_.packageSystem();
    const auto note = [&out](const std::string& text) {
        LauncherResult r;
        r.name = text;
        r.type = "Install";
        r.iconName = "info";
        r.iconType = ResultIcon::Material;
        r.execute = [] {};
        out.push_back(std::move(r));
    };
    if (!system_ || system_->family.empty()) {
        note("Installing packages is supported on Arch and Gentoo");
        return out;
    }
    if (foundTerm_.empty()) {
        note("Searching\u2026");
    } else if (packageExit_ == 3) {
        note("fzf is not installed");
    } else if (packages_.empty()) {
        note(packageExit_ == 0 ? "No packages found" : "The package list could not be read");
    }
    for (const Package& package : packages_) {
        LauncherResult r;
        r.id = package.repo + "/" + package.name;
        r.name = package.name;
        r.type = package.installed ? package.repo + " \u00b7 installed" : package.repo;
        r.verb = "Install";
        r.iconName = "download";
        r.iconType = ResultIcon::Material;
        r.monospace = true;
        r.execute = [this, command = installCommand(*system_, package)] {
            if (!command.empty()) env_.spawn(terminalCommand(config_.terminal, command), {});
        };
        out.push_back(std::move(r));
    }
    return out;
}

void LauncherSearch::tick(Clock::time_point now) {
    if (packagesDue_ && now >= *packagesDue_) {
        packagesDue_.reset();
        searchPackages();
    }
    if (mathDue_ && now >= *mathDue_) {
        mathDue_.reset();
        runMath();
    }
}

int LauncherSearch::timeoutMs(Clock::time_point now) const {
    std::optional<Clock::time_point> due = mathDue_;
    if (packagesDue_ && (!due || *packagesDue_ < *due)) due = packagesDue_;
    if (!due) return -1;
    return static_cast<int>(
        std::max<long long>(0, std::chrono::duration_cast<std::chrono::milliseconds>(*due - now).count()));
}

void LauncherSearch::appendPollFds(std::vector<pollfd>& fds) const {
    // Which children have slots this round: dispatch() may start new ones.
    polled_ = 0;
    unsigned bit = 1;
    for (const auto* p : {&math_, &clipList_, &clipEdit_, &packageSearch_}) {
        if (*p) {
            (*p)->appendPollFds(fds);
            polled_ |= bit;
        }
        bit <<= 1;
    }
    thumbs_.appendPollFds(fds);
}

void LauncherSearch::dispatch(const std::vector<pollfd>& fds, size_t& index, Clock::time_point now) {
    const unsigned polled = std::exchange(polled_, 0);
    if ((polled & 1) && math_ && math_->dispatch(fds, index)) {
        // SplitParser.onRead per line: the last line is the result.
        std::string last;
        std::istringstream lines(mathBuffer_);
        for (std::string line; std::getline(lines, line);) last = line;
        const bool changed = !mathBuffer_.empty() && last != mathResult_;
        if (!mathBuffer_.empty()) mathResult_ = last;
        math_.reset();
        if (changed) rebuild(now);
    }
    if ((polled & 2) && clipList_ && clipList_->dispatch(fds, index)) {
        const bool ok = clipList_->exitCode() == 0;
        const std::string out = clipList_->takeOutput();
        clipList_.reset();
        if (ok) {
            clips_.emplace();
            clipTargets_.clear();
            std::istringstream lines(out);
            for (std::string line; std::getline(lines, line) && clips_->size() < kMaxClipLines;) {
                clipTargets_.push_back(dropFirstWord(line));
                clips_->push_back(std::move(line));
            }
        } else if (!clips_) {
            clips_.emplace();
        }
        rebuild(now);
    }
    if ((polled & 4) && clipEdit_ && clipEdit_->dispatch(fds, index)) {
        clipEdit_.reset();
        refreshClipboard();
    }
    if ((polled & 8) && packageSearch_ && packageSearch_->dispatch(fds, index)) {
        packageExit_ = packageSearch_->exitCode();
        const std::string out = packageSearch_->takeOutput();
        packageSearch_.reset();
        if (!installTerm().empty()) {
            foundTerm_ = searchedTerm_;
            packages_ = parsePackages(out);
            rebuild(now);
            if (installTerm() != foundTerm_ && !packagesDue_) searchPackages();
        }
    }
    if (thumbs_.dispatch(fds, index)) ++thumbGeneration_;
}

void LauncherSearch::cliphistCopy(const std::string& entry) {
    // An image is offered as what it is, not as wl-copy would guess.
    ClipImage image;
    std::string copy = "wl-copy";
    if (parseClipImage(entry, image) && (image.format == "png" || image.format == "jpeg" || image.format == "gif" ||
                                         image.format == "bmp" || image.format == "webp" || image.format == "tiff")) {
        copy += " --type image/" + image.format;
    }
    env_.spawn({"bash", "-c", "printf '%s\\n' '" + shellSingleQuoteEscape(entry) + "' | cliphist decode | " + copy}, {});
}

void LauncherSearch::cliphistDelete(const std::string& entry) {
    if (clipEdit_) return;
    clipEdit_ = std::make_unique<ChildProcess>();
    if (!clipEdit_->start({"bash", "-c", "echo '" + shellSingleQuoteEscape(entry) + "' | cliphist delete"})) {
        clipEdit_.reset();
    }
}

void LauncherSearch::cliphistWipe() {
    if (clipEdit_) return;
    clipEdit_ = std::make_unique<ChildProcess>();
    if (!clipEdit_->start({"cliphist", "wipe"})) clipEdit_.reset();
}

void LauncherSearch::superpaste(int count, bool images) {
    if (!clips_) return;  // Cliphist.entries: nothing read yet
    std::vector<std::string> picked;
    for (const std::string& e : *clips_) {
        if (static_cast<int>(picked.size()) >= count) break;
        if (!images || cliphistEntryIsImage(e)) picked.push_back(e);
    }
    std::reverse(picked.begin(), picked.end());
    const std::string paste = "ydotool key -d 1 29:1 47:1 47:0 29:0";
    std::string script;
    for (size_t i = 0; i < picked.size(); ++i) {
        if (i) script += " && sleep 0.05 && ";
        script += "printf '%s\\n' '" + shellSingleQuoteEscape(picked[i]) + "' | cliphist decode | wl-copy && sleep 0.05 && " + paste;
    }
    env_.spawn({"bash", "-c", script}, {});
}

}  // namespace codenamemeep
