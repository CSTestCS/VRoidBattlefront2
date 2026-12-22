#include "writers.h"
#define STB_DXT_IMPLEMENTATION
#include "../../third_party/stb/stb_dxt.h"

void writeRawChunk(Writer& w, const char* tag, const Bytes& body) { size_t a = w.begin(tag); w.raw(body.data(), body.size()); w.end(a); }

static Image halve(const Image& s) {
   Image d; d.w = std::max(1, s.w / 2); d.h = std::max(1, s.h / 2); d.px.resize(size_t(d.w) * d.h * 4);
   for (int y = 0; y < d.h; ++y) for (int x = 0; x < d.w; ++x) {
      int acc[4] = {0, 0, 0, 0}, wa = 0;
      for (int k = 0; k < 4; ++k) {
         const u8* p = &s.px[(size_t(std::min(y * 2 + (k >> 1), s.h - 1)) * s.w + std::min(x * 2 + (k & 1), s.w - 1)) * 4];
         int a = p[3] + 1; wa += a; for (int c = 0; c < 3; ++c) acc[c] += p[c] * a; acc[3] += p[3];
      }
      u8* o = &d.px[(size_t(y) * d.w + x) * 4]; for (int c = 0; c < 3; ++c) o[c] = u8(acc[c] / wa); o[3] = u8(acc[3] / 4);
   }
   return d;
}
static Bytes compress(const Image& m, bool alpha) {
   Bytes out; int bw = std::max(1, (m.w + 3) / 4), bh = std::max(1, (m.h + 3) / 4); out.resize(size_t(bw) * bh * (alpha ? 16 : 8)); u8* o = out.data();
   for (int y = 0; y < bh; ++y) for (int x = 0; x < bw; ++x) {
      u8 blk[64];
      for (int j = 0; j < 4; ++j) for (int i = 0; i < 4; ++i) memcpy(&blk[(j * 4 + i) * 4], &m.px[(size_t(std::min(y * 4 + j, m.h - 1)) * m.w + std::min(x * 4 + i, m.w - 1)) * 4], 4);
      stb_compress_dxt_block(o, blk, alpha, STB_DXT_HIGHQUAL); o += alpha ? 16 : 8;
   }
   return out;
}
static void textureChunk(Writer& w, const std::string& name, int W, int H, bool alpha, const std::vector<Bytes>& mips, size_t from) {
   u32 fmt; memcpy(&fmt, alpha ? "DXT5" : "DXT1", 4);
   size_t t = w.begin("tex_");
   size_t a = w.begin("NAME"); w.str(name); w.end(a);
   a = w.begin("INFO"); w.u32_(1); w.u32_(fmt); w.end(a);
   size_t f = w.begin("FMT_");
   a = w.begin("INFO"); w.u32_(fmt); w.put<u16>(u16(std::max(1, W >> from))); w.put<u16>(u16(std::max(1, H >> from))); w.put<u16>(1); w.put<u16>(u16(mips.size() - from)); w.u32_(1); w.end(a);
   size_t face = w.begin("FACE");
   for (size_t i = from; i < mips.size(); ++i) {
      size_t l = w.begin("LVL_");
      a = w.begin("INFO"); w.u32_(u32(i - from)); w.u32_(u32(mips[i].size())); w.end(a);
      a = w.begin("BODY"); w.raw(mips[i].data(), mips[i].size()); w.end(a); w.end(l);
   }
   w.end(face); w.end(f); w.end(t);
}
void writeTexture(Writer& full, Writer& half, const std::string& name, const Image& img, bool alpha) {
   std::vector<Bytes> mips; for (Image cur = img;;) { mips.push_back(compress(cur, alpha)); if (cur.w == 1 && cur.h == 1) break; cur = halve(cur); }
   textureChunk(full, name, img.w, img.h, alpha, mips, 0); textureChunk(half, name, img.w, img.h, alpha, mips, img.w > 256 || img.h > 256 ? 1 : 0);
}

