// g++ -std=c++17 -O2 -o physics_test tests/physics_test.cpp && ./physics_test
#include "../src/common/physics.h"
#include <cstdio>
using namespace phys;
int main() {
   int bad = 0; auto check = [&](bool ok, const char* what, float v) { printf("%s %s (%.4f)\n", ok ? "ok  " : "FAIL", what, v); bad += !ok; };
   // A skirt strand of five bones in front of a thigh that kicks 70 degrees forward and back while the soldier runs.
   Rig r; r.body = {{1, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 1, 0}}}, {2, {{1, 0, 0}, {0, 1, 0}, {0, 0, 1}, {0, 1, 0}}}}; r.collider = {{1, 1, {0, .95f, 0}, {0, .5f, 0}, .08f}}; r.set = {{0}};
   for (int i = 0; i < 5; ++i) r.spring.push_back({i - 1, 0, uint32_t(100 + i), 0, {0, 1 - i * .09f, .1f + i * .01f}, {0, .91f - i * .09f, .11f + i * .01f}, 1, .4f, .01f, {0, -.1f, 0}});
   r.finish(); std::string f; save(f, {r}); std::vector<Rig> back; check(load(f, back) && back[0].spring.size() == 5, "file round trip", float(f.size())); bool rejects = true; for (size_t n = 0; n < f.size(); ++n) { std::vector<Rig> x; rejects &= !load(f.substr(0, n), x); } check(rejects, "truncated files are rejected", 1);
   Mat I = {{{1, 0, 0, 0}, {0, 1, 0, 0}, {0, 0, 1, 0}, {0, 0, 0, 1}}}, hip = I, world = I; hip.m[3][1] = 1; State s; float worst = 1, stretch = 0; bool finite = true;
   for (int k = 0; k < 600; ++k) {
      float a = 1.2f * std::sin(k * .12f); Mat leg = I; leg.m[1][1] = leg.m[2][2] = std::cos(a); leg.m[1][2] = -std::sin(a); leg.m[2][1] = std::sin(a); leg.m[3][1] = 1; world.m[3][2] = k * .1f; const Mat* pose[2] = {&hip, &leg};
      s.advance(back[0], pose, world, 1 + k / 60.); Mat W = mul(mul(r.bindInv[1], leg), world); Vec A = point(W, r.collider[0].a), B = point(W, r.collider[0].b); Vec head = point(world, r.spring[0].pos);
      for (int i = 0; i < 5; ++i) { worst = std::min(worst, Rig::gap(s.cur[i], A, B) - back[0].keep[i][0]); stretch = std::max(stretch, std::fabs(length(s.cur[i] - head) - r.len[i])); head = s.cur[i]; finite &= std::isfinite(s.cur[i].x + s.cur[i].y + s.cur[i].z); }
   }
   check(finite, "stays finite", 1); check(stretch < .002f, "strands keep their length", stretch); check(worst > -.02f, "skirt stays outside the leg", worst); return bad;
}
