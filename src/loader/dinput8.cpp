// VRoid Battlefront II: game plug-in.
//
// The game loads dinput8.dll from its own folder. This one passes DirectInput through to the real DLL, runs the
// converter when avatars changed, and then teaches the game's soldier classes to pick a random avatar per spawn.
//
// How the replacement works (Steam build of BattlefrontII.exe, addresses relative to image base 0x400000):
//  * ReadDataFile (Lua): when a mission loads a unit, the avatars assigned to that unit are loaded first.
//  * EntitySoldierClass::PostReadSetup: when a unit's class is complete, one derived class per avatar is created with
//    the avatar's model and skeleton; everything else (weapons, health, sounds, AI) stays inherited.
//  * EntitySoldierClass::Build: each spawn uses one of those classes at random.
//  * RedModel::Render, for avatar models only: hair and cloth are simulated and drawn as extra models with their own bones.
//  * Two limits of the original are raised in memory: soldiers drawn in full detail, and bone matrices per frame.
// Nothing on disk is modified. If anything looks different from what is expected the plug-in switches itself off.
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <unknwn.h>
#include <cstdint>
#include <cstdio>
#include <cstdarg>
#include <cstring>
#include <map>
#include <set>
#include <string>
#include <vector>
#include <algorithm>
#include "../common/physics.h"

typedef uint32_t u32; typedef uint8_t u8; typedef uint64_t u64;
#define THISCALL __attribute__((thiscall))

static wchar_t g_dir[MAX_PATH];                 // the GameData folder, with trailing backslash
static HMODULE g_real; static FARPROC g_realCreate; static uintptr_t g_delta; static bool g_ready;

static void note(const char* f, ...) {
   static bool fresh = true; std::wstring p = std::wstring(g_dir) + L"VRoid\\Game log.txt"; FILE* o = _wfopen(p.c_str(), fresh ? L"w" : L"a"); if (!o) return; fresh = false;
   va_list a; va_start(a, f); vfprintf(o, f, a); va_end(a); fputs("\n", o); fclose(o);
}
static bool readable(const void* p, size_t n) {
   const char *c = (const char*)p, *e = c + n; if (e < c || !p) return false;
   while (c < e) { MEMORY_BASIC_INFORMATION m; if (!VirtualQuery(c, &m, sizeof m) || m.State != MEM_COMMIT || (m.Protect & (PAGE_NOACCESS | PAGE_GUARD)) || !m.Protect) return false; c = (const char*)m.BaseAddress + m.RegionSize; }
   return true;
}
static uintptr_t at(uintptr_t va) { return va + g_delta; }
static u32 pblHash(const char* s) { u32 h = 0x811c9dc5; for (; *s; ++s) { h ^= u8(*s) | 0x20; h *= 0x01000193; } return h; }
static u32 rnd() { static u32 s = 0; if (!s) { LARGE_INTEGER q; QueryPerformanceCounter(&q); s = u32(q.QuadPart) ^ GetTickCount() ^ 0x9e3779b9u; if (!s) s = 1; } s ^= s << 13; s ^= s >> 17; s ^= s << 5; return s * 0x9e3779b1u >> 8; }

// ---------------------------------------------------------------- manifest
struct Use { int avatar, anims; };
struct AvatarInfo { std::string id, tex; bool low = false; float scale = 1; };
static std::vector<AvatarInfo> g_avatars; static std::vector<std::string> g_anims;
static std::map<u32, std::vector<Use>> g_units; static std::multimap<u32, u32> g_subs; static bool g_original;

static bool loadManifest() {
   FILE* f = _wfopen((std::wstring(g_dir) + L"VRoid\\Cache\\manifest.txt").c_str(), L"rb"); if (!f) { note("No converted avatars found."); return false; }
   std::string t; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f);
   if (t.compare(0, 11, "vroidbf2 2\n")) { note("The manifest has an unknown version."); return false; }
   for (size_t i = 0; i < t.size();) {
      size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size(); std::string l = t.substr(i, e - i); i = e + 1; char w[64], x[64]; int a = 0; float s = 1; u32 h = 0, k = 0;
      if (sscanf(l.c_str(), "original %d", &a) == 1) g_original = a != 0;
      else if (sscanf(l.c_str(), "avatar %63s %d %f %63s", w, &a, &s, x) == 4) { AvatarInfo v; v.id = w; v.tex = x; v.low = a != 0; v.scale = s; g_avatars.push_back(v); }
      else if (sscanf(l.c_str(), "anims %63s", w) == 1) g_anims.push_back(w);
      else if (sscanf(l.c_str(), "sub %x %x", &h, &k) == 2) g_subs.insert({h, k});
      else if (sscanf(l.c_str(), "unit %x %d", &h, &a) == 2) { const char* p = l.c_str(); for (int q = 0; q < 3 && p; ++q) p = strchr(p + (q > 0), ' '); while (p && *p) { Use u; if (sscanf(p, " %d:%d", &u.avatar, &u.anims) != 2) break; g_units[h].push_back(u); p = strchr(p + 1, ' '); } }
   }
   for (auto& u : g_units) { auto& v = u.second; v.erase(std::remove_if(v.begin(), v.end(), [](const Use& x) { return x.avatar < 0 || size_t(x.avatar) >= g_avatars.size() || x.anims >= int(g_anims.size()); }), v.end()); }
   note("%zu avatars for %zu unit classes.", g_avatars.size(), g_units.size()); return !g_units.empty();
}

