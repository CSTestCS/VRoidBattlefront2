#include "avatar.h"
#define CGLTF_IMPLEMENTATION
#include "../../third_party/cgltf/cgltf.h"
#define STB_IMAGE_IMPLEMENTATION
#define STBI_NO_STDIO
#include "../../third_party/stb/stb_image.h"
#include "../../third_party/meshoptimizer/meshoptimizer.h"

const char* const kVrmBone[HB_COUNT] = {"hips", "spine", "chest", "upperChest", "neck", "head", "leftShoulder", "leftUpperArm", "leftLowerArm", "leftHand",
   "rightShoulder", "rightUpperArm", "rightLowerArm", "rightHand", "leftUpperLeg", "leftLowerLeg", "leftFoot", "leftToes", "rightUpperLeg", "rightLowerLeg", "rightFoot", "rightToes"};
const char* const kGameBone[HB_COUNT] = {"bone_pelvis", "bone_a_spine", "bone_b_spine", "bone_ribcage", "bone_neck", "bone_head", "bone_l_clavicle", "bone_l_upperarm", "bone_l_forearm", "bone_l_hand",
   "bone_r_clavicle", "bone_r_upperarm", "bone_r_forearm", "bone_r_hand", "bone_l_thigh", "bone_l_calf", "bone_l_foot", "bone_l_toe", "bone_r_thigh", "bone_r_calf", "bone_r_foot", "bone_r_toe"};

