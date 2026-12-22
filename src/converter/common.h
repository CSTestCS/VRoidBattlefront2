// Shared helpers: math, engine hashes, byte buffers, files, logging.
#pragma once
#include <algorithm>
#include <array>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <stdexcept>
#include <string>
#include <unordered_map>
#include <vector>

namespace fs = std::filesystem;
using u8 = uint8_t; using u16 = uint16_t; using u32 = uint32_t; using u64 = uint64_t;
using i8 = int8_t; using i16 = int16_t; using i32 = int32_t;
using Bytes = std::vector<u8>;

struct Error : std::runtime_error { using std::runtime_error::runtime_error; };
std::string strf(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));
void logf(const char* fmt, ...) __attribute__((format(gnu_printf, 1, 2)));

// ---- math: right-handed, +Y up, characters face +Z (their left is +X) ----
struct V3 {
   float x = 0, y = 0, z = 0;
   V3 operator+(V3 o) const { return {x + o.x, y + o.y, z + o.z}; }
   V3 operator-(V3 o) const { return {x - o.x, y - o.y, z - o.z}; }
   V3 operator-() const { return {-x, -y, -z}; }
   V3 operator*(float s) const { return {x * s, y * s, z * s}; }
   V3& operator+=(V3 o) { x += o.x; y += o.y; z += o.z; return *this; }
   float& operator[](int i) { return (&x)[i]; }
   float operator[](int i) const { return (&x)[i]; }
};
inline float dot(V3 a, V3 b) { return a.x * b.x + a.y * b.y + a.z * b.z; }
inline V3 cross(V3 a, V3 b) { return {a.y * b.z - a.z * b.y, a.z * b.x - a.x * b.z, a.x * b.y - a.y * b.x}; }
inline float len(V3 a) { return std::sqrt(dot(a, a)); }
inline V3 norm(V3 a, V3 fallback = {0, 1, 0}) { float l = len(a); return l > 1e-8f ? a * (1 / l) : fallback; }
inline V3 lerp(V3 a, V3 b, float t) { return a + (b - a) * t; }
inline float clampf(float v, float a, float b) { return v < a ? a : v > b ? b : v; }
inline float smooth(float t) { t = clampf(t, 0, 1); return t * t * (3 - 2 * t); }

struct Quat {
   float x = 0, y = 0, z = 0, w = 1;
   Quat operator*(Quat b) const {
      return {w * b.x + x * b.w + y * b.z - z * b.y, w * b.y - x * b.z + y * b.w + z * b.x,
              w * b.z + x * b.y - y * b.x + z * b.w, w * b.w - x * b.x - y * b.y - z * b.z};
   }
   Quat conj() const { return {-x, -y, -z, w}; }
   V3 rot(V3 v) const { V3 q{x, y, z}; V3 t = cross(q, v) * 2; return v + t * w + cross(q, t); }
};
inline float qdot(Quat a, Quat b) { return a.x * b.x + a.y * b.y + a.z * b.z + a.w * b.w; }
inline Quat qnorm(Quat q) {
   float l = std::sqrt(qdot(q, q)); if (l < 1e-9f) return {};
   return {q.x / l, q.y / l, q.z / l, q.w / l};
}
inline Quat axisAngle(V3 axis, float a) { V3 n = norm(axis); float s = std::sin(a / 2); return {n.x * s, n.y * s, n.z * s, std::cos(a / 2)}; }
Quat fromAxes(V3 x, V3 y, V3 z);                 // rotation taking unit axes onto x, y, z
Quat shortestArc(V3 from, V3 to);
Quat slerp(Quat a, Quat b, float t);
// Rotation taking the frame (dir1, side1) onto (dir2, side2); sides are orthogonalised.
Quat alignFrames(V3 dir1, V3 side1, V3 dir2, V3 side2);

struct Xform { Quat q; V3 p; };
inline Xform compose(const Xform& parent, const Xform& local) { return {qnorm(parent.q * local.q), parent.p + parent.q.rot(local.p)}; }

// ---- engine hashes ----
u32 nameHash(const std::string& s);   // PblHash: FNV-1a over (c | 0x20)
u32 boneCrc(const std::string& s);    // PblTEMPHash: bone and animation names
u64 hash64(const void* p, size_t n, u64 h = 0xcbf29ce484222325ull);

// ---- byte writer with ucfb chunk support ----
struct Writer {
   Bytes b;
   void raw(const void* p, size_t n) { auto c = (const u8*)p; b.insert(b.end(), c, c + n); }
   template <class T> void put(T v) { raw(&v, sizeof v); }
   void u32_(u32 v) { put(v); } void f32(float v) { put(v); }
   void v3(V3 v) { f32(v.x); f32(v.y); f32(v.z); }
   void str(const std::string& s) { raw(s.c_str(), s.size() + 1); }
   void align() { while (b.size() & 3) b.push_back(0); }
   size_t begin(const char* tag) { align(); raw(tag, 4); put<u32>(0); return b.size(); }
   void end(size_t at) { u32 n = u32(b.size() - at); memcpy(&b[at - 4], &n, 4); align(); }
};

struct Reader {
   const u8 *p, *e;
   Reader(const u8* a, size_t n) : p(a), e(a + n) {}
   size_t left() const { return size_t(e - p); }
   void need(size_t n) const { if (left() < n) throw Error("unexpected end of data"); }
   template <class T> T get() { need(sizeof(T)); T v; memcpy(&v, p, sizeof v); p += sizeof v; return v; }
   std::string str() { std::string s; while (p < e && *p) s += char(*p++); if (p < e) ++p; return s; }
};

// ---- files ----
Bytes readFile(const fs::path& p);
void writeFile(const fs::path& p, const Bytes& b);
void writeText(const fs::path& p, const std::string& s);
std::string lower(std::string s);
std::string u8s(const fs::path& p);              // UTF-8 for logs and hashing
std::string trim(const std::string& s);
bool wildcard(const char* pattern, const char* s);

// Minimal JSON tree, enough for the VRM extension blocks.
struct Json {
   enum T { Null, Bool, Num, Str, Arr, Obj } t = Null;
   double n = 0; std::string s; std::vector<Json> a; std::vector<std::pair<std::string, Json>> o;
   const Json& operator[](const char* k) const;
   const Json& operator[](size_t i) const;
   bool has(const char* k) const { return (*this)[k].t != Null; }
   double num(double d = 0) const { return t == Num || t == Bool ? n : d; }
   static Json parse(const char* p, size_t len);
};
