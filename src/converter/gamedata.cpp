#include "gamedata.h"

void eachChunk(const u8* p, const u8* e, const std::function<void(const char*, const u8*, u32)>& f) {
   while (e - p >= 8) {
      u32 n; memcpy(&n, p + 4, 4);
      if (n > size_t(e - p - 8)) return;
      char tag[5] = {char(p[0]), char(p[1]), char(p[2]), char(p[3]), 0};
      f(tag, p + 8, n);
      size_t adv = 8 + ((size_t(n) + 3) & ~size_t(3));
      if (adv >= size_t(e - p)) return;
      p += adv;
   }
}
static std::string cstr(const u8* d, u32 n) { size_t k = 0; while (k < n && d[k]) ++k; return std::string((const char*)d, k); }
static bool is(const char* a, const char* b) { return !memcmp(a, b, 4); }

void GameData::addFile(const fs::path& path) {
   auto b = std::make_shared<Bytes>(readFile(path));
   if (b->size() < 8 || memcmp(b->data(), "ucfb", 4)) return;
   files_.push_back(b);
   scan(b->data() + 8, b->data() + b->size(), 0, 0);
}

void GameData::scan(const u8* p, const u8* e, u32 sub, int depth) {
   Chunk lastSkel;
   eachChunk(p, e, [&](const char* t, const u8* d, u32 n) {
      if (is(t, "lvl_") && n > 8 && depth < 4) {
         u32 h; memcpy(&h, d, 4); scan(d + 8, d + n, depth ? sub : h, depth + 1);
      } else if (is(t, "ucfb") && depth < 4) scan(d, d + n, sub, depth + 1);
      else if (is(t, "skel")) lastSkel = {d, n};
      else if (is(t, "modl")) {
         std::string name; eachChunk(d, d + n, [&](const char* k, const u8* q, u32 m) { if (is(k, "NAME")) name = cstr(q, m); });
         models_.emplace(nameHash(name), Mdl{{d, n}, lastSkel});
      } else if (is(t, "gmod")) {
         std::string name, l0, l1; eachChunk(d, d + n, [&](const char* k, const u8* q, u32 m) { if (is(k, "NAME")) name = cstr(q, m); if (is(k, "LOD0")) l0 = cstr(q, m); if (is(k, "LOD1") || (is(k, "LOD2") && l1.empty())) l1 = cstr(q, m); });
         lod0_.emplace(nameHash(name), l0.empty() ? l1 : l0);
      } else if (is(t, "zaf_")) {
         eachChunk(d, d + n, [&](const char* k, const u8* q, u32 m) { if (is(k, "NAME")) zafs_.emplace(nameHash(cstr(q, m)), Chunk{d, n}); });
      } else if (is(t, "entc")) {
         EntClass c; c.file = int(files_.size()) - 1;
         eachChunk(d, d + n, [&](const char* k, const u8* q, u32 m) {
            if (is(k, "BASE")) c.base = lower(cstr(q, m));
            else if (is(k, "TYPE")) c.name = lower(cstr(q, m));
            else if (is(k, "PROP") && m > 4) { u32 h; memcpy(&h, q, 4); c.props.emplace_back(h, cstr(q + 4, m - 4)); }
         });
         auto& slot = classes_[c.name];
         if (slot.name.empty()) slot = c;
         if (sub) slot.subs.insert(sub);
      }
   });
}

std::vector<const EntClass*> GameData::soldiers() const {
   std::vector<const EntClass*> r;
   for (auto& kv : classes_) {
      const EntClass* c = &kv.second;
      for (int guard = 0; c && guard < 16; ++guard) {
         if (c->base == "soldier") { r.push_back(&kv.second); break; }
         auto it = classes_.find(c->base); c = it == classes_.end() ? nullptr : &it->second;
      }
   }
   return r;
}

UnitInfo GameData::resolve(const EntClass& cls) const {
   std::vector<const EntClass*> chain; const EntClass* c = &cls;
   while (c && chain.size() < 16) { chain.push_back(c); auto it = classes_.find(c->base); c = it == classes_.end() ? nullptr : &it->second; }
   UnitInfo u; u.className = cls.name; u.subs = cls.subs; u.subs.insert(nameHash(cls.name));
   auto first = [](const std::string& s) { auto t = trim(s); return lower(t.substr(0, t.find(' '))); };
   for (size_t i = chain.size(); i-- > 0;) for (auto& p : chain[i]->props) switch (p.first) {
      case 0x47C86B4A: u.geometry = first(p.second); u.skeleton = "human"; u.skeletonLow = "humanlz"; break;
      case 0xA490EBA1: u.geometryLow = first(p.second); break;
      case 0x7012F6CD: case 0x98557A5E: if (zafs_.count(nameHash(first(p.second)))) u.skeleton = first(p.second); break;
      case 0x55F297D2: case 0x1ECC7E0D: if (zafs_.count(nameHash(first(p.second)))) u.skeletonLow = first(p.second); break;
      case 0x4CACC3D0: { float v = strtof(p.second.c_str(), nullptr); if (v > 0.05f && v < 20) u.rootScale = v; break; }
   }
   return u;
}