namespace {
struct Mat { const cgltf_image* img = nullptr; float col[4] = {1, 1, 1, 1}; bool cutout = false, blend = false, twoSided = false; float cutoff = .5f; };

float toSrgb(float c) { return c <= 0.0031308f ? c * 12.92f : 1.055f * std::pow(c, 1 / 2.4f) - 0.055f; }

Image decode(const cgltf_image* im) {
   Image o; const u8* p = nullptr; size_t n = 0;
   if (im && im->buffer_view) { p = cgltf_buffer_view_data(im->buffer_view); n = im->buffer_view->size; }
   int c; u8* d = p ? stbi_load_from_memory(p, int(n), &o.w, &o.h, &c, 4) : nullptr;
   if (!d) { if (im) logf("    warning: a texture could not be decoded; using plain colour"); o.w = o.h = 4; o.px.assign(64, 255); return o; }
   o.px.assign(d, d + size_t(o.w) * o.h * 4); stbi_image_free(d); return o;
}

// One rectangle of one source texture that ends up in an atlas.
struct Island { Mat mat; int sheet = 0; float u0 = 1e9f, v0 = 1e9f, u1 = -1e9f, v1 = -1e9f; int x = 0, y = 0, w = 0, h = 0, page = 0; int iw = 0, ih = 0; bool holes = false, used = true; };

const int kPad = 4;
struct Sheet { int w, h; bool cutout, own; struct Seg { int x, y, w; }; std::vector<Seg> sky; int used = 0; };
bool place(Sheet& p, Island& i) {                       // skyline packing
   int w = i.w + kPad * 2, h = i.h + kPad * 2, bestY = 1 << 30, bestI = -1; auto& sky = p.sky; if (p.own) return false;
   for (size_t s = 0; s < sky.size(); ++s) {
      if (sky[s].x + w > p.w) break;
      int y = 0, left = w; for (size_t k = s; k < sky.size() && left > 0; ++k) { y = std::max(y, sky[k].y); left -= sky[k].w; }
      if (y + h <= p.h && y < bestY) { bestY = y; bestI = int(s); }
   }
   if (bestI < 0) return false;
   int x = sky[size_t(bestI)].x; i.x = x + kPad; i.y = bestY + kPad; p.used = std::max(p.used, bestY + h);
   std::vector<Sheet::Seg> ns; bool placed = false;
   for (auto& s : sky) {
      if (s.x + s.w <= x || s.x >= x + w) { if (s.x >= x + w && !placed) { ns.push_back({x, bestY + h, w}); placed = true; } ns.push_back(s); continue; }
      if (s.x < x) ns.push_back({s.x, s.y, x - s.x});
      if (!placed) { ns.push_back({x, bestY + h, w}); placed = true; }
      if (s.x + s.w > x + w) ns.push_back({x + w, s.y, s.x + s.w - x - w});
   }
   if (!placed) ns.push_back({x, bestY + h, w});
   sky.swap(ns); return true;
}
int pow2(int n) { int p = 4; while (p < n) p *= 2; return p; }

void blit(Image& dst, const Island& i, const Image& src) {
   const int pad = std::max({kPad, dst.w - i.w, dst.h - i.h}) * (i.x ? 0 : 1) + (i.x ? kPad : 0); float su = (i.u1 - i.u0) * float(src.w) / float(i.w), sv = (i.v1 - i.v0) * float(src.h) / float(i.h);
   auto wrap = [](int a, int n) { a %= n; return a < 0 ? a + n : a; };
   for (int y = -pad; y < i.h + pad; ++y) for (int x = -pad; x < i.w + pad; ++x) {
      int dx = i.x + x, dy = i.y + y; if (dx < 0 || dy < 0 || dx >= dst.w || dy >= dst.h) continue;
      float cx = float(std::min(std::max(x, 0), i.w - 1)), cy = float(std::min(std::max(y, 0), i.h - 1));
      float fx0 = i.u0 * float(src.w) + cx * su, fy0 = i.v0 * float(src.h) + cy * sv;
      int x0 = int(std::floor(fx0)), y0 = int(std::floor(fy0)), x1 = std::max(x0 + 1, int(std::ceil(fx0 + su - .01f))), y1 = std::max(y0 + 1, int(std::ceil(fy0 + sv - .01f)));
      float acc[3] = {0, 0, 0}, plain[3] = {0, 0, 0}, sa = 0; int n = 0;
      for (int b = y0; b < y1; ++b) for (int a = x0; a < x1; ++a) { const u8* p = &src.px[(size_t(wrap(b, src.h)) * src.w + size_t(wrap(a, src.w))) * 4]; float al = p[3] / 255.f; for (int c = 0; c < 3; ++c) { acc[c] += p[c] * al; plain[c] += p[c]; } sa += al; ++n; }
      u8* o = &dst.px[(size_t(dy) * dst.w + size_t(dx)) * 4];
      for (int c = 0; c < 3; ++c) o[c] = u8(clampf((i.sheet && sa > .01f ? acc[c] / sa : plain[c] / float(n)) * i.mat.col[c] + .5f, 0, 255));
      if (!i.sheet) { o[3] = 255; continue; }
      // The game alpha-tests at one half. Move the material's own threshold there and keep thin soft strands visible.
      float al = sa / float(n) * i.mat.col[3], cut = clampf(i.mat.blend ? .25f : i.mat.cutoff, .05f, .95f);
      o[3] = u8(clampf(al < cut ? al / cut * .5f : .5f + (al - cut) / (1 - cut) * .5f, 0, 1) * 255 + .5f);
   }
}

void decimate(std::vector<AvVertex>& verts, std::vector<AvGroup>& groups, size_t target, V3 head, float headScale) {
   size_t have = 0; for (auto& g : groups) have += g.idx.size() / 3; if (!target || have <= target) return;
   // One combined pass spreads the error evenly over the whole avatar. The face is measured enlarged, because that is where people look.
   std::vector<u32> idx, out; std::vector<u8> owner(verts.size(), 0); for (size_t g = 0; g < groups.size(); ++g) for (u32 i : groups[g].idx) { idx.push_back(i); owner[i] = u8(g); }
   std::vector<V3> pos(verts.size()); std::vector<float> at(verts.size() * 5);
   for (size_t i = 0; i < verts.size(); ++i) {
      auto& v = verts[i]; float k = v.bone[0] == Head ? (v.loose ? 1.0f : 1 + (headScale - 1) * v.w[0]) : 1; pos[i] = head + (v.pos - head) * k;
      at[i * 5] = v.nrm.x; at[i * 5 + 1] = v.nrm.y; at[i * 5 + 2] = v.nrm.z; at[i * 5 + 3] = v.u; at[i * 5 + 4] = v.v;
   }
   const float wt[5] = {.2f, .2f, .2f, 1.5f, 1.5f}; float err = 0;
   for (unsigned opt : {0u, unsigned(meshopt_SimplifyPermissive)}) {
      if (idx.size() <= target * 3) break; out.resize(idx.size());
      out.resize(meshopt_simplifyWithAttributes(out.data(), idx.data(), idx.size(), &pos[0].x, pos.size(), sizeof(V3), at.data(), 20, wt, 5, nullptr, target * 3, 1.0f, opt, &err)); idx = out;
   }
   if (idx.size() > target * 3 * 5 / 4) {            // hair cards can resist: fall back to the topology-free simplifier
      out.resize(idx.size()); size_t n = meshopt_simplifySloppy(out.data(), idx.data(), idx.size(), &pos[0].x, pos.size(), sizeof(V3), nullptr, target * 3, 1.0f, &err); out.resize(n); if (n) idx = out;
   }
   for (auto& g : groups) g.idx.clear();
   for (size_t t = 0; t + 2 < idx.size(); t += 3) { u8 g = owner[idx[t]]; if (owner[idx[t + 1]] == g && owner[idx[t + 2]] == g) groups[g].idx.insert(groups[g].idx.end(), {idx[t], idx[t + 1], idx[t + 2]}); }
   std::vector<u32> map(verts.size(), ~0u); std::vector<AvVertex> nv;
   for (auto& g : groups) for (u32& i : g.idx) { if (map[i] == ~0u) { map[i] = u32(nv.size()); nv.push_back(verts[i]); } i = map[i]; }
   verts.swap(nv);
}
}

