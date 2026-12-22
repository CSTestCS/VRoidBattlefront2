// Writers for the engine's packed formats.
#pragma once
#include "common.h"

struct Image { int w = 0, h = 0; std::vector<u8> px; };                // RGBA8

struct OutVertex { V3 pos, nrm; float u = 0, v = 0; u8 bone[3] = {0, 0, 0}; float w[3] = {1, 0, 0}; };
struct OutGroup { std::string texture, material; bool cutout = false, twoSided = false; std::vector<u32> idx; };
struct OutModel {
   std::string name;
   std::vector<std::string> bones; std::vector<int> parent; std::vector<Xform> world;
   std::vector<OutVertex> verts; std::vector<OutGroup> groups;
   bool flipWinding = false;
};
void writeTexture(Writer& full, Writer& half, const std::string& name, const Image& img, bool alpha);   // half: same picture without the largest level
size_t writeModel(Writer& w, const OutModel& m);                      // skel + modl + gmod; returns the number of segments
void writeRawChunk(Writer& w, const char* tag, const Bytes& body);

struct AnimTrack { u32 crc; std::vector<Quat> q; std::vector<V3> t; bool animatedT = false; };
struct Anim { std::string name; int frames = 0; std::vector<AnimTrack> tracks; };
void writeAnimBank(Writer& w, const std::string& name, const std::vector<Anim>& anims);
std::vector<Anim> readAnimBank(const Bytes& zaaChunk);                 // for tests; names are left empty
