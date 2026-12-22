// Fits an avatar onto a unit: the unit's bone orientations and height, the avatar's own proportions.
#include "avatar.h"
#ifndef BONES_PER_MODEL                                             // tests use a small number to force splitting
#define BONES_PER_MODEL 120
#endif
static const size_t kBonesPerModel = BONES_PER_MODEL;

static const int kParent[HB_COUNT] = {-1, Hips, Spine, Chest, UpperChest, Neck, UpperChest, LShoulder, LUpperArm, LLowerArm, UpperChest, RShoulder, RUpperArm, RLowerArm,
                                      Hips, LUpperLeg, LLowerLeg, LFoot, Hips, RUpperLeg, RLowerLeg, RFoot};

void deriveWorlds(std::map<u32, Xform>& w, const std::vector<Joint>& js) {
   for (bool more = true; more;) {
      more = false;
      for (auto& j : js) {
         if (!j.parent) continue; bool a = w.count(j.crc), b = w.count(j.parent);
         if (b && !a) { w[j.crc] = compose(w[j.parent], {j.q, j.t}); more = true; }
         if (a && !b) { Quat q = qnorm(w[j.crc].q * j.q.conj()); w[j.parent] = {q, w[j.crc].p - q.rot(j.t)}; more = true; }
      }
   }
}

UnitRig loadUnitRig(const GameData& g, const UnitInfo& info) {
   UnitRig u; u.info = info; u.hi = g.model(info.geometry); u.skel = g.skeleton(info.skeleton, &u.zaf);
   const u32 head = boneCrc("bone_head"); std::vector<float> ys;
   for (auto& v : u.hi.verts) if (v.bone[0] == head && v.w[0] > .4f) ys.push_back(v.pos.y);
   if (ys.size() < 8) { ys.clear(); for (auto& v : u.hi.verts) ys.push_back(v.pos.y); }
   if (ys.empty()) ys.push_back(u.hi.boxMax.y);
   size_t k = size_t(double(ys.size() - 1) * .98); std::nth_element(ys.begin(), ys.begin() + ptrdiff_t(k), ys.end()); u.height = ys[k];
   if (!(u.height > .3f && u.height < 8)) throw Error(strf("unexpected unit height %.2f", u.height));
   for (int b : {Hips, LUpperArm, LLowerArm, LUpperLeg, LLowerLeg, RUpperArm, RLowerArm, RUpperLeg, RLowerLeg, Head}) {
      bool ok = false; for (auto& j : u.skel) ok |= j.crc == boneCrc(kGameBone[b]);
      if (!ok) throw Error(strf("this unit is not humanoid (no %s)", kGameBone[b]));
   }
   if (!info.geometryLow.empty()) try { u.low = g.model(info.geometryLow); u.hasLow = u.low.find(boneCrc("bone_pelvis")) >= 0; } catch (Error&) {}
   u.flip = u.hi.windingVotes < 0;
   u64 h = hash64(u.zaf.data(), u.zaf.size()); auto add = [&](const void* p, size_t n) { h = hash64(p, n, h); };
   for (auto* m : {&u.hi, &u.low}) for (size_t i = 0; i < m->bones.size(); ++i) { add(m->bones[i].c_str(), m->bones[i].size() + 1); add(&m->parent[i], sizeof(int)); add(&m->world[i], sizeof(Xform)); }
   add(&u.height, 4); add(&u.info.rootScale, 4); add(&u.flip, 1); u.key = h; return u;
}

