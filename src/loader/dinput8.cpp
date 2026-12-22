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

typedef uint32_t u32; typedef uint8_t u8;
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
struct AvatarInfo { std::string id; bool low = false; float scale = 1; };
static std::vector<AvatarInfo> g_avatars; static std::vector<std::string> g_anims;
static std::map<u32, std::vector<Use>> g_units; static std::multimap<u32, u32> g_subs; static bool g_original;
static const size_t kPerUnit = 8, kPerMission = 40;

static bool loadManifest() {
   FILE* f = _wfopen((std::wstring(g_dir) + L"VRoid\\Cache\\manifest.txt").c_str(), L"rb"); if (!f) { note("No converted avatars found."); return false; }
   std::string t; char b[4096]; size_t n; while ((n = fread(b, 1, sizeof b, f)) > 0) t.append(b, n); fclose(f);
   if (t.compare(0, 11, "vroidbf2 1\n")) { note("The manifest has an unknown version."); return false; }
   for (size_t i = 0; i < t.size();) {
      size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size(); std::string l = t.substr(i, e - i); i = e + 1; char w[64]; int a = 0; float s = 1; u32 h = 0, k = 0;
      if (sscanf(l.c_str(), "original %d", &a) == 1) g_original = a != 0;
      else if (sscanf(l.c_str(), "avatar %63s %d %f", w, &a, &s) == 3) { AvatarInfo v; v.id = w; v.low = a != 0; v.scale = s; g_avatars.push_back(v); }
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

static void forget(void* c) {
   auto b = g_base.find(c); if (b != g_base.end()) { auto v = g_variants.find(b->second); if (v != g_variants.end()) v->second.erase(std::remove(v->second.begin(), v->second.end(), c), v->second.end()); g_base.erase(b); }
   auto i = g_variants.find(c); if (i != g_variants.end()) { for (void* v : i->second) g_base.erase(v); g_variants.erase(i); }
}
static void newMission() { g_variants.clear(); g_base.clear(); g_loaded.clear(); g_missionAvatars.clear(); g_chosen.clear(); }

static bool loadLevel(void* st, const std::string& id) {
   if (g_loaded.count(id)) return true;
   std::wstring w(id.begin(), id.end()); if (GetFileAttributesW((std::wstring(g_dir) + L"VRoid\\Cache\\" + w + L".lvl").c_str()) == INVALID_FILE_ATTRIBUTES) { note("Missing file %s.lvl", id.c_str()); return false; }
   std::string p = "..\\..\\VRoid\\Cache\\" + id + ".lvl"; int top = L.gettop(st);
   L.pushcclosure(st, g_readData, 0); L.pushlstring(st, p.c_str(), p.size()); int e = L.pcall(st, 1, 0, 0); L.settop(st, top);
   if (e) { note("The game could not load %s.lvl", id.c_str()); return false; }
   g_loaded.insert(id); return true;
}

static void prepareUnits(void* st, const std::set<u32>& names) {
   for (u32 n : names) for (auto r = g_subs.equal_range(n); r.first != r.second; ++r.first) {
      u32 unit = r.first->second; if (g_chosen.count(unit) || !g_units.count(unit)) continue;
      auto all = g_units[unit]; for (size_t i = all.size(); i > 1; --i) std::swap(all[i - 1], all[rnd() % i]);
      auto& out = g_chosen[unit];
      for (auto& u : all) {
         if (out.size() >= kPerUnit) break; if (!g_missionAvatars.count(u.avatar) && g_missionAvatars.size() >= kPerMission) continue;
         if (!loadLevel(st, g_avatars[size_t(u.avatar)].id)) continue; g_missionAvatars.insert(u.avatar); Use v = u; if (v.anims >= 0 && !loadLevel(st, g_anims[size_t(v.anims)])) v.anims = -1; out.push_back(v);
      }
      note("  unit %08x: %zu avatar(s) loaded", unit, out.size());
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
      if (int(b) == newBank && (a <= 32 || a == ~0u)) bank.push_back(int(i * 4));
   }
   if (skel.size() != 1) { note("Avatars switched off: skeleton field not recognised (%zu candidates).", skel.size()); return false; }
   bank.erase(std::remove_if(bank.begin(), bank.end(), [&](int o) { return o <= skel[0] + 16; }), bank.end());
   if (bank.size() != 1) { note("Avatars switched off: animation field not recognised (%zu candidates).", bank.size()); return false; }
   g_skelOffset = skel[0]; g_bankOffset = bank[0]; note("Fields: skeleton +%x, animation bank +%x", unsigned(g_skelOffset), unsigned(g_bankOffset)); return true;
}

static const char* bankName(u32 i) {
   if (i >= 16 || int(i) >= bankCount()) return nullptr; const char* p = (const char*)at(0x007e9440) + i * 0x2c;
   size_t n = strnlen(p, 32); return n && n < 32 && *(const u32*)(p + 32) == pblHash(p) ? p : nullptr;
}

static void* makeVariant(void* base, u32 classId, const Use& use) {
   const AvatarInfo& a = g_avatars[size_t(use.avatar)]; void* v = g_derive(base, classId); if (!v) return nullptr;
   u32 unitBank = g_bankOffset >= 0 ? field(base, g_bankOffset) : 0;
   g_setProp(v, P_Geometry, a.id.c_str()); if (a.low) g_setProp(v, P_GeometryLow, (a.id + "l").c_str());

   // Registering the avatar's name as an animation bank is the game's own way to give a class a special skeleton. The bank
   // entry itself is not wanted (there are only 16), so it is taken back straight away.
   std::vector<u32> before(window(v) / 4); memcpy(before.data(), v, before.size() * 4);
   int banks = bankCount(); g_setProp(v, P_Animation, a.id.c_str()); bankCount() = banks;
   if (g_skelOffset < 0) { if (!locate(v, before, banks < 16 ? banks : -1)) { g_failed = true; return nullptr; } unitBank = field(base, g_bankOffset); }
   if (field(v, g_skelOffset) == before[size_t(g_skelOffset) / 4]) { note("  %s: the skeleton was not accepted", a.id.c_str()); return nullptr; }
   field(v, g_bankOffset) = unitBank; u32 skeleton = field(v, g_skelOffset);
   field(v, g_skelOffset + 12) = field(base, g_skelOffset + 12);     // far-away skeleton: the unit's own
   field(v, g_skelOffset + 16) = 0;                                  // animated add-ons belong to the original model

   if (use.anims >= 0) {
      const std::string& n = g_anims[size_t(use.anims)]; const char* parent = bankName(unitBank); bool known = false; for (int i = 0; i < bankCount(); ++i) { const char* b = bankName(u32(i)); known |= b && !_stricmp(b, n.c_str()); }
      if (parent && (known || (bankCount() <= 11 && mapCount() <= 16))) {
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
   g_ready = true; note("Plug-in installed."); return true;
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
