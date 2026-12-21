#include "services/todo.h"

#include <algorithm>
#include <fstream>
#include <iterator>
#include <system_error>

#include <nlohmann/json.hpp>

namespace codenamemeep {

void Todo::load() {
    std::ifstream in(file_);
    if (!in) {
        list_.clear();
        save();
        return;
    }
    const std::string text{std::istreambuf_iterator<char>(in), {}};
    const nlohmann::json j = nlohmann::json::parse(text, nullptr, false);
    if (!j.is_array()) return;  // JSON.parse throws: the list stays as it was
    std::vector<TodoItem> items;
    for (const auto& entry : j) {
        if (!entry.is_object()) continue;
        TodoItem item;
        if (auto it = entry.find("content"); it != entry.end() && it->is_string()) item.content = it->get<std::string>();
        if (auto it = entry.find("done"); it != entry.end() && it->is_boolean()) item.done = it->get<bool>();
        items.push_back(std::move(item));
    }
    list_ = std::move(items);
}

size_t Todo::remaining() const {
    return static_cast<size_t>(std::count_if(list_.begin(), list_.end(), [](const TodoItem& t) { return !t.done; }));
}

void Todo::addTask(const std::string& content) {
    list_.push_back({content, false});
    save();
}

void Todo::markDone(size_t index) {
    if (index >= list_.size()) return;
    list_[index].done = true;
    save();
}

void Todo::markUnfinished(size_t index) {
    if (index >= list_.size()) return;
    list_[index].done = false;
    save();
}

void Todo::deleteItem(size_t index) {
    if (index >= list_.size()) return;
    list_.erase(list_.begin() + static_cast<std::ptrdiff_t>(index));
    save();
}

void Todo::save() const {
    nlohmann::json j = nlohmann::json::array();
    for (const TodoItem& t : list_) j.push_back({{"content", t.content}, {"done", t.done}});
    std::error_code ec;
    std::filesystem::create_directories(file_.parent_path(), ec);
    const std::filesystem::path tmp = file_.string() + ".tmp";
    {
        std::ofstream out(tmp, std::ios::trunc);
        if (!out) return;
        out << j.dump();
    }
    std::filesystem::rename(tmp, file_, ec);
}

}  // namespace codenamemeep
