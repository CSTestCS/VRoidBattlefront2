// Fits an avatar onto a unit: the unit's bone orientations and height, the avatar's own proportions.
#include "avatar.h"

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

RigResult rigAvatar(const Avatar& A, const UnitRig& U, const std::string& id) {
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

   auto poseMesh = [&](const std::vector<AvVertex>& in) {
      std::vector<AvVertex> out(in);
      const float hipY = (J[LUpperLeg].y + J[RUpperLeg].y) * .5f, kneeY = (J[LLowerLeg].y + J[RLowerLeg].y) * .5f, half = std::max(.02f, std::fabs(J[LUpperLeg].x - J[RUpperLeg].x) * .5f);
      for (auto& v : out) {
         V3 p = v.pos * s; for (u8& b : v.bone) b = u8(remap[b]);
         // Skirts and coats hang from the hips in VRoid; let them follow the legs. Long hair follows the back.
         if (v.loose && v.bone[0] == Hips && p.y < hipY) {
            float t = smooth((hipY - p.y) / std::max(.05f, (hipY - kneeY) * .8f)) * .9f, l = smooth(.5f + p.x / (2.4f * half));
            v.bone[0] = Hips; v.bone[1] = LUpperLeg; v.bone[2] = RUpperLeg; v.w[0] = 1 - t; v.w[1] = t * l; v.w[2] = t * (1 - l); v.w[3] = 0;
         } else if (v.loose && v.bone[0] == Head && p.y < J[Neck].y) {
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
   auto hi = poseMesh(A.verts), lo = poseMesh(A.lowVerts);

   // Stand on the ground, sit on the unit's axis, match the height exactly.
   float sole = 1e9f; for (auto& v : hi) { float f = 0; for (int k = 0; k < 4; ++k) if (v.bone[k] == LFoot || v.bone[k] == RFoot || v.bone[k] == LToes || v.bone[k] == RToes) f += v.w[k]; if (f > .5f) sole = std::min(sole, v.pos.y); }
   if (sole > 1e8f) sole = std::min(P[LFoot].y, P[RFoot].y) - .08f;
   float top = A.headTop * s - J[Head].y + P[Head].y - sole, f = U.height / std::max(top, .05f);
   V3 off{-P[Hips].x, -sole, (has[Hips] ? S[Hips].p.z : 0) / f - P[Hips].z};
   for (auto* m : {&hi, &lo}) for (auto& v : *m) v.pos = (v.pos + off) * f;
   for (V3& p : P) p = (p + off) * f;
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
   auto emit = [&](OutModel& o, const std::vector<AvVertex>& in, const std::vector<AvGroup>& gs, const int* slot) {
      for (auto& v : in) {
         OutVertex q; q.pos = v.pos; q.nrm = v.nrm; q.u = v.u; q.v = v.v; std::map<int, float> w; for (int k = 0; k < 4; ++k) if (v.w[k] > 0) w[slot[v.bone[k]]] += v.w[k];
         std::vector<std::pair<float, int>> r; for (auto& e : w) r.push_back({e.second, e.first}); std::sort(r.rbegin(), r.rend()); if (r.size() > 3) r.resize(3); float t = 0; for (auto& e : r) t += e.first;
         q.w[0] = 0; for (size_t k = 0; k < r.size(); ++k) { q.bone[k] = u8(r[k].second); q.w[k] = r[k].first / t; }
         o.verts.push_back(q);
      }
      for (auto& g : gs) if (!g.idx.empty()) o.groups.push_back({id + (g.atlas ? "b" : "a"), g.atlas == 1, g.twoSided, g.idx});
   };
   Writer w; size_t file = w.begin("ucfb");
   for (int i = 0; i < 2; ++i) if (A.used[i]) writeTexture(w, id + (i ? "b" : "a"), A.atlas[i], i == 1);
   OutModel mh; mh.name = id; bones(U.hi, mh, true); int slot[HB_COUNT];
   for (int b = 0; b < HB_COUNT; ++b) { slot[b] = 0; for (size_t i = 0; i < mh.bones.size(); ++i) if (boneCrc(mh.bones[i]) == crc[to[b]]) slot[b] = int(i); }
   emit(mh, hi, A.groups, slot); writeModel(w, mh);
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
      for (auto& v : lo) { V3 o; for (int q = 0; q < 4; ++q) if (v.w[q] > 0) { int b = v.bone[q]; V3 d = v.pos - PP[b]; if (child[b] >= 0) d += dir[b] * (dot(d, dir[b]) * (k[b] - 1)); o += (T[b] + d) * v.w[q]; } v.pos = o; }
      float lt = 0; for (auto& v : lo) lt = std::max(lt, v.pos.y); (void)lt;
      OutModel ml; ml.name = id + "l"; bones(U.low, ml, false); emit(ml, lo, A.lowGroups, ls); writeModel(w, ml);
   }
   Bytes z = patchZaf(U.zaf, id, nt); writeRawChunk(w, "zaf_", z);
   w.end(file); R.lvl = std::move(w.b); return R;
}
