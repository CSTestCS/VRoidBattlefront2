// VRM import and rigging onto a game unit's skeleton.
#pragma once
#include "gamedata.h"
#include "writers.h"

// VRM humanoid bones the converter understands.
enum HB { Hips, Spine, Chest, UpperChest, Neck, Head, LShoulder, LUpperArm, LLowerArm, LHand, RShoulder, RUpperArm, RLowerArm, RHand,
          LUpperLeg, LLowerLeg, LFoot, LToes, RUpperLeg, RLowerLeg, RFoot, RToes, HB_COUNT };
extern const char* const kVrmBone[HB_COUNT];     // VRM 1.0 names
extern const char* const kGameBone[HB_COUNT];    // the game's bone names

struct AvVertex { V3 pos, nrm; float u = 0, v = 0; u8 bone[4] = {0, 0, 0, 0}; float w[4] = {0, 0, 0, 0}; bool loose = false; };
struct AvGroup { int atlas = 0; bool twoSided = false; std::vector<u32> idx; };
struct Avatar {
   std::string title;
   V3 joint[HB_COUNT]; bool has[HB_COUNT] = {};
   std::vector<AvVertex> verts; std::vector<AvGroup> groups;       // decimated, UVs point into the atlases
   std::vector<AvVertex> lowVerts; std::vector<AvGroup> lowGroups;
   Image atlas[2]; bool used[2] = {false, false};                  // 0 opaque, 1 cut-out
   size_t sourceTris = 0;
   float headTop = 0;
   V3 middleFinger[2]; bool hasFinger[2] = {false, false};
};
struct Options { int textureSize = 1024, triangles = 8000, lowTriangles = 900; };
Avatar loadVrm(const Bytes& file, const Options& o);

struct RigResult { Bytes lvl; float rootScale = 1; float height = 0, stockHeight = 0; };
struct UnitRig { UnitInfo info; StockModel hi, low; bool hasLow = false; std::vector<Joint> skel; Bytes zaf; float height = 0; bool flip = false; u64 key = 0; };
UnitRig loadUnitRig(const GameData& g, const UnitInfo& u);
RigResult rigAvatar(const Avatar& a, const UnitRig& u, const std::string& id);

struct Repose { Quat q[HB_COUNT]; float twist[HB_COUNT] = {0}; V3 axis[HB_COUNT]; };
Repose repose(const V3* joints, const bool* has, const Xform* stock, const bool* hasFinger, const V3* finger);
void deriveWorlds(std::map<u32, Xform>& w, const std::vector<Joint>& js);

// Mixamo clips. Slot names are the game's own ("stand_runforward") or friendly aliases ("run forward").
struct ClipSlot { std::string weapon, slot; };
bool parseSlot(const std::string& fileStem, ClipSlot& out);
std::vector<Anim> retargetClip(const Bytes& fbx, const ClipSlot& slot, const UnitRig& unit, const std::string& bank);
