#include "common.h"
#include <cstdarg>
#include <fstream>
#include <mutex>

static std::string vstrf(const char* fmt, va_list ap) {
   va_list b; va_copy(b, ap);
   int n = vsnprintf(nullptr, 0, fmt, ap);
   std::string s(size_t(std::max(n, 0)), 0);
   vsnprintf(&s[0], s.size() + 1, fmt, b); va_end(b);
   return s;
}
std::string strf(const char* fmt, ...) { va_list ap; va_start(ap, fmt); auto s = vstrf(fmt, ap); va_end(ap); return s; }

std::string g_log;
static std::mutex g_logMutex;
void logf(const char* fmt, ...) {
   va_list ap; va_start(ap, fmt); auto s = vstrf(fmt, ap); va_end(ap);
   std::lock_guard<std::mutex> l(g_logMutex);
   g_log += s + "\r\n";
#ifndef _WIN32
   puts(s.c_str());
#endif
}

Quat fromAxes(V3 X, V3 Y, V3 Z) {
   float m00 = X.x, m10 = X.y, m20 = X.z, m01 = Y.x, m11 = Y.y, m21 = Y.z, m02 = Z.x, m12 = Z.y, m22 = Z.z;
   float t = m00 + m11 + m22; Quat q;
   if (t > 0) { float s = std::sqrt(t + 1) * 2; q = {(m21 - m12) / s, (m02 - m20) / s, (m10 - m01) / s, s / 4}; }
   else if (m00 > m11 && m00 > m22) { float s = std::sqrt(1 + m00 - m11 - m22) * 2; q = {s / 4, (m01 + m10) / s, (m02 + m20) / s, (m21 - m12) / s}; }
   else if (m11 > m22) { float s = std::sqrt(1 + m11 - m00 - m22) * 2; q = {(m01 + m10) / s, s / 4, (m12 + m21) / s, (m02 - m20) / s}; }
   else { float s = std::sqrt(1 + m22 - m00 - m11) * 2; q = {(m02 + m20) / s, (m12 + m21) / s, s / 4, (m10 - m01) / s}; }
   return qnorm(q);
}
Quat shortestArc(V3 a, V3 b) {
   a = norm(a); b = norm(b); float d = dot(a, b);
   if (d < -0.99999f) { V3 ax = cross({1, 0, 0}, a); if (len(ax) < 1e-3f) ax = cross({0, 1, 0}, a); return axisAngle(ax, 3.14159265f); }
   V3 c = cross(a, b); return qnorm({c.x, c.y, c.z, 1 + d});
}
Quat slerp(Quat a, Quat b, float t) {
   float d = qdot(a, b); if (d < 0) { b = {-b.x, -b.y, -b.z, -b.w}; d = -d; }
   float wa = 1 - t, wb = t;
   if (d < 0.9995f) { float th = std::acos(d), s = std::sin(th); wa = std::sin(wa * th) / s; wb = std::sin(wb * th) / s; }
   return qnorm({a.x * wa + b.x * wb, a.y * wa + b.y * wb, a.z * wa + b.z * wb, a.w * wa + b.w * wb});
}
static Quat frame(V3 d, V3 s) {
   d = norm(d); s = s - d * dot(s, d);
   if (len(s) < 1e-4f) { s = std::fabs(d.y) < 0.9f ? V3{0, 1, 0} : V3{0, 0, 1}; s = s - d * dot(s, d); }
   s = norm(s); return fromAxes(d, s, cross(d, s));
}
Quat alignFrames(V3 d1, V3 s1, V3 d2, V3 s2) { return qnorm(frame(d2, s2) * frame(d1, s1).conj()); }

u32 nameHash(const std::string& s) {
   if (s.empty()) return 0;
   u32 h = 0x811c9dc5; for (char c : s) { h ^= u32(i32(i8(c))) | 0x20; h *= 0x01000193; } return h;
}
u32 boneCrc(const std::string& s) {
   if (s.empty()) return 0;
   static u32 t[256]; static bool init = [] { for (u32 i = 0; i < 256; ++i) { u32 c = i << 24; for (int k = 0; k < 8; ++k) c = c & 0x80000000u ? (c << 1) ^ 0x04C11DB7u : c << 1; t[i] = c; } return true; }(); (void)init;
   u32 c = 0xffffffffu; for (char ch : s) { u8 k = u8(ch >= 'A' && ch <= 'Z' ? ch + 32 : ch); c = (c << 8) ^ t[(c >> 24) ^ k]; } return ~c;
}
u64 hash64(const void* p, size_t n, u64 h) { auto c = (const u8*)p; for (size_t i = 0; i < n; ++i) { h ^= c[i]; h *= 0x100000001b3ull; } return h; }

