#pragma once

#ifdef __cplusplus
#include <string>
#include <vector>

// One entry in the mods/ folder, whether or not it is currently loaded.
//
// A pack is disabled by appending ".disabled" to its file name: ListMods() only collects ".o2r",
// ".zip" and directories, so anything else is skipped before it is ever opened. That keeps the
// toggle a cheap rename instead of a change to the load order.
struct ModFileInfo {
    std::string path;        // full path on disk, as it is right now
    std::string fileName;    // file name only, including any ".disabled" suffix
    std::string displayName; // mods.toml name when the pack is loaded, else the file stem
    std::string version;     // mods.toml version when the pack is loaded, else empty
    bool enabled = false;    // false when the name ends in ".disabled"
    bool isDirectory = false;
};

// Scans the mods/ folder. Enabled entries are matched against the loaded archives by path so the
// name and version from mods.toml can be shown; disabled ones are not opened, so they fall back to
// the file stem. Cheap enough to call when a menu opens, but not every frame.
std::vector<ModFileInfo> ScanModFiles();

// Renames the pack to add or drop the ".disabled" suffix. Mods are bound to the resource manager
// once at startup (InitModsSystem -> SetArchives), so the change applies on the next launch.
// Returns false and fills outError on failure; never partially renames.
bool SetModFileEnabled(const std::string& path, bool enable, std::string& outError);
#endif

void InitModsSystem();
void UnloadMods();
