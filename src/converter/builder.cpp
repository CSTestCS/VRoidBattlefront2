// Finds the player's avatars and clips, converts what changed and writes the manifest for the game plug-in.
#include "builder.h"
#include <atomic>
#include <mutex>
#include <thread>
extern std::string g_log;
static const char* const kVersion = "VRoidBF2 converter 2";

const UnitFolder kUnits[] = {
   {"Republic", "Clone Trooper", "rep_inf_ep?_rifleman* rep_inf_rifleman*"}, {"Republic", "Heavy Trooper", "rep_inf_ep?_rocketeer*"}, {"Republic", "Clone Engineer", "rep_inf_ep?_engineer*"},
   {"Republic", "Clone Sharpshooter", "rep_inf_ep?_sniper*"}, {"Republic", "Clone Commander", "rep_inf_ep?_officer*"}, {"Republic", "Jet Trooper", "rep_inf_ep?_jettrooper*"},
   {"Republic", "Clone Pilot", "rep_inf_ep?_pilot*"}, {"Republic", "Clone Marine", "rep_inf_ep?_marine*"},
   {"Republic", "Hero - Obi-Wan Kenobi", "rep_hero_*obiwan*"}, {"Republic", "Hero - Yoda", "rep_hero_yoda*"}, {"Republic", "Hero - Mace Windu", "rep_hero_macewindu*"}, {"Republic", "Hero - Anakin Skywalker", "rep_hero_*anakin*"},
   {"Republic", "Hero - Aayla Secura", "rep_hero_aalya* rep_hero_aayla*"}, {"Republic", "Hero - Ki-Adi-Mundi", "rep_hero_kiyadimundi* rep_hero_kiadimundi*"},
   {"CIS", "Super Battle Droid", "cis_inf_rifleman*"}, {"CIS", "Assault Droid", "cis_inf_rocketeer*"}, {"CIS", "Engineer Droid", "cis_inf_engineer*"}, {"CIS", "Assassin Droid", "cis_inf_sniper*"}, {"CIS", "MagnaGuard", "cis_inf_officer*"},
   {"CIS", "Droid Pilot", "cis_inf_pilot*"}, {"CIS", "Droid Marine", "cis_inf_marine*"},
   {"CIS", "Hero - Darth Maul", "cis_hero_darthmaul*"}, {"CIS", "Hero - Count Dooku", "cis_hero_countdooku*"}, {"CIS", "Hero - General Grievous", "cis_hero_grievous*"}, {"CIS", "Hero - Jango Fett", "cis_hero_jangofett*"},
   {"Rebel Alliance", "Rebel Soldier", "all_inf_rifleman* all_inf_soldier*"}, {"Rebel Alliance", "Vanguard", "all_inf_rocketeer* all_inf_vanguard*"}, {"Rebel Alliance", "Smuggler", "all_inf_engineer* all_inf_smuggler*"}, {"Rebel Alliance", "Marksman", "all_inf_sniper* all_inf_marksman*"},
   {"Rebel Alliance", "Bothan Spy", "all_inf_officer*"}, {"Rebel Alliance", "Wookiee Warrior", "all_inf_wookiee*"}, {"Rebel Alliance", "Rebel Pilot", "all_inf_pilot*"}, {"Rebel Alliance", "Rebel Marine", "all_inf_marine*"},
   {"Rebel Alliance", "Hero - Luke Skywalker", "all_hero_luke*"}, {"Rebel Alliance", "Hero - Han Solo", "all_hero_hansolo*"}, {"Rebel Alliance", "Hero - Princess Leia", "all_hero_leia*"}, {"Rebel Alliance", "Hero - Chewbacca", "all_hero_chewbacca*"},
   {"Empire", "Stormtrooper", "imp_inf_rifleman*"}, {"Empire", "Shock Trooper", "imp_inf_rocketeer*"}, {"Empire", "Imperial Engineer", "imp_inf_engineer*"}, {"Empire", "Scout Trooper", "imp_inf_sniper*"}, {"Empire", "Imperial Officer", "imp_inf_officer*"},
   {"Empire", "Dark Trooper", "imp_inf_dark_trooper*"}, {"Empire", "Imperial Pilot", "imp_inf_pilot*"}, {"Empire", "Imperial Marine", "imp_inf_marine*"},
   {"Empire", "Hero - Darth Vader", "imp_hero_darthvader*"}, {"Empire", "Hero - Emperor Palpatine", "imp_hero_emperor*"}, {"Empire", "Hero - Boba Fett", "imp_hero_bobafett*"},
   {"Locals", "Gungan", "gun_inf_*"}, {"Locals", "Ewok", "ewk_inf_*"}, {"Locals", "Jawa", "jaw_inf_* jwa_inf_* des_inf_jawa*"}, {"Locals", "Tusken Raider", "tus_inf_* des_inf_tusken*"}, {"Locals", "Wookiee", "wok_inf_*"}, {"Locals", "Geonosian", "geo_inf_* gen_inf_*"}, {"Locals", "Gamorrean Guard", "gam_inf_*"},
   {"Republic", "_All Republic soldiers", "rep_inf_*"}, {"CIS", "_All CIS soldiers", "cis_inf_*"}, {"Rebel Alliance", "_All Rebel soldiers", "all_inf_*"}, {"Empire", "_All Imperial soldiers", "imp_inf_*"},
};
const size_t kUnitCount = sizeof kUnits / sizeof *kUnits;

