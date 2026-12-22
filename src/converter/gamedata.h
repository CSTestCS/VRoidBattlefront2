// Reads unit definitions, models and skeletons out of the player's installed .lvl files.
#pragma once
#include "common.h"

struct Chunk { const u8* p = nullptr; u32 n = 0; explicit operator bool() const { return p != nullptr; } };

struct Joint { u32 crc; Quat q; V3 t; u32 parent, child, sibling; };   // one entry of an animation skeleton

struct EntClass { std::string name, base; std::vector<std::pair<u32, std::string>> props; int file = 0; std::set<u32> subs; };

struct StockVertex { V3 pos, nrm; u32 bone[3]; float w[3]; };          // bone = CRC of the bone name

struct StockModel {
   std::vector<std::string> bones; std::vector<int> parent; std::vector<Xform> world;
   std::vector<StockVertex> verts; V3 boxMin, boxMax; int windingVotes = 0;
   int find(u32 crc) const { for (size_t i = 0; i < bones.size(); ++i) if (boneCrc(bones[i]) == crc) return int(i); return -1; }
};

struct UnitInfo {
   std::string className, geometry, geometryLow, skeleton = "human", skeletonLow = "humanlz";
   float rootScale = 1; std::set<u32> subs;
};

class GameData {
public:
   void addFile(const fs::path& p);
   std::vector<const EntClass*> soldiers() const;
   UnitInfo resolve(const EntClass& c) const;
   StockModel model(const std::string& geometry) const;                // throws Error when missing
   std::vector<Joint> skeleton(const std::string& bank, Bytes* rawZaf = nullptr) const;
private:
   struct Mdl { Chunk modl, skel; };
   std::vector<std::shared_ptr<Bytes>> files_;
   std::map<std::string, EntClass> classes_;
   std::unordered_map<u32, Mdl> models_; std::unordered_map<u32, std::string> lod0_; std::unordered_map<u32, Chunk> zafs_;
   void scan(const u8* p, const u8* e, u32 sub, int depth);
};
std::vector<Joint> parseZaf(const Bytes& zafChunk);
Bytes patchZaf(const Bytes& zafChunk, const std::string& newName, const std::map<u32, V3>& newTranslations);
void eachChunk(const u8* p, const u8* e, const std::function<void(const char* tag, const u8* d, u32 n)>& f);