// ---------------------------------------------------------------- game access
struct Lua {
   typedef int(__cdecl* Fn)(void*);
   void(__cdecl* pushcclosure)(void*, Fn, int); void(__cdecl* pushlstring)(void*, const char*, size_t); const char*(__cdecl* tolstring)(void*, int, size_t*);
   int(__cdecl* gettop)(void*); void(__cdecl* settop)(void*, int); int(__cdecl* type)(void*, int); int(__cdecl* next)(void*, int); void(__cdecl* pushnil)(void*); int(__cdecl* pcall)(void*, int, int, int);
} L;
static Lua::Fn g_readData;
typedef void*(THISCALL* DeriveFn)(void*, u32); typedef void*(THISCALL* BuildFn)(void*, const void*); typedef void(THISCALL* SetPropFn)(void*, u32, const char*); typedef void(THISCALL* PostFn)(void*); typedef void*(THISCALL* GetClassFn)(void*);
static DeriveFn g_derive; static BuildFn g_build; static SetPropFn g_setProp; static PostFn g_post; static void** g_vtable;

enum : u32 { P_Geometry = 0x47C86B4A, P_GeometryLow = 0xA490EBA1, P_Animation = 0x7012F6CD, P_RootScale = 0x4CACC3D0 };
static const u32 kOwnProps[] = {P_Geometry, P_GeometryLow, P_Animation, 0x98557A5E, 0x55F297D2, 0x1ECC7E0D, P_RootScale, 0xE8888B42, 0x94272331, 0xA423E008, 0xDDDCDE45, 0x26239CD4, 0x6363D774};

static std::map<void*, std::vector<void*>> g_variants;   // unit class -> its avatar classes
static std::map<void*, void*> g_base;                    // avatar class -> unit class
static std::set<std::string> g_loaded; static std::set<int> g_missionAvatars; static std::map<u32, std::vector<Use>> g_chosen;
static int g_idOffset = -1, g_skelOffset = -1, g_bankOffset = -1; static bool g_failed; static bool g_busy;

static bool multiplayer() { return *(volatile u8*)at(0x01E62EA9) || *(volatile u8*)at(0x01E62EA8); }
static int& bankCount() { return *(int*)at(0x007e9430); }
static int mapCount() { return *(int*)at(0x007e906c); }
static bool protect(void* p, size_t n, const void* v) { DWORD o; if (!VirtualProtect(p, n, PAGE_EXECUTE_READWRITE, &o)) return false; memcpy(p, v, n); DWORD x; VirtualProtect(p, n, o, &x); return true; }

// ---------------------------------------------------------------- hair and cloth
static u32* findIn(u32* table, u32 slots, u32 hash) { u32 i = hash & (slots - 1); for (u32 n = 0; n < slots && table[i]; ++n, i = (i - 1) & (slots - 1)) if (table[i] == hash) return (u32*)uintptr_t(table[slots + i]); return nullptr; }   // PblHashTable
static uintptr_t target(uintptr_t f) { const u8* p = (const u8*)f; if (readable(p, 5) && *p == 0xE9) { int r; memcpy(&r, p + 1, 4); return f + 5 + uintptr_t(r); } return f; }   // looks through the linker's jump table
struct Pose { int count; u32 table[256]; void* skeleton; };          // RedPose
typedef void(THISCALL* RenderFn)(void*, const phys::Mat*, Pose*, const void*, u32, void*);
struct Moving { size_t avatar; const phys::Rig* rig; int countOffset; int body, all; std::vector<void*> pieces; };
struct AvatarPhysics { std::vector<phys::Rig> rigs; std::vector<phys::State*> soldiers; phys::State* last = nullptr; };
static int g_skeletonField = -1; static std::map<u32, u32> g_springIndex;
static std::map<size_t, AvatarPhysics> g_physics; static std::map<void*, Moving> g_moving; static RenderFn g_render; static void* g_modelVt[17]; static bool g_physicsOff;

static double seconds() { static double f = 0; LARGE_INTEGER q; if (f == 0) { QueryPerformanceFrequency(&q); f = 1 / double(q.QuadPart); } QueryPerformanceCounter(&q); return double(q.QuadPart) * f; }
static u32* models() { return (u32*)at(0x0093ebdc); }
static size_t modelCount() { size_t n = 0; if (readable(models(), 8192)) for (int i = 0; i < 1024; ++i) n += models()[i] != 0; return n; }
static bool mentions(const void* o, u32 value, int bytes) { if (!o || !readable(o, size_t(bytes))) return false; for (int i = 0; i < bytes; i += 4) if (*(const u32*)((const char*)o + i) == value) return true; return false; }