Bytes readFile(const fs::path& p) {
   std::ifstream f(p, std::ios::binary | std::ios::ate); if (!f) throw Error("cannot open " + u8s(p));
   auto n = f.tellg(); if (n < 0) throw Error("cannot read " + u8s(p));
   Bytes b(size_t(n), 0); f.seekg(0); if (n > 0) f.read((char*)b.data(), n); if (!f) throw Error("cannot read " + u8s(p)); return b;
}
void writeFile(const fs::path& p, const Bytes& b) {
   auto tmp = p; tmp += ".tmp";
   { std::ofstream f(tmp, std::ios::binary); f.write((const char*)b.data(), std::streamsize(b.size())); f.flush(); if (!f) throw Error("cannot write " + u8s(p)); }
   std::error_code ec; fs::rename(tmp, p, ec);
   if (ec) { fs::remove(p, ec); fs::rename(tmp, p); }
}
void writeText(const fs::path& p, const std::string& s) { writeFile(p, Bytes(s.begin(), s.end())); }
std::string lower(std::string s) { for (auto& c : s) if (c >= 'A' && c <= 'Z') c += 32; return s; }
std::string u8s(const fs::path& p) { auto s = p.u8string(); return std::string(s.begin(), s.end()); }
std::string trim(const std::string& s) { size_t a = s.find_first_not_of(" \t\r\n"), b = s.find_last_not_of(" \t\r\n"); return a == std::string::npos ? "" : s.substr(a, b - a + 1); }
bool wildcard(const char* p, const char* s) {
   for (; *p; ++p, ++s) { if (*p == '*') { while (*p == '*') ++p; if (!*p) return true; for (; *s; ++s) if (wildcard(p, s)) return true; return false; } if (*p != *s) return false; }
   return !*s;
}

static const Json kNull;
const Json& Json::operator[](const char* k) const { if (t == Obj) for (auto& e : o) if (e.first == k) return e.second; return kNull; }
const Json& Json::operator[](size_t i) const { return t == Arr && i < a.size() ? a[i] : kNull; }
namespace {
struct JP {
   const char *p, *e; int depth = 0;
   void ws() { while (p < e && (*p == ' ' || *p == '\n' || *p == '\r' || *p == '\t')) ++p; }
   char peek() { ws(); if (p >= e) throw Error("bad JSON"); return *p; }
   std::string str() {
      std::string r; ++p;
      while (p < e && *p != '"') {
         if (*p == '\\' && p + 1 < e) {
            ++p; char c = *p++;
            if (c == 'n') r += '\n'; else if (c == 't') r += '\t';
            else if (c == 'u') { u32 v = 0; for (int i = 0; i < 4 && p < e; ++i, ++p) v = v * 16 + u32(*p <= '9' ? *p - '0' : (*p | 32) - 'a' + 10); if (v < 0x80) r += char(v); else if (v < 0x800) { r += char(0xC0 | v >> 6); r += char(0x80 | (v & 63)); } else { r += char(0xE0 | v >> 12); r += char(0x80 | (v >> 6 & 63)); r += char(0x80 | (v & 63)); } }
            else r += c;
         } else r += *p++;
      }
      if (p >= e) throw Error("bad JSON"); ++p; return r;
   }
   Json val() {
      if (++depth > 200) throw Error("bad JSON");
      Json j; char c = peek();
      if (c == '{') { j.t = Json::Obj; ++p; while (peek() != '}') { if (*p == ',') { ++p; continue; } if (*p != '"') throw Error("bad JSON"); auto k = str(); if (peek() != ':') throw Error("bad JSON"); ++p; j.o.emplace_back(k, val()); } ++p; }
      else if (c == '[') { j.t = Json::Arr; ++p; while (peek() != ']') { if (*p == ',') { ++p; continue; } j.a.push_back(val()); } ++p; }
      else if (c == '"') { j.t = Json::Str; j.s = str(); }
      else if (c == 't') { j.t = Json::Bool; j.n = 1; p += 4; } else if (c == 'f') { j.t = Json::Bool; p += 5; } else if (c == 'n') p += 4;
      else { std::string s; while (p < e && strchr("+-.eE0123456789", *p) && *p) s += *p++; if (s.empty()) throw Error("bad JSON"); j.t = Json::Num; j.n = strtod(s.c_str(), nullptr); }
      --depth; return j;
   }
};
}
Json Json::parse(const char* p, size_t n) { JP j{p, p + n}; return j.val(); }