static u32 packB(float r, float g, float b) { auto c = [](float v) { return u32(clampf(std::floor(v * 255 + 0.5f), 0, 255)); }; return 0xFF000000u | c(r) << 16 | c(g) << 8 | c(b); }

size_t writeModel(Writer& w, const OutModel& m) {
   const size_t nb = m.bones.size();
   if (!nb || nb > 127) throw Error("bad bone count");
   size_t s = w.begin("skel");
   size_t a = w.begin("INFO"); w.str(m.name); w.u32_(u32(nb)); w.end(a);
   a = w.begin("NAME"); for (auto& b : m.bones) w.str(b); w.end(a);
   a = w.begin("PRNT"); for (size_t i = 0; i < nb; ++i) w.str(m.parent[i] < 0 ? "" : m.bones[size_t(m.parent[i])]); w.end(a);
   a = w.begin("XFRM");
   for (size_t i = 0; i < nb; ++i) {
      Xform l = m.world[i];
      if (m.parent[i] >= 0) { const Xform& p = m.world[size_t(m.parent[i])]; l.q = qnorm(p.q.conj() * l.q); l.p = p.q.conj().rot(l.p - p.p); }
      w.v3(l.q.rot({1, 0, 0})); w.v3(l.q.rot({0, 1, 0})); w.v3(l.q.rot({0, 0, 1})); w.v3(l.p);
   }
   w.end(a); w.end(s);

   V3 lo{1e9f, 1e9f, 1e9f}, hi{-1e9f, -1e9f, -1e9f};
   for (auto& v : m.verts) for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], v.pos[k]); hi[k] = std::max(hi[k], v.pos[k]); }
   for (int k = 0; k < 3; ++k) if (hi[k] - lo[k] < 0.01f) hi[k] = lo[k] + 0.01f;

   // Split triangles into segments of at most 15 bones and 60000 vertices.
   struct Seg { const OutGroup* g; std::vector<u8> pal; std::vector<u32> verts; std::vector<u16> idx; std::unordered_map<u32, u16> map; };
   std::vector<Seg> segs; u32 tris = 0;
   for (auto& g : m.groups) {
      std::vector<u32> todo(g.idx);
      while (!todo.empty()) {
         segs.push_back({&g, {}, {}, {}, {}}); Seg& sg = segs.back(); std::vector<u32> rest;
         for (size_t t = 0; t + 2 < todo.size(); t += 3) {
            std::vector<u8> pal = sg.pal; size_t nv = 0;
            for (int c = 0; c < 3; ++c) { auto& v = m.verts[todo[t + size_t(c)]]; nv += !sg.map.count(todo[t + size_t(c)]); for (int k = 0; k < 3; ++k) if (v.w[k] > 0 && std::find(pal.begin(), pal.end(), v.bone[k]) == pal.end()) pal.push_back(v.bone[k]); }
            if (pal.size() > 15 || sg.verts.size() + nv > 60000) { rest.insert(rest.end(), &todo[t], &todo[t] + 3); continue; }
            sg.pal = pal; u16 out[3];
            for (int c = 0; c < 3; ++c) { u32 vi = todo[t + size_t(c)]; auto it = sg.map.find(vi); if (it == sg.map.end()) { it = sg.map.emplace(vi, u16(sg.verts.size())).first; sg.verts.push_back(vi); } out[c] = it->second; }
            if (m.flipWinding) std::swap(out[1], out[2]);
            for (u16 o : out) sg.idx.push_back(o);
            ++tris;
         }
         if (rest.size() == todo.size()) throw Error("triangle uses too many bones");
         todo.swap(rest);
      }
   }
   if (segs.size() > 512) throw Error("the avatar needs too many separate parts");
   size_t md = w.begin("modl");
   a = w.begin("NAME"); w.str(m.name); w.end(a);
   a = w.begin("NODE"); w.str(m.bones[0]); w.end(a);
   // Animated soldiers reach well outside their bind pose, so the visibility box is generous.
   V3 vlo = lo - V3{0.6f, 0.3f, 0.6f}, vhi = hi + V3{0.6f, 0.3f, 0.6f};
   a = w.begin("INFO"); w.u32_(2); w.u32_(0); w.u32_(u32(segs.size())); w.u32_(0); w.v3(lo); w.v3(hi); w.v3(vlo); w.v3(vhi); w.u32_(u32(nb)); w.u32_(tris); w.end(a);
   for (auto& sg : segs) {
      size_t sm = w.begin("segm"); const u32 n = u32(sg.verts.size());
      a = w.begin("INFO"); w.u32_(4); w.u32_(n); w.u32_(u32(sg.idx.size() / 3)); w.end(a);
      a = w.begin("MTRL"); w.u32_(1u | (sg.g->cutout ? 2u : 0u) | (sg.g->twoSided ? 65536u : 0u)); w.u32_(0xFFFFFFFF); w.u32_(0xFF000000); w.u32_(50); w.u32_(0); w.u32_(0); w.str(""); w.end(a);
      a = w.begin("RTYP"); w.str("Normal"); w.end(a);
      a = w.begin("MNAM"); w.str(sg.g->material.empty() ? m.name : sg.g->material); w.end(a);
      a = w.begin("TNAM"); w.u32_(0); w.str(sg.g->texture); w.end(a);
      V3 bl{1e9f, 1e9f, 1e9f}, bh{-1e9f, -1e9f, -1e9f}; for (u32 vi : sg.verts) for (int k = 0; k < 3; ++k) { bl[k] = std::min(bl[k], m.verts[vi].pos[k]); bh[k] = std::max(bh[k], m.verts[vi].pos[k]); }
      a = w.begin("BBOX"); w.v3(bl); w.v3(bh); w.end(a);
      a = w.begin("IBUF"); w.u32_(u32(sg.idx.size())); w.raw(sg.idx.data(), sg.idx.size() * 2); w.end(a);
      auto slot = [&](const OutVertex& v, int k) -> u32 { return v.w[k] > 0 ? u32(std::find(sg.pal.begin(), sg.pal.end(), v.bone[k]) - sg.pal.begin()) : 0; };
      auto boneIdx = [&](const OutVertex& v) { return slot(v, 0) << 16 | slot(v, 1) << 8 | slot(v, 2); };
      // The loader takes the packed buffer only when the renderer runs in packed mode; it must come first.
      a = w.begin("VBUF"); w.u32_(n); w.u32_(24); w.u32_(0xF22E);
      for (u32 vi : sg.verts) {
         auto& v = m.verts[vi];
         for (int k = 0; k < 3; ++k) w.put<i16>(i16(clampf(std::floor((v.pos[k] - lo[k]) / (hi[k] - lo[k]) * 65535 + 0.5f), 0, 65535) - 32768));
         w.put<i16>(0);
         w.u32_(packB(v.w[0], v.w[1], v.w[2])); w.u32_(boneIdx(v));
         w.u32_(packB(v.nrm.x * .5f + .5f, v.nrm.y * .5f + .5f, v.nrm.z * .5f + .5f));
         w.put<i16>(i16(clampf(std::floor(v.u * 2048 + .5f), -32768, 32767))); w.put<i16>(i16(clampf(std::floor(v.v * 2048 + .5f), -32768, 32767)));
      }
      w.end(a);
      a = w.begin("VBUF"); w.u32_(n); w.u32_(44); w.u32_(0x22E);
      for (u32 vi : sg.verts) { auto& v = m.verts[vi]; w.v3(v.pos); w.f32(v.w[0]); w.f32(v.w[1]); w.u32_(boneIdx(v)); w.v3(v.nrm); w.f32(v.u); w.f32(v.v); }
      w.end(a);
      a = w.begin("VDAT"); w.u32_(n); w.u32_(32); w.u32_(0x222);
      for (u32 vi : sg.verts) { auto& v = m.verts[vi]; w.v3(v.pos); w.v3(v.nrm); w.f32(v.u); w.f32(v.v); }
      w.end(a);
      a = w.begin("SKIN"); w.u32_(n); w.u32_(3);
      for (u32 vi : sg.verts) { auto& v = m.verts[vi]; for (int k = 0; k < 2; ++k) w.put<u8>(u8(clampf(v.w[k] * 255 + .5f, 0, 255))); for (int k = 0; k < 3; ++k) w.put<u8>(u8(slot(v, k))); }
      w.end(a);
      a = w.begin("BNAM"); w.str(m.bones[0]); w.end(a);
      a = w.begin("BMAP"); w.u32_(u32(sg.pal.size())); w.raw(sg.pal.data(), sg.pal.size()); w.end(a);
      w.end(sm);
   }
   w.end(md);
   size_t gm = w.begin("gmod");
   a = w.begin("NAME"); w.str(m.name); w.end(a);
   a = w.begin("INFO"); w.u32_(0); w.f32(1.0f); w.u32_(0); w.end(a);
   a = w.begin("LOD0"); w.str(m.name); w.u32_(tris); w.end(a);
   w.end(gm); return segs.size();
}

