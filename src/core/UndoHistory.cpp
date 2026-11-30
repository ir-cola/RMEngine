#include "core/UndoHistory.h"

namespace rm {

bool UndoHistory::Push(std::unique_ptr<ICommand> cmd, bool alreadyDone) {
    if (!cmd || executing_) return false;
    if (!alreadyDone) {
        executing_ = true;
        cmd->Do();
        executing_ = false;
    }
    // (保存した位置のエントリーには合流させない: 合流すると、保存した中身が変わってしまう)
    const bool savedTop = savedValid_ && !undo_.empty() && undo_.back().id == savedId_;
    if (redo_.empty() && !undo_.empty() && !savedTop && undo_.back().cmd->MergeWith(*cmd)) {
        if (undo_.back().cmd->IsNoOp()) undo_.pop_back();
        Modified();
        return true;
    }
    undo_.push_back({std::move(cmd), nextId_++});
    redo_.clear();
    Trim();
    Modified();
    return true;
}

void UndoHistory::Trim() {
    size_t bytes = 0;
    for (const auto& c : undo_) bytes += c.cmd->Bytes();
    size_t drop = 0;
    while (undo_.size() - drop > 1 && (undo_.size() - drop > maxDepth_ || bytes > maxBytes_)) {
        bytes -= undo_[drop].cmd->Bytes();
        // (保存した位置が消える所より下なら、もうそこへは戻れない)
        if (savedValid_ && (savedId_ == 0 || savedId_ == undo_[drop].id)) savedValid_ = false;
        ++drop;
    }
    if (drop > 0) undo_.erase(undo_.begin(), undo_.begin() + static_cast<std::ptrdiff_t>(drop));
}

bool UndoHistory::Undo() {
    if (!CanUndo()) return false;
    Entry e = std::move(undo_.back());
    undo_.pop_back();
    executing_ = true;
    e.cmd->Undo();
    executing_ = false;
    redo_.push_back(std::move(e));
    Modified();
    return true;
}

bool UndoHistory::Redo() {
    if (!CanRedo()) return false;
    Entry e = std::move(redo_.back());
    redo_.pop_back();
    executing_ = true;
    e.cmd->Do();
    executing_ = false;
    undo_.push_back(std::move(e));
    Modified();
    return true;
}

void UndoHistory::Clear() {
    const bool saved = AtSavePoint();
    undo_.clear();
    redo_.clear();
    savedId_ = 0;
    savedValid_ = saved;
    ++changes_;
}

void UndoHistory::MarkSaved() {
    savedId_ = TopId();
    savedValid_ = true;
}

}  // namespace rm