// Decodes skinned vertices of one segment (uncompressed preferred, compressed as fallback).
static void readSegment(const u8* d, u32 n, StockModel& m, bool rigid) {
   struct VB { u32 count, stride, flags; const u8* p; size_t n; }; VB best{0, 0, 0, nullptr, 0};
   std::vector<u8> bmap; std::vector<u16> idx; u32 prim = 0; int rigidBone = 0;
   eachChunk(d, d + n, [&](const char* t, const u8* q, u32 k) {
      if (is(t, "INFO") && k >= 12) memcpy(&prim, q, 4);
      else if (is(t, "BMAP") && k > 4) bmap.assign(q + 4, q + k);
      else if (is(t, "BNAM")) rigidBone = std::max(0, m.find(boneCrc(cstr(q, k))));
      else if (is(t, "IBUF") && k > 4) { idx.resize((k - 4) / 2); memcpy(idx.data(), q + 4, idx.size() * 2); u32 c; memcpy(&c, q, 4); idx.resize(std::min<size_t>(idx.size(), c)); }
      else if (is(t, "VBUF") && k > 12) {
         VB v; memcpy(&v.count, q, 4); memcpy(&v.stride, q + 4, 4); memcpy(&v.flags, q + 8, 4); v.p = q + 12; v.n = k - 12;
         if (size_t(v.count) * v.stride > v.n || v.stride < 8) return;
         if (!best.p || ((best.flags & 0xF000) && !(v.flags & 0xF000))) best = v;
      }
   });
   if (!best.p) return;
   size_t base = m.verts.size(); const u32 f = best.flags;
   for (u32 i = 0; i < best.count; ++i) {
      Reader r(best.p + size_t(i) * best.stride, best.stride); StockVertex v{}; v.w[0] = 1;
      if (f & 0x1000) { float c[3]; for (float& x : c) x = (r.get<i16>() + 32768) / 65535.0f; r.get<i16>(); for (int a = 0; a < 3; ++a) v.pos[a] = m.boxMin[a] + (m.boxMax[a] - m.boxMin[a]) * c[a]; }
      else { v.pos.x = r.get<float>(); v.pos.y = r.get<float>(); v.pos.z = r.get<float>(); }
      if (f & 8) {
         if (f & 0x2000) { u32 c = r.get<u32>(); v.w[0] = float(c >> 16 & 255) / 255; v.w[1] = float(c >> 8 & 255) / 255; }
         else { v.w[0] = r.get<float>(); v.w[1] = r.get<float>(); }
         v.w[2] = std::max(0.f, 1 - v.w[0] - v.w[1]);
      }
      u8 bi[3] = {0, 0, 0}; bool skinned = false;
      if (f & 4) { u32 c = r.get<u32>(); bi[0] = u8(c >> 16); bi[1] = u8(c >> 8); bi[2] = u8(c); skinned = true; }
      if (f & 0x20) {
         if (f & 0x4000) { u32 c = r.get<u32>(); v.nrm = {float(c >> 16 & 255) / 127.5f - 1, float(c >> 8 & 255) / 127.5f - 1, float(c & 255) / 127.5f - 1}; }
         else { v.nrm.x = r.get<float>(); v.nrm.y = r.get<float>(); v.nrm.z = r.get<float>(); }
      }
      for (int k = 0; k < 3; ++k) {
         size_t b = skinned && bi[k] < bmap.size() ? bmap[bi[k]] : size_t(rigidBone);
         if (b >= m.bones.size()) b = 0;
         v.bone[k] = m.bones.empty() ? 0 : boneCrc(m.bones[b]);
         if (!(f & 8) && rigid && !k && !m.world.empty()) { v.pos = m.world[b].p + m.world[b].q.rot(v.pos); v.nrm = m.world[b].q.rot(v.nrm); }
      }
      m.verts.push_back(v);
   }
   auto tri = [&](u32 a, u32 b, u32 c) {
      if (a >= best.count || b >= best.count || c >= best.count || a == b || b == c || a == c) return;
      auto &A = m.verts[base + a], &B = m.verts[base + b], &C = m.verts[base + c];
      float s = dot(cross(B.pos - A.pos, C.pos - A.pos), A.nrm + B.nrm + C.nrm);
      if (s != 0) m.windingVotes += s > 0 ? 1 : -1;
   };
   if (prim == 4) for (size_t i = 0; i + 2 < idx.size(); i += 3) tri(idx[i], idx[i + 1], idx[i + 2]);
   if (prim == 5) for (size_t i = 0; i + 2 < idx.size(); ++i) i & 1 ? tri(idx[i + 1], idx[i], idx[i + 2]) : tri(idx[i], idx[i + 1], idx[i + 2]);
}