// Finds the soldier this drawing belongs to: the simulation of this avatar that was closest to here a moment ago.
static phys::State* soldierAt(AvatarPhysics& P, const phys::Mat& w, double now) {
   phys::State* best = nullptr; float bd = 1e9f; auto& v = P.soldiers;
   for (size_t i = 0; i < v.size();) {
      double age = now - v[i]->time; if (age > 3) { if (P.last == v[i]) P.last = nullptr; delete v[i]; v[i] = v.back(); v.pop_back(); continue; }
      float d = phys::length(phys::Vec{w.m[3][0], w.m[3][1], w.m[3][2]} - v[i]->root); bool thisFrame = age < .002;
      if (d < bd && d < 1.5f + 30 * float(age) && (!thisFrame || d < 1e-3f)) { bd = d; best = v[i]; } ++i;
   }
   if (!best) { best = new phys::State; v.push_back(best); } return best;
}

static void THISCALL hookRender(void* self, const phys::Mat* world, Pose* pose, const void* color, u32 flags, void* shading) {
   auto it = g_moving.find(self); if (it == g_moving.end() || !pose || !world) { g_render(self, world, pose, color, flags, shading); return; }
   Moving& M = it->second; const phys::Rig& R = *M.rig; auto& P = g_physics[M.avatar]; phys::Mat W; memcpy(&W, world, sizeof W);
   static std::vector<phys::Mat> bodyM; static std::vector<const phys::Mat*> body; bodyM.resize(R.body.size()); body.resize(R.body.size());
   for (size_t i = 0; i < R.body.size(); ++i) { const void* m = findIn(pose->table, 128, R.body[i].crc); if (m) { memcpy(&bodyM[i], m, 64); body[i] = &bodyM[i]; } else body[i] = nullptr; }
   // Reflections are drawn right after the soldier with a mirrored matrix and reuse its result.
   phys::State* s = phys::det(W) < 0 ? P.last : nullptr; if (!s) { double now = seconds(); s = soldierAt(P, W, now); s->advance(R, body.data(), W, now); P.last = s; }
   if (s->bone.size() != R.spring.size()) { g_render(self, world, pose, color, flags, shading); return; }
   int& count = *(int*)((char*)self + M.countOffset); count = M.body; if (count) g_render(self, world, pose, color, flags, shading); count = M.all;
   alignas(16) static phys::Mat identity = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}; static Pose mine;
   for (size_t p = 0; p < M.pieces.size(); ++p) {
      // A pose has room for 128 bones, so each part gets one with just the bones it uses.
      memset(&mine, 0, sizeof mine); auto put = [&](u32 h, const void* m) { u32 i = h & 127; while (mine.table[i] && mine.table[i] != h) i = (i - 1) & 127; if (!mine.table[i]) { mine.table[i] = h; mine.table[128 + i] = u32(uintptr_t(m)); ++mine.count; } };
      u32* skel = *(u32**)((char*)M.pieces[p] + g_skeletonField); const u32* names = (const u32*)uintptr_t(skel[3]); u32 n = std::min<u32>(skel[4], 126);
      for (u32 b = 1; b < n; ++b) { auto e = g_springIndex.find(names[b]); if (e != g_springIndex.end() && e->second < s->bone.size()) put(names[b], &s->bone[e->second]); else { const void* m = findIn(pose->table, 128, names[b]); put(names[b], m ? m : &identity); } }
      g_render(M.pieces[p], world, &mine, color, flags & ~0x10000u, shading);
   }
}

