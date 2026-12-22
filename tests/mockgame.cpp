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
#include <cmath>
#include <algorithm>
typedef uint32_t u32; typedef uint8_t u8;
#define THISCALL __attribute__((thiscall))
__asm__(".section .init,\"x\"\n.globl _g_low\n_g_low: .space 0x8000, 0xcc\n.text\n"); extern "C" u8 g_low[];   // keeps 0x401000 - 0x409000 free for engine code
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

// --- renderer: RedModel, RedSegment, RedSkeleton and RedPose with the engine's field order ---
struct RSkel { void *pose, *inv, *conn; u32* names; u32 n, hash; }; struct RSeg { void* vt; float box[6]; u32 material; u32 pad[40]; };
struct RModel { void** vt; float matrix[16]; u32 hasXf, hash, flags, drawBytes; float box[6], sphere[4], total[6]; RSeg** segs; int nseg; u32 strip; u32 hard; RSkel* skel; int bones; void* shadow; int refs; };
struct RPose { int count; u32 t[256]; void* skel; }; static u32* g_models = (u32*)0x0093ebdc; static void* g_rvt[32]; static RSkel* g_lastSkel;
static u32 crcOf(const char* s) { static u32 T[256]; if (!T[1]) for (u32 i = 0; i < 256; ++i) { u32 c = i << 24; for (int k = 0; k < 8; ++k) c = c & 0x80000000u ? c << 1 ^ 0x04C11DB7 : c << 1; T[i] = c; } u32 c = ~0u; for (; *s; ++s) { u8 b = u8(*s); if (b >= 'A' && b <= 'Z') b += 32; c = c << 8 ^ T[c >> 24 ^ b]; } return ~c; }
static void put(u32* t, u32 slots, u32 h, u32 v) { u32 i = h & (slots - 1); while (t[i] && t[i] != h) i = (i - 1) & (slots - 1); t[i] = h; t[slots + i] = v; }
static u32 get(const u32* t, u32 slots, u32 h) { u32 i = h & (slots - 1); while (t[i] && t[i] != h) i = (i - 1) & (slots - 1); return t[i] ? t[slots + i] : 0; }
struct Draw { std::string what; RModel* m; int segs; u32 flags; float tip[3]; bool complete, bodyOnly; }; static std::vector<Draw> draws;
static void THISCALL modelRender(RModel* m, const float* w, RPose* p, const u32* color, u32 flags, void* shading) {
   CHECK(color && *color == 0x11223344 && shading == (void*)0x77 && w, "render arguments"); Draw d; d.m = m; d.segs = m->nseg; d.flags = flags; d.complete = true; d.bodyOnly = true; d.tip[0] = d.tip[1] = d.tip[2] = 0; if (!p) return; p->skel = m->skel;
   for (u32 i = 1; i < m->skel->n; ++i) { const float* x = (const float*)uintptr_t(get(p->t, 128, m->skel->names[i])); if (!x) d.complete = false; else { for (int k = 0; k < 16; ++k) if (!(x[k] > -1e5f && x[k] < 1e5f)) d.complete = false; for (int k = 0; k < 3; ++k) d.tip[k] += x[12 + k]; } }
   draws.push_back(d);
}
static const u8* sub(const u8* d, u32 l, const char* tag, u32* n) { for (u32 o = 0; o + 8 <= l;) { u32 k; memcpy(&k, d + o + 4, 4); if (!memcmp(d + o, tag, 4)) { *n = k; return d + o + 8; } o += 8 + ((k + 3) & ~3u); } *n = 0; return 0; }
static void readModel(const char* id, const u8* d, u32 l) {
   u32 n; if (!memcmp(id, "skel", 4)) { const u8* i = sub(d, l, "INFO", &n); RSkel* s = new RSkel(); s->hash = fnv((const char*)i); memcpy(&s->n, i + strlen((const char*)i) + 1, 4); CHECK(s->n <= 127, "bones %u", s->n); s->names = new u32[s->n]; const char* q = (const char*)sub(d, l, "NAME", &n); std::set<u32> u; for (u32 k = 0; k < s->n; ++k) { s->names[k] = crcOf(q); u.insert(s->names[k]); q += strlen(q) + 1; } CHECK(u.size() == s->n, "duplicate bones"); g_lastSkel = s; return; }
   RModel* m = new RModel(); m->vt = g_rvt; m->hash = fnv((const char*)sub(d, l, "NAME", &n)); m->skel = g_lastSkel; std::vector<RSeg*> v;
   for (u32 o = 0; o + 8 <= l;) { u32 k; memcpy(&k, d + o + 4, 4); if (!memcmp(d + o, "segm", 4)) { RSeg* g = new RSeg(); u32 z; g->material = fnv((const char*)sub(d + o + 8, k, "MNAM", &z)); v.push_back(g); const u8* b = sub(d + o + 8, k, "BMAP", &z); u32 c; memcpy(&c, b, 4); CHECK(c <= 15, "palette %u", c); for (u32 q = 0; q < c; ++q) CHECK(b[4 + q] < g_lastSkel->n, "palette bone"); } o += 8 + ((k + 3) & ~3u); }
   m->nseg = int(v.size()); CHECK(m->nseg <= 512, "segments"); m->segs = new RSeg*[v.size()]; for (size_t i = 0; i < v.size(); ++i) m->segs[i] = v[i]; if (v.size() > 2) std::swap(m->segs[0], m->segs[v.size() - 1]); put(g_models, 1024, m->hash, u32(uintptr_t(m)));
}

