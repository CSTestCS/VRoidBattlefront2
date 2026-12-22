// Stand-in for BattlefrontII.exe: lays out the few engine structures the plug-in touches at their real addresses, with the behaviour
// documented by the community decompilation, then plays a couple of "missions". Build:
// i686-w64-mingw32-g++ -std=c++17 -O1 -Wl,--image-base,0x400000 -Wl,--disable-dynamicbase -o BattlefrontII.exe tests/mockgame.cpp
// and run it from a GameData folder that has the stock-like test data described in main().
#include <windows.h>
#include <cstdio>
#include <cstring>
#include <cstdlib>
#include <cstdint>
#include <map>
#include <string>
#include <vector>
#include <set>
typedef uint32_t u32; typedef uint8_t u8;
#define THISCALL __attribute__((thiscall))
static char g_space[0x01e64000 - 0x00410000];                       // .bss covering the engine's address range
static char kName[] = "ReadDataFile"; struct Reg { const char* n; u32 f; }; __attribute__((used)) Reg kTable[3] = {{"Other", 0x500000}, {kName, 0x0058AC50}, {0, 0}};
static int fails; 
#define CHECK(c, ...) do { bool ok_ = (c); if (!ok_) { ++fails; printf("FAIL %d: %s ", __LINE__, #c); printf(__VA_ARGS__); printf("\n"); } } while (0)
static u32 fnv(const char* s) { u32 h = 0x811c9dc5; for (; *s; ++s) { h ^= u8(*s) | 0x20; h *= 0x01000193; } return h; }
static void jump(u32 at, void* f) { u8 b[9] = {0x55, 0x8b, 0xec, 0x5d, 0xe9}; u32 r = u32(uintptr_t(f)) - (at + 9); memcpy(b + 5, &r, 4); memcpy((void*)uintptr_t(at), b, 9); }

// --- a miniature Lua stack ---
struct Val { int t = 0; std::string s; int(__cdecl* f)(void*) = 0; std::vector<std::string> tab; size_t it = 0; };
struct State { std::vector<Val> v; size_t base = 0; } S;
static Val& idx(int i) { return i > 0 ? S.v[S.base + i - 1] : S.v[S.v.size() + i]; }
static void __cdecl l_closure(void*, int(__cdecl* f)(void*), int) { Val v; v.t = 6; v.f = f; S.v.push_back(v); }
static void __cdecl l_lstr(void*, const char* p, size_t n) { Val v; v.t = 4; v.s.assign(p, n); S.v.push_back(v); }
static const char* __cdecl l_tostr(void*, int i, size_t*) { return idx(i).s.c_str(); }
static int __cdecl l_top(void*) { return int(S.v.size() - S.base); }
static void __cdecl l_settop(void*, int n) { size_t want = n >= 0 ? S.base + n : S.v.size() + n + 1; S.v.resize(want); }
static int __cdecl l_type(void*, int i) { return idx(i).t; }
static void __cdecl l_nil(void*) { S.v.push_back(Val()); }
static int __cdecl l_next(void*, int i) { Val& t = idx(i); if (S.v.back().t == 0) t.it = 0; S.v.pop_back(); Val& u = S.v[S.base + i - 1]; if (u.it >= u.tab.size()) return 0; Val k; k.t = 3; Val x; x.t = 4; x.s = u.tab[u.it++]; S.v.push_back(k); S.v.push_back(x); return 1; }
static int __cdecl l_pcall(void* st, int na, int, int) { size_t f = S.v.size() - na - 1, old = S.base; auto fn = S.v[f].f; S.base = f + 1; fn(st); S.v.resize(f); S.base = old; return 0; }