static void* modelNamed(const std::string& n) { void* m = findIn(models(), 1024, pblHash(n.c_str())); return m && mentions(m, pblHash(n.c_str()), 128) ? m : nullptr; }
static bool attachLevel(size_t avatar, const phys::Rig& R, const std::string& name, char tag, std::string& why) {
   void* m = modelNamed(name); if (!m) { why = "model not found"; return false; }
   void** vt = *(void***)m; if (vt != g_modelVt + 1) {
      if (!readable(vt - 1, 17 * 4) || target(uintptr_t(vt[1])) != at(0x006c4490)) { why = "renderer differs"; return false; }
      if (!g_render) { memcpy(g_modelVt, vt - 1, sizeof g_modelVt); g_render = RenderFn(vt[1]); g_modelVt[2] = (void*)hookRender; }
   }
   // The object holds "pointer to segments, number of segments"; every segment remembers its material's name.
   Moving M; M.avatar = avatar; M.rig = &R; M.countOffset = -1; M.all = int(R.segments); u32 body = pblHash(name.c_str()), loose = pblHash((name + "r").c_str()); void** segs = nullptr;
   for (int o = 72; o < 240 && readable((char*)m + o, 8); o += 4) { void** a = *(void***)((char*)m + o); if (*(int*)((char*)m + o + 4) == M.all && readable(a, size_t(M.all) * 4) && (mentions(a[0], body, 128) || mentions(a[0], loose, 128))) { segs = a; M.countOffset = o + 4; break; } }
   if (!segs) { why = "model layout differs"; return false; }
   std::vector<void*> front, back; for (int i = 0; i < M.all; ++i) { bool b = mentions(segs[i], body, 128), l = mentions(segs[i], loose, 128); if (b == l) { why = "segment layout differs"; return false; } (b ? front : back).push_back(segs[i]); }
   for (u32 i = 0; i < R.pieces; ++i) {
      std::string pn = name; pn.resize(g_avatars[avatar].id.size()); void* p = modelNamed(pn + tag + std::to_string(i)); if (!p) { why = "hair model not found"; return false; }
      int found = -1;
      for (int o = 72; o < 240 && readable((char*)p + o, 4); o += 4) { u32* k = *(u32**)((char*)p + o); if (uintptr_t(k) % 4 || !readable(k, 24) || k[4] < 2 || k[4] > 127 || k[5] != pblHash((pn + tag + std::to_string(i)).c_str()) || !readable((void*)uintptr_t(k[3]), k[4] * 4)) continue; found = o; break; }
      if (found < 0 || (g_skeletonField >= 0 && g_skeletonField != found)) { why = "skeleton layout differs"; return false; } g_skeletonField = found; M.pieces.push_back(p);
   }
   for (size_t i = 0; i < R.spring.size(); ++i) g_springIndex[R.spring[i].crc] = u32(i);   // the names are numbered, so all avatars agree
   std::copy(front.begin(), front.end(), segs); std::copy(back.begin(), back.end(), segs + front.size()); M.body = int(front.size());
   *(void***)m = g_modelVt + 1; g_moving[m] = M; return true;
}
static void attachPhysics(size_t avatar) {
   const AvatarInfo& a = g_avatars[avatar]; if (g_physicsOff || g_physics.count(avatar)) return; std::wstring w(a.id.begin(), a.id.end()); FILE* f = _wfopen((std::wstring(g_dir) + L"VRoid\\Cache\\" + w + L".phy").c_str(), L"rb"); if (!f) return;
   std::string t; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f); auto& P = g_physics[avatar]; if (!phys::load(t, P.rigs) || P.rigs.empty()) { note("  %s: damaged physics file", a.id.c_str()); P.rigs.clear(); return; }
   std::string why; if (!attachLevel(avatar, P.rigs[0], a.id, 'p', why) || (a.low && P.rigs.size() > 1 && !attachLevel(avatar, P.rigs[1], a.id + "l", 'q', why))) { note("  Hair and cloth physics are off: %s", why.c_str()); g_physicsOff = true; }
}
static void clearPhysics() { g_moving.clear(); for (auto& p : g_physics) for (auto* s : p.second.soldiers) delete s; g_physics.clear(); }

// ---------------------------------------------------------------- limits of the original engine
// Patch points documented by the BF2GameExt project (MIT licence). A set is applied only if every value is the original one.
struct Fix { u32 va; u8 size; u32 from, to; bool address; };
static bool applyFixes(const char* what, const std::vector<Fix>& v) {
   for (auto& f : v) { u32 want = f.address ? u32(at(f.from)) : f.from; if (!readable((void*)at(f.va), f.size) || memcmp((void*)at(f.va), &want, f.size)) { note("%s: left as it is.", what); return false; } }
   for (auto& f : v) protect((void*)at(f.va), f.size, &f.to); FlushInstructionCache(GetCurrentProcess(), nullptr, 0); note("%s: raised.", what); return true;
}
static void raiseLimits() {
   if (GetFileAttributesW((std::wstring(g_dir) + L"BF2GameExt.dll").c_str()) != INVALID_FILE_ATTRIBUTES) return;       // does the same itself
   applyFixes("Soldiers in full detail", {{0x006bc7f2, 4, 0x4650, 0x4650 * 10, false}, {0x006bc7e6, 4, 0x9c40, 0x9c40 * 10, false}});
   static const u32 count = 65536; alignas(16) static u8 pool[(count + 256) * 64]; const u32 p = u32(uintptr_t(pool));
   applyFixes("Bone matrices per frame", {{0x006b0283, 4, 0x8bef50, p, true}, {0x006b02f1, 4, 0x8bef50, p, true}, {0x006b89a9, 4, 0x8bef50, p, true}, {0x00407593, 4, 0x8bef50, p, true}, {0x006b028c, 4, 0xbf6, count, false}, {0x006b02f9, 4, 0xbf6, count, false}, {0x00407598, 4, 0xbf5, count - 1, false},
      {0x00407711, 4, 0x320, 0x32000, false}, {0x00407681, 4, 0x200, 0x20000, false}});
}

static void forget(void* c) {
   auto b = g_base.find(c); if (b != g_base.end()) { auto v = g_variants.find(b->second); if (v != g_variants.end()) v->second.erase(std::remove(v->second.begin(), v->second.end(), c), v->second.end()); g_base.erase(b); }
   auto i = g_variants.find(c); if (i != g_variants.end()) { for (void* v : i->second) g_base.erase(v); g_variants.erase(i); }
}
static void newMission() { g_variants.clear(); g_base.clear(); g_loaded.clear(); g_missionAvatars.clear(); g_chosen.clear(); clearPhysics(); }

static bool loadLevel(void* st, const std::string& id) {
   if (g_loaded.count(id)) return true;
   std::wstring w(id.begin(), id.end()); if (GetFileAttributesW((std::wstring(g_dir) + L"VRoid\\Cache\\" + w + L".lvl").c_str()) == INVALID_FILE_ATTRIBUTES) { note("Missing file %s.lvl", id.c_str()); return false; }
   std::string p = "..\\..\\VRoid\\Cache\\" + id + ".lvl"; int top = L.gettop(st);
   L.pushcclosure(st, g_readData, 0); L.pushlstring(st, p.c_str(), p.size()); int e = L.pcall(st, 1, 0, 0); L.settop(st, top);
   if (e) { note("The game could not load %s.lvl", id.c_str()); return false; }
   g_loaded.insert(id); return true;
}