StockModel GameData::model(const std::string& geometry) const {
   auto g = lod0_.find(nameHash(geometry));
   auto it = models_.find(nameHash(g != lod0_.end() && !g->second.empty() ? g->second : geometry));
   if (it == models_.end()) it = models_.find(nameHash(geometry));
   if (it == models_.end()) throw Error("model '" + geometry + "' was not found in the game files");
   if (!it->second.skel) throw Error("model '" + geometry + "' has no skeleton");
   StockModel m; std::vector<Xform> local;
   std::vector<std::string> parents;
   { const Chunk& s = it->second.skel; u32 count = 0;
     eachChunk(s.p, s.p + s.n, [&](const char* t, const u8* d, u32 n) {
        Reader r(d, n);
        if (is(t, "INFO")) { r.str(); count = r.get<u32>(); if (count > 256) throw Error("bad skeleton"); }
        else if (is(t, "NAME")) for (u32 i = 0; i < count; ++i) m.bones.push_back(r.str());
        else if (is(t, "PRNT")) for (u32 i = 0; i < count; ++i) parents.push_back(r.str());
        else if (is(t, "XFRM")) for (u32 i = 0; i < count; ++i) {
           V3 a[4]; for (V3& v : a) { v.x = r.get<float>(); v.y = r.get<float>(); v.z = r.get<float>(); }
           local.push_back({fromAxes(norm(a[0]), norm(a[1]), norm(a[2])), a[3]});
        }
     });
     if (local.size() != m.bones.size() || parents.size() != m.bones.size() || m.bones.empty()) throw Error("bad skeleton"); }
   size_t nb = m.bones.size(); m.parent.assign(nb, -1); m.world.resize(nb);
   for (size_t i = 0; i < nb; ++i) if (!parents[i].empty()) for (size_t j = 0; j < nb; ++j) if (j != i && lower(m.bones[j]) == lower(parents[i])) m.parent[i] = int(j);
   for (size_t i = 0; i < nb; ++i) {
      Xform x = local[i]; int guard = 0;
      for (int p = m.parent[i]; p >= 0 && guard < 256; p = m.parent[size_t(p)], ++guard) x = compose(local[size_t(p)], x);
      m.world[i] = x;
   }
   const Chunk& c = it->second.modl; i32 skin = 0;
   eachChunk(c.p, c.p + c.n, [&](const char* t, const u8* d, u32 n) {
      if (is(t, "INFO") && n >= 64) { Reader r(d, n); skin = r.get<i32>(); r.p += 12; for (int a = 0; a < 3; ++a) m.boxMin[a] = r.get<float>(); for (int a = 0; a < 3; ++a) m.boxMax[a] = r.get<float>(); }
      else if (is(t, "segm")) readSegment(d, n, m, true);
   });
   return m;
}

// ---- animation skeleton ("zaf_") ----
// Layout: NAME, BIN_ { FFAZ { SREV, EZIS, SLTM, STSJ, SNKS, LEKS { TNOJ{crc, quat, trans, parent, child, sibling} } } }
static void eachJoint(const Bytes& z, const std::function<void(size_t off)>& f) {
   auto walk = [&](size_t b, size_t e, const char* want, auto&& fn) {
      eachChunk(z.data() + b, z.data() + e, [&](const char* t, const u8* d, u32 n) { if (is(t, want)) fn(size_t(d - z.data()), size_t(d - z.data()) + n); });
   };
   walk(0, z.size(), "BIN_", [&](size_t a, size_t b) { walk(a, b, "FFAZ", [&](size_t a2, size_t b2) { walk(a2, b2, "LEKS", [&](size_t a3, size_t b3) { walk(a3, b3, "TNOJ", [&](size_t o, size_t e) { if (e - o >= 44) f(o); }); }); }); });
}
std::vector<Joint> parseZaf(const Bytes& z) {
   std::vector<Joint> r;
   eachJoint(z, [&](size_t o) { Reader d(&z[o], 44); Joint j; j.crc = d.get<u32>(); j.q.x = d.get<float>(); j.q.y = d.get<float>(); j.q.z = d.get<float>(); j.q.w = d.get<float>(); j.t.x = d.get<float>(); j.t.y = d.get<float>(); j.t.z = d.get<float>(); j.parent = d.get<u32>(); j.child = d.get<u32>(); j.sibling = d.get<u32>(); r.push_back(j); });
   if (r.empty() || r.size() > 32) throw Error("unsupported animation skeleton");
   return r;
}
std::vector<Joint> GameData::skeleton(const std::string& bank, Bytes* raw) const {
   auto it = zafs_.find(nameHash(bank));
   if (it == zafs_.end()) it = zafs_.find(nameHash(bank + "_0"));
   if (it == zafs_.end()) throw Error("animation skeleton '" + bank + "' was not found in the game files");
   Bytes z(it->second.p, it->second.p + it->second.n);
   if (raw) *raw = z;
   return parseZaf(z);
}
Bytes patchZaf(const Bytes& z, const std::string& name, const std::map<u32, V3>& nt) {
   Bytes c = z;
   eachJoint(c, [&](size_t o) { u32 crc; memcpy(&crc, &c[o], 4); auto it = nt.find(crc); if (it != nt.end()) memcpy(&c[o + 20], &it->second, 12); });
   Writer w; eachChunk(c.data(), c.data() + c.size(), [&](const char* t, const u8* d, u32 n) {
      size_t a = w.begin(t); if (is(t, "NAME")) w.str(name); else w.raw(d, n); w.end(a); });
   return w.b;
}