// --- level loading: walks the chunks like the engine and remembers names ---
static std::set<std::string> models, textures; static std::map<u32, u32*> skeletons; static std::vector<std::string> opened;
static bool walk(const u8* b, u32 n) {
   for (u32 o = 0; o + 8 <= n;) {
      o = (o + 3) & ~3u; if (o + 8 > n) break; u32 id, l; memcpy(&id, b + o, 4); memcpy(&l, b + o + 4, 4); if (o + 8 + l > n) return false; const u8* d = b + o + 8;
      if (!memcmp(&id, "ucfb", 4)) return walk(d, l);
      if (!memcmp(&id, "modl", 4) || !memcmp(&id, "tex_", 4)) { CHECK(!memcmp(d, "NAME", 4), "name first"); std::string s((const char*)d + 8); (id == 0x6c646f6d ? models : textures).insert(s); }
      if (!memcmp(&id, "zaf_", 4)) { const u8* p = 0; u32 cnt = 0; std::string nm; for (u32 k = 0; k + 8 < l; ++k) { if (!memcmp(d + k, "LEKS", 4)) { p = d + k; u32 z; memcpy(&z, d + k + 4, 4); cnt = z / 52; } if (!memcmp(d + k, "NIBZ", 4) || !memcmp(d + k, "BIN_", 4)) {} }
         CHECK(p && cnt > 10 && cnt < 200, "joints %u", cnt); u32 h; memcpy(&h, d, 4); (void)h; u32* sk = (u32*)calloc(1, 64); sk[1] = cnt; std::string base = opened.back(); size_t q = base.find_last_of('\\'); base = base.substr(q + 1); base.resize(base.size() - 4); skeletons[fnv(base.c_str())] = sk; }
      o += 8 + l;
   }
   return true;
}
static int __cdecl readData(void* st) {
   std::string f = l_tostr(st, 1, 0); size_t c = f.find(';'); if (c != std::string::npos) f.resize(c); std::string p = "data\\_lvl_pc\\" + f; CHECK(p.size() < 256, "path"); opened.push_back(f);
   if (f.find("VRoid") == std::string::npos) return 0; FILE* h = fopen(p.c_str(), "rb"); CHECK(h, "open %s", p.c_str()); if (!h) return 0; std::vector<u8> b; u8 t[65536]; size_t n; while ((n = fread(t, 1, sizeof t, h)) > 0) b.insert(b.end(), t, t + n); fclose(h);
   CHECK(walk(b.data(), u32(b.size())), "chunks of %s", p.c_str()); return 0;
}

// --- soldier classes; field order as in EntitySoldierClass, distances arbitrary ---
struct Bank { char name[32]; u32 hash; int parent, low; }; static Bank* banks = (Bank*)0x007e9440; static int& nb = *(int*)0x007e9430; static int& nm = *(int*)0x007e906c;
struct Cls { void** vt; void* node[4]; Cls* parent; u32 id; int net; u32 pad[300]; u32 model, modelLow; float speed; u32 pad2[200]; u32* skel; u32 mU, mL; u32* skelLow; void* addon; u32 pad3[60]; float rootScale; float x; u32 bank; u32 tail[40]; int posts; };
struct Ent { void** vt; u32 id; Cls* cls; }; static void* entVt[24]; static u32 defSkel[16], defLow[16], wookLow[16]; static std::vector<Cls*> all;
static void* THISCALL getClass(Ent* e) { return e->cls; }
static void* THISCALL derive(Cls* b, u32 id) { Cls* c = (Cls*)malloc(sizeof(Cls)); *c = *b; c->id = id; c->parent = b; c->posts = 0; all.push_back(c); return c; }
static void* THISCALL build(Cls* c, const void*) { Ent* e = new Ent{entVt, 1, c}; return e; }
static int addBank(const char* n, const char* par) { for (int i = 0; i < nb; ++i) if (banks[i].hash == fnv(n)) return i; int p = 0; if (par && !strcmp(par, n)) p = nb; else if (par) { p = -1; for (int i = 0; i < nb; ++i) if (banks[i].hash == fnv(par)) p = i; if (p < 0) return -1; } if (nb >= 16) return -1; Bank& b = banks[nb]; strcpy(b.name, n); b.hash = fnv(n); b.parent = p; b.low = 0; return nb++; }
static void THISCALL setProp(Cls* c, u32 p, const char* v) {
   if (p == 0x47C86B4A) { CHECK(models.count(v) || v[0] != 'v', "model %s", v); c->model = fnv(v); c->skel = defSkel; c->skelLow = defLow; c->mU = 1; c->mL = 2; }
   else if (p == 0xA490EBA1) { CHECK(models.count(v) || v[0] != 'v', "low model %s", v); c->modelLow = fnv(v); }
   else if (p == 0x7012F6CD) { char b[257]; strcpy(b, v); char* n = strtok(b, " "); char* par = strtok(0, " "); auto s = skeletons.find(fnv(n)); if (s != skeletons.end()) { c->skel = s->second; c->mU = 5; c->mL = 9; c->bank = u32(addBank(n, par)); } }
   else if (p == 0x4CACC3D0) sscanf(v, "%f", &c->rootScale); else if (p == 0x86DF0364) sscanf(v, "%f", &c->speed);
}
static void THISCALL post(Cls* c) { ++c->posts; nm += c->bank > 0 ? 0 : 0; }
static void lua(const char* f, std::vector<std::string> names, bool table = false) {   // what a mission script does
   S.v.clear(); S.base = 0; l_lstr(0, f, strlen(f)); if (table) { Val t; t.t = 5; t.tab = names; S.v.push_back(t); } else for (auto& n : names) l_lstr(0, n.c_str(), n.size()); size_t top = S.v.size();
   ((int(__cdecl*)(void*))uintptr_t(kTable[1].f))(&S); CHECK(S.v.size() == top, "stack changed");
}
static void** vt = (void**)0x0079d2a4;
static Cls* unit(const char* name, u32 bank = 0) {                   // what the game does for an 'entc' chunk
   static Cls root; root.vt = vt; root.skel = defSkel; root.skelLow = defLow; root.rootScale = 1; Cls* c = ((Cls * (THISCALL*)(Cls*, u32)) vt[1])(&root, fnv(name));
   auto sp = (void(THISCALL*)(Cls*, u32, const char*))vt[6]; sp(c, 0x47C86B4A, "imp_inf_trooper"); sp(c, 0xA490EBA1, "imp_inf_trooper_low1"); sp(c, 0x86DF0364, "7.5"); c->bank = bank; if (bank) c->skelLow = wookLow; c->addon = malloc(4);
   ((void(THISCALL*)(Cls*))vt[7])(c); return c;
}
static std::map<u32, int> spawn(Cls* c, int n) { std::map<u32, int> r; for (int i = 0; i < n; ++i) { Ent* e = ((Ent * (THISCALL*)(Cls*, const void*)) vt[2])(c, 0); ++r[e->cls->model]; CHECK(((void*(THISCALL*)(Ent*))e->vt[9])(e) == c, "class query"); CHECK(((void*(THISCALL*)(Ent*))e->vt[10])(e) == c, "class query const"); delete e; } return r; }