// The game is a 32-bit program, so memory is what really limits the number of avatars. How many fit depends on the map and the avatars.
static size_t freeMemory() {                    // in megabytes; address space in pieces too small for a mesh or picture does not count
   u64 sum = 0; MEMORY_BASIC_INFORMATION m; SYSTEM_INFO si; GetSystemInfo(&si); for (const char* p = (const char*)si.lpMinimumApplicationAddress; p < (const char*)si.lpMaximumApplicationAddress && VirtualQuery(p, &m, sizeof m); p = (const char*)m.BaseAddress + m.RegionSize) {
      if (m.RegionSize < 4u << 20 || m.State == MEM_COMMIT) continue;
      if (m.State == MEM_RESERVE) { void* t = VirtualAlloc((void*)((uintptr_t(m.BaseAddress) + 0xffff) & ~uintptr_t(0xffff)), 0x10000, MEM_RESERVE, PAGE_NOACCESS); if (!t) continue; VirtualFree(t, 0, MEM_RELEASE); }   // Wine and Proton list usable space as reserved
      sum += m.RegionSize;
   }
   MEMORYSTATUSEX x; x.dwLength = sizeof x; if (GlobalMemoryStatusEx(&x)) sum = std::min<u64>(sum, x.ullAvailPageFile); return size_t(sum >> 20);
}
static size_t megabytes(const std::string& id) { std::wstring w(id.begin(), id.end()); WIN32_FILE_ATTRIBUTE_DATA d; return GetFileAttributesExW((std::wstring(g_dir) + L"VRoid\\Cache\\" + w + L".lvl").c_str(), GetFileExInfoStandard, &d) ? (d.nFileSizeLow >> 20) + 1 : 0; }
static bool loadAvatar(void* st, int n, bool first) {
   const AvatarInfo& a = g_avatars[size_t(n)]; if (g_missionAvatars.count(n)) return true;
   size_t room = freeMemory(), keep = first ? 350 : 500; if (modelCount() > (first ? 980u : 850u) || room < keep + megabytes(a.id)) return false; room -= keep + megabytes(a.id);
   if (!g_loaded.count(a.tex) && !g_loaded.count(a.tex + "h")) { std::string t = room > megabytes(a.tex) + 200 ? a.tex : a.tex + "h"; if (room < megabytes(t) || !loadLevel(st, t)) return false; }
   if (!loadLevel(st, a.id)) return false; g_missionAvatars.insert(n); attachPhysics(size_t(n)); return true;
}
static void prepareUnits(void* st, const std::set<u32>& names) {
   for (u32 n : names) for (auto r = g_subs.equal_range(n); r.first != r.second; ++r.first) {
      u32 unit = r.first->second; if (g_chosen.count(unit) || !g_units.count(unit)) continue;
      auto all = g_units[unit]; for (size_t i = all.size(); i > 1; --i) std::swap(all[i - 1], all[rnd() % i]);
      auto& out = g_chosen[unit];
      for (auto& u : all) { if (!loadAvatar(st, u.avatar, out.empty())) continue; Use v = u; if (v.anims >= 0 && !loadLevel(st, g_anims[size_t(v.anims)])) v.anims = -1; out.push_back(v); }
      note("  unit %08x: %zu of %zu avatar(s) loaded, %zu MB free", unit, out.size(), all.size(), freeMemory());
   }
}

static bool luaOk() {
   static int state = 0; if (state) return state > 0;
   const uintptr_t fn[] = {0x69bf30, 0x69c000, 0x69c5b0, 0x69bba0, 0x69c400, 0x69c680, 0x69be70, 0x69c040, 0x69beb0};
   for (uintptr_t a : fn) { const u8* p = (const u8*)at(a); if (!readable(p, 3) || p[0] != 0x55 || p[1] != 0x8b || p[2] != 0xec) { note("This version of the game is not supported (script engine at %08x differs).", unsigned(a)); state = -1; return false; } }
   L.pushcclosure = decltype(L.pushcclosure)(at(fn[0])); L.pushlstring = decltype(L.pushlstring)(at(fn[1])); L.tolstring = decltype(L.tolstring)(at(fn[2])); L.gettop = decltype(L.gettop)(at(fn[3])); L.settop = decltype(L.settop)(at(fn[4]));
   L.type = decltype(L.type)(at(fn[5])); L.next = decltype(L.next)(at(fn[6])); L.pushnil = decltype(L.pushnil)(at(fn[7])); L.pcall = decltype(L.pcall)(at(fn[8])); state = 1; return true;
}

