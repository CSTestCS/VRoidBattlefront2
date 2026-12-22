// Retargets Mixamo FBX clips onto a unit's animation skeleton.
#include "avatar.h"
#include "../../third_party/ufbx/ufbx.h"

static const char* const kMix[HB_COUNT] = {"hips", "spine", "spine1", "spine2", "neck", "head", "leftshoulder", "leftarm", "leftforearm", "lefthand",
   "rightshoulder", "rightarm", "rightforearm", "righthand", "leftupleg", "leftleg", "leftfoot", "lefttoebase", "rightupleg", "rightleg", "rightfoot", "righttoebase"};
static const char* const kWeapons[] = {"rifle", "bazooka", "tool", "pistol", "melee"};
static const char* const kMove[] = {"idle_emote", "idle_checkweapon", "idle_lookaround", "idle_takeknee", "turnleft", "turnright", "walkforward", "runforward", "walkbackward", "runbackward", "walkright", "runright", "walkleft", "runleft",
   "shoot", "shoot2", "shoot_secondary", "shoot_secondary2", "charge", "reload"};
static const char* const kAction[] = {"sprint", "jump", "jump_forward", "jump_backward", "jump_left", "jump_right", "landsoft", "landhard", "fall", "thrown_flail", "thrown_flyingfront", "thrown_flyingback", "thrown_flyingleft", "thrown_flyingright",
   "thrown_tumblefront", "thrown_tumbleback", "thrown_bouncefrontsoft", "thrown_bouncebacksoft", "thrown_landfrontsoft", "thrown_landbacksoft", "stand_getupfront", "stand_getupback", "thrown_restfrontsoft", "thrown_restbacksoft",
   "diveforward", "jetpack_hover", "stand_deadhero", "stand_death_forward", "stand_death_backward", "stand_death_left", "stand_death_right", "stand_hitfront", "stand_hitback", "stand_hitleft", "stand_hitright"};
static const char* const kAlias[][2] = {
   {"idle", "stand_idle_emote"}, {"idle2", "stand_idle_checkweapon"}, {"idle3", "stand_idle_lookaround"}, {"walk", "stand_walkforward"}, {"run", "stand_runforward"},
   {"walkforward", "stand_walkforward"}, {"walkbackward", "stand_walkbackward"}, {"walkleft", "stand_walkleft"}, {"walkright", "stand_walkright"},
   {"runforward", "stand_runforward"}, {"runbackward", "stand_runbackward"}, {"runleft", "stand_runleft"}, {"runright", "stand_runright"}, {"turnleft", "stand_turnleft"}, {"turnright", "stand_turnright"},
   {"crouch", "crouch_idle_emote"}, {"crouchidle", "crouch_idle_emote"}, {"crouchwalk", "crouch_walkforward"}, {"crouchwalkforward", "crouch_walkforward"}, {"crouchwalkbackward", "crouch_walkbackward"}, {"crouchwalkleft", "crouch_walkleft"}, {"crouchwalkright", "crouch_walkright"},
   {"shoot", "stand_shoot"}, {"fire", "stand_shoot"}, {"reload", "stand_reload"}, {"crouchshoot", "crouch_shoot"}, {"crouchreload", "crouch_reload"}, {"land", "landsoft"}, {"falling", "fall"}, {"roll", "diveforward"}, {"dive", "diveforward"}, {"hover", "jetpack_hover"},
   {"death", "stand_death_backward"}, {"deathforward", "stand_death_forward"}, {"deathbackward", "stand_death_backward"}, {"deathleft", "stand_death_left"}, {"deathright", "stand_death_right"},
   {"hitfront", "stand_hitfront"}, {"hitback", "stand_hitback"}, {"hitleft", "stand_hitleft"}, {"hitright", "stand_hitright"}, {"getupfront", "stand_getupfront"}, {"getupback", "stand_getupback"}};