static LONG WINAPI crashed(EXCEPTION_POINTERS* e) { printf("CRASH %08lx at %p\n", e->ExceptionRecord->ExceptionCode, e->ExceptionRecord->ExceptionAddress); fflush(stdout); TerminateProcess(GetCurrentProcess(), 3); return 0; }
int main(int argc, char** argv) {
   setvbuf(stdout, 0, _IONBF, 0); SetUnhandledExceptionFilter(crashed);
   bool late = argc > 1 && !strcmp(argv[1], "late"); DWORD old; CHECK(uintptr_t(g_space) < 0x443000, "space at %p", g_space); if (fails) return 9;
   HMODULE di = late ? LoadLibraryA("dinput8.dll") : 0; VirtualProtect(g_space, sizeof g_space, PAGE_EXECUTE_READWRITE, &old);
   u32 lf[] = {0x69bf30, 0x69c000, 0x69c5b0, 0x69bba0, 0x69c400, 0x69c680, 0x69be70, 0x69c040, 0x69beb0}; void* lp[] = {(void*)l_closure, (void*)l_lstr, (void*)l_tostr, (void*)l_top, (void*)l_settop, (void*)l_type, (void*)l_next, (void*)l_nil, (void*)l_pcall}; for (int i = 0; i < 9; ++i) jump(lf[i], lp[i]);
   jump(0x58AC50, (void*)readData); jump(0x4fa900, (void*)derive); jump(0x4fa970, (void*)build); jump(0x4f82e0, (void*)setProp); jump(0x4f67c0, (void*)post); jump(0x443ef0, (void*)getClass); jump(0x443f00, (void*)getClass);
   vt[1] = (void*)0x4fa900; vt[2] = (void*)0x4fa970; vt[6] = (void*)0x4f82e0; vt[7] = (void*)0x4f67c0; vt[0] = vt[3] = vt[4] = vt[5] = (void*)0x500000; for (auto& e : entVt) e = (void*)0x500000; entVt[9] = (void*)0x443ef0; entVt[10] = (void*)0x443f00; defSkel[1] = 41; defLow[1] = 14; wookLow[1] = 14; nb = 0; addBank("human", "human");
   if (!late) di = LoadLibraryA("dinput8.dll"); CHECK(di, "plug-in did not load (%lu)", GetLastError()); if (!di) return 1;
   auto create = (HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, void*))GetProcAddress(di, "DirectInput8Create"); IID iid = {0xBF798030, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}}; void* o = 0; HRESULT hr = create(GetModuleHandleA(0), 0x800, iid, &o, 0); CHECK(hr == 0 && o, "DirectInput8Create %08lx", hr);
   CHECK(vt[2] != (void*)0x4fa970, "hooks missing");

   for (int mission = 0; mission < 3; ++mission) {
      for (Cls* c : all) free(c); all.clear(); models.clear(); textures.clear(); skeletons.clear(); opened.clear(); nb = 1; nm = 6;
      lua("ingame.lvl", {}); lua("SIDE\\imp.lvl", {"imp_inf_rifleman", "imp_inf_rifleman_snow"}); size_t files = opened.size(); CHECK(files == 4, "%u files", unsigned(files)); lua("SIDE\\rep.lvl", {"rep_inf_ep3_rifleman", "rep_inf_ep3_engineer"}, true); CHECK(opened.size() == files + 3, "%u", unsigned(opened.size()));
      CHECK(models.size() == 6 && textures.size() >= 3, "%u models", unsigned(models.size()));
      Cls *a = unit("imp_inf_rifleman"), *b = unit("imp_inf_rifleman_snow"), *r = unit("rep_inf_ep3_rifleman"), *e = unit("rep_inf_ep3_engineer"); CHECK(nb == 2 && !strcmp(banks[1].name + 0, banks[1].name) && banks[1].parent == 0 && banks[1].name[0] == 'w', "banks %d", nb);
      auto x = spawn(a, 1000); CHECK(x.size() == 2 && !x.count(a->model), "%u kinds", unsigned(x.size())); for (auto& k : x) CHECK(k.second > 400, "uneven %d", k.second); CHECK(spawn(b, 50).size() == 2, "snow"); auto y = spawn(r, 50); CHECK(y.size() == 1 && !y.count(r->model), "clone"); CHECK(spawn(e, 20).count(e->model) == 1, "engineer must stay original");
      for (Cls* c : all) if (c->parent == a || c->parent == b || c->parent == r) { CHECK(c->id == c->parent->id && c->posts == 1 && !c->addon && c->skel != defSkel && c->skelLow == defLow && c->modelLow != c->parent->modelLow && c->mU == 5 && c->speed == 7.5f, "variant"); CHECK(c->bank == (c->parent == r ? 1u : 0u), "bank %u", c->bank); CHECK(c->rootScale > .8f && c->rootScale < 1.3f, "scale %f", c->rootScale); }
      ((void(THISCALL*)(Cls*, u32, const char*))vt[6])(a, 0x86DF0364, "9"); ((void(THISCALL*)(Cls*, u32, const char*))vt[6])(a, 0x47C86B4A, "imp_inf_trooper"); for (Cls* c : all) if (c->parent == a) CHECK(c->speed == 9 && c->model != a->model, "forwarded property");
      if (mission == 1) { *(u8*)0x01E62EA9 = 1; CHECK(spawn(a, 20).count(a->model) == 1, "multiplayer build"); lua("ingame.lvl", {}); size_t n = opened.size(); lua("SIDE\\imp.lvl", {"imp_inf_rifleman"}); CHECK(opened.size() == n + 1, "multiplayer load"); *(u8*)0x01E62EA9 = 0; }
   }
   // a unit with its own bank and far skeleton, and a full bank table
   for (Cls* c : all) free(c); all.clear(); skeletons.clear(); nb = 1; nm = 6; lua("ingame.lvl", {}); lua("SIDE\\imp.lvl", {"imp_inf_rifleman"}); while (nb < 16) { char q[8]; sprintf(q, "b%d", nb); addBank(q, "human"); } Cls* w = unit("imp_inf_rifleman", 3); CHECK(nb == 16, "banks"); int seen = 0; for (Cls* c : all) if (c->parent == w) { ++seen; CHECK(c->bank == 3 && c->skelLow == wookLow, "own bank kept"); } CHECK(seen == 2, "%d", seen);
   printf(fails ? "%d FAILED\n" : "mock game: all checks passed\n", fails); return fails != 0;
}
