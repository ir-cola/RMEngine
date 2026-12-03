#include "editor/project/ProjectRename.h"

#include "base/Utf.h"
#include "editor/project/Project.h"

#include <cwctype>
#include <string>

namespace fs = std::filesystem;

namespace rm::editor {

bool SameFileName(const fs::path& a, const fs::path& b) {
    const std::wstring& x = a.native();
    const std::wstring& y = b.native();
    if (x.size() != y.size()) return false;
    for (size_t i = 0; i < x.size(); ++i) {
        if (std::towlower(x[i]) != std::towlower(y[i])) return false;
    }
    return true;
}

bool ProjectOwnsFolder(const fs::path& file, std::string_view nameUtf8) {
    const fs::path folder = file.parent_path();
    // (ドライブの一番上 (C:\) は決して自分のフォルダではない)
    return !folder.filename().empty() && folder.has_parent_path() && folder.parent_path() != folder &&
           SameFileName(folder.filename(), PathFromUtf8(std::string(nameUtf8)));
}

ProjectRenamePlan PlanProjectRename(const fs::path& file, std::string_view oldNameUtf8, std::string_view newNameUtf8) {
    ProjectRenamePlan plan;
    const fs::path oldFolder = file.parent_path();
    const fs::path newName = PathFromUtf8(std::string(newNameUtf8));
    const bool folderIsProjects = ProjectOwnsFolder(file, oldNameUtf8);
    plan.folder = folderIsProjects ? oldFolder.parent_path() / newName : oldFolder;
    plan.renameFolder = folderIsProjects && oldFolder.filename().native() != newName.native();
    plan.file = plan.folder / (newName.native() + kProjectExtension);
    return plan;
}

}  // namespace rm::editor