// Rotations that swing T-posed limbs into the unit's bind pose without changing their lengths.
Repose repose(const V3* J, const bool* has, const Xform* S, const bool* hasFinger, const V3* finger) {
   const V3 fwd{0, 0, 1}; Repose R; Quat* Q = R.q; float* twist = R.twist; V3* axis = R.axis;
   auto limb = [&](int b, int child) {
      V3 da = J[child] - J[b]; if (!has[b] || len(da) < 1e-4f) { Q[b] = Q[kParent[b]]; axis[b] = Q[b].rot(norm(da)); return; }
      V3 ds = has[child] ? S[child].p - S[b].p : S[b].q.rot({1, 0, 0}); if (len(ds) < 1e-4f) ds = S[b].q.rot({1, 0, 0});
      bool std_ = dot(norm(ds), S[b].q.rot({1, 0, 0})) > .85f;       // game limb bones run along local +X and bend towards -Y
      Q[b] = std_ ? alignFrames(da, fwd, ds, -S[b].q.rot({0, 1, 0})) : shortestArc(da, ds); axis[b] = norm(ds);
   };
   for (int side = 0; side < 2; ++side) {
      int ua = side ? RUpperArm : LUpperArm, la = ua + 1, ha = ua + 2, ul = side ? RUpperLeg : LUpperLeg, ll = ul + 1, ft = ul + 2;
      limb(ua, la); limb(la, ha);
      if (has[ha] && dot(axis[la], S[la].q.rot({1, 0, 0})) > .85f) {
         V3 da = hasFinger[side] ? finger[side] - J[ha] : J[ha] - J[la];
         V3 across{0, 0, 1}, palm = cross(norm(da), across); if (palm.y > 0) palm = -palm;   // T-pose palms face down
         Q[ha] = alignFrames(da, palm, S[ha].q.rot({1, 0, 0}), -S[ha].q.rot({0, 1, 0}));
         Quat rel = qnorm(Q[ha] * Q[la].conj()); float t = 2 * std::atan2(dot(V3{rel.x, rel.y, rel.z}, axis[la]), rel.w);
         if (t > 3.14159265f) t -= 6.2831853f; if (t < -3.14159265f) t += 6.2831853f; twist[la] = t;
      } else Q[ha] = Q[la];
      limb(ul, ll); limb(ll, ft);
      if (has[ft]) {
         V3 a = J[ft + 1] - J[ft], b = has[ft + 1] ? S[ft + 1].p - S[ft].p : S[ft].q.rot({1, 0, 0}); a.y = b.y = 0;
         if (len(a) > 1e-3f && len(b) > 1e-3f) Q[ft] = axisAngle({0, 1, 0}, std::atan2(b.x, b.z) - std::atan2(a.x, a.z));
      }
      Q[ft + 1] = Q[ft];
   }
   return R;
}

void writePages(const Avatar& A, const std::string& name, Bytes& full, Bytes& half) {
   Writer f, h; size_t a = f.begin("ucfb"), b = h.begin("ucfb"); for (size_t i = 0; i < A.pages.size(); ++i) writeTexture(f, h, name + strf("_%zu", i), A.pages[i].img, A.pages[i].cutout);
   f.end(a); h.end(b); full = std::move(f.b); half = std::move(h.b);
}