static int __cdecl hookReadData(void* st) {
   if (!g_busy && !g_failed && st && luaOk()) {
      g_busy = true; int n = L.gettop(st); const char* file = n > 0 && L.type(st, 1) == 4 ? L.tolstring(st, 1, nullptr) : nullptr;
      if (file) {
         if (!_stricmp(file, "ingame.lvl")) { newMission(); note("New mission%s", multiplayer() ? " (multiplayer: avatars are off)" : ""); }
         if (!multiplayer()) {
            std::set<u32> names; const char* semi = strchr(file, ';'); if (semi && semi[1]) names.insert(pblHash(semi + 1));
            for (int i = 2; i <= n; ++i) {
               int t = L.type(st, i); if (t == 4) names.insert(pblHash(L.tolstring(st, i, nullptr)));
               else if (t == 5) { L.pushnil(st); while (L.next(st, i)) { if (L.type(st, -1) == 4) names.insert(pblHash(L.tolstring(st, -1, nullptr))); L.settop(st, -2); } }
            }
            prepareUnits(st, names);
         }
      }
      g_busy = false;
   }
   return g_readData(st);
}

static size_t window(void* o) { size_t n = 0x400; while (n < 0x1800 && readable((char*)o + n, 0x100)) n += 0x100; return n; }
static u32& field(void* o, int off) { return *(u32*)((char*)o + off); }

// Finds where a class keeps its skeleton and animation bank by watching what a property change does.
static bool locate(void* v, const std::vector<u32>& before, int newBank) {
   std::vector<int> skel, bank;
   for (size_t i = 1; i < before.size(); ++i) {
      u32 a = before[i], b = field(v, int(i * 4)); if (a == b) continue;
      if (b > 0x10000 && readable((void*)uintptr_t(b), 8) && b % 4 == 0) { u32 j = ((u32*)uintptr_t(b))[1]; if (j >= 10 && j <= 200) skel.push_back(int(i * 4)); }
      if (int(b) == newBank && (a <= 128 || a == ~0u)) bank.push_back(int(i * 4));
   }
   if (skel.size() != 1) { note("Avatars switched off: skeleton field not recognised (%zu candidates).", skel.size()); return false; }
   bank.erase(std::remove_if(bank.begin(), bank.end(), [&](int o) { return o <= skel[0] + 16; }), bank.end());
   if (bank.size() != 1) { note("Avatars switched off: animation field not recognised (%zu candidates).", bank.size()); return false; }
   g_skelOffset = skel[0]; g_bankOffset = bank[0]; note("Fields: skeleton +%x, animation bank +%x", unsigned(g_skelOffset), unsigned(g_bankOffset)); return true;
}

// BF2GameExt can enlarge the animation tables, so their size and place are read from the game's code.
static int capacity(u32 va, int stock) { const u8* p = (const u8*)at(va); return readable(p, 3) && p[0] == 0x83 && p[1] == 0xF8 && p[2] >= stock && p[2] < 128 ? p[2] : stock; }
static int maxBanks() { return capacity(0x0063c4cb, 16); }
static int maxMaps() { return capacity(0x0063c9b2, 30); }
static const char* bankName(u32 i) {
   if (int(i) >= maxBanks() || int(i) >= bankCount()) return nullptr; const u8* c = (const u8*)at(0x0063c3c3); uintptr_t base = at(0x007e9440); if (readable(c, 5) && *c == 0x05) { u32 v; memcpy(&v, c + 1, 4); base = v; }
   const char* p = (const char*)base + i * 0x2c; if (!readable(p, 0x2c)) return nullptr;
   size_t n = strnlen(p, 32); return n && n < 32 && *(const u32*)(p + 32) == pblHash(p) ? p : nullptr;
}

static void* makeVariant(void* base, u32 classId, const Use& use) {
   const AvatarInfo& a = g_avatars[size_t(use.avatar)]; void* v = g_derive(base, classId); if (!v) return nullptr;
   u32 unitBank = g_bankOffset >= 0 ? field(base, g_bankOffset) : 0;
   g_setProp(v, P_Geometry, a.id.c_str()); if (a.low) g_setProp(v, P_GeometryLow, (a.id + "l").c_str());

   // Registering the avatar's name as an animation bank is the game's own way to give a class a special skeleton. The bank
   // entry itself is not wanted (there is only room for 16), so it is taken back straight away.
   std::vector<u32> before(window(v) / 4); memcpy(before.data(), v, before.size() * 4);
   int banks = bankCount(); g_setProp(v, P_Animation, a.id.c_str()); bankCount() = banks;
   if (g_skelOffset < 0) { if (!locate(v, before, banks < maxBanks() ? banks : -1)) { g_failed = true; return nullptr; } unitBank = field(base, g_bankOffset); }
   if (field(v, g_skelOffset) == before[size_t(g_skelOffset) / 4]) { note("  %s: the skeleton was not accepted", a.id.c_str()); return nullptr; }
   field(v, g_bankOffset) = unitBank; u32 skeleton = field(v, g_skelOffset);
   field(v, g_skelOffset + 12) = field(base, g_skelOffset + 12);     // far-away skeleton: the unit's own
   field(v, g_skelOffset + 16) = 0;                                  // animated add-ons belong to the original model

   if (use.anims >= 0) {
      const std::string& n = g_anims[size_t(use.anims)]; const char* parent = bankName(unitBank); bool known = false; for (int i = 0; i < bankCount(); ++i) { const char* b = bankName(u32(i)); known |= b && !_stricmp(b, n.c_str()); }
      if (parent && (known || (bankCount() <= maxBanks() - 5 && mapCount() <= maxMaps() - 14))) {
         u32 keep[4]; memcpy(keep, (char*)v + g_skelOffset, sizeof keep); g_setProp(v, P_Animation, (n + " " + parent).c_str()); int got = int(field(v, g_bankOffset));
         memcpy((char*)v + g_skelOffset, keep, sizeof keep); if (got < 0 || got >= bankCount()) { field(v, g_bankOffset) = unitBank; note("  custom animations %s were not accepted", n.c_str()); }
      } else note("  custom animations %s skipped: the game has no room for more animation sets in this mission", n.c_str());
   }
   field(v, g_skelOffset) = skeleton; char num[32]; snprintf(num, sizeof num, "%f", a.scale); g_setProp(v, P_RootScale, num);
   g_post(v); return v;
}