// --- level loading: walks the chunks like the engine and remembers names ---
static std::set<std::string> models, textures; static std::map<u32, u32*> skeletons; static std::vector<std::string> opened;
static bool walk(const u8* b, u32 n) {
   for (u32 o = 0; o + 8 <= n;) {
      o = (o + 3) & ~3u; if (o + 8 > n) break; u32 id, l; memcpy(&id, b + o, 4); memcpy(&l, b + o + 4, 4); if (o + 8 + l > n) return false; const u8* d = b + o + 8;
      if (!memcmp(&id, "ucfb", 4)) return walk(d, l);
      if (!memcmp(&id, "modl", 4) || !memcmp(&id, "tex_", 4)) { CHECK(!memcmp(d, "NAME", 4), "name first"); std::string s((const char*)d + 8); (id == 0x6c646f6d ? models : textures).insert(s); }
      if (!memcmp(&id, "skel", 4) || !memcmp(&id, "modl", 4)) readModel((const char*)&id, d, l);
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
   for (int i = 1; i < argc; ++i) if (!strncmp(argv[i], "reserve=", 8)) for (int k = atoi(argv[i] + 8) / 50; k > 0; --k) VirtualAlloc(0, 50u << 20, MEM_RESERVE, PAGE_NOACCESS);   // imitates a map that needs much memory
   setvbuf(stdout, 0, _IONBF, 0); SetUnhandledExceptionFilter(crashed);
   bool late = argc > 1 && !strcmp(argv[1], "late"); DWORD old; CHECK(uintptr_t(g_space) < 0x443000, "space at %p", g_space); if (fails) return 9;
   HMODULE di = late ? LoadLibraryA("dinput8.dll") : 0; VirtualProtect(g_space, sizeof g_space, PAGE_EXECUTE_READWRITE, &old);
   u32 lf[] = {0x69bf30, 0x69c000, 0x69c5b0, 0x69bba0, 0x69c400, 0x69c680, 0x69be70, 0x69c040, 0x69beb0}; void* lp[] = {(void*)l_closure, (void*)l_lstr, (void*)l_tostr, (void*)l_top, (void*)l_settop, (void*)l_type, (void*)l_next, (void*)l_nil, (void*)l_pcall}; for (int i = 0; i < 9; ++i) jump(lf[i], lp[i]);
   jump(0x58AC50, (void*)readData); jump(0x4fa900, (void*)derive); jump(0x4fa970, (void*)build); jump(0x4f82e0, (void*)setProp); jump(0x4f67c0, (void*)post); jump(0x443ef0, (void*)getClass); jump(0x443f00, (void*)getClass);
   vt[1] = (void*)0x4fa900; vt[2] = (void*)0x4fa970; vt[6] = (void*)0x4f82e0; vt[7] = (void*)0x4f67c0; vt[0] = vt[3] = vt[4] = vt[5] = (void*)0x500000; for (auto& e : entVt) e = (void*)0x500000; for (auto& e : g_rvt) e = (void*)0x500000; jump(0x6c4490, (void*)modelRender); { u8 j[5] = {0xE9}; u32 r = 0x6c4490 - (0x500100 + 5); memcpy(j + 1, &r, 4); memcpy((void*)0x500100, j, 5); } g_rvt[1] = (void*)0x500100;
   VirtualProtect(g_low, 0x8000, PAGE_EXECUTE_READWRITE, &old); CHECK(uintptr_t(g_low) <= 0x407000, "low %p", g_low); struct { u32 a, v; } code[] = {{0x6bc7f2, 0x4650}, {0x6bc7e6, 0x9c40}, {0x6b0283, 0x8bef50}, {0x6b02f1, 0x8bef50}, {0x6b89a9, 0x8bef50}, {0x407593, 0x8bef50}, {0x6b028c, 0xbf6}, {0x6b02f9, 0xbf6}, {0x407598, 0xbf5}, {0x407711, 0x320}, {0x407681, 0x200}}; for (auto& c : code) memcpy((void*)uintptr_t(c.a), &c.v, 4); entVt[9] = (void*)0x443ef0; entVt[10] = (void*)0x443f00; defSkel[1] = 41; defLow[1] = 14; wookLow[1] = 14; nb = 0; addBank("human", "human");
   if (!late) di = LoadLibraryA("dinput8.dll"); CHECK(di, "plug-in did not load (%lu)", GetLastError()); if (!di) return 1;
   auto create = (HRESULT(WINAPI*)(HINSTANCE, DWORD, REFIID, LPVOID*, void*))GetProcAddress(di, "DirectInput8Create"); IID iid = {0xBF798030, 0x483A, 0x4DA2, {0xAA, 0x99, 0x5D, 0x64, 0xED, 0x36, 0x97, 0x00}}; void* o = 0; HRESULT hr = create(GetModuleHandleA(0), 0x800, iid, &o, 0); CHECK(hr == 0 && o, "DirectInput8Create %08lx", hr);
   CHECK(vt[2] != (void*)0x4fa970, "hooks missing"); CHECK(*(u32*)0x6bc7f2 == 180000 && *(u32*)0x6b028c == 65536 && *(u32*)0x407598 == 65535 && *(u32*)0x6b0283 == *(u32*)0x407593 && *(u32*)0x6b0283 % 16 == 0 && *(u32*)0x6b0283 != 0x8bef50, "limits");

   for (int mission = 0; mission < 3; ++mission) {
      for (Cls* c : all) free(c); all.clear(); models.clear(); textures.clear(); skeletons.clear(); opened.clear(); memset(g_models, 0, 8192); nb = 1; nm = 6;
      lua("ingame.lvl", {}); lua("SIDE\\imp.lvl", {"imp_inf_rifleman", "imp_inf_rifleman_snow"}); size_t files = opened.size(); CHECK(files == 6, "%u files", unsigned(files)); lua("SIDE\\rep.lvl", {"rep_inf_ep3_rifleman", "rep_inf_ep3_engineer"}, true); CHECK(opened.size() == files + 4, "%u", unsigned(opened.size()));
      CHECK(models.size() == 12 && textures.size() >= 5, "%u models %u textures", unsigned(models.size()), unsigned(textures.size()));
      Cls *a = unit("imp_inf_rifleman"), *b = unit("imp_inf_rifleman_snow"), *r = unit("rep_inf_ep3_rifleman"), *e = unit("rep_inf_ep3_engineer"); CHECK(nb == 2 && !strcmp(banks[1].name + 0, banks[1].name) && banks[1].parent == 0 && banks[1].name[0] == 'w', "banks %d", nb);
      auto x = spawn(a, 1000); CHECK(x.size() == 2 && !x.count(a->model), "%u kinds", unsigned(x.size())); for (auto& k : x) CHECK(k.second > 400, "uneven %d", k.second); CHECK(spawn(b, 50).size() == 2, "snow"); auto y = spawn(r, 50); CHECK(y.size() == 1 && !y.count(r->model), "clone"); CHECK(spawn(e, 20).count(e->model) == 1, "engineer must stay original");
      for (Cls* c : all) if (c->parent == a || c->parent == b || c->parent == r) { CHECK(c->id == c->parent->id && c->posts == 1 && !c->addon && c->skel != defSkel && c->skelLow == defLow && c->modelLow != c->parent->modelLow && c->mU == 5 && c->speed == 7.5f, "variant"); CHECK(c->bank == (c->parent == r ? 1u : 0u), "bank %u", c->bank); CHECK(c->rootScale > .8f && c->rootScale < 1.3f, "scale %f", c->rootScale); }
      ((void(THISCALL*)(Cls*, u32, const char*))vt[6])(a, 0x86DF0364, "9"); ((void(THISCALL*)(Cls*, u32, const char*))vt[6])(a, 0x47C86B4A, "imp_inf_trooper"); for (Cls* c : all) if (c->parent == a) CHECK(c->speed == 9 && c->model != a->model, "forwarded property");
      // --- hair and cloth ---
      { std::set<RModel*> mains; for (Cls* c : all) if (c->parent == a || c->parent == b || c->parent == r) { mains.insert((RModel*)uintptr_t(get(g_models, 1024, c->model))); mains.insert((RModel*)uintptr_t(get(g_models, 1024, c->modelLow))); } CHECK(mains.size() == 6 && !mains.count(0), "%u", unsigned(mains.size()));
        static float id[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; static const u32 color = 0x11223344;
        for (RModel* m : mains) {
           RPose p; memset(&p, 0, sizeof p); static float bones[128][16]; for (u32 i = 0; i < m->skel->n; ++i) { memcpy(bones[i], id, 64); bones[i][13] = 1; put(p.t, 128, m->skel->names[i], u32(uintptr_t(bones[i]))); } int total = m->nseg; float w[16]; memcpy(w, id, 64); w[12] = 300; float first[3] = {0}, moved = 0; size_t per = 0;
           for (int frame = 0; frame < 12; ++frame) { draws.clear(); w[14] = frame * .15f; ((void(THISCALL*)(RModel*, const float*, RPose*, const u32*, u32, void*))m->vt[1])(m, w, &p, &color, 0x10001, (void*)0x77); per = draws.size(); CHECK(per >= 2 && draws[0].m == m && draws[0].segs < total && m->nseg == total && draws[0].flags == 0x10001, "main draw %u", unsigned(per)); for (auto& d : draws) CHECK(d.complete, "bones missing"); for (size_t i = 1; i < per; ++i) CHECK(draws[i].flags == 1 && draws[i].m != m, "part");
              if (!frame) memcpy(first, draws[1].tip, 12); else for (int k = 0; k < 3; ++k) moved = std::max(moved, std::fabs(draws[1].tip[k] - first[k])); Sleep(12); }
           CHECK(moved > .003f, "nothing moved (%f)", moved);
           auto last = draws; float mir[16]; memcpy(mir, w, 64); mir[5] = -1; mir[13] = -5; draws.clear(); ((void(THISCALL*)(RModel*, const float*, RPose*, const u32*, u32, void*))m->vt[1])(m, mir, &p, &color, 1, (void*)0x77); CHECK(draws.size() == per && !memcmp(draws[1].tip, last[1].tip, 12), "reflection differs");
           draws.clear(); ((void(THISCALL*)(RModel*, const float*, RPose*, const u32*, u32, void*))m->vt[1])(m, w, 0, &color, 1, (void*)0x77); CHECK(m->nseg == total, "no pose");
        } }
      if (mission == 1) { *(u8*)0x01E62EA9 = 1; CHECK(spawn(a, 20).count(a->model) == 1, "multiplayer build"); lua("ingame.lvl", {}); size_t n = opened.size(); lua("SIDE\\imp.lvl", {"imp_inf_rifleman"}); CHECK(opened.size() == n + 1, "multiplayer load"); *(u8*)0x01E62EA9 = 0; }
   }
   // a unit with its own bank and far skeleton, and a full bank table
   for (Cls* c : all) free(c); all.clear(); skeletons.clear(); memset(g_models, 0, 8192); nb = 1; nm = 6; lua("ingame.lvl", {}); lua("SIDE\\imp.lvl", {"imp_inf_rifleman"}); while (nb < 16) { char q[8]; sprintf(q, "b%d", nb); addBank(q, "human"); } Cls* w = unit("imp_inf_rifleman", 3); CHECK(nb == 16, "banks"); int seen = 0; for (Cls* c : all) if (c->parent == w) { ++seen; CHECK(c->bank == 3 && c->skelLow == wookLow, "own bank kept"); } CHECK(seen == 2, "%d", seen);
   printf(fails ? "%d FAILED\n" : "mock game: all checks passed\n", fails); return fails != 0;
}