RigResult rigAvatar(const Avatar& A, const UnitRig& U, const std::string& id, const std::string& textures) {
   // Stock bind pose of every joint, by bone CRC.
   std::map<u32, Xform> st; for (size_t i = 0; i < U.hi.bones.size(); ++i) st[boneCrc(U.hi.bones[i])] = U.hi.world[i];
   std::set<u32> joints; for (auto& j : U.skel) joints.insert(j.crc);
   if (!st.count(boneCrc("bone_pelvis"))) for (auto& j : U.skel) if (!j.parent && !st.count(j.crc)) st[j.crc] = Xform{};
   deriveWorlds(st, U.skel);
   u32 crc[HB_COUNT]; bool has[HB_COUNT]; Xform S[HB_COUNT];
   for (int b = 0; b < HB_COUNT; ++b) { crc[b] = boneCrc(kGameBone[b]); has[b] = st.count(crc[b]) && joints.count(crc[b]); if (has[b]) S[b] = st[crc[b]]; }
   // Where a unit lacks a bone, its weights go to the closest ancestor.
   int to[HB_COUNT]; for (int b = 0; b < HB_COUNT; ++b) { int p = b; while (p >= 0 && !has[p]) p = kParent[p]; to[b] = p < 0 ? int(Hips) : p; }

   // ---- avatar joints, completed and scaled to roughly the unit's height ----
   float s = U.height / std::max(A.headTop, .05f);
   V3 J[HB_COUNT]; for (int b = 0; b < HB_COUNT; ++b) J[b] = A.joint[b] * s;
   int remap[HB_COUNT]; for (int b = 0; b < HB_COUNT; ++b) remap[b] = b;
   if (!A.has[UpperChest]) { if (A.has[Chest]) { J[UpperChest] = J[Chest]; J[Chest] = lerp(J[Spine], J[UpperChest], .5f); remap[Chest] = UpperChest; } else { J[UpperChest] = lerp(J[Spine], J[Head], .45f); J[Chest] = lerp(J[Spine], J[UpperChest], .5f); } }
   if (!A.has[Chest] && A.has[UpperChest]) J[Chest] = lerp(J[Spine], J[UpperChest], .5f);
   if (!A.has[Neck]) J[Neck] = lerp(J[UpperChest], J[Head], .7f);
   if (!A.has[LShoulder]) J[LShoulder] = lerp(J[Neck], J[LUpperArm], .3f);
   if (!A.has[RShoulder]) J[RShoulder] = lerp(J[Neck], J[RUpperArm], .3f);
   for (int f : {LFoot, RFoot}) if (!A.has[f + 1]) { float l = len(J[f] - J[f - 1]); J[f + 1] = {J[f].x, J[f].y * .3f, J[f].z + l * .3f}; }

   // ---- repose: swing the avatar's limbs into the unit's bind pose, keeping their lengths ----
   V3 fing[2]; for (int side = 0; side < 2; ++side) fing[side] = A.hasFinger[side] ? A.middleFinger[side] * s : V3{};
   Repose rp = repose(J, has, S, A.hasFinger, fing); Quat* Q = rp.q; float* twist = rp.twist; V3* axis = rp.axis;
   V3 P[HB_COUNT]; P[Hips] = J[Hips];
   for (int b = 1; b < HB_COUNT; ++b) P[b] = P[kParent[b]] + Q[kParent[b]].rot(J[b] - J[kParent[b]]);

   // Springs and colliders move with the body part they hang from, exactly like the vertices around them.
   auto follow = [&](V3 p, int b) { b = remap[b]; return P[b] + Q[b].rot(p * s - J[b]); };
   std::vector<AvSpring> springs(A.springs); std::vector<AvCollider> colliders(A.colliders);
   for (auto& q : springs) { q.pos = follow(q.pos, q.anchor); q.tail = follow(q.tail, q.anchor); q.anchor = remap[q.anchor]; }
   for (auto& c : colliders) { c.a = follow(c.a, c.anchor); c.b = follow(c.b, c.anchor); c.anchor = remap[c.anchor]; }

   // physical: hair and cloth keep their spring bones. Otherwise they get a stand-in that needs no simulation.
   auto poseMesh = [&](const std::vector<AvVertex>& in, bool physical) {
      std::vector<AvVertex> out(in);
      const float hipY = (J[LUpperLeg].y + J[RUpperLeg].y) * .5f, kneeY = (J[LLowerLeg].y + J[RLowerLeg].y) * .5f, half = std::max(.02f, std::fabs(J[LUpperLeg].x - J[RUpperLeg].x) * .5f);
      for (auto& v : out) {
         V3 p = v.pos * s; for (u8& b : v.bone) b = u8(remap[b]);
         // Skirts and coats hang from the hips in VRoid; let them follow the legs. Long hair follows the back.
         const bool spring = physical && v.sprung();
         if (!spring) for (i16& q : v.spr) q = -1;
         if (!spring && v.loose && v.bone[0] == Hips && p.y < hipY) {
            float t = smooth((hipY - p.y) / std::max(.05f, (hipY - kneeY) * .8f)) * .9f, l = smooth(.5f + p.x / (2.4f * half));
            v.bone[0] = Hips; v.bone[1] = LUpperLeg; v.bone[2] = RUpperLeg; v.w[0] = 1 - t; v.w[1] = t * l; v.w[2] = t * (1 - l); v.w[3] = 0;
         } else if (!spring && v.loose && v.bone[0] == Head && p.y < J[Neck].y) {
            float t = smooth((J[Neck].y - p.y) / std::max(.05f, (J[Neck].y - J[Spine].y) * .5f)) * .85f;
            v.bone[0] = Head; v.bone[1] = UpperChest; v.w[0] = 1 - t; v.w[1] = t; v.w[2] = v.w[3] = 0;
         }
         V3 o, n; float sum = v.w[0] + v.w[1] + v.w[2] + v.w[3]; if (sum <= 0) { v.w[0] = sum = 1; }
         for (int k = 0; k < 4; ++k) {
            if (v.w[k] <= 0) continue; int b = v.bone[k]; v.w[k] /= sum; Quat q = Q[b];
            if (twist[b] != 0) { V3 d = J[b + 1] - J[b]; float L = len(d); q = qnorm(axisAngle(axis[b], twist[b] * smooth(dot(p - J[b], d) / (L * L))) * q); }
            o += (P[b] + q.rot(p - J[b])) * v.w[k]; n += q.rot(v.nrm) * v.w[k];
         }
         v.pos = o; v.nrm = norm(n);
      }
      return out;
   };
   auto hi = poseMesh(A.verts, false), lo = poseMesh(A.lowVerts, false); std::vector<AvVertex> hiP, loP; if (!springs.empty()) { hiP = poseMesh(A.verts, true); loP = poseMesh(A.lowVerts, true); }

   // Stand on the ground, sit on the unit's axis, match the height exactly.
   float sole = 1e9f; for (auto& v : hi) { float f = 0; for (int k = 0; k < 4; ++k) if (v.bone[k] == LFoot || v.bone[k] == RFoot || v.bone[k] == LToes || v.bone[k] == RToes) f += v.w[k]; if (f > .5f) sole = std::min(sole, v.pos.y); }
   if (sole > 1e8f) sole = std::min(P[LFoot].y, P[RFoot].y) - .08f;
   float top = A.headTop * s - J[Head].y + P[Head].y - sole, f = U.height / std::max(top, .05f);
   V3 off{-P[Hips].x, -sole, (has[Hips] ? S[Hips].p.z : 0) / f - P[Hips].z};
   for (auto* m : {&hi, &lo, &hiP, &loP}) for (auto& v : *m) v.pos = (v.pos + off) * f;
   for (auto& q : springs) { q.pos = (q.pos + off) * f; q.tail = (q.tail + off) * f; q.radius *= s * f; } for (auto& c : colliders) { c.a = (c.a + off) * f; c.b = (c.b + off) * f; c.radius *= s * f; }
   for (V3& p : P) p = (p + off) * f;
   // Skirts and coats: the unit's strides are wider than most avatars were made for, so the legs always count as obstacles.
   const size_t ownColliders = colliders.size(); bool cloth = false; for (auto& q : springs) cloth |= q.anchor == Hips && q.tail.y < P[LUpperLeg].y;
   if (cloth) for (int b : {LUpperLeg, RUpperLeg, LLowerLeg, RLowerLeg}) {
      std::vector<float> d; for (auto& v : hi) if (v.bone[0] == b && v.w[0] > .7f && !v.loose) { V3 ax = P[b + 1] - P[b], c = P[b] + ax * clampf(dot(v.pos - P[b], ax) / std::max(dot(ax, ax), 1e-6f), 0, 1); d.push_back(len(v.pos - c)); }
      if (d.size() < 8) continue; std::nth_element(d.begin(), d.begin() + ptrdiff_t(d.size() / 2), d.end()); AvCollider c; c.anchor = b; c.a = lerp(P[b], P[b + 1], b == LUpperLeg || b == RUpperLeg ? .12f : 0); c.b = P[b + 1]; c.radius = d[d.size() / 2]; colliders.push_back(c);
   }
   V3 anatomicalHand[2] = {P[LHand], P[RHand]};

   // The game holds weapons a fixed distance in front of the hand joint. Slide the joint up the forearm so that the grip meets the avatar's palm.
   float grip = .1662f; for (auto& j : U.skel) if (j.crc == boneCrc("hp_weapons") && j.parent == crc[RHand] && j.t.x > .02f && j.t.x < .5f) grip = j.t.x;
   for (int side = 0; side < 2; ++side) {
      int h = side ? RHand : LHand; if (!has[h]) continue; float fore = len(P[h] - P[h - 1]);
      float own = (A.hasFinger[side] ? len(A.middleFinger[side] * s - J[h]) * f : fore * .35f) * .85f;
      P[h] = P[h] - norm(P[h] - P[h - 1]) * clampf(grip - own, 0, fore * .4f);
   }

   // ---- root: legs keep their length, so the animated hip height scales with them ----
   const u32 rootCrc = boneCrc("bone_root"); V3 rootSt = st.count(rootCrc) ? st[rootCrc].p : S[Hips].p;
   V3 legSt = (S[LUpperLeg].p + S[RUpperLeg].p) * .5f; float lenSt = len(S[LUpperLeg].p - S[LLowerLeg].p) + (has[LFoot] ? len(S[LLowerLeg].p - S[LFoot].p) : 0), lenAv = len(P[LUpperLeg] - P[LLowerLeg]) + (has[LFoot] ? len(P[LLowerLeg] - P[LFoot]) : 0);
   float ratio = lenSt > .01f ? lenAv / lenSt : 1; V3 root = (P[LUpperLeg] + P[RUpperLeg]) * .5f - (legSt - rootSt) * ratio;
   P[Hips] = root + (S[Hips].p - rootSt) * ratio;
   RigResult R; R.height = U.height; R.stockHeight = U.height; R.rootScale = U.info.rootScale * (rootSt.y > .1f ? clampf(root.y / rootSt.y, .2f, 4) : 1);

   std::map<u32, V3> np; np[rootCrc] = root; for (int b = 0; b < HB_COUNT; ++b) if (has[b]) np[crc[b]] = P[b];
   std::map<u32, const Joint*> jm; for (auto& j : U.skel) jm[j.crc] = &j;
   std::function<V3(u32)> newPos = [&](u32 c) -> V3 { auto it = np.find(c); if (it != np.end()) return it->second; auto j = jm.find(c); if (j == jm.end() || !j->second->parent) return {}; u32 p = j->second->parent; np[c] = {}; V3 v = newPos(p) + st[p].q.rot(j->second->t); np[c] = v; return v; };
   std::map<u32, V3> nt;
   for (int b = 0; b < HB_COUNT; ++b) if (has[b]) { auto j = jm.find(crc[b]); if (j == jm.end() || !j->second->parent) continue; u32 p = j->second->parent; nt[crc[b]] = st[p].q.conj().rot(newPos(crc[b]) - newPos(p)); }

   // ---- output models ----
   auto bones = [&](const StockModel& m, OutModel& o, bool avatarPos) {
      o.bones = m.bones; o.parent = m.parent; o.world = m.world; o.flipWinding = U.flip;
      if (!avatarPos) return;
      for (int b = 0; b < HB_COUNT; ++b) if (has[b] && m.find(crc[b]) < 0) { int p = kParent[b]; while (p >= 0 && m.find(crc[p]) < 0) p = kParent[p]; o.bones.push_back(kGameBone[b]); o.parent.push_back(p < 0 ? 0 : m.find(crc[p])); o.world.push_back(S[b]); }
      std::vector<V3> pos(o.bones.size()); std::vector<int> done(o.bones.size(), 0);
      std::function<V3(size_t)> get = [&](size_t i) -> V3 { if (done[i]) return pos[i]; done[i] = 1; u32 c = boneCrc(o.bones[i]); auto it = np.find(c); int p = o.parent[i]; pos[i] = it != np.end() ? it->second : p >= 0 ? get(size_t(p)) + o.world[i].p - o.world[size_t(p)].p : o.world[i].p; return pos[i]; };
      for (size_t i = 0; i < pos.size(); ++i) get(i);
      for (size_t i = 0; i < pos.size(); ++i) o.world[i].p = pos[i];
   };
   Writer w; size_t file = w.begin("ucfb");
   // slot: the model's bone for each body part, or for each spring once index >= HB_COUNT.
   auto vertex = [&](const AvVertex& v, const std::function<int(int, int)>& slot) {
      OutVertex q; q.pos = v.pos; q.nrm = v.nrm; q.u = v.u; q.v = v.v; std::map<int, float> w; for (int k = 0; k < 4; ++k) if (v.w[k] > 0) w[slot(v.bone[k], v.spr[k])] += v.w[k];
      std::vector<std::pair<float, int>> r; for (auto& e : w) r.push_back({e.second, e.first}); std::sort(r.rbegin(), r.rend()); if (r.size() > 3) r.resize(3); float t = 0; for (auto& e : r) t += e.first;
      q.w[0] = 0; for (size_t k = 0; k < r.size(); ++k) { q.bone[k] = u8(r[k].second); q.w[k] = r[k].first / t; }
      return q;
   };
   auto group = [&](const AvGroup& g, const std::string& material) { OutGroup o; o.texture = textures + strf("_%d", g.page); o.material = material; o.cutout = g.cutout; o.twoSided = g.twoSided; return o; };
   auto moves = [](const std::vector<AvVertex>& v, const std::vector<u32>& ix, size_t t) { return v[ix[t]].sprung() || v[ix[t + 1]].sprung() || v[ix[t + 2]].sprung(); };
   // Writes one level of detail: the main model (body plus the stand-in for hair and cloth) and, for avatars with spring bones, the moving parts.
   std::vector<phys::Rig> levels;
   auto level = [&](OutModel& o, const std::vector<AvVertex>& in, const std::vector<AvVertex>& ph, const std::vector<AvGroup>& gs, const std::vector<AvVertex>& source, const int* slot, const std::vector<AvSpring>& sp, const std::vector<AvCollider>& co, char tag) {
      for (auto& v : in) o.verts.push_back(vertex(v, [&](int b, int) { return slot[b]; }));
      for (int pass = 0; pass < 2; ++pass) for (auto& g : gs) { OutGroup q = group(g, o.name + (pass ? "r" : "")); for (size_t t = 0; t + 2 < g.idx.size(); t += 3) if ((!sp.empty() && moves(source, g.idx, t)) == (pass == 1)) q.idx.insert(q.idx.end(), {g.idx[t], g.idx[t + 1], g.idx[t + 2]}); if (!q.idx.empty()) o.groups.push_back(q); }
      const size_t segments = writeModel(w, o); phys::Rig R; if (sp.empty()) return;
      auto pv = [](V3 v) { return phys::Vec{v.x, v.y, v.z}; };
      std::map<int, u32> bodies; auto body = [&](int b) { int i = slot[b]; auto e = bodies.emplace(i, u32(R.body.size())); if (e.second) { phys::Body q; q.crc = boneCrc(o.bones[size_t(i)]); Xform x = o.world[size_t(i)]; V3 r[4] = {x.q.rot({1, 0, 0}), x.q.rot({0, 1, 0}), x.q.rot({0, 0, 1}), x.p}; for (int k = 0; k < 4; ++k) for (int c = 0; c < 3; ++c) q.bind[k][c] = r[k][c]; R.body.push_back(q); } return e.first->second; };
      std::map<std::vector<u32>, u32> sets; R.scale = s * f; R.segments = u32(segments); auto bone = [](size_t i) { return strf("vbf_spring_%zu", i); };
      for (size_t i = 0; i < co.size(); ++i) R.collider.push_back({body(co[i].anchor), i >= ownColliders, pv(co[i].a), pv(co[i].b), co[i].radius});
      for (size_t i = 0; i < sp.size(); ++i) {
         auto& q = sp[i]; auto set = q.colliders; if (q.anchor == Hips) for (size_t c = ownColliders; c < co.size(); ++c) set.push_back(u32(c)); auto e = sets.emplace(set, u32(R.set.size())); if (e.second) R.set.push_back(set);
         R.spring.push_back({q.parent, body(q.anchor), boneCrc(bone(i)), e.first->second, pv(q.pos), pv(q.tail), q.stiffness, q.drag, q.radius, pv(q.gravity)});
      }
      // Moving triangles, strand by strand, into as many models as the bones need (the engine takes at most 127 bones per model).
      struct T { int key; u32 g, t; }; std::vector<T> todo; for (size_t g = 0; g < gs.size(); ++g) for (size_t t = 0; t + 2 < gs[g].idx.size(); t += 3) if (moves(source, gs[g].idx, t)) { int k = 1 << 30; for (size_t c = 0; c < 3; ++c) for (i16 x : ph[gs[g].idx[t + c]].spr) if (x >= 0) k = std::min(k, int(x)); int r = k; while (r < int(sp.size()) && sp[size_t(r)].parent >= 0) r = sp[size_t(r)].parent; todo.push_back({r * 10000 + k, u32(g), u32(t)}); }
      std::stable_sort(todo.begin(), todo.end(), [](const T& a, const T& b) { return a.key < b.key; });
      while (!todo.empty()) {
         OutModel m; m.name = id + tag + strf("%u", R.pieces++); m.flipWinding = o.flipWinding; m.bones = {"vbf_root"}; m.parent = {-1}; m.world = {Xform{}}; std::map<std::pair<int, int>, int> at; std::vector<OutGroup> out; for (auto& g : gs) out.push_back(group(g, o.name)); std::unordered_map<u32, u32> vm; std::vector<T> rest;
         auto key = [&](int b, int q) { return q >= 0 ? std::make_pair(-1, q) : std::make_pair(slot[b], -1); };
         for (auto& t : todo) {
            std::set<std::pair<int, int>> add; for (u32 c = 0; c < 3; ++c) { auto& v = ph[gs[t.g].idx[t.t + c]]; for (int k = 0; k < 4; ++k) if (v.w[k] > 0 && !at.count(key(v.bone[k], v.spr[k]))) add.insert(key(v.bone[k], v.spr[k])); }
            if (m.bones.size() + add.size() > kBonesPerModel) { rest.push_back(t); continue; }
            for (auto& k : add) { at[k] = int(m.bones.size()); m.parent.push_back(0); if (k.second >= 0) { m.bones.push_back(bone(size_t(k.second))); m.world.push_back({Quat{}, sp[size_t(k.second)].pos}); } else { m.bones.push_back(o.bones[size_t(k.first)]); m.world.push_back(o.world[size_t(k.first)]); } }
            for (u32 c = 0; c < 3; ++c) { u32 i = gs[t.g].idx[t.t + c]; auto e = vm.emplace(i, u32(m.verts.size())); if (e.second) m.verts.push_back(vertex(ph[i], [&](int b, int q) { return at.at(key(b, q)); })); out[t.g].idx.push_back(e.first->second); }
         }
         for (auto& g : out) if (!g.idx.empty()) m.groups.push_back(g);
         writeModel(w, m); if (rest.size() == todo.size() || R.pieces > 60) throw Error("the avatar's hair and cloth need too many bones"); todo.swap(rest);
      }
      levels.push_back(R);
   };
   OutModel mh; mh.name = id; bones(U.hi, mh, true); int slot[HB_COUNT];
   for (int b = 0; b < HB_COUNT; ++b) { slot[b] = 0; for (size_t i = 0; i < mh.bones.size(); ++i) if (boneCrc(mh.bones[i]) == crc[to[b]]) slot[b] = int(i); }
   level(mh, hi, hiP, A.groups, A.verts, slot, springs, colliders, 'p');
   if (U.hasLow) {
      // Distant soldiers share one simplified skeleton, so the far model takes the unit's own proportions.
      int ls[HB_COUNT]; V3 T[HB_COUNT], dir[HB_COUNT]; float k[HB_COUNT];
      static const int child[HB_COUNT] = {Spine, Chest, UpperChest, Neck, Head, -1, LUpperArm, LLowerArm, LHand, -1, RUpperArm, RLowerArm, RHand, -1, LLowerLeg, LFoot, -1, -1, RLowerLeg, RFoot, -1, -1};
      for (int b = 0; b < HB_COUNT; ++b) {
         int p = b, i; while ((i = U.low.find(crc[p])) < 0 && kParent[p] >= 0) p = kParent[p]; ls[b] = std::max(i, 0);
         T[b] = i >= 0 && p == b ? U.low.world[size_t(i)].p : has[b] ? S[b].p : P[b]; k[b] = 1;
      }
      T[LHand] = has[LHand] ? S[LHand].p : T[LHand]; T[RHand] = has[RHand] ? S[RHand].p : T[RHand]; V3 PP[HB_COUNT]; std::copy(P, P + HB_COUNT, PP); PP[LHand] = anatomicalHand[0]; PP[RHand] = anatomicalHand[1];
      for (int b = 0; b < HB_COUNT; ++b) if (child[b] >= 0) { V3 d = PP[child[b]] - PP[b], t = T[child[b]] - T[b]; dir[b] = norm(d); if (len(d) > .01f) k[b] = clampf(dot(t, dir[b]) / len(d), .4f, 2.5f); }
      auto fit = [&](V3 p, int b) { V3 d = p - PP[b]; if (child[b] >= 0) d += dir[b] * (dot(d, dir[b]) * (k[b] - 1)); return T[b] + d; };
      for (auto* m : {&lo, &loP}) for (auto& v : *m) { V3 o; for (int q = 0; q < 4; ++q) if (v.w[q] > 0) o += fit(v.pos, v.bone[q]) * v.w[q]; v.pos = o; }
      for (auto& q : springs) { q.pos = fit(q.pos, q.anchor); q.tail = fit(q.tail, q.anchor); } for (auto& c : colliders) { c.a = fit(c.a, c.anchor); c.b = fit(c.b, c.anchor); }
      OutModel ml; ml.name = id + "l"; bones(U.low, ml, false); level(ml, lo, loP, A.lowGroups, A.lowVerts, ls, springs, colliders, 'q');
   }
   Bytes z = patchZaf(U.zaf, id, nt); writeRawChunk(w, "zaf_", z);
   w.end(file); R.lvl = std::move(w.b); if (!levels.empty()) phys::save(R.physics, levels); return R;
}