static bool knownSlot(const std::string& s) {
   for (auto a : kAction) if (s == a) return true;
   for (auto p : {"stand_", "crouch_", "prone_", "standalert_", "crouchalert_", "pronealert_"}) if (!s.rfind(p, 0)) for (auto m : kMove) if (s.substr(strlen(p)) == m) return true;
   return false;
}
bool parseSlot(const std::string& stem, ClipSlot& out) {
   std::string s; for (char c : lower(stem)) s += (c == ' ' || c == '-') ? '_' : c;
   out.weapon = "rifle"; for (auto w : kWeapons) if (!s.rfind(std::string(w) + "_", 0)) { out.weapon = w; s = s.substr(strlen(w) + 1); break; }
   if (s.size() > 5 && s.substr(s.size() - 5) == "_full") s.resize(s.size() - 5);
   if (knownSlot(s)) { out.slot = s; return true; }
   std::string flat; for (char c : s) if (c != '_') flat += c;
   for (auto& a : kAlias) if (flat == a[0]) { out.slot = a[1]; return true; }
   for (auto a : kAction) { std::string f; for (const char* c = a; *c; ++c) if (*c != '_') f += *c; if (f == flat) { out.slot = a; return true; } }
   return false;
}

static V3 v3(ufbx_vec3 v) { return {float(v.x), float(v.y), float(v.z)}; }
static Xform fromMat(const ufbx_matrix& m) { V3 x = norm(v3(m.cols[0])), y = norm(v3(m.cols[1])); y = norm(y - x * dot(x, y)); return {fromAxes(x, y, cross(x, y)), v3(m.cols[3])}; }