static void THISCALL hookPost(void* self) {
   g_post(self); if (g_busy || g_failed || g_chosen.empty() || multiplayer()) return;
   forget(self); u32 id = 0;
   if (g_idOffset >= 0) id = field(self, g_idOffset);
   else for (int o = 4; o < 64; o += 4) if (g_chosen.count(field(self, o))) { g_idOffset = o; id = field(self, o); break; }
   auto c = g_chosen.find(id); if (c == g_chosen.end()) return;
   g_busy = true; std::vector<void*> made;
   for (auto& u : c->second) { void* v = makeVariant(self, id, u); if (g_failed) break; if (v) { made.push_back(v); g_base[v] = self; } }
   g_busy = false; if (g_failed) return;
   note("  unit %08x is ready with %zu avatar(s)", id, made.size()); if (!made.empty()) g_variants[self] = made;
}
static void* THISCALL hookDerive(void* self, u32 id) { void* v = g_derive(self, id); if (v && !g_busy) forget(v); return v; }
static void THISCALL hookSetProp(void* self, u32 prop, const char* value) {
   g_setProp(self, prop, value); if (g_busy || g_variants.empty()) return;
   auto i = g_variants.find(self); if (i == g_variants.end()) return; for (u32 p : kOwnProps) if (p == prop) return;
   for (void* v : i->second) g_setProp(v, prop, value);              // later balance tweaks by scripts reach the avatars too
}
static GetClassFn g_getClass[2];
template <int N> static void* THISCALL hookGetClass(void* self) { void* c = g_getClass[N](self); auto i = g_base.find(c); return i == g_base.end() ? c : i->second; }

static void* THISCALL hookBuild(void* self, const void* desc) {
   if (!g_failed && !g_variants.empty() && !multiplayer()) {
      auto i = g_variants.find(self);
      if (i != g_variants.end()) {
         size_t n = i->second.size() + (g_original ? 1 : 0), k = rnd() % n;
         if (k < i->second.size()) {
            void* e = g_build(i->second[k], desc);
            static bool patched = false;                              // scripts that compare a soldier's class must keep seeing the unit's class
            if (e && !patched) {
               patched = true; void** vt = *(void***)e; int found = 0;
               for (int s = 0; s < 24 && readable(vt + s, 4); ++s) for (int q = 0; q < 2; ++q) if (uintptr_t(vt[s]) == at(q ? 0x00443f00 : 0x00443ef0)) { g_getClass[q] = GetClassFn(vt[s]); void* h = q ? (void*)hookGetClass<1> : (void*)hookGetClass<0>; protect(vt + s, 4, &h); ++found; }
               note("First avatar spawned (%d class queries redirected).", found);
            }
            return e;
         }
      }
   }
   return g_build(self, desc);
}

// ---------------------------------------------------------------- installation
static bool install() {
   if (g_ready) return true;
   u8* img = (u8*)GetModuleHandleW(nullptr); auto* nt = (IMAGE_NT_HEADERS*)(img + ((IMAGE_DOS_HEADER*)img)->e_lfanew); g_delta = uintptr_t(img) - 0x400000;
   if (nt->OptionalHeader.SizeOfImage < 0x01e62eb0 - 0x400000) { note("This is not the supported Steam version of the game."); return false; }
   uintptr_t end = uintptr_t(img) + nt->OptionalHeader.SizeOfImage;
   g_vtable = (void**)at(0x0079d2a4); const uintptr_t want[] = {0x004fa900, 0x004fa970, 0x004f82e0, 0x004f67c0}; const int slot[] = {1, 2, 6, 7}; int same = 0; if (!readable(g_vtable, 32)) return false;
   for (int i = 0; i < 4; ++i) { uintptr_t v = uintptr_t(g_vtable[slot[i]]); if (v < uintptr_t(img) || v >= end) return false; same += v == at(want[i]); }
   if (same < 2) { note("This version of the game is not supported (soldier class differs)."); return false; }
   // Lua registration table entry { "ReadDataFile", function }
   void** entry = nullptr; auto* sec = IMAGE_FIRST_SECTION(nt); const uintptr_t fn = at(0x0058AC50);
   for (int s = 0; s < nt->FileHeader.NumberOfSections && !entry; ++s) {
      if (sec[s].Characteristics & IMAGE_SCN_MEM_EXECUTE) continue; u32* p = (u32*)(img + sec[s].VirtualAddress); size_t n = std::min<size_t>(sec[s].Misc.VirtualSize, sec[s].SizeOfRawData) / 4; if (n < 2 || !readable(p, n * 4)) continue;
      for (size_t i = 1; i < n; ++i) if (p[i] == fn && p[i - 1] > uintptr_t(img) && p[i - 1] < end && readable((void*)uintptr_t(p[i - 1]), 13) && !memcmp((void*)uintptr_t(p[i - 1]), "ReadDataFile", 13)) { entry = (void**)(p + i); break; }
   }
   if (!entry) { note("This version of the game is not supported (ReadDataFile not found)."); return false; }
   g_readData = Lua::Fn(*entry); g_derive = DeriveFn(g_vtable[1]); g_build = BuildFn(g_vtable[2]); g_setProp = SetPropFn(g_vtable[6]); g_post = PostFn(g_vtable[7]);
   void *h = (void*)hookReadData, *d = (void*)hookDerive, *b = (void*)hookBuild, *s = (void*)hookSetProp, *r = (void*)hookPost;
   if (!protect(entry, 4, &h) || !protect(g_vtable + 1, 4, &d) || !protect(g_vtable + 2, 4, &b) || !protect(g_vtable + 6, 4, &s) || !protect(g_vtable + 7, 4, &r)) { note("The plug-in could not be installed."); g_failed = true; return false; }
   g_ready = true; note("Plug-in installed."); raiseLimits(); return true;
}