static bool matches(const std::string& patterns, const std::string& name) {
   size_t i = 0; while (i < patterns.size()) { size_t e = patterns.find(' ', i); if (e == std::string::npos) e = patterns.size(); std::string p = patterns.substr(i, e - i), n = name;
      for (size_t k = 0; k < p.size() && k < n.size() && p[k] != '*'; ++k) if (p[k] == '?') n[k] = '?';
      if (!p.empty() && wildcard(p.c_str(), n.c_str())) return true; i = e + 1; }
   return false;
}
void createFolders(const fs::path& gd) {
   for (size_t i = 0; i < kUnitCount; ++i) fs::create_directories(gd / "VRoid" / "Units" / kUnits[i].faction / kUnits[i].unit);
   fs::create_directories(gd / "VRoid" / "Units" / "Custom"); fs::create_directories(gd / "VRoid" / "Animations"); fs::create_directories(gd / "VRoid" / "Cache");
}

namespace {
struct Settings { Options o; bool includeOriginal = false, enabled = true; };
Settings readSettings(const fs::path& f) {
   Settings s; std::string t; try { auto b = readFile(f); t.assign(b.begin(), b.end()); } catch (Error&) { return s; }
   for (size_t i = 0; i < t.size();) {
      size_t e = t.find('\n', i); if (e == std::string::npos) e = t.size(); std::string l = t.substr(i, e - i); i = e + 1; size_t c = l.find(';'); if (c != std::string::npos) l.resize(c);
      size_t q = l.find('='); if (q == std::string::npos) continue; std::string k = lower(trim(l.substr(0, q))), v = lower(trim(l.substr(q + 1))); int n = atoi(v.c_str()); bool b = v == "yes" || v == "true" || v == "on" || n != 0;
      if (k == "texturesize") s.o.textureSize = n <= 0 ? 4096 : n <= 256 ? 256 : n <= 512 ? 512 : n <= 1024 ? 1024 : n <= 2048 ? 2048 : n <= 4096 ? 4096 : 8192;   // "full"
      else if (k == "triangles") s.o.triangles = n <= 0 ? 0 : std::max(n, 500); else if (k == "distanttriangles") s.o.lowTriangles = n <= 0 ? 0 : std::max(n, 100);
      else if (k == "physics") s.o.physics = b;
      else if (k == "includeoriginal") s.includeOriginal = b; else if (k == "enabled") s.enabled = b;
   }
   return s;
}
struct Clip { fs::path path; ClipSlot slot; u64 hash = 0; };
using Clips = std::map<std::string, Clip>;                               // "weapon_slot" -> file
struct Entry { fs::path vrm; Clips clips; };
struct Folder { std::string label, patterns; bool catchAll = false, custom = false; std::vector<Entry> entries; };

std::vector<fs::path> list(const fs::path& d, const char* ext, bool dirs = false) {
   std::vector<fs::path> r; std::error_code ec; for (fs::directory_iterator it(d, ec), end; !ec && it != end; it.increment(ec)) { std::error_code e2; if (dirs ? it->is_directory(e2) : it->is_regular_file(e2) && lower(u8s(it->path().extension())) == ext) r.push_back(it->path()); }
   std::sort(r.begin(), r.end()); return r;
}
void readClips(const fs::path& d, Clips& into, int* problems) {
   for (auto& f : list(d, ".fbx")) { ClipSlot s; if (!parseSlot(u8s(f.stem()), s)) { if (problems) { ++*problems; logf("PROBLEM: %s - this file name is not an animation slot; see the README for the names", u8s(f.filename()).c_str()); } continue; } into[s.weapon + "_" + s.slot] = {f, s, 0}; }
}
std::vector<Folder> scan(const fs::path& root, int* problems) {
   Clips global; readClips(root / "Animations", global, problems); std::vector<Folder> r;
   auto one = [&](const fs::path& d, Folder f) {
      Clips base = global; readClips(d, base, problems); for (auto& s : list(d, "", true)) if (lower(u8s(s.filename())) == "animations") readClips(s, base, problems);
      for (auto& v : list(d, ".vrm")) f.entries.push_back({v, base});
      for (auto& s : list(d, "", true)) { if (lower(u8s(s.filename())) == "animations") continue; Clips own = base; auto vs = list(s, ".vrm"); if (!vs.empty()) readClips(s, own, problems); for (auto& v : vs) f.entries.push_back({v, own}); }
      if (!f.entries.empty()) r.push_back(f);
   };
   for (size_t i = 0; i < kUnitCount; ++i) one(root / "Units" / kUnits[i].faction / kUnits[i].unit, {std::string(kUnits[i].faction) + " / " + kUnits[i].unit, kUnits[i].patterns, kUnits[i].unit[0] == '_', false, {}});
   for (auto& d : list(root / "Units" / "Custom", "", true)) { auto n = lower(u8s(d.filename())); one(d, {"Custom / " + n, n, false, true, {}}); }
   return r;
}
u64 stamp(const fs::path& f, u64 h) { std::error_code ec; auto s = u8s(f); u64 v[2] = {u64(fs::file_size(f, ec)), u64(fs::last_write_time(f, ec).time_since_epoch().count())}; h = hash64(s.data(), s.size(), h); return hash64(v, sizeof v, h); }
}

