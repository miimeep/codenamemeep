// services/Todo.qml: the to-do list in Directories.state/user/todo.json, a
// JSON array of {"content", "done"}. Read when something shows it, written
// (compact, as JSON.stringify) after each change.
#pragma once

#include <filesystem>
#include <string>
#include <vector>

namespace codenamemeep {

struct TodoItem {
    std::string content;
    bool done = false;
};

class Todo {
public:
    explicit Todo(std::filesystem::path file) : file_(std::move(file)) {}

    // FileView.reload(); a missing file becomes an empty list (and is written).
    void load();
    const std::vector<TodoItem>& list() const { return list_; }
    size_t remaining() const;

    void addTask(const std::string& content);
    void markDone(size_t index);
    void markUnfinished(size_t index);
    void deleteItem(size_t index);

private:
    void save() const;

    std::filesystem::path file_;
    std::vector<TodoItem> list_;
};

}  // namespace codenamemeep
