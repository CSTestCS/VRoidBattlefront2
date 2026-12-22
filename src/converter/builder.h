#pragma once
#include "avatar.h"
struct UnitFolder { const char *faction, *unit, *patterns; };            // patterns: space separated class-name wildcards
extern const UnitFolder kUnits[]; extern const size_t kUnitCount;
struct BuildReport { int avatars = 0, units = 0, problems = 0; bool upToDate = false; };
using Progress = std::function<void(float done, const std::string& what)>;
// gameData is the folder holding BattlefrontII.exe; everything of ours is in gameData/VRoid.
BuildReport buildAll(const fs::path& gameData, bool force, const Progress& p);
void createFolders(const fs::path& gameData);
