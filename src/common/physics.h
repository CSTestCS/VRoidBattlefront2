// VRM spring bones: hair, skirts, ribbons and so on. Shared by the game plug-in and the tests; no platform code.
//
// All bind-pose data is in the space of the unit's model. Matrices are the engine's: row vectors, translation in the last row.
#pragma once
#include <cmath>
#include <cstdint>
#include <cstring>
#include <string>
#include <vector>
#include <algorithm>

namespace phys {
struct Vec { float x, y, z; };
inline Vec operator+(Vec a, Vec b) { return {a.x + b.x, a.y + b.y, a.z + b.z}; }
inline Vec operator-(Vec a, Vec b) { return {a.x - b.x, a.y - b.y, a.z - b.z}; }
inline Vec operator*(Vec a, float s) { return {a.x * s, a.y * s, a.z * s}; }
inline float dot(Vec a, Vec b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline Vec cross(Vec a, Vec b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float length(Vec a) { return std::sqrt(dot(a, a)); }
inline Vec unit(Vec a, Vec f = {0, -1, 0}) { float l = length(a); return l > 1e-7f ? a * (1 / l) : f; }

struct alignas(16) Mat { float m[4][4]; };
inline Vec point(const Mat& a, Vec v) { return {v.x * a.m[0][0] + v.y * a.m[1][0] + v.z * a.m[2][0] + a.m[3][0], v.x * a.m[0][1] + v.y * a.m[1][1] + v.z * a.m[2][1] + a.m[3][1], v.x * a.m[0][2] + v.y * a.m[1][2] + v.z * a.m[2][2] + a.m[3][2]}; }
inline Mat mul(const Mat& a, const Mat& b) { Mat r; for (int i = 0; i < 4; ++i) for (int k = 0; k < 4; ++k) r.m[i][k] = a.m[i][0] * b.m[0][k] + a.m[i][1] * b.m[1][k] + a.m[i][2] * b.m[2][k] + a.m[i][3] * b.m[3][k]; return r; }
inline float det(const Mat& a) { auto& m = a.m; return m[0][0] * (m[1][1] * m[2][2] - m[1][2] * m[2][1]) - m[0][1] * (m[1][0] * m[2][2] - m[1][2] * m[2][0]) + m[0][2] * (m[1][0] * m[2][1] - m[1][1] * m[2][0]); }
inline Mat inverse(const Mat& a) {
   auto& m = a.m; float d = det(a); d = std::fabs(d) > 1e-12f ? 1 / d : 0; Mat r;
   r.m[0][0] = (m[1][1] * m[2][2] - m[1][2] * m[2][1]) * d; r.m[0][1] = (m[0][2] * m[2][1] - m[0][1] * m[2][2]) * d; r.m[0][2] = (m[0][1] * m[1][2] - m[0][2] * m[1][1]) * d;
   r.m[1][0] = (m[1][2] * m[2][0] - m[1][0] * m[2][2]) * d; r.m[1][1] = (m[0][0] * m[2][2] - m[0][2] * m[2][0]) * d; r.m[1][2] = (m[0][2] * m[1][0] - m[0][0] * m[1][2]) * d;
   r.m[2][0] = (m[1][0] * m[2][1] - m[1][1] * m[2][0]) * d; r.m[2][1] = (m[0][1] * m[2][0] - m[0][0] * m[2][1]) * d; r.m[2][2] = (m[0][0] * m[1][1] - m[0][1] * m[1][0]) * d;
   for (int i = 0; i < 3; ++i) { r.m[i][3] = 0; r.m[3][i] = -(m[3][0] * r.m[0][i] + m[3][1] * r.m[1][i] + m[3][2] * r.m[2][i]); } r.m[3][3] = 1; return r;
}
// Rotation about a point that swings direction a onto direction b (both unit length).
inline Mat swing(Vec a, Vec b, Vec about) {
   Vec v = cross(a, b); float c = dot(a, b); Mat r; if (c < -.9999f) { v = unit(cross(a, std::fabs(a.x) < .9f ? Vec{1, 0, 0} : Vec{0, 1, 0})); }
   float k = c < -.9999f ? 2 : 1 / (1 + c); if (c < -.9999f) { float p[3] = {v.x, v.y, v.z}; for (int i = 0; i < 3; ++i) for (int j = 0; j < 3; ++j) r.m[i][j] = k * p[i] * p[j] - (i == j); }
   else { r.m[0][0] = c + k * v.x * v.x; r.m[0][1] = k * v.x * v.y + v.z; r.m[0][2] = k * v.x * v.z - v.y; r.m[1][0] = k * v.x * v.y - v.z; r.m[1][1] = c + k * v.y * v.y; r.m[1][2] = k * v.y * v.z + v.x; r.m[2][0] = k * v.x * v.z + v.y; r.m[2][1] = k * v.y * v.z - v.x; r.m[2][2] = c + k * v.z * v.z; }
   r.m[0][3] = r.m[1][3] = r.m[2][3] = 0; r.m[3][3] = 1; r.m[3][0] = r.m[3][1] = r.m[3][2] = 0; Vec o = point(r, about); r.m[3][0] = about.x - o.x; r.m[3][1] = about.y - o.y; r.m[3][2] = about.z - o.z; return r;
}

// ---- file records (all little-endian, 4-byte fields) ----
struct Body { uint32_t crc; float bind[4][3]; };                                    // a unit bone the springs hang from or collide with
struct Spring { int32_t parent; uint32_t body, crc, set; Vec pos, tail; float stiffness, drag, radius; Vec gravity; };   // parents come first
struct Collider { uint32_t body, automatic; Vec a, b; float radius; };
struct Rig {                                                                       // one level of detail of one avatar
   std::vector<Body> body; std::vector<Spring> spring; std::vector<Collider> collider; std::vector<std::vector<uint32_t>> set;
   uint32_t pieces = 0, segments = 0;                                              // extra models; segments of the main model
   float scale = 1;                                                                // avatar metres to game metres
   std::vector<Mat> bindInv; std::vector<float> len; std::vector<std::vector<float>> keep;
   void finish() {
      bindInv.clear(); len.clear(); keep.clear();
      for (auto& b : body) { Mat m; for (int i = 0; i < 4; ++i) { for (int k = 0; k < 3; ++k) m.m[i][k] = b.bind[i][k]; m.m[i][3] = i == 3; } bindInv.push_back(inverse(m)); }
      for (auto& s : spring) { len.push_back(length(s.tail - s.pos)); std::vector<float> k; for (uint32_t c : set[s.set]) { auto& q = collider[c]; float r = q.radius + (q.automatic ? 0 : s.radius); if (q.automatic) r = std::min(r, std::max(0.f, gap(s.tail, q.a, q.b) - .002f)); k.push_back(r); } keep.push_back(k); }
   }
   static Vec nearest(Vec p, Vec a, Vec b) { Vec d = b - a; float l = dot(d, d), t = l > 1e-10f ? dot(p - a, d) / l : 0; return a + d * std::min(1.f, std::max(0.f, t)); }
   static float gap(Vec p, Vec a, Vec b) { return length(p - nearest(p, a, b)); }
};
inline void save(std::string& o, const std::vector<Rig>& v) {
   auto u = [&](uint32_t x) { o.append((char*)&x, 4); }; o += "VBP1"; u(uint32_t(v.size()));
   for (auto& r : v) {
      u(uint32_t(r.body.size())); u(uint32_t(r.spring.size())); u(uint32_t(r.collider.size())); u(uint32_t(r.set.size())); u(r.pieces); u(r.segments); o.append((char*)&r.scale, 4);
      o.append((const char*)r.body.data(), r.body.size() * sizeof(Body)); o.append((const char*)r.spring.data(), r.spring.size() * sizeof(Spring)); o.append((const char*)r.collider.data(), r.collider.size() * sizeof(Collider));
      for (auto& s : r.set) { u(uint32_t(s.size())); for (uint32_t i : s) u(i); }
   }
}
inline bool load(const std::string& f, std::vector<Rig>& out) {
   size_t at = 4; bool ok = f.size() >= 8 && !f.compare(0, 4, "VBP1"); auto take = [&](void* p, size_t n) { if (!ok || n > f.size() - at) { ok = false; memset(p, 0, n); return; } memcpy(p, f.data() + at, n); at += n; }; auto u = [&] { uint32_t x; take(&x, 4); return x; };
   if (!ok) return false; uint32_t n = u(); if (n > 2) return false; out.resize(n);
   for (auto& r : out) {
      uint32_t c[4]; for (auto& x : c) { x = u(); if (x > 20000) return false; } r.pieces = u(); r.segments = u(); take(&r.scale, 4); if (!ok || r.pieces > 64) return false;
      r.body.resize(c[0]); r.spring.resize(c[1]); r.collider.resize(c[2]); r.set.resize(c[3]); take(r.body.data(), c[0] * sizeof(Body)); take(r.spring.data(), c[1] * sizeof(Spring)); take(r.collider.data(), c[2] * sizeof(Collider));
      for (auto& s : r.set) { uint32_t k = u(); if (k > c[2]) return false; s.resize(k); for (auto& i : s) { i = u(); if (i >= c[2]) return false; } }
      if (!ok) return false; for (size_t i = 0; i < c[1]; ++i) { auto& s = r.spring[i]; if (s.parent >= int(i) || s.parent < -1 || s.body >= c[0] || s.set >= c[3]) return false; } for (auto& q : r.collider) if (q.body >= c[0]) return false;
      r.finish();
   }
   return true;
}

// ---- simulation, one per soldier ----
struct State {
   std::vector<Vec> cur, prev; std::vector<Mat> bone; Vec root{0, 0, 0}; double time = -1; float dt = 1 / 60.f;
   // pose[i]: current matrix of rig.body[i] in model space (null: bone not animated). world: model to world. Fills bone[] with model-space matrices.
   void advance(const Rig& r, const Mat* const* pose, const Mat& world, double now) {
      const size_t n = r.spring.size(); Vec at{world.m[3][0], world.m[3][1], world.m[3][2]}; double gone = now - time; bool fresh = time < 0 || gone > .5 || gone < 0 || cur.size() != n; if (!fresh && gone < .002) return;
      std::vector<Mat> W(r.body.size()), G(n); for (size_t i = 0; i < W.size(); ++i) W[i] = pose[i] ? mul(mul(r.bindInv[i], *pose[i]), world) : world;
      std::vector<Vec> A(r.collider.size()), B(A.size()); for (size_t i = 0; i < A.size(); ++i) { A[i] = point(W[r.collider[i].body], r.collider[i].a); B[i] = point(W[r.collider[i].body], r.collider[i].b); }
      cur.resize(n); prev.resize(n); bone.resize(n); int steps = 1; float total = float(std::min(gone, 4 / 30.));
      if (fresh) { total = 0; for (size_t i = 0; i < n; ++i) cur[i] = prev[i] = point(W[r.spring[i].body], r.spring[i].tail); }
      else {
         steps = std::max(1, int(std::ceil(total * 30 - .01f)));
         // Soldiers sprint and fly far faster than a person walks. Beyond a jog the hair is carried along, so it streams instead of standing straight back.
         Vec d = at - root; float v = length(d) / float(gone), carry = v > 2.5f ? 1 - 2.5f / v : 0; for (size_t i = 0; i < n; ++i) { cur[i] = cur[i] + d * carry; prev[i] = prev[i] + d * carry; }
      }
      const float h = total / float(steps), ratio = dt > 0 ? h / dt : 1;
      for (int s = 0; s < steps; ++s) for (size_t i = 0; i < n; ++i) {
         auto& q = r.spring[i]; const Mat& F = q.parent >= 0 ? G[size_t(q.parent)] : W[q.body]; Vec head = point(F, q.pos), rest = unit(point(F, q.tail) - head); float L = r.len[i]; Vec next = cur[i];
         if (h > 0) {
            float f = h * h * 60 * r.scale; next = next + (cur[i] - prev[i]) * ((s ? 1 : ratio) * std::pow(std::max(0.f, 1 - q.drag), h * 60)) + rest * (q.stiffness * f) + q.gravity * f;
            next = head + unit(next - head, rest) * L; auto& set = r.set[q.set];
            for (size_t k = 0; k < set.size(); ++k) { Vec c = Rig::nearest(next, A[set[k]], B[set[k]]), o = next - c; float R = r.keep[i][k], l = length(o); if (l < R) next = head + unit(c + unit(o, rest) * R - head, rest) * L; }
            prev[i] = cur[i]; cur[i] = next;
         }
         G[i] = mul(F, swing(rest, unit(next - head, rest), head));
      }
      if (h > 0) dt = h; time = now; root = at; const Mat inv = inverse(world);
      for (size_t i = 0; i < n; ++i) { Mat t; memset(&t, 0, sizeof t); t.m[0][0] = t.m[1][1] = t.m[2][2] = t.m[3][3] = 1; t.m[3][0] = r.spring[i].pos.x; t.m[3][1] = r.spring[i].pos.y; t.m[3][2] = r.spring[i].pos.z; bone[i] = mul(t, mul(G[i], inv)); }
   }
};
}