// ---- animation bank ("zaa_") ----
static u32 track(Bytes& d, const std::vector<i16>& v) {
   u32 at = u32(d.size());
   auto s16 = [&](i16 x) { d.push_back(u8(x)); d.push_back(u8(u16(x) >> 8)); };
   s16(v[0]);
   for (size_t i = 1; i < v.size();) {
      size_t run = 0; while (i + run < v.size() && v[i + run] == v[i - 1] && run < 255) ++run;
      if (run > 1) { d.push_back(0x80); d.push_back(u8(run)); i += run; continue; }
      int dl = int(v[i]) - v[i - 1];
      if (dl >= -126 && dl <= 127) d.push_back(u8(i8(dl))); else { d.push_back(0x81); s16(v[i]); }
      ++i;
   }
   return at;
}
void writeAnimBank(Writer& w, const std::string& name, const std::vector<Anim>& anims) {
   Bytes data; Writer an, jt; u32 joints = 0;
   for (auto& A : anims) {
      u64 flags = 0;
      for (size_t j = 0; j < A.tracks.size(); ++j) {
         auto& T = A.tracks[j]; ++joints; jt.u32_(T.crc); std::vector<i16> ch(size_t(A.frames));
         Quat prev = T.q[0]; std::vector<Quat> q = T.q; for (auto& e : q) { if (qdot(prev, e) < 0) e = {-e.x, -e.y, -e.z, -e.w}; prev = e; }
         for (int c = 0; c < 4; ++c) { for (int f = 0; f < A.frames; ++f) ch[size_t(f)] = i16(std::lround((&q[size_t(f)].x)[c] * 2047)); jt.u32_(track(data, ch)); }
         if (T.animatedT) {
            flags |= u64(1) << j; V3 lo = T.t[0], hi = T.t[0]; for (auto& t : T.t) for (int k = 0; k < 3; ++k) { lo[k] = std::min(lo[k], t[k]); hi[k] = std::max(hi[k], t[k]); }
            V3 mid = (lo + hi) * .5f; float ext = std::max({hi.x - lo.x, hi.y - lo.y, hi.z - lo.z, 1e-5f}) * .5f, sc = ext / 2047;
            u32 off[3]; for (int k = 0; k < 3; ++k) { for (int f = 0; f < A.frames; ++f) ch[size_t(f)] = i16(std::lround((T.t[size_t(f)][k] - mid[k]) / sc)); off[k] = track(data, ch); }
            for (u32 o : off) jt.u32_(o); jt.v3(mid); jt.f32(sc);
         } else { for (int k = 0; k < 3; ++k) jt.u32_(0); jt.v3(T.t[0]); jt.f32(0); }
      }
      an.put<u64>(flags); an.u32_(boneCrc(A.name)); an.put<u16>(u16(A.frames)); an.put<u16>(u16(A.tracks.size()));
   }
   while (data.size() & 3) data.push_back(0);
   size_t z = w.begin("zaa_"); size_t a = w.begin("NAME"); w.str(name); w.end(a);
   a = w.begin("BIN_");
   auto tag = [&](const char* t, size_t n) { w.raw(t, 4); w.u32_(u32(n)); };
   tag("SMNA", 0); w.put<u16>(8); w.put<u16>(0); w.u32_(joints); w.u32_(u32(data.size())); w.put<u16>(u16(anims.size())); w.put<u16>(0);
   tag("MINA", an.b.size()); w.raw(an.b.data(), an.b.size());
   tag("TNJA", jt.b.size()); w.raw(jt.b.data(), jt.b.size());
   tag("TADA", data.size()); w.raw(data.data(), data.size());
   w.end(a); w.end(z);
}
std::vector<Anim> readAnimBank(const Bytes& c) {
   const char m[] = "SMNA"; auto it = std::search(c.begin(), c.end(), m, m + 4); if (it == c.end()) throw Error("no animations");
   size_t o = size_t(it - c.begin()) + 8; Reader r(&c[o], c.size() - o);
   if (r.get<u16>() != 8) throw Error("animation version"); r.get<u16>(); u32 tj = r.get<u32>(), ds = r.get<u32>(); u32 na = r.get<u16>(); r.get<u16>();
   r.p += 8; const u8* pa = r.p; r.need(na * 16); r.p += na * 16 + 8; const u8* pj = r.p; r.need(tj * 48 + 8 + ds); const u8* pd = r.p + tj * 48 + 8;
   auto dec = [&](u32 off, int n) { Reader t(pd + off, ds - off); std::vector<i16> v{t.get<i16>()}; while (int(v.size()) < n) { u8 b = t.get<u8>(); if (b == 0x80) { int k = t.get<u8>(); while (k-- && int(v.size()) < n) v.push_back(v.back()); } else if (b == 0x81) v.push_back(t.get<i16>()); else v.push_back(i16(v.back() + i8(b))); } return v; };
   std::vector<Anim> out; size_t j = 0;
   for (u32 i = 0; i < na; ++i) {
      Reader a(pa + i * 16, 16); u64 fl = a.get<u64>(); Anim A; A.name = strf("%08x", a.get<u32>()); A.frames = a.get<u16>(); u32 nj = a.get<u16>();
      for (u32 k = 0; k < nj; ++k, ++j) {
         Reader t(pj + j * 48, 48); AnimTrack T; T.crc = t.get<u32>(); T.q.resize(size_t(A.frames)); T.t.resize(size_t(A.frames));
         for (int c2 = 0; c2 < 4; ++c2) { auto v = dec(t.get<u32>(), A.frames); for (int f = 0; f < A.frames; ++f) (&T.q[size_t(f)].x)[c2] = v[size_t(f)] / 2047.f; }
         u32 off[3]; for (u32& x : off) x = t.get<u32>(); V3 b; b.x = t.get<float>(); b.y = t.get<float>(); b.z = t.get<float>(); float sc = t.get<float>(); T.animatedT = fl >> k & 1;
         for (int c2 = 0; c2 < 3; ++c2) { std::vector<i16> v; if (T.animatedT) v = dec(off[c2], A.frames); for (int f = 0; f < A.frames; ++f) T.t[size_t(f)][c2] = b[c2] + (T.animatedT ? v[size_t(f)] * sc : 0); }
         A.tracks.push_back(T);
      }
      out.push_back(A);
   }
   return out;
}