Avatar loadVrm(const Bytes& file, const Options& opt) {
   cgltf_options co{}; cgltf_data* d = nullptr;
   if (cgltf_parse(&co, file.data(), file.size(), &d) != cgltf_result_success) throw Error("not a readable VRM file");
   std::unique_ptr<cgltf_data, void (*)(cgltf_data*)> hold(d, cgltf_free);
   if (cgltf_load_buffers(&co, d, nullptr) != cgltf_result_success || cgltf_validate(d) != cgltf_result_success) throw Error("the VRM file is damaged");
   for (size_t i = 0; i < d->extensions_required_count; ++i) if (strstr(d->extensions_required[i], "draco") || strstr(d->extensions_required[i], "meshopt")) throw Error("compressed VRM files are not supported; export without mesh compression");

   Json ext0, ext1;
   for (size_t i = 0; i < d->data_extensions_count; ++i) {
      auto& e = d->data_extensions[i]; if (!e.name || !e.data) continue;
      if (!strcmp(e.name, "VRM")) ext0 = Json::parse(e.data, strlen(e.data));
      if (!strcmp(e.name, "VRMC_vrm")) ext1 = Json::parse(e.data, strlen(e.data));
   }
   const bool v0 = ext0.t == Json::Obj && ext1.t != Json::Obj;
   if (!v0 && ext1.t != Json::Obj) throw Error("this file has no VRM avatar data (plain .glb files are not supported)");

   Avatar A; A.title = v0 ? ext0["meta"]["title"].s : ext1["meta"]["name"].s;
   std::vector<int> nodeBone(d->nodes_count, -1); int boneNode[HB_COUNT]; std::fill(boneNode, boneNode + HB_COUNT, -1); int fing[2] = {-1, -1};
   auto assign = [&](const std::string& name, double node) {
      if (node < 0 || node >= double(d->nodes_count)) return; int n = int(node);
      for (int b = 0; b < HB_COUNT; ++b) if (name == kVrmBone[b]) { nodeBone[size_t(n)] = b; boneNode[b] = n; }
      if (name == "leftMiddleProximal") fing[0] = n; if (name == "rightMiddleProximal") fing[1] = n;
   };
   if (v0) for (auto& h : ext0["humanoid"]["humanBones"].a) assign(h["bone"].s, h["node"].num(-1));
   else for (auto& h : ext1["humanoid"]["humanBones"].o) assign(h.first, h.second["node"].num(-1));
   for (int b : {Hips, Spine, Head, LUpperArm, LLowerArm, LHand, RUpperArm, RLowerArm, RHand, LUpperLeg, LLowerLeg, LFoot, RUpperLeg, RLowerLeg, RFoot})
      if (boneNode[b] < 0) throw Error(strf("the avatar has no '%s' bone", kVrmBone[b]));

   // VRM 0.x avatars look down -Z, VRM 1.0 and the game down +Z.
   auto face = [&](V3 p) { return v0 ? V3{-p.x, p.y, -p.z} : p; };
   std::vector<std::array<float, 16>> world(d->nodes_count);
   for (size_t i = 0; i < d->nodes_count; ++i) cgltf_node_transform_world(&d->nodes[i], world[i].data());
   auto xf = [](const float* m, V3 p, float w) { return V3{m[0] * p.x + m[4] * p.y + m[8] * p.z + m[12] * w, m[1] * p.x + m[5] * p.y + m[9] * p.z + m[13] * w, m[2] * p.x + m[6] * p.y + m[10] * p.z + m[14] * w}; };
   auto nodePos = [&](int n) { auto& m = world[size_t(n)]; return face({m[12], m[13], m[14]}); };
   for (int b = 0; b < HB_COUNT; ++b) if (boneNode[b] >= 0) { A.has[b] = true; A.joint[b] = nodePos(boneNode[b]); }
   for (int s = 0; s < 2; ++s) if (fing[s] >= 0) { A.hasFinger[s] = true; A.middleFinger[s] = nodePos(fing[s]); }
   // Nearest humanoid ancestor of every node; "loose" nodes are hair, skirts and accessories.
   std::vector<int> anchor(d->nodes_count, Hips); std::vector<bool> loose(d->nodes_count, false);
   for (size_t i = 0; i < d->nodes_count; ++i) { const cgltf_node* n = &d->nodes[i]; int hops = 0; while (n && nodeBone[size_t(n - d->nodes)] < 0 && hops < 1000) { n = n->parent; ++hops; } if (n) { anchor[i] = nodeBone[size_t(n - d->nodes)]; loose[i] = hops > 0; } }

   // VRM 1.0 "aim" constraints: a helper that points at the elbow or knee moves exactly like the limb it sits on.
   std::vector<int> aimed(d->nodes_count, -1);
   for (size_t i = 0; i < d->nodes_count; ++i) for (size_t k = 0; k < d->nodes[i].extensions_count; ++k) {
      auto& e = d->nodes[i].extensions[k]; if (!e.name || !e.data || strcmp(e.name, "VRMC_node_constraint")) continue;
      Json c = Json::parse(e.data, strlen(e.data)); double src = c["constraint"]["aim"]["source"].num(-1); if (src < 0 || src >= double(d->nodes_count)) continue;
      int b = nodeBone[size_t(src)], limb = b == LLowerArm ? LUpperArm : b == RLowerArm ? RUpperArm : b == LLowerLeg ? LUpperLeg : b == RLowerLeg ? RUpperLeg : b == LHand ? LLowerArm : b == RHand ? RLowerArm : b == LFoot ? LLowerLeg : b == RFoot ? RLowerLeg : -1;
      if (limb >= 0 && len(nodePos(int(i)) - A.joint[limb]) < .08f) aimed[i] = limb;
   }
   for (size_t i = 0; i < d->nodes_count; ++i) for (const cgltf_node* n = &d->nodes[i]; n && nodeBone[size_t(n - d->nodes)] < 0; n = n->parent) if (aimed[size_t(n - d->nodes)] >= 0) { anchor[i] = aimed[size_t(n - d->nodes)]; loose[i] = false; break; }

   // ---- spring bones: hair, skirts, ribbons ----
   std::vector<int> springOf(d->nodes_count, -1); auto inTree = [&](double n) { return n >= 0 && n < double(d->nodes_count); };
   if (opt.physics) {
      struct Raw { int node, tail; float stiff, drag, radius; V3 grav; std::vector<u32> col; }; std::vector<Raw> raws; std::vector<bool> seen(d->nodes_count, false); auto vec = [](const Json& j, V3 z) { return j.t == Json::Arr ? V3{float(j[size_t(0)].num()), float(j[1].num()), float(j[2].num())} : j.t == Json::Obj ? V3{float(j["x"].num()), float(j["y"].num()), float(j["z"].num())} : z; };
      std::vector<std::vector<u32>> cg; auto addCol = [&](int node, V3 a, V3 b, float r) { auto* m = world[size_t(node)].data(); A.colliders.push_back({anchor[size_t(node)], face(xf(m, a, 1)), face(xf(m, b, 1)), r}); return u32(A.colliders.size() - 1); };
      auto groupsOf = [&](const Json& j) { std::vector<u32> r; for (auto& g : j.a) if (g.num(-1) >= 0 && g.num() < double(cg.size())) for (u32 c : cg[size_t(g.num())]) if (std::find(r.begin(), r.end(), c) == r.end()) r.push_back(c); return r; };
      auto add = [&](int n, int tail, const Json& j, const char* st, const std::vector<u32>& col) { if (seen[size_t(n)] || nodeBone[size_t(n)] >= 0) return; seen[size_t(n)] = true; raws.push_back({n, tail, float(j[st].num(1)), clampf(float(j["dragForce"].num(.5)), 0, 1), float(j["hitRadius"].num(0)), face(vec(j["gravityDir"], {0, -1, 0})) * float(j["gravityPower"].num(0)), col}); };
      if (v0) {
         const Json& sa = ext0["secondaryAnimation"];
         for (auto& g : sa["colliderGroups"].a) { cg.emplace_back(); double n = g["node"].num(-1); if (inTree(n)) for (auto& c : g["colliders"].a) { V3 o = vec(c["offset"], {}); o.z = -o.z; cg.back().push_back(addCol(int(n), o, o, float(c["radius"].num()))); } }
         for (auto& g : sa["boneGroups"].a) { auto col = groupsOf(g["colliderGroups"]); for (auto& b : g["bones"].a) if (inTree(b.num(-1))) {
            std::function<void(const cgltf_node*, int)> walk = [&](const cgltf_node* n, int depth) { int i = int(n - d->nodes); if (depth > 200 || nodeBone[size_t(i)] >= 0) return; add(i, n->children_count ? int(n->children[0] - d->nodes) : -1, g, "stiffiness", col); for (size_t k = 0; k < n->children_count; ++k) walk(n->children[k], depth + 1); };
            walk(&d->nodes[size_t(b.num())], 0); } }
      } else for (size_t e = 0; e < d->data_extensions_count; ++e) {
         auto& x = d->data_extensions[e]; if (!x.name || !x.data || strcmp(x.name, "VRMC_springBone")) continue; Json sb = Json::parse(x.data, strlen(x.data)); std::vector<int> cid;
         for (auto& c : sb["colliders"].a) { double n = c["node"].num(-1); cid.push_back(-1); if (!inTree(n)) continue; auto &sp = c["shape"]["sphere"], &cp = c["shape"]["capsule"]; if (sp.t == Json::Obj) { V3 o = vec(sp["offset"], {}); cid.back() = int(addCol(int(n), o, o, float(sp["radius"].num()))); } else if (cp.t == Json::Obj) cid.back() = int(addCol(int(n), vec(cp["offset"], {}), vec(cp["tail"], {}), float(cp["radius"].num()))); }
         for (auto& g : sb["colliderGroups"].a) { cg.emplace_back(); for (auto& c : g["colliders"].a) if (c.num(-1) >= 0 && c.num() < double(cid.size()) && cid[size_t(c.num())] >= 0) cg.back().push_back(u32(cid[size_t(c.num())])); }
         for (auto& sp : sb["springs"].a) { auto col = groupsOf(sp["colliderGroups"]); auto& js = sp["joints"].a; for (size_t k = 0; k + 1 < js.size(); ++k) if (inTree(js[k]["node"].num(-1)) && inTree(js[k + 1]["node"].num(-1))) add(int(js[k]["node"].num()), int(js[k + 1]["node"].num()), js[k], "stiffness", col); }
      }
      auto depth = [&](int n) { int k = 0; for (auto* p = d->nodes[size_t(n)].parent; p && k < 1000; p = p->parent) ++k; return k; };
      std::stable_sort(raws.begin(), raws.end(), [&](const Raw& a, const Raw& b) { return depth(a.node) < depth(b.node); });
      std::vector<int> own(d->nodes_count, -1); if (raws.size() > 8000) raws.clear();
      for (auto& r : raws) {
         AvSpring q; q.node = r.node; q.anchor = anchor[size_t(r.node)]; q.pos = nodePos(r.node); auto* up = d->nodes[size_t(r.node)].parent; V3 dir = up ? q.pos - nodePos(int(up - d->nodes)) : V3{0, -1, 0}; if (len(dir) < 1e-4f) dir = {0, -1, 0};
         q.tail = r.tail >= 0 ? nodePos(r.tail) : q.pos + norm(dir) * .07f; if (len(q.tail - q.pos) < 1e-3f) q.tail = q.pos + norm(dir) * .02f;
         for (auto* p = up; p && nodeBone[size_t(p - d->nodes)] < 0; p = p->parent) if (own[size_t(p - d->nodes)] >= 0) { q.parent = own[size_t(p - d->nodes)]; break; }
         q.stiffness = r.stiff; q.drag = r.drag; q.radius = r.radius; q.gravity = r.grav; q.colliders = r.col; own[size_t(r.node)] = int(A.springs.size()); A.springs.push_back(q);
      }
      for (size_t i = 0; i < d->nodes_count; ++i) for (const cgltf_node* n = &d->nodes[i]; n && nodeBone[size_t(n - d->nodes)] < 0; n = n->parent) if (own[size_t(n - d->nodes)] >= 0) { springOf[i] = own[size_t(n - d->nodes)]; break; }
   }

   std::vector<Mat> mats(d->materials_count + 1);
   for (size_t i = 0; i < d->materials_count; ++i) {
      auto& m = d->materials[i]; Mat& o = mats[i]; auto& p = m.pbr_metallic_roughness;
      if (m.has_pbr_metallic_roughness) { if (p.base_color_texture.texture) o.img = p.base_color_texture.texture->image; for (int c = 0; c < 3; ++c) o.col[c] = toSrgb(clampf(p.base_color_factor[c], 0, 1)); o.col[3] = p.base_color_factor[3]; }
      o.cutout = m.alpha_mode != cgltf_alpha_mode_opaque; o.blend = m.alpha_mode == cgltf_alpha_mode_blend; o.twoSided = m.double_sided; if (m.alpha_mode == cgltf_alpha_mode_mask) o.cutoff = m.alpha_cutoff;
      if (v0) {
         auto& mp = ext0["materialProperties"][i]; auto& f = mp["floatProperties"];
         if (mp["shader"].s.find("MToon") != std::string::npos) {
            int bm = int(f["_BlendMode"].num()); o.cutout = bm > 0; o.blend = bm > 1; o.cutoff = float(f["_Cutoff"].num(.5)); o.twoSided = int(f["_CullMode"].num(2)) != 2;
            auto& c = mp["vectorProperties"]["_Color"]; if (c.a.size() == 4) for (size_t k = 0; k < 4; ++k) o.col[k] = clampf(float(c[k].num(1)), 0, 1);
            double ti = mp["textureProperties"]["_MainTex"].num(-1); if (ti >= 0 && ti < double(d->textures_count) && d->textures[size_t(ti)].image) o.img = d->textures[size_t(ti)].image;
         }
      }
   }

   std::vector<Island> isl; std::map<std::string, size_t> islOf; std::map<std::pair<size_t, bool>, size_t> groupOf;
   std::vector<size_t> grpIsl; std::vector<size_t> vertIsl; std::vector<AvGroup> raw;
   for (size_t ni = 0; ni < d->nodes_count; ++ni) {
      const cgltf_node& n = d->nodes[ni]; if (!n.mesh) continue;
      std::vector<std::array<float, 16>> jm;
      if (n.skin) for (size_t j = 0; j < n.skin->joints_count; ++j) {
         float ib[16] = {1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1, 0, 0, 0, 0, 1}; if (n.skin->inverse_bind_matrices) cgltf_accessor_read_float(n.skin->inverse_bind_matrices, j, ib, 16);
         auto& W = world[size_t(n.skin->joints[j] - d->nodes)]; std::array<float, 16> r;
         for (int c = 0; c < 4; ++c) for (int k = 0; k < 4; ++k) { r[size_t(c * 4 + k)] = 0; for (int q = 0; q < 4; ++q) r[size_t(c * 4 + k)] += W[size_t(q * 4 + k)] * ib[c * 4 + q]; }
         jm.push_back(r);
      }
      for (size_t pi = 0; pi < n.mesh->primitives_count; ++pi) {
         auto& pr = n.mesh->primitives[pi]; if (pr.type != cgltf_primitive_type_triangles) continue;
         const cgltf_accessor *ap = nullptr, *an = nullptr, *at = nullptr, *aj = nullptr, *aw = nullptr;
         for (size_t k = 0; k < pr.attributes_count; ++k) { auto& a = pr.attributes[k]; if (a.type == cgltf_attribute_type_position) ap = a.data; if (a.type == cgltf_attribute_type_normal) an = a.data; if (a.index) continue; if (a.type == cgltf_attribute_type_texcoord) at = a.data; if (a.type == cgltf_attribute_type_joints) aj = a.data; if (a.type == cgltf_attribute_type_weights) aw = a.data; }
         if (!ap || !ap->count) continue;
         const Mat& mt = pr.material ? mats[size_t(pr.material - d->materials)] : mats.back();
         if (mt.col[3] < .02f) continue;
         std::vector<u32> ix; size_t ic = pr.indices ? pr.indices->count : ap->count; ix.reserve(ic); for (size_t k = 0; k < ic; ++k) ix.push_back(u32(pr.indices ? cgltf_accessor_read_index(pr.indices, k) : k)); ix.resize(ix.size() / 3 * 3);
         // Only vertices this primitive uses: VRoid shares one vertex pool between primitives.
         std::vector<u32> rm(ap->count, ~0u);
         std::string key = strf("%zd|%.3f,%.3f,%.3f,%.3f|%d%d", mt.img ? ptrdiff_t(mt.img - d->images) : -1, mt.col[0], mt.col[1], mt.col[2], mt.col[3], mt.cutout, mt.blend);
         auto ins = islOf.emplace(key, isl.size()); if (ins.second) { Island is; is.mat = mt; is.sheet = mt.cutout; isl.push_back(is); } size_t si = ins.first->second;
         auto gi = groupOf.emplace(std::make_pair(si, mt.twoSided), raw.size()); if (gi.second) { raw.push_back({0, mt.twoSided, {}, mt.cutout}); grpIsl.push_back(si); } AvGroup& G = raw[gi.first->second];
         float minu = 1e9f, minv = 1e9f;
         if (at) for (u32 k : ix) { float t[2] = {0, 0}; cgltf_accessor_read_float(at, k, t, 2); minu = std::min(minu, t[0]); minv = std::min(minv, t[1]); }
         float shU = std::isfinite(minu) && at ? std::floor(minu + 1e-4f) : 0, shV = std::isfinite(minv) && at ? std::floor(minv + 1e-4f) : 0;
         for (u32 k : ix) {
            if (k >= ap->count) throw Error("the VRM file is damaged");
            if (rm[k] == ~0u) {
               rm[k] = u32(A.verts.size()); AvVertex v; float t[4] = {0, 0, 0, 0}; cgltf_accessor_read_float(ap, k, t, 3); V3 p{t[0], t[1], t[2]}; V3 nr{0, 1, 0};
               if (an) { cgltf_accessor_read_float(an, k, t, 3); nr = {t[0], t[1], t[2]}; }
               if (at) { cgltf_accessor_read_float(at, k, t, 2); v.u = t[0] - shU; v.v = t[1] - shV; }
               std::map<std::pair<int, int>, float> acc; float lw = 0;
               if (!jm.empty() && aj && aw) {
                  cgltf_uint j4[4] = {0, 0, 0, 0}; float w4[4] = {0, 0, 0, 0}; cgltf_accessor_read_uint(aj, k, j4, 4); cgltf_accessor_read_float(aw, k, w4, 4); float s = w4[0] + w4[1] + w4[2] + w4[3];
                  if (s < 1e-6f) { w4[0] = s = 1; } V3 P, N;
                  for (int q = 0; q < 4; ++q) if (w4[q] > 0) { if (j4[q] >= jm.size()) throw Error("the VRM file is damaged"); float w = w4[q] / s; P += xf(jm[j4[q]].data(), p, 1) * w; N += xf(jm[j4[q]].data(), nr, 0) * w; size_t nd = size_t(n.skin->joints[j4[q]] - d->nodes); acc[{anchor[nd], springOf[nd]}] += w; if (loose[nd]) lw += w; }
                  p = P; nr = N;
               } else { p = xf(world[ni].data(), p, 1); nr = xf(world[ni].data(), nr, 0); acc[{anchor[ni], springOf[ni]}] = 1; lw = loose[ni]; }
               v.pos = face(p); v.nrm = norm(face(nr)); v.loose = lw > .5f;
               if (!std::isfinite(v.pos.x + v.pos.y + v.pos.z + v.u + v.v)) throw Error("the VRM file is damaged");
               for (int q = 0; q < 4 && !acc.empty(); ++q) { auto b = std::max_element(acc.begin(), acc.end(), [](auto& x, auto& y) { return x.second < y.second; }); v.bone[q] = u8(b->first.first); v.spr[q] = i16(b->first.second); v.w[q] = b->second; acc.erase(b); }
               Island& I = isl[si]; I.u0 = std::min(I.u0, v.u); I.u1 = std::max(I.u1, v.u); I.v0 = std::min(I.v0, v.v); I.v1 = std::max(I.v1, v.v);
               A.verts.push_back(v); vertIsl.push_back(si);
            }
            G.idx.push_back(rm[k]);
         }
      }
   }
   for (auto& g : raw) A.sourceTris += g.idx.size() / 3;
   if (!A.sourceTris) throw Error("the avatar has no visible mesh");

   // ---- textures ----
   std::vector<Image> src(isl.size());
   for (size_t i = 0; i < isl.size(); ++i) {
      Island& I = isl[i]; src[i] = decode(I.mat.img); I.iw = src[i].w; I.ih = src[i].h; I.u1 = std::max(I.u1, I.u0 + 4.f / float(I.iw)); I.v1 = std::max(I.v1, I.v0 + 4.f / float(I.ih));
      I.u1 = std::min(I.u1, I.u0 + 4); I.v1 = std::min(I.v1, I.v0 + 4);
   }
   // Cut-out materials: drop triangles that are completely transparent and treat textures without any holes as solid.
   for (size_t g = 0; g < raw.size(); ++g) {
      Island& I = isl[grpIsl[g]]; if (!I.sheet) continue; const Image& im = src[grpIsl[g]]; float cut = clampf(I.mat.blend ? .25f : I.mat.cutoff, .02f, .98f) * 255 / std::max(I.mat.col[3], .02f); std::vector<u32> keep;
      for (size_t t = 0; t + 2 < raw[g].idx.size(); t += 3) {
         const AvVertex* v[3]; for (size_t k = 0; k < 3; ++k) v[k] = &A.verts[raw[g].idx[t + k]]; float W = float(im.w), H = float(im.h);
         int x0 = int(std::floor(std::min({v[0]->u, v[1]->u, v[2]->u}) * W)), x1 = int(std::ceil(std::max({v[0]->u, v[1]->u, v[2]->u}) * W)), y0 = int(std::floor(std::min({v[0]->v, v[1]->v, v[2]->v}) * H)), y1 = int(std::ceil(std::max({v[0]->v, v[1]->v, v[2]->v}) * H));
         int sx = std::max(1, (x1 - x0) / 48), sy = std::max(1, (y1 - y0) / 48); bool vis = false, hole = false;
         for (int y = y0; y <= y1; y += sy) for (int x = x0; x <= x1; x += sx) { int a = ((x % im.w) + im.w) % im.w, b = ((y % im.h) + im.h) % im.h; if (float(im.px[(size_t(b) * im.w + size_t(a)) * 4 + 3]) >= cut) vis = true; else hole = true; }
         if (vis) keep.insert(keep.end(), {raw[g].idx[t], raw[g].idx[t + 1], raw[g].idx[t + 2]}); I.holes |= hole && vis;
      }
      raw[g].idx.swap(keep);
   }
   for (size_t g = 0; g < raw.size(); ++g) { Island& I = isl[grpIsl[g]]; if (!I.holes) { I.sheet = 0; raw[g].cutout = false; } }
   // Hair strands are closed tubes. Drawing their insides as well would only make front and back flicker, so they become single-sided.
   for (size_t g = 0, ng = raw.size(); g < ng; ++g) {
      if (!raw[g].twoSided) continue; const auto ix = raw[g].idx; std::map<std::array<float, 3>, u32> weld; std::vector<u32> w(ix.size());
      for (size_t i = 0; i < ix.size(); ++i) { V3 p = A.verts[ix[i]].pos; w[i] = weld.emplace(std::array<float, 3>{p.x, p.y, p.z}, u32(weld.size())).first->second; }
      std::vector<u32> up(weld.size()); for (u32 i = 0; i < up.size(); ++i) up[i] = i; auto root = [&](u32 i) { while (up[i] != i) i = up[i] = up[up[i]]; return i; };
      for (size_t t = 0; t + 2 < w.size(); t += 3) { up[root(w[t])] = root(w[t + 1]); up[root(w[t + 1])] = root(w[t + 2]); }
      std::map<std::pair<u32, u32>, int> edge; for (size_t t = 0; t + 2 < w.size(); t += 3) for (size_t k = 0; k < 3; ++k) { u32 a = w[t + k], b = w[t + (k + 1) % 3]; if (a != b) ++edge[{std::min(a, b), std::max(a, b)}]; }
      struct C { int edges = 0, open = 0, verts = 0, hair = 0; }; std::map<u32, C> comp; for (auto& e : edge) { C& c = comp[root(e.first.first)]; ++c.edges; c.open += e.second == 1; }
      for (size_t i = 0; i < ix.size(); ++i) { C& c = comp[root(w[i])]; ++c.verts; c.hair += A.verts[ix[i]].bone[0] == Head; }
      AvGroup shut{0, false, {}, raw[g].cutout}; std::vector<u32> rest;
      for (size_t t = 0; t + 2 < ix.size(); t += 3) { C& c = comp[root(w[t])]; auto& d = c.hair * 2 > c.verts && c.open * 100 < c.edges * 12 ? shut.idx : rest; d.insert(d.end(), {ix[t], ix[t + 1], ix[t + 2]}); }
      raw[g].idx.swap(rest); if (!shut.idx.empty()) { raw.push_back(shut); grpIsl.push_back(grpIsl[g]); }
   }
   {  // forget vertices nothing uses any more
      std::vector<u32> map(A.verts.size(), ~0u); std::vector<AvVertex> nv; std::vector<size_t> ni; for (auto& g : raw) for (u32& i : g.idx) { if (map[i] == ~0u) { map[i] = u32(nv.size()); nv.push_back(A.verts[i]); ni.push_back(vertIsl[i]); } i = map[i]; }
      A.verts.swap(nv); vertIsl.swap(ni); if (A.verts.empty()) throw Error("the avatar has no visible mesh");
      std::vector<bool> any(isl.size(), false); for (size_t i : vertIsl) any[i] = true; for (size_t i = 0; i < isl.size(); ++i) isl[i].used = any[i];
   }
   // Every picture keeps its original resolution (up to TextureSize). Small ones share a page, large ones get their own.
   std::vector<Sheet> sheets; std::vector<Island*> order; for (auto& i : isl) if (i.used) order.push_back(&i);
   for (auto* i : order) {
      float w = float(i->iw) * (i->u1 - i->u0), h = float(i->ih) * (i->v1 - i->v0), k = std::min(1.f, float(opt.textureSize) / std::max(w, h));
      i->w = std::max(4, int(std::ceil(w * k - .01f))); i->h = std::max(4, int(std::ceil(h * k - .01f)));
   }
   std::sort(order.begin(), order.end(), [](Island* a, Island* b) { return a->h != b->h ? a->h > b->h : a->w > b->w; });
   const int shared = std::min(opt.textureSize, 2048);      // the engine stores texture positions in steps of 1/2048
   for (auto* i : order) {
      const bool cut = i->sheet == 1;
      if (std::max(i->w, i->h) > shared - kPad * 2) { i->x = i->y = 0; i->page = int(sheets.size()); sheets.push_back({pow2(i->w), pow2(i->h), cut, true, {}, i->h}); continue; }
      bool ok = false; for (size_t p = 0; p < sheets.size() && !ok; ++p) if (sheets[p].cutout == cut && place(sheets[p], *i)) { i->page = int(p); ok = true; }
      if (!ok) { sheets.push_back({shared, shared, cut, false, {{0, 0, shared}}, 0}); i->page = int(sheets.size()) - 1; if (!place(sheets.back(), *i)) throw Error("the avatar's textures do not fit"); }
   }
   for (auto& p : sheets) { AvPage g; g.cutout = p.cutout; g.img.w = p.w; g.img.h = p.own ? p.h : pow2(p.used); g.img.px.assign(size_t(g.img.w) * g.img.h * 4, p.cutout ? 0 : 128); A.pages.push_back(std::move(g)); }
   for (size_t i = 0; i < isl.size(); ++i) if (isl[i].used) blit(A.pages[size_t(isl[i].page)].img, isl[i], src[i]);
   for (size_t i = 0; i < A.verts.size(); ++i) {
      auto& v = A.verts[i]; auto& I = isl[vertIsl[i]]; auto& p = A.pages[size_t(I.page)].img;
      v.u = (float(I.x) + clampf((v.u - I.u0) / (I.u1 - I.u0), 0, 1) * float(I.w)) / float(p.w); v.v = (float(I.y) + clampf((v.v - I.v0) / (I.v1 - I.v0), 0, 1) * float(I.h)) / float(p.h);
   }
   for (size_t k = 0; k < raw.size(); ++k) { auto& g = raw[k]; if (g.idx.empty()) continue; g.page = isl[grpIsl[k]].page; AvGroup* t = nullptr; for (auto& o : A.groups) if (o.page == g.page && o.twoSided == g.twoSided) t = &o; if (!t) { A.groups.push_back({g.page, g.twoSided, {}, g.cutout}); t = &A.groups.back(); } t->idx.insert(t->idx.end(), g.idx.begin(), g.idx.end()); }

   // Highest point of the head, ignoring stray hair tips.
   std::vector<float> ys; for (auto& v : A.verts) if (v.bone[0] == Head) ys.push_back(v.pos.y);
   if (ys.empty()) for (auto& v : A.verts) ys.push_back(v.pos.y);
   std::nth_element(ys.begin(), ys.begin() + ptrdiff_t(double(ys.size() - 1) * .995), ys.end()); A.headTop = ys[size_t(double(ys.size() - 1) * .995)];

   decimate(A.verts, A.groups, size_t(opt.triangles), A.joint[Head], 2.5f);
   A.lowVerts = A.verts; A.lowGroups = A.groups;
   decimate(A.lowVerts, A.lowGroups, size_t(opt.lowTriangles), A.joint[Head], 1.6f);
   return A;
}