BuildReport buildAll(const fs::path& gd, bool force, const Progress& progress) {
   const fs::path root = gd / "VRoid", cache = root / "Cache", lvl = gd / "data" / "_lvl_pc"; BuildReport R; createFolders(gd);
   Settings set = readSettings(root / "Settings.ini");
   auto folders = scan(root, nullptr); if (!set.enabled) folders.clear();
   std::vector<fs::path> sides = list(lvl / "side", ".lvl");
   // ---- anything changed? ----
   u64 fp = hash64(kVersion, strlen(kVersion)); { int v[6] = {set.o.textureSize, set.o.triangles, set.o.lowTriangles, set.o.physics, set.includeOriginal, set.enabled}; fp = hash64(v, sizeof v, fp); }
   for (auto& f : folders) for (auto& e : f.entries) { fp = hash64(f.label.data(), f.label.size(), fp); fp = stamp(e.vrm, fp); for (auto& c : e.clips) { fp = hash64(c.first.data(), c.first.size(), fp); fp = stamp(c.second.path, fp); } }
   { int bad = 0; std::string old = g_log; scan(root, &bad); g_log = old; fp = hash64(&bad, sizeof bad, fp); }
   if (!folders.empty()) for (auto& s : sides) fp = stamp(s, fp);
   const std::string stampText = strf("%016llx", (unsigned long long)fp);
   if (!force) try { auto b = readFile(cache / "stamp.txt"); if (trim(std::string(b.begin(), b.end())) == stampText && fs::exists(cache / "manifest.txt")) { R.upToDate = true; return R; } } catch (Error&) {}

   g_log.clear(); logf("%s", kVersion); scan(root, &R.problems); progress(0, "Reading game files...");
   struct Job { std::string id, tex; fs::path vrm; std::shared_ptr<UnitRig> rig; bool ok = false, low = false; float scale = 1; };
   struct AnimJob { std::string name; const Clips* clips; std::shared_ptr<UnitRig> rig; bool ok = false; };
   struct Use { std::string id, anim; }; struct Unit { u32 hash; std::set<u32> subs; std::string name, label; std::vector<Use> uses; };
   std::map<std::string, Job> jobs; std::map<std::string, AnimJob> anims; std::vector<Unit> units; std::string manifest;
   if (!folders.empty()) {
      GameData G; std::set<fs::path> loaded;
      auto load = [&](const fs::path& p) { if (!loaded.insert(p).second) return; try { G.addFile(p); } catch (std::exception& e) { logf("note: %s", e.what()); } };
      if (sides.empty()) throw Error("The game's unit files (data\\_lvl_pc\\side) were not found. The VRoid folder has to be inside the game's GameData folder, next to BattlefrontII.exe.");
      load(lvl / "ingame.lvl"); for (auto& s : sides) load(s);
      auto have = [&](const char* n) { try { G.skeleton(n); return true; } catch (Error&) { return false; } };
      if (!have("human")) for (auto& f : list(lvl, ".lvl")) { load(f); if (have("human")) break; }
      bool needAddons = false; for (auto& f : folders) if (f.custom) { bool found = false; for (auto* c : G.soldiers()) found |= c->name == f.patterns; needAddons |= !found; }
      if (needAddons) for (auto& a : list(gd / "addon", "", true)) for (auto& s : list(a / "data" / "_lvl_pc" / "side", ".lvl")) load(s);

      std::map<std::string, std::shared_ptr<UnitRig>> rigs; std::map<fs::path, u64> hashes; std::set<std::string> taken;
      auto fileHash = [&](const fs::path& p) { auto it = hashes.find(p); if (it != hashes.end()) return it->second; auto b = readFile(p); return hashes[p] = hash64(b.data(), b.size()); };
      auto soldiers = G.soldiers(); logf("%zu soldier classes found in the game files", soldiers.size());
      { std::string all; for (auto* c : soldiers) all += c->name + "\r\n"; writeText(cache / "unit names found.txt", all); }
      for (int pass = 0; pass < 2; ++pass) for (auto& f : folders) {
         if (f.catchAll != (pass == 1)) continue; bool any = false; std::string why;
         for (auto* c : soldiers) {
            if (!matches(f.patterns, c->name) || (pass == 1 && taken.count(c->name))) continue;
            UnitInfo info = G.resolve(*c); if (info.geometry.empty()) continue;          // abstract parent class
            any = true; std::shared_ptr<UnitRig> rig; std::string rk = info.geometry + "|" + info.geometryLow + "|" + info.skeleton + "|" + strf("%g", info.rootScale);
            try { auto it = rigs.find(rk); if (it == rigs.end()) it = rigs.emplace(rk, std::make_shared<UnitRig>(loadUnitRig(G, info))).first; rig = it->second; }
            catch (std::exception& e) { if (pass == 0) { ++R.problems; logf("PROBLEM: %s (%s) keeps its original look: %s", f.label.c_str(), c->name.c_str(), e.what()); } continue; }
            taken.insert(c->name); Unit u{nameHash(c->name), info.subs, c->name, f.label, {}};
            for (auto& e : f.entries) try {
               const u64 h0 = fileHash(e.vrm); u64 h = h0; u64 k[3] = {h, rig->key, 0}; h = hash64(k, sizeof k, hash64(kVersion, strlen(kVersion))); int ov[4] = {set.o.textureSize, set.o.triangles, set.o.lowTriangles, set.o.physics}; h = hash64(ov, sizeof ov, h);
               u64 th = hash64(&h0, 8, hash64(kVersion, strlen(kVersion))); th = hash64(ov, sizeof(int), th);
               std::string id = strf("v%010llx", (unsigned long long)(h & 0xffffffffffull)), an;
               Job& j = jobs[id]; if (j.id.empty()) { j.id = id; j.tex = strf("t%010llx", (unsigned long long)(th & 0xffffffffffull)); j.vrm = e.vrm; j.rig = rig; }
               if (!e.clips.empty()) {
                  u64 ch = hash64(rig->zaf.data(), rig->zaf.size(), hash64(&rig->info.rootScale, sizeof(float), hash64(kVersion, strlen(kVersion)))); for (auto& cl : e.clips) { ch = hash64(cl.first.data(), cl.first.size(), ch); u64 q = fileHash(cl.second.path); ch = hash64(&q, 8, ch); }
                  an = strf("w%08llx", (unsigned long long)((ch ^ ch >> 32) & 0xffffffffull)); auto& aj = anims[an]; if (aj.name.empty()) aj = {an, &e.clips, rig, false};
               }
               u.uses.push_back({id, an});
            } catch (std::exception& ex) { ++R.problems; logf("PROBLEM: %s", ex.what()); }
            units.push_back(u);
         }
         if (!any && !f.catchAll) { ++R.problems; logf("PROBLEM: %s - this unit was not found in the game files", f.label.c_str()); }
      }

      // ---- convert, one VRM at a time per worker ----
      std::map<fs::path, std::vector<Job*>> byVrm; size_t total = 0;
      for (auto& kv : jobs) { Job& j = kv.second; if (!force) try { auto b = readFile(cache / (j.id + ".txt")); std::string t(b.begin(), b.end()); int low = 0; if (fs::exists(cache / (j.id + ".lvl")) && fs::exists(cache / (j.tex + ".lvl")) && fs::exists(cache / (j.tex + "h.lvl")) && sscanf(t.c_str(), "%f %d", &j.scale, &low) == 2) { j.low = low; j.ok = true; continue; } } catch (Error&) {} byVrm[j.vrm].push_back(&j); ++total; }
      std::vector<std::pair<fs::path, std::vector<Job*>>> work(byVrm.begin(), byVrm.end()); std::atomic<size_t> next{0}, done{0}; std::mutex mu;
      auto worker = [&] {
         for (size_t i; (i = next++) < work.size();) {
            std::string name = u8s(work[i].first.filename()); { std::lock_guard<std::mutex> l(mu); progress(.05f + .85f * float(done) / float(std::max<size_t>(total, 1)), "Converting " + name + "..."); }
            try {
               Avatar A = loadVrm(readFile(work[i].first), set.o); size_t tr = 0, lt = 0; for (auto& g : A.groups) tr += g.idx.size() / 3; for (auto& g : A.lowGroups) lt += g.idx.size() / 3;
               logf("%s: %zu triangles, %zu near / %zu far; %zu texture pages; %zu spring bones, %zu colliders", name.c_str(), A.sourceTris, tr, lt, A.pages.size(), A.springs.size(), A.colliders.size());
               { Bytes full, half; const std::string& t = work[i].second[0]->tex; writePages(A, t, full, half); for (auto& p : A.pages) Bytes().swap(p.img.px); writeFile(cache / (t + ".lvl"), full); writeFile(cache / (t + "h.lvl"), half); }
               for (Job* j : work[i].second) {
                  try { auto r = rigAvatar(A, *j->rig, j->id, j->tex); std::error_code pe; if (r.physics.empty()) fs::remove(cache / (j->id + ".phy"), pe); else writeText(cache / (j->id + ".phy"), r.physics); writeFile(cache / (j->id + ".lvl"), r.lvl); writeText(cache / (j->id + ".txt"), strf("%f %d", r.rootScale, int(j->rig->hasLow))); j->scale = r.rootScale; j->low = j->rig->hasLow; j->ok = true; }
                  catch (std::exception& e) { std::lock_guard<std::mutex> l(mu); ++R.problems; logf("PROBLEM: %s on %s: %s", name.c_str(), j->rig->info.geometry.c_str(), e.what()); }
                  ++done; std::lock_guard<std::mutex> l(mu); progress(.05f + .85f * float(done) / float(std::max<size_t>(total, 1)), "Converting " + name + "...");
               }
            } catch (std::exception& e) { std::lock_guard<std::mutex> l(mu); ++R.problems; done += work[i].second.size(); logf("PROBLEM: %s: %s", name.c_str(), e.what()); }
         }
      };
      unsigned nt = std::min({4u, std::max(1u, std::thread::hardware_concurrency()), unsigned(std::max<size_t>(1, work.size()))}); std::vector<std::thread> pool; for (unsigned t = 1; t < nt; ++t) pool.emplace_back(worker); worker(); for (auto& t : pool) t.join();

      for (auto& kv : anims) {
         AnimJob& a = kv.second; if (!force && fs::exists(cache / (a.name + ".lvl"))) { a.ok = true; continue; } progress(.92f, "Converting animations..."); std::vector<Anim> all;
         for (auto& c : *a.clips) try { auto v = retargetClip(readFile(c.second.path), c.second.slot, *a.rig, a.name); logf("%s -> %s, %d frames", u8s(c.second.path.filename()).c_str(), c.first.c_str(), v[0].frames); for (auto& x : v) all.push_back(std::move(x)); }
         catch (std::exception& e) { ++R.problems; logf("PROBLEM: %s: %s", u8s(c.second.path.filename()).c_str(), e.what()); }
         if (all.empty()) continue;
         // A clip placed directly on an "alert" slot wins over the copy made from its relaxed twin.
         std::map<std::string, Anim> uniq; for (auto& x : all) { bool direct = a.clips->count(x.name.substr(a.name.size() + 1, x.name.size() - a.name.size() - 6)) > 0; if (direct || !uniq.count(x.name)) uniq[x.name] = x; } all.clear(); for (auto& e : uniq) all.push_back(e.second);
         Writer w; size_t f = w.begin("ucfb"); writeRawChunk(w, "zaf_", patchZaf(a.rig->zaf, a.name, {})); writeAnimBank(w, a.name, all); w.end(f); writeFile(cache / (a.name + ".lvl"), w.b); a.ok = true;
      }
   }
   // ---- manifest ----
   manifest = strf("vroidbf2 2\noriginal %d\n", int(set.includeOriginal)); std::map<std::string, int> ai, ni; std::set<std::string> keep{"manifest.txt", "stamp.txt", "unit names found.txt"};
   for (auto& kv : jobs) if (kv.second.ok) { int n = int(ai.size()); ai[kv.first] = n; manifest += strf("avatar %s %d %f %s\n", kv.first.c_str(), int(kv.second.low), kv.second.scale, kv.second.tex.c_str()); keep.insert(kv.first + ".phy"); keep.insert(kv.second.tex + ".lvl"); keep.insert(kv.second.tex + "h.lvl"); keep.insert(kv.first + ".lvl"); keep.insert(kv.first + ".txt"); }
   for (auto& kv : anims) if (kv.second.ok) { int n = int(ni.size()); ni[kv.first] = n; manifest += strf("anims %s %s\n", kv.first.c_str(), kv.second.rig->info.skeleton.c_str()); keep.insert(kv.first + ".lvl"); }
   for (auto& u : units) { std::string l; int n = 0; for (auto& x : u.uses) if (ai.count(x.id)) { l += strf(" %d:%d", ai[x.id], ni.count(x.anim) ? ni[x.anim] : -1); ++n; } if (!n) continue; manifest += strf("unit %08x %d%s\n", u.hash, n, l.c_str()); for (u32 s : u.subs) manifest += strf("sub %08x %08x\n", s, u.hash); ++R.units; logf("%s (%s): %d avatar%s", u.label.c_str(), u.name.c_str(), n, n == 1 ? "" : "s"); }
   R.avatars = int(ai.size()); writeText(cache / "manifest.txt", manifest); writeText(cache / "stamp.txt", stampText);
   std::error_code ec; for (auto& e : fs::directory_iterator(cache, ec)) { auto n = u8s(e.path().filename()); auto x = u8s(e.path().extension()); if (!keep.count(n) && (x == ".lvl" || x == ".txt" || x == ".phy" || x == ".tmp")) { std::error_code e2; fs::remove(e.path(), e2); } }
   progress(1, "Done"); return R;
}