std::vector<Anim> retargetClip(const Bytes& file, const ClipSlot& slot, const UnitRig& U, const std::string& bank) {
   ufbx_load_opts lo{}; lo.target_axes = ufbx_axes_right_handed_y_up; lo.target_unit_meters = 1; lo.ignore_embedded = true; ufbx_error err;
   ufbx_scene* sc = ufbx_load_memory(file.data(), file.size(), &lo, &err); if (!sc) throw Error("not a readable FBX file");
   std::unique_ptr<ufbx_scene, void (*)(ufbx_scene*)> hold(sc, ufbx_free_scene);
   ufbx_node* bone[HB_COUNT] = {};
   for (size_t i = 0; i < sc->nodes.count; ++i) {
      std::string n = lower(sc->nodes.data[i]->name.data); size_t c = n.rfind(':'); if (c != std::string::npos) n = n.substr(c + 1); else if (!n.rfind("mixamorig", 0)) { n = n.substr(9); while (!n.empty() && (n[0] == '_' || (n[0] >= '0' && n[0] <= '9'))) n.erase(0, 1); }
      for (int b = 0; b < HB_COUNT; ++b) if (n == kMix[b] && !bone[b]) bone[b] = sc->nodes.data[i];
   }
   for (int b = 0; b < HB_COUNT; ++b) if (!bone[b] && b != Chest && b != UpperChest && b != LToes && b != RToes && b != Neck && b != LShoulder && b != RShoulder) throw Error(strf("no Mixamo '%s' bone in this file", kMix[b]));
   ufbx_anim_stack* stack = nullptr; for (size_t i = 0; i < sc->anim_stacks.count; ++i) if (!stack || sc->anim_stacks.data[i]->time_end - sc->anim_stacks.data[i]->time_begin > stack->time_end - stack->time_begin) stack = sc->anim_stacks.data[i];
   if (!stack || stack->time_end <= stack->time_begin) throw Error("this FBX file holds no animation");

   using Pose = std::vector<Xform>;
   auto fk = [&](const std::function<ufbx_transform(ufbx_node*)>& local) {
      std::unordered_map<ufbx_node*, ufbx_matrix> memo; std::function<ufbx_matrix(ufbx_node*)> w = [&](ufbx_node* n) { auto it = memo.find(n); if (it != memo.end()) return it->second; ufbx_transform t = local(n); ufbx_matrix m = ufbx_transform_to_matrix(&t); if (n->parent) { ufbx_matrix p = w(n->parent); m = ufbx_matrix_mul(&p, &m); } memo[n] = m; return m; };
      Pose r(HB_COUNT); for (int b = 0; b < HB_COUNT; ++b) if (bone[b]) r[size_t(b)] = fromMat(w(bone[b])); return r;
   };
   auto at = [&](double t) { return fk([&](ufbx_node* n) { return n->is_root ? n->local_transform : ufbx_evaluate_transform(stack->anim, n, t); }); };

   // ---- find the source T-pose ----
   auto score = [&](const Pose& p) {
      V3 left = p[LUpperArm].p - p[RUpperArm].p; left.y = 0; if (len(left) < 1e-4f) return 1e9f; left = norm(left); float s = 0;
      auto d = [&](int a, int b, V3 want) { s += std::acos(clampf(dot(norm(p[size_t(b)].p - p[size_t(a)].p), want), -1, 1)); };
      d(LUpperArm, LLowerArm, left); d(LLowerArm, LHand, left); d(RUpperArm, RLowerArm, -left); d(RLowerArm, RHand, -left); d(LUpperLeg, LLowerLeg, {0, -1, 0}); d(LLowerLeg, LFoot, {0, -1, 0}); d(RUpperLeg, RLowerLeg, {0, -1, 0}); d(RLowerLeg, RFoot, {0, -1, 0}); d(Hips, Head, {0, 1, 0}); return s;
   };
   std::vector<Pose> cand;
   { Pose p = fk([&](ufbx_node* n) { return n->local_transform; }); Pose q = p; bool any = false;
     for (size_t i = 0; i < sc->skin_clusters.count; ++i) { auto* c = sc->skin_clusters.data[i]; for (int b = 0; b < HB_COUNT; ++b) if (bone[b] && c->bone_node == bone[b]) { q[size_t(b)] = fromMat(c->bind_to_world); any = true; } }
     if (any) cand.push_back(q);
     for (size_t i = 0; i < sc->poses.count; ++i) { q = p; for (size_t k = 0; k < sc->poses.data[i]->bone_poses.count; ++k) { auto& bp = sc->poses.data[i]->bone_poses.data[k]; for (int b = 0; b < HB_COUNT; ++b) if (bone[b] == bp.bone_node) q[size_t(b)] = fromMat(bp.bone_to_world); } cand.push_back(q); }
     cand.push_back(p); }
   cand.push_back(fk([&](ufbx_node* n) { ufbx_transform t = n->local_transform; bool rig = false; for (auto* b : bone) rig |= b == n; if (rig) { ufbx_vec3 z{}; z = ufbx_find_vec3(&n->props, "PreRotation", z); t.rotation = ufbx_euler_to_quat(z, UFBX_ROTATION_ORDER_XYZ); } return t; }));
   cand.push_back(at(stack->time_begin));
   Pose rest; float best = 1e9f; for (auto& c : cand) { float s = score(c); if (s < best) { best = s; rest = c; } }
   if (best > 1e8f) throw Error("the FBX skeleton could not be understood");
   V3 left = rest[LUpperArm].p - rest[RUpperArm].p; Quat yaw = axisAngle({0, 1, 0}, std::atan2(left.z, left.x));   // turn the clip so that it faces +Z
   auto turn = [&](Pose& p) { for (auto& x : p) x = {qnorm(yaw * x.q), yaw.rot(x.p)}; }; turn(rest);
   auto child = [](int b) { return b == LUpperArm || b == LLowerArm || b == RUpperArm || b == RLowerArm || b == LUpperLeg || b == LLowerLeg || b == RUpperLeg || b == RLowerLeg ? b + 1 : -1; };
   for (int b : {LUpperArm, LLowerArm, RUpperArm, RLowerArm, LUpperLeg, LLowerLeg, RUpperLeg, RLowerLeg}) {       // remove what is left of a not-quite T-pose
      V3 want = b < RShoulder ? V3{1, 0, 0} : b < LUpperLeg ? V3{-1, 0, 0} : V3{0, -1, 0}; Quat c = shortestArc(rest[size_t(child(b))].p - rest[size_t(b)].p, want);
      rest[size_t(b)].q = qnorm(c * rest[size_t(b)].q); if (child(b) == LHand || child(b) == RHand) rest[size_t(child(b))].q = qnorm(c * rest[size_t(child(b))].q);
   }

   // ---- the unit's frames as they would sit on a T-posed body ----
   std::map<u32, Xform> st; for (size_t i = 0; i < U.hi.bones.size(); ++i) st[boneCrc(U.hi.bones[i])] = U.hi.world[i]; deriveWorlds(st, U.skel);
   std::set<u32> js; for (auto& j : U.skel) js.insert(j.crc);
   bool has[HB_COUNT]; Xform S[HB_COUNT]; for (int b = 0; b < HB_COUNT; ++b) { u32 c = boneCrc(kGameBone[b]); has[b] = st.count(c) && js.count(c); if (has[b]) S[b] = st[c]; }
   V3 J[HB_COUNT] = {{0, 1, 0}, {0, 1.1f, 0}, {0, 1.2f, 0}, {0, 1.3f, 0}, {0, 1.45f, 0}, {0, 1.55f, 0}, {.05f, 1.4f, 0}, {.15f, 1.4f, 0}, {.4f, 1.4f, 0}, {.65f, 1.4f, 0}, {-.05f, 1.4f, 0}, {-.15f, 1.4f, 0}, {-.4f, 1.4f, 0}, {-.65f, 1.4f, 0},
      {.1f, .95f, 0}, {.1f, .5f, 0}, {.1f, .08f, 0}, {.1f, 0, .15f}, {-.1f, .95f, 0}, {-.1f, .5f, 0}, {-.1f, .08f, 0}, {-.1f, 0, .15f}};
   const bool noFing[2] = {false, false}; const V3 zf[2]; Repose rp = repose(J, has, S, noFing, zf);
   const u32 rootCrc = boneCrc("bone_root"), dummy = boneCrc("dummyroot"); Xform rootSt = st.count(rootCrc) ? st[rootCrc] : S[Hips];
   Quat F[HB_COUNT]; for (int b = 0; b < HB_COUNT; ++b) F[b] = qnorm(rp.q[b].conj() * S[b].q);

   // ---- sample ----
   double dur = stack->time_end - stack->time_begin; int n = int(clampf(float(std::lround(dur * 30)) + 1, 2, 600)); std::vector<Pose> ps;
   for (int f = 0; f < n; ++f) { ps.push_back(at(stack->time_begin + dur * f / (n - 1))); turn(ps.back()); }
   float floor = std::min(rest[LFoot].p.y, rest[RFoot].p.y); if (bone[LToes] && bone[RToes]) floor = std::min({floor, rest[LToes].p.y, rest[RToes].p.y});
   if (std::fabs(floor) > .15f) floor = 0;                                       // hips are measured from the ground plane
   float srcH = std::max(.05f, rest[Hips].p.y - floor), k = rootSt.p.y / std::max(.05f, U.info.rootScale) / srcH; std::vector<V3> hip; for (auto& p : ps) hip.push_back((p[Hips].p - V3{0, floor, 0}) * k);
   const bool moving = slot.slot.find("walk") != std::string::npos || slot.slot.find("run") != std::string::npos || slot.slot == "sprint", air = !slot.slot.rfind("jump", 0) || slot.slot == "fall" || !slot.slot.rfind("thrown_fly", 0) || slot.slot == "thrown_flail" || slot.slot == "jetpack_hover";
   V3 travel; if (moving) { travel = hip.back() - hip[0]; travel.y = 0; if (len(travel) < .25f) travel = {}; }
   V3 mean; for (int f = 0; f < n; ++f) { hip[size_t(f)] = hip[size_t(f)] - travel * (float(f) / float(n - 1)); mean += hip[size_t(f)] * (1.f / float(n)); }
   for (auto& h : hip) { if (moving) { h.x -= mean.x; h.z -= mean.z; } else { V3 o = hip[0]; (void)o; } if (air) h.y = std::min(h.y, rootSt.p.y / U.info.rootScale * .95f); }
   if (!moving) { V3 o = hip[0]; for (auto& h : hip) { h.x -= o.x; h.z -= o.z; } }

   Anim A; A.frames = n; std::map<u32, size_t> tr;
   auto want = [&](u32 c) { if (c == rootCrc || c == dummy || c == boneCrc("hp_weapons")) return true; for (int b = 0; b < HB_COUNT; ++b) if (has[b] && c == boneCrc(kGameBone[b])) return true; return false; };
   for (auto& j : U.skel) if (want(j.crc)) { tr[j.crc] = A.tracks.size(); AnimTrack t; t.crc = j.crc; t.q.resize(size_t(n)); t.t.assign(size_t(n), j.t); t.animatedT = j.crc == rootCrc || (j.crc == dummy && moving); A.tracks.push_back(t); }
   std::map<u32, const Joint*> jm; for (auto& j : U.skel) jm[j.crc] = &j;
   for (int f = 0; f < n; ++f) {
      const Pose& p = ps[size_t(f)]; std::map<u32, Quat> w; Quat D[HB_COUNT]; int src[HB_COUNT];
      for (int b = 0; b < HB_COUNT; ++b) { int s = b; static const int up[HB_COUNT] = {0, Hips, Spine, Chest, UpperChest, Neck, UpperChest, LShoulder, LUpperArm, LLowerArm, UpperChest, RShoulder, RUpperArm, RLowerArm, Hips, LUpperLeg, LLowerLeg, LFoot, Hips, RUpperLeg, RLowerLeg, RFoot}; while (!bone[s]) s = up[s]; src[b] = s; D[b] = qnorm(p[size_t(s)].q * rest[size_t(s)].q.conj()); }
      for (int b = 0; b < HB_COUNT; ++b) if (has[b]) {
         Quat q = qnorm(D[b] * F[b]);
         if (rp.twist[b] != 0) q = qnorm(axisAngle(D[b].rot(rp.q[b].conj().rot(rp.axis[b])), -rp.twist[b] * .5f) * q);     // share the wrist's half turn with the forearm
         w[boneCrc(kGameBone[b])] = q;
      }
      w[rootCrc] = qnorm(D[Hips] * rootSt.q); (void)src;
      std::function<Quat(u32)> world = [&](u32 c) -> Quat { auto it = w.find(c); if (it != w.end()) return it->second; auto j = jm.find(c); if (j == jm.end()) return {}; Quat q = c == dummy || !j->second->parent ? Quat{} : qnorm(world(j->second->parent) * j->second->q); w[c] = q; return q; };
      for (auto& e : tr) { auto* j = jm[e.first]; Quat q = world(e.first); if (j->parent) q = qnorm(world(j->parent).conj() * q); else q = {}; A.tracks[e.second].q[size_t(f)] = q; }
      if (tr.count(rootCrc)) A.tracks[tr[rootCrc]].t[size_t(f)] = hip[size_t(f)];
      if (moving && tr.count(dummy)) A.tracks[tr[dummy]].t[size_t(f)] = travel * (float(f) / float(n - 1));
   }
   std::vector<Anim> out; auto add = [&](const std::string& s) { Anim a = A; a.name = bank + "_" + slot.weapon + "_" + s + "_full"; out.push_back(a); };
   add(slot.slot);
   for (auto p : {"stand", "crouch", "prone"}) { std::string q = std::string(p) + "_"; if (!slot.slot.rfind(q, 0)) for (auto m : kMove) if (slot.slot == q + m) add(std::string(p) + "alert_" + m); }
   return out;
}
