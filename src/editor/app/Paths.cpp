#include "editor/app/Paths.h"

#include "editor/app/EngineKey.h"
#include "base/Utf.h"
#include "platform/Shell.h"

namespace rm::editor::paths {

namespace fs = std::filesystem;

namespace {
fs::path LocalRoot() { return platform::GetKnownFolder(platform::KnownFolder::LocalAppData) / L"RM_Engine"; }
}  // namespace

fs::path DefaultProjects() { return platform::EngineDirectory() / L"Project"; }
fs::path EnginePlugins() { return platform::ExeDirectory() / L"Plugins"; }
fs::path InstalledPlugins() { return LocalRoot() / L"Engines" / PathFromUtf8(EngineKey(platform::ExeDirectory())) / L"Plugins"; }
fs::path LegacyInstalledPlugins() { return LocalRoot() / L"Plugins"; }
fs::path LogFolder() { return LocalRoot() / L"Logs"; }
fs::path LogFile() { return LogFolder() / L"editor.log"; }
fs::path CrashFolder() { return platform::GetKnownFolder(platform::KnownFolder::RoamingAppData) / L"RM_Engine" / L"Crashes"; }
fs::path HubSettingsFile() { return platform::GetKnownFolder(platform::KnownFolder::RoamingAppData) / L"RM_Engine" / L"hub.json"; }
fs::path SharedLayoutsFile() { return platform::GetKnownFolder(platform::KnownFolder::RoamingAppData) / L"RM_Engine" / L"Layouts.json"; }
fs::path PluginSettingsFile(const PluginId& plugin) {
    return platform::GetKnownFolder(platform::KnownFolder::RoamingAppData) / L"RM_Engine" / L"PluginSettings" /
           PathFromUtf8(plugin.author + "." + plugin.name + ".json");
}
fs::path LangFolder() { return platform::ExeDirectory() / L"Lang"; }
fs::path HelpFolder() { return platform::ExeDirectory() / L"Help"; }
fs::path SdkFolder() { return platform::ExeDirectory() / L"Sdk"; }
fs::path FileList() { return platform::ExeDirectory() / L"RM_Engine.files.json"; }

}  // namespace rm::editor::paths