static void convert() {
   std::wstring exe = std::wstring(g_dir) + L"VRoid\\VRoid Converter.exe"; if (GetFileAttributesW(exe.c_str()) == INVALID_FILE_ATTRIBUTES) { note("VRoid Converter.exe is missing."); return; }
   std::wstring cmd = L"\"" + exe + L"\" --auto"; std::vector<wchar_t> c(cmd.begin(), cmd.end()); c.push_back(0); STARTUPINFOW si; memset(&si, 0, sizeof si); si.cb = sizeof si; PROCESS_INFORMATION pi;
   if (!CreateProcessW(exe.c_str(), c.data(), nullptr, nullptr, FALSE, 0, nullptr, (std::wstring(g_dir) + L"VRoid").c_str(), &si, &pi)) { note("The converter could not be started (error %lu).", GetLastError()); return; }
   WaitForSingleObject(pi.hProcess, INFINITE); DWORD code = 0; GetExitCodeProcess(pi.hProcess, &code); if (code) note("The converter reported a problem; see \"Converter log.txt\"."); CloseHandle(pi.hThread); CloseHandle(pi.hProcess);
}

static bool g_wanted;
extern "C" HRESULT WINAPI DirectInput8Create(HINSTANCE h, DWORD v, REFIID r, LPVOID* o, IUnknown* u) {
   if (g_wanted && !g_ready && !g_failed) install();                 // in case the program image was not ready earlier
   typedef HRESULT(WINAPI * F)(HINSTANCE, DWORD, REFIID, LPVOID*, IUnknown*); return g_realCreate ? F(g_realCreate)(h, v, r, o, u) : E_FAIL;
}

BOOL WINAPI DllMain(HINSTANCE self, DWORD why, LPVOID) {
   if (why != DLL_PROCESS_ATTACH) return TRUE;
   DisableThreadLibraryCalls(self); GetModuleFileNameW(self, g_dir, MAX_PATH); g_dir[MAX_PATH - 1] = 0; if (wchar_t* s = wcsrchr(g_dir, L'\\')) s[1] = 0;
   wchar_t me[MAX_PATH] = L""; GetModuleFileNameW(self, me, MAX_PATH); me[MAX_PATH - 1] = 0; const wchar_t* mine = wcsrchr(me, L'\\'); mine = mine ? mine + 1 : me;
   WIN32_FIND_DATAW fd; HANDLE f = FindFirstFileW((std::wstring(g_dir) + L"dinput8_*.dll").c_str(), &fd);      // pass DirectInput on to another mod's dinput8_name.dll
   if (f != INVALID_HANDLE_VALUE) { do if (_wcsicmp(fd.cFileName, mine)) g_real = LoadLibraryW((std::wstring(g_dir) + fd.cFileName).c_str()); while (!g_real && FindNextFileW(f, &fd)); FindClose(f); }
   if (!g_real) { wchar_t sys[MAX_PATH]; UINT n = GetSystemDirectoryW(sys, MAX_PATH); if (n && n < MAX_PATH - 14) g_real = LoadLibraryW((std::wstring(sys) + L"\\dinput8.dll").c_str()); }
   if (g_real) g_realCreate = GetProcAddress(g_real, "DirectInput8Create");
   wchar_t exe[MAX_PATH] = L""; GetModuleFileNameW(nullptr, exe, MAX_PATH); exe[MAX_PATH - 1] = 0; const wchar_t* n = wcsrchr(exe, L'\\'); n = n ? n + 1 : exe;
   if (_wcsicmp(n, L"BattlefrontII.exe")) return TRUE;               // launcher or tools: stay a plain pass-through
   convert(); if (loadManifest()) { g_wanted = true; install(); }
   return TRUE;
}
