#include "character_builder.h"
#include <glm/gtc/matrix_transform.hpp>
#include <algorithm>
#include <array>
#include <cmath>
#include <functional>
#include <string>

namespace {

using glm::vec3;

constexpr float PI = 3.14159265358979f;

struct Infl {
    int   bone = -1;
    float w    = 0.0f;
};
using Weights = std::array<Infl, 4>;

Weights w1(int a) {
    Weights w{};
    w[0] = {a, 1.0f};
    return w;
}

Weights w2(int a, int b, float t) {
    t = std::clamp(t, 0.0f, 1.0f);
    Weights w{};
    w[0] = {a, 1.0f - t};
    w[1] = {b, t};
    return w;
}

float smooth01(float e0, float e1, float x) {
    float t = std::clamp((x - e0) / (e1 - e0), 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

struct Ring {
    vec3  c{0.0f};
    vec3  u{1.0f, 0.0f, 0.0f};
    vec3  v{0.0f, 0.0f, 1.0f};
    float ru = 0.1f;
    float rv = 0.1f;
    float rv_neg = -1.0f;
    float bulge = 0.0f;
    float neg_exp = 1.0f;
    std::function<float(float)> mod;
    vec3    color{1.0f};
    float   gloss = 0.0f;
    float   mat = -1.0f;
    float   tear = 0.0f;
    float   wrinkle = 0.0f;
    Weights w{};
};

struct Mesh {
    std::vector<SkinnedVertex> verts;
    std::vector<uint32_t>      idx;
    float mat = 0.0f;
    float wrinkle = 0.0f;
};

constexpr float MAT_SKIN = 0.0f, MAT_CLOTH = 1.0f, MAT_LEATHER = 2.0f, MAT_METAL = 3.0f,
                MAT_HAIR = 4.0f;

uint32_t add_vertex(Mesh &m, const vec3 &p, const vec3 &color, const Weights &w,
                    float gloss = 0.0f, float mat = -1.0f, float tear = 0.0f,
                    float wrinkle = 0.0f) {
    SkinnedVertex sv{};
    sv.position = p;
    sv.normal   = vec3(0.0f);
    sv.texcoord = {p.x, p.y};
    sv.tangent  = {p.z, mat < 0.0f ? m.mat : mat, tear, mat < 0.0f ? m.wrinkle : wrinkle};

    float total = 0.0f;
    for (const Infl &i : w)
        if (i.bone >= 0 && i.w > 0.0f) total += i.w;
    int slot = 0;
    for (const Infl &i : w) {
        if (i.bone < 0 || i.w <= 0.0f || total <= 0.0f) continue;
        sv.joints[slot]  = (uint8_t)i.bone;
        sv.weights[slot] = i.w / total;
        ++slot;
    }
    if (slot == 0) {
        sv.joints[0]  = 0;
        sv.weights[0] = 1.0f;
    }

    for (int k = 0; k < 3; ++k)
        sv.color[k] = (uint8_t)std::lround(std::clamp(color[k], 0.0f, 1.0f) * 255.0f);
    sv.color[3] = (uint8_t)std::lround(std::clamp(gloss, 0.0f, 1.0f) * 255.0f);

    m.verts.push_back(sv);
    return (uint32_t)m.verts.size() - 1;
}

vec3 ring_point(const Ring &r, float theta) {
    float cs = std::cos(theta), sn = std::sin(theta);
    float scale = r.mod ? r.mod(theta) : 1.0f;
    float along_v;
    if (sn >= 0.0f) {
        along_v = r.rv * (1.0f + r.bulge * sn * sn) * sn;
    } else {
        float rn = r.rv_neg >= 0.0f ? r.rv_neg : r.rv;
        along_v = -rn * std::pow(-sn, r.neg_exp);
    }
    return r.c + (r.u * (r.ru * cs) + r.v * along_v) * scale;
}

void add_loft(Mesh &m, const std::vector<Ring> &rings, int segs,
              const vec3 &pole0, const vec3 &pole1) {
    if (rings.size() < 2 || segs < 3) return;
    const uint32_t first_vert = (uint32_t)m.verts.size();
    const size_t   first_idx  = m.idx.size();
    const int      n          = (int)rings.size();

    for (const Ring &r : rings)
        for (int s = 0; s < segs; ++s)
            add_vertex(m, ring_point(r, 2.0f * PI * (float)s / (float)segs), r.color, r.w, r.gloss,
                       r.mat, r.tear, r.wrinkle);

    const Ring &rf = rings.front(), &rb = rings.back();
    uint32_t p0 = add_vertex(m, pole0, rf.color, rf.w, rf.gloss, rf.mat, rf.tear, rf.wrinkle);
    uint32_t p1 = add_vertex(m, pole1, rb.color, rb.w, rb.gloss, rb.mat, rb.tear, rb.wrinkle);

    auto at = [&](int k, int s) { return first_vert + (uint32_t)(k * segs + (s % segs)); };

    for (int k = 0; k + 1 < n; ++k) {
        for (int s = 0; s < segs; ++s) {
            uint32_t a = at(k, s), b = at(k, s + 1), c = at(k + 1, s), d = at(k + 1, s + 1);
            m.idx.insert(m.idx.end(), {a, b, d, a, d, c});
        }
    }
    for (int s = 0; s < segs; ++s) {
        m.idx.insert(m.idx.end(), {at(0, s + 1), at(0, s), p0});
        m.idx.insert(m.idx.end(), {at(n - 1, s), at(n - 1, s + 1), p1});
    }

    vec3 centroid(0.0f);
    for (uint32_t i = first_vert; i < (uint32_t)m.verts.size(); ++i)
        centroid += m.verts[i].position;
    centroid /= (float)(m.verts.size() - first_vert);

    float volume = 0.0f;
    for (size_t i = first_idx; i + 2 < m.idx.size(); i += 3) {
        vec3 a = m.verts[m.idx[i]].position - centroid;
        vec3 b = m.verts[m.idx[i + 1]].position - centroid;
        vec3 c = m.verts[m.idx[i + 2]].position - centroid;
        volume += glm::dot(a, glm::cross(b, c));
    }
    if (volume < 0.0f)
        for (size_t i = first_idx; i + 2 < m.idx.size(); i += 3)
            std::swap(m.idx[i + 1], m.idx[i + 2]);
}

void add_ellipsoid(Mesh &m, const vec3 &center, const vec3 &axis, const vec3 &u,
                   const vec3 &v, const vec3 &color, const Weights &w,
                   int stacks = 4, int segs = 8, float gloss = 0.0f) {
    std::vector<Ring> rings;
    for (int k = 1; k <= stacks; ++k) {
        float phi = PI * (float)k / (float)(stacks + 1);
        Ring  r;
        r.c = center - axis * std::cos(phi);
        float su = glm::length(u), sv = glm::length(v);
        r.u  = su > 0.0f ? u / su : vec3(1, 0, 0);
        r.v  = sv > 0.0f ? v / sv : vec3(0, 0, 1);
        r.ru = su * std::sin(phi);
        r.rv = sv * std::sin(phi);
        r.color = color;
        r.gloss = gloss;
        r.w     = w;
        rings.push_back(r);
    }
    add_loft(m, rings, segs, center - axis, center + axis);
}

void compute_normals(Mesh &m) {
    for (size_t i = 0; i + 2 < m.idx.size(); i += 3) {
        SkinnedVertex &a = m.verts[m.idx[i]];
        SkinnedVertex &b = m.verts[m.idx[i + 1]];
        SkinnedVertex &c = m.verts[m.idx[i + 2]];
        vec3 fn = glm::cross(b.position - a.position, c.position - a.position);
        a.normal += fn;
        b.normal += fn;
        c.normal += fn;
    }
    for (SkinnedVertex &sv : m.verts) {
        float len = glm::length(sv.normal);
        sv.normal = len > 1e-12f ? sv.normal / len : vec3(0.0f, 1.0f, 0.0f);
    }
}

std::string core_name(const std::string &full) {
    size_t colon = full.rfind(':');
    return colon == std::string::npos ? full : full.substr(colon + 1);
}

struct SideJoints {
    int shoulder = -1, arm = -1, forearm = -1, hand = -1;
    int middle1 = -1, middle_tip = -1, thumb1 = -1, thumb_tip = -1;
    int finger[5][4] = {{-1, -1, -1, -1}, {-1, -1, -1, -1}, {-1, -1, -1, -1},
                        {-1, -1, -1, -1}, {-1, -1, -1, -1}}; // thumb..pinky, joints 1..4
    int upleg = -1, leg = -1, foot = -1, toe = -1, toe_end = -1;
};

struct Rig {
    std::vector<vec3> pos;
    int hips = -1, spine = -1, spine1 = -1, spine2 = -1, neck = -1, head = -1;
    SideJoints side[2];
};

int find_joint(const GltfSkeleton &skel, const std::string &name) {
    for (int i = 0; i < (int)skel.bones.size(); ++i)
        if (core_name(skel.bones[i].name) == name) return i;
    return -1;
}

struct KeyR {
    float s;
    float r;
};

float catmull(float p0, float p1, float p2, float p3, float t) {
    float v = 0.5f * ((2.0f * p1) + (-p0 + p2) * t + (2.0f * p0 - 5.0f * p1 + 4.0f * p2 - p3) * t * t +
                      (-p0 + 3.0f * p1 - 3.0f * p2 + p3) * t * t * t);
    float lo = std::min(p1, p2), hi = std::max(p1, p2), pad = 0.12f * (hi - lo);
    return std::clamp(v, lo - pad, hi + pad);
}

float sample_keys(const std::vector<KeyR> &keys, float s) {
    if (s <= keys.front().s) return keys.front().r;
    if (s >= keys.back().s) return keys.back().r;
    const int n = (int)keys.size();
    for (int i = 1; i < n; ++i) {
        if (s <= keys[i].s) {
            float t = (s - keys[i - 1].s) / (keys[i].s - keys[i - 1].s);
            return catmull(keys[std::max(i - 2, 0)].r, keys[i - 1].r, keys[i].r,
                           keys[std::min(i + 1, n - 1)].r, t);
        }
    }
    return keys.back().r;
}

void densify(std::vector<float> &stations, float max_gap) {
    std::vector<float> out;
    for (size_t i = 0; i < stations.size(); ++i) {
        if (i > 0) {
            float gap = stations[i] - stations[i - 1];
            int   extra = gap > max_gap ? (int)std::ceil(gap / max_gap) - 1 : 0;
            for (int k = 1; k <= extra; ++k)
                out.push_back(stations[i - 1] + gap * (float)k / (float)(extra + 1));
        }
        out.push_back(stations[i]);
    }
    stations = std::move(out);
}

struct LimbSpec {
    vec3 a, b, c;
    int  bone_a = -1, bone_b = -1, bone_c = -1;
    std::vector<KeyR> keys;
    float pole_start = -0.3f, pole_end = 2.05f;
    float cut = 0.0f;
    float cloth_scale = 1.07f;
    vec3  cloth_color{1.0f}, skin_color{1.0f};
    float cut2 = 99.0f;
    float scale2 = 1.1f;
    vec3  color2{1.0f};
    vec3  ref{0.0f, 1.0f, 0.0f};
    int   segs = 12;
};

vec3 limb_point(const LimbSpec &l, float s) {
    return s <= 1.0f ? l.a + (l.b - l.a) * s : l.b + (l.c - l.b) * (s - 1.0f);
}

void add_limb(Mesh &m, const LimbSpec &l) {
    std::vector<float> stations;
    for (const KeyR &k : l.keys) stations.push_back(k.s);
    const float eps = 0.004f;
    bool has_cut = l.cut > l.keys.front().s + 0.02f && l.cut < l.keys.back().s - 0.02f;
    if (has_cut) {
        stations.erase(std::remove_if(stations.begin(), stations.end(),
                                      [&](float s) { return std::fabs(s - l.cut) < 0.03f; }),
                       stations.end());
        stations.push_back(l.cut - eps);
        stations.push_back(l.cut + eps);
    }
    bool has_cut2 = l.cut2 > l.keys.front().s + 0.02f && l.cut2 < l.keys.back().s - 0.02f;
    if (has_cut2) {
        stations.erase(std::remove_if(stations.begin(), stations.end(),
                                      [&](float s) { return std::fabs(s - l.cut2) < 0.03f; }),
                       stations.end());
        stations.push_back(l.cut2 - eps);
        stations.push_back(l.cut2 + eps);
    }
    std::sort(stations.begin(), stations.end());
    densify(stations, 0.13f);

    vec3 d0 = glm::normalize(l.b - l.a), d1 = glm::normalize(l.c - l.b);

    std::vector<Ring> rings;
    for (float s : stations) {
        float bend = smooth01(0.8f, 1.2f, s);
        vec3  d    = glm::normalize(glm::mix(d0, d1, bend));
        vec3  u    = l.ref - d * glm::dot(l.ref, d);
        u = glm::normalize(u);
        vec3 v = glm::cross(d, u);

        bool clothed = l.cut >= l.keys.back().s - 0.02f || (has_cut && s < l.cut);
        Ring r;
        r.c  = limb_point(l, s);
        r.u  = u;
        r.v  = v;
        r.ru = r.rv = sample_keys(l.keys, s) * (clothed ? l.cloth_scale : 1.0f);
        r.color = clothed ? l.cloth_color : l.skin_color;
        r.mat   = clothed ? MAT_CLOTH : MAT_SKIN;
        if (clothed) {
            float joint = std::exp(-((s - 1.0f) * (s - 1.0f)) / 0.07f);
            r.wrinkle = -(0.45f + 0.55f * joint);
            r.ru = r.rv = r.ru * (1.0f + 0.05f * joint * std::sin(s * 41.0f));
        }
        if (has_cut2 && s > l.cut2) {
            r.ru = r.rv = sample_keys(l.keys, s) * l.scale2 *
                          (1.0f + 0.03f * std::sin(s * 55.0f));
            r.color = l.color2;
            r.mat = MAT_LEATHER;
            r.wrinkle = -0.5f;
        }

        if (s < 0.8f)
            r.w = w1(l.bone_a);
        else if (s < 1.2f)
            r.w = w2(l.bone_a, l.bone_b, (s - 0.8f) / 0.4f);
        else if (s < 1.88f || l.bone_c < 0)
            r.w = w1(l.bone_b);
        else
            r.w = w2(l.bone_b, l.bone_c, (s - 1.88f) / 0.24f);
        rings.push_back(r);
    }
    add_loft(m, rings, l.segs, limb_point(l, l.pole_start), limb_point(l, l.pole_end));
}

struct TorsoKey {
    float y, ru, rvf, rvb, bulge;
};

TorsoKey sample_torso(const std::vector<TorsoKey> &keys, float y) {
    if (y <= keys.front().y) return keys.front();
    if (y >= keys.back().y) return keys.back();
    for (size_t i = 1; i < keys.size(); ++i) {
        if (y <= keys[i].y) {
            const TorsoKey &a = keys[i - 1], &b = keys[i];
            const TorsoKey &p0 = keys[i >= 2 ? i - 2 : 0];
            const TorsoKey &p3 = keys[std::min(i + 1, keys.size() - 1)];
            float t = (y - a.y) / std::max(b.y - a.y, 1e-6f);
            return {y, catmull(p0.ru, a.ru, b.ru, p3.ru, t), catmull(p0.rvf, a.rvf, b.rvf, p3.rvf, t),
                    catmull(p0.rvb, a.rvb, b.rvb, p3.rvb, t), glm::mix(a.bulge, b.bulge, t)};
        }
    }
    return keys.back();
}

struct HeadKey {
    float y, ru, rv, cz;
};

const HeadKey kSkull[] = {
    {0.012f, 0.038f, 0.045f, 0.030f}, {0.050f, 0.066f, 0.075f, 0.020f},
    {0.095f, 0.078f, 0.092f, 0.015f}, {0.135f, 0.082f, 0.098f, 0.012f},
    {0.180f, 0.076f, 0.094f, 0.010f}, {0.215f, 0.052f, 0.066f, 0.005f},
};
constexpr int   kSkullKeys   = (int)(sizeof(kSkull) / sizeof(kSkull[0]));
constexpr float kSkullChinY  = -0.010f;
constexpr float kSkullTopY   = 0.236f;

HeadKey sample_skull(float y) {
    if (y <= kSkull[0].y) return kSkull[0];
    if (y >= kSkull[kSkullKeys - 1].y) return kSkull[kSkullKeys - 1];
    for (int i = 1; i < kSkullKeys; ++i) {
        if (y <= kSkull[i].y) {
            const HeadKey &a = kSkull[i - 1], &b = kSkull[i];
            const HeadKey &p0 = kSkull[std::max(i - 2, 0)], &p3 = kSkull[std::min(i + 1, kSkullKeys - 1)];
            float t = (y - a.y) / (b.y - a.y);
            return {y, catmull(p0.ru, a.ru, b.ru, p3.ru, t), catmull(p0.rv, a.rv, b.rv, p3.rv, t),
                    glm::mix(a.cz, b.cz, t)};
        }
    }
    return kSkull[kSkullKeys - 1];
}

}

const char *hair_style_name(HairStyle s) {
    switch (s) {
        case HairStyle::Bald:    return "Bald";
        case HairStyle::Short:   return "Short";
        case HairStyle::Bob:     return "Bob";
        case HairStyle::Long:    return "Long";
        case HairStyle::Topknot: return "Topknot";
        case HairStyle::Mohawk:  return "Mohawk";
        default:                 return "?";
    }
}

const char *race_name(Race r) {
    switch (r) {
        case Race::Human:    return "Human";
        case Race::Elf:      return "Elf";
        case Race::Dwarf:    return "Dwarf";
        case Race::Orc:      return "Orc";
        case Race::Halfling: return "Halfling";
        case Race::Goblin:   return "Goblin";
        default:             return "?";
    }
}

void apply_race(CharacterParams &p, Race race) {
    const CharacterParams d{};
    p.height = d.height;           p.weight = d.weight;         p.muscle = d.muscle;
    p.head_size = d.head_size;     p.neck_length = d.neck_length;
    p.torso_length = d.torso_length; p.leg_length = d.leg_length;
    p.arm_length = d.arm_length;   p.shoulder_width = d.shoulder_width;
    p.hip_width = d.hip_width;     p.limb_thickness = d.limb_thickness;
    p.hand_size = d.hand_size;     p.foot_size = d.foot_size;
    p.jaw_width = d.jaw_width;     p.nose_size = d.nose_size;
    p.ear_size = d.ear_size;       p.ear_point = d.ear_point;
    p.tusks = d.tusks;             p.beard = d.beard;
    p.skin_color = d.skin_color;

    switch (race) {
        case Race::Human:
            break;
        case Race::Elf:
            p.height = 1.06f; p.weight = -0.45f; p.muscle = 0.1f;
            p.head_size = 1.05f; p.neck_length = 1.15f; p.leg_length = 1.06f;
            p.shoulder_width = 0.94f; p.limb_thickness = 1.0f;
            p.hand_size = 1.0f; p.foot_size = 1.0f;
            p.jaw_width = 0.85f; p.nose_size = 0.8f;
            p.ear_size = 1.1f; p.ear_point = 0.85f;
            p.skin_color = {0.74f, 0.68f, 0.64f};
            break;
        case Race::Dwarf:
            p.height = 0.86f; p.weight = 0.55f; p.muscle = 0.7f;
            p.head_size = 1.3f; p.neck_length = 0.7f; p.torso_length = 0.95f;
            p.leg_length = 0.62f; p.arm_length = 0.82f;
            p.shoulder_width = 1.18f; p.hip_width = 1.12f; p.limb_thickness = 1.5f;
            p.hand_size = 1.35f; p.foot_size = 1.3f;
            p.jaw_width = 1.2f; p.nose_size = 1.5f; p.beard = 0.85f;
            p.skin_color = {0.64f, 0.48f, 0.40f};
            break;
        case Race::Orc:
            p.height = 1.08f; p.weight = 0.4f; p.muscle = 1.0f;
            p.head_size = 1.15f; p.neck_length = 0.75f; p.leg_length = 0.92f;
            p.arm_length = 1.1f; p.shoulder_width = 1.28f; p.limb_thickness = 1.45f;
            p.hand_size = 1.4f; p.foot_size = 1.3f;
            p.jaw_width = 1.3f; p.nose_size = 1.1f;
            p.ear_size = 1.1f; p.ear_point = 0.35f; p.tusks = 1.0f;
            p.skin_color = {0.36f, 0.42f, 0.33f};
            break;
        case Race::Halfling:
            p.height = 0.72f; p.weight = 0.2f; p.muscle = 0.1f;
            p.head_size = 1.3f; p.leg_length = 0.8f; p.arm_length = 0.9f;
            p.limb_thickness = 1.15f; p.hand_size = 1.15f; p.foot_size = 1.35f;
            p.ear_point = 0.2f;
            p.skin_color = {0.68f, 0.55f, 0.46f};
            break;
        case Race::Goblin:
            p.height = 0.68f; p.weight = -0.3f; p.muscle = 0.2f;
            p.head_size = 1.45f; p.neck_length = 0.8f; p.leg_length = 0.78f;
            p.arm_length = 1.12f; p.shoulder_width = 0.9f; p.limb_thickness = 1.0f;
            p.hand_size = 1.35f; p.foot_size = 1.3f;
            p.jaw_width = 0.9f; p.nose_size = 1.7f;
            p.ear_size = 1.5f; p.ear_point = 1.0f; p.tusks = 0.3f;
            p.skin_color = {0.42f, 0.46f, 0.28f};
            break;
        default:
            break;
    }
}

CharacterBuild build_character(const GltfSkeleton &base, const CharacterParams &params) {
    CharacterBuild out;
    const int n = (int)base.bones.size();
    if (n == 0 || n > 65) return out;

    CharacterParams p = params;
    const float fem  = std::clamp(p.sex, 0.0f, 1.0f);
    const float masc = std::clamp(-p.sex, 0.0f, 1.0f);
    const float h    = std::max(p.height, 0.2f) * (1.0f + 0.02f * masc - 0.03f * fem);
    const float shw  = p.shoulder_width * (1.0f + 0.10f * masc - 0.08f * fem);
    const float hipw = p.hip_width * (1.0f + 0.10f * fem - 0.03f * masc);
    const float wpos = std::max(p.weight, 0.0f);

    std::vector<glm::mat4> bind(n);
    std::vector<vec3>      pos0(n);
    for (int i = 0; i < n; ++i) {
        int parent = base.bones[i].parent_index;
        if (parent >= i) return out;
        bind[i] = (parent < 0 ? base.armature_transform : bind[parent]) *
                  base.bones[i].local_rest_transform;
        pos0[i] = vec3(bind[i][3]);
    }

    std::vector<bool> in_hand(n, false);
    for (int i = 0; i < n; ++i) {
        int parent = base.bones[i].parent_index;
        if (parent < 0) continue;
        std::string pc = core_name(base.bones[parent].name);
        in_hand[i] = in_hand[parent] || pc == "LeftHand" || pc == "RightHand";
    }

    auto joint_scale = [&](int i) -> vec3 {
        std::string c = core_name(base.bones[i].name);
        if (c.rfind("Left", 0) == 0) c = c.substr(4);
        else if (c.rfind("Right", 0) == 0) c = c.substr(5);

        if (in_hand[i]) return vec3(h * p.hand_size);
        if (c == "Spine" || c == "Spine1" || c == "Spine2" || c == "Neck")
            return vec3(h, h * p.torso_length, h);
        if (c == "Head") return vec3(h, h * p.neck_length, h);
        if (c == "HeadTop_End") return vec3(h * p.head_size);
        if (c == "Shoulder") return vec3(h * shw, h * p.torso_length, h);
        if (c == "Arm") return vec3(h * shw, h, h);
        if (c == "ForeArm" || c == "Hand") return vec3(h * p.arm_length);
        if (c == "UpLeg") return vec3(h * hipw, h, h);
        if (c == "Leg" || c == "Foot") return vec3(h * p.leg_length);
        if (c == "ToeBase" || c == "Toe_End") return vec3(h * p.foot_size, h, h * p.foot_size);
        return vec3(h);
    };

    std::vector<vec3> pos(n);
    for (int i = 0; i < n; ++i) {
        int parent = base.bones[i].parent_index;
        if (parent < 0)
            pos[i] = pos0[i] * h;
        else
            pos[i] = pos[parent] + joint_scale(i) * (pos0[i] - pos0[parent]);
    }

    float min0 = 1e9f, min1 = 1e9f;
    for (int i = 0; i < n; ++i) {
        min0 = std::min(min0, pos0[i].y);
        min1 = std::min(min1, pos[i].y);
    }
    const float ground_shift = min0 * h - min1;
    for (vec3 &q : pos) q.y += ground_shift;

    out.skeleton = base;
    std::vector<glm::mat4> new_bind(n);
    for (int i = 0; i < n; ++i) {
        new_bind[i]    = bind[i];
        new_bind[i][3] = glm::vec4(pos[i], 1.0f);
        int parent     = base.bones[i].parent_index;
        glm::mat4 parent_global = parent < 0 ? base.armature_transform : new_bind[parent];
        out.skeleton.bones[i].local_rest_transform = glm::inverse(parent_global) * new_bind[i];
        out.skeleton.bones[i].inverse_bind_matrix  = glm::inverse(new_bind[i]);
    }

    Rig rig;
    rig.pos    = pos;
    rig.hips   = find_joint(base, "Hips");
    rig.spine  = find_joint(base, "Spine");
    rig.spine1 = find_joint(base, "Spine1");
    rig.spine2 = find_joint(base, "Spine2");
    rig.neck   = find_joint(base, "Neck");
    rig.head   = find_joint(base, "Head");
    const char *prefix[2] = {"Left", "Right"};
    for (int sd = 0; sd < 2; ++sd) {
        std::string  pf = prefix[sd];
        SideJoints  &sj = rig.side[sd];
        sj.shoulder   = find_joint(base, pf + "Shoulder");
        sj.arm        = find_joint(base, pf + "Arm");
        sj.forearm    = find_joint(base, pf + "ForeArm");
        sj.hand       = find_joint(base, pf + "Hand");
        sj.middle1    = find_joint(base, pf + "HandMiddle1");
        sj.middle_tip = find_joint(base, pf + "HandMiddle4");
        sj.thumb1     = find_joint(base, pf + "HandThumb1");
        sj.thumb_tip  = find_joint(base, pf + "HandThumb4");
        static const char *finger_names[5] = {"Thumb", "Index", "Middle", "Ring", "Pinky"};
        for (int f = 0; f < 5; ++f)
            for (int j = 0; j < 4; ++j)
                sj.finger[f][j] = find_joint(base, pf + "Hand" + finger_names[f] + std::to_string(j + 1));
        sj.upleg      = find_joint(base, pf + "UpLeg");
        sj.leg        = find_joint(base, pf + "Leg");
        sj.foot       = find_joint(base, pf + "Foot");
        sj.toe        = find_joint(base, pf + "ToeBase");
        sj.toe_end    = find_joint(base, pf + "Toe_End");
    }

    if (rig.hips < 0 || rig.spine < 0 || rig.spine1 < 0 || rig.spine2 < 0 ||
        rig.neck < 0 || rig.head < 0)
        return out;
    for (const SideJoints &sj : rig.side)
        if (sj.arm < 0 || sj.forearm < 0 || sj.hand < 0 || sj.upleg < 0 || sj.leg < 0 ||
            sj.foot < 0)
            return out;

    out.root_motion_scale = pos0[rig.hips].y > 1e-4f ? pos[rig.hips].y / pos0[rig.hips].y : 1.0f;

    Mesh m;
    const float u    = h;
    const float limb = p.limb_thickness * (1.0f + 0.18f * p.weight) *
                       (1.0f + 0.08f * masc - 0.08f * fem);
    const float mus  = std::clamp(p.muscle, 0.0f, 1.5f);
    const float tw   = 1.0f + 0.22f * p.weight;
    const float td   = 1.15f * (1.0f + 0.30f * p.weight);

    const vec3 X(1, 0, 0), Y(0, 1, 0), Z(0, 0, 1);
    const vec3 skin = p.skin_color;

    const float yH  = pos[rig.hips].y,   yS0 = pos[rig.spine].y, yS1 = pos[rig.spine1].y;
    const float yS2 = pos[rig.spine2].y, yN  = pos[rig.neck].y,  yHD = pos[rig.head].y;
    const float yA  = pos[rig.side[0].arm].y;
    const float xA  = std::fabs(pos[rig.side[0].arm].x);
    const float xL  = std::fabs(pos[rig.side[0].upleg].x);
    const float yUL = pos[rig.side[0].upleg].y;

    struct SpineNode { float y; int bone; };
    const SpineNode spine_nodes[6] = {
        {yH, rig.hips},
        {(yS0 + yS1) * 0.5f, rig.spine},
        {(yS1 + yS2) * 0.5f, rig.spine1},
        {(yS2 + yN) * 0.5f, rig.spine2},
        {(yN + yHD) * 0.5f, rig.neck},
        {yHD + 0.03f * u, rig.head},
    };
    auto spine_weights = [&](float y) -> Weights {
        if (y <= spine_nodes[0].y) return w1(spine_nodes[0].bone);
        for (int i = 1; i < 6; ++i)
            if (y <= spine_nodes[i].y)
                return w2(spine_nodes[i - 1].bone, spine_nodes[i].bone,
                          (y - spine_nodes[i - 1].y) /
                              std::max(spine_nodes[i].y - spine_nodes[i - 1].y, 1e-5f));
        return w1(spine_nodes[5].bone);
    };

    const int spine_chain[6] = {rig.hips, rig.spine, rig.spine1, rig.spine2, rig.neck, rig.head};
    auto spine_z = [&](float y) -> float {
        if (y <= pos[spine_chain[0]].y) return pos[spine_chain[0]].z;
        for (int i = 1; i < 6; ++i) {
            const vec3 &a = pos[spine_chain[i - 1]], &b = pos[spine_chain[i]];
            if (y <= b.y) return glm::mix(a.z, b.z, (y - a.y) / std::max(b.y - a.y, 1e-5f));
        }
        return pos[spine_chain[5]].z;
    };

    {
        const float hip_r    = xL + 0.080f * u * tw * (1.0f + 0.10f * fem);
        const float waist_r  = 0.135f * u * (1.0f + 0.40f * p.weight) *
                               (1.0f - 0.14f * fem + 0.04f * masc) * (0.6f + 0.4f * hipw);
        const float chest_r  = 0.180f * u * shw * tw * (1.0f + 0.08f * mus) * (1.0f - 0.05f * fem);
        const float line_r   = std::max(xA - 0.012f * u, 0.08f * u);
        const float neck_t   = (0.75f + 0.25f * limb) * (1.0f + 0.25f * mus * masc);
        const float bust     = 0.42f * fem;
        const float belly    = 0.40f * wpos;
        const float pecs     = 0.10f * mus * (1.0f - fem);

        std::vector<TorsoKey> keys = {
            {yH - 0.100f * u, 0.070f * u * tw, 0.060f * u * td, 0.060f * u * td, 0.0f},
            {yUL, hip_r, 0.105f * u * td, 0.114f * u * td * (1.0f + 0.06f * fem), 0.0f},
            {yH + 0.020f * u, hip_r * 0.98f, 0.102f * u * td, 0.106f * u * td, belly * 0.5f},
            {yS0, glm::mix(hip_r, waist_r, 0.6f), 0.095f * u * td, 0.095f * u * td, belly},
            {yS1 - 0.030f * u, waist_r, 0.090f * u * td, 0.090f * u * td, belly},
            {yS1 + 0.060f * u, glm::mix(waist_r, chest_r, 0.6f), 0.100f * u * td, 0.100f * u * td,
             belly * 0.4f + bust * 0.25f},
            {yS2 - 0.010f * u, chest_r * 0.98f, 0.110f * u * td, 0.105f * u * td, bust + pecs},
            {yS2 + 0.050f * u, chest_r, 0.110f * u * td, 0.105f * u * td, bust * 0.55f + pecs},
            {yA - 0.010f * u, line_r, 0.095f * u * td, 0.095f * u * td, 0.0f},
            {(yA + yN) * 0.5f + 0.020f * u, 0.095f * u * shw, 0.070f * u, 0.072f * u, 0.0f},
            {yN + 0.035f * u, 0.052f * u * neck_t, 0.052f * u * neck_t, 0.052f * u * neck_t, 0.0f},
            {yHD + 0.020f * u, 0.046f * u * neck_t, 0.050f * u * neck_t, 0.050f * u * neck_t, 0.0f},
        };
        std::sort(keys.begin(), keys.end(),
                  [](const TorsoKey &a, const TorsoKey &b) { return a.y < b.y; });

        const float belt_lo  = yS0 - 0.018f * u;
        const float belt_hi  = yS0 + 0.022f * u;
        const float neckline = yN + 0.015f * u;
        const float eps      = 0.0015f * u;

        std::vector<float> ys;
        for (const TorsoKey &k : keys) ys.push_back(k.y);
        for (float cut : {belt_lo, belt_hi, neckline}) {
            ys.erase(std::remove_if(ys.begin(), ys.end(),
                                    [&](float y) { return std::fabs(y - cut) < 0.006f * u; }),
                     ys.end());
            ys.push_back(cut - eps);
            ys.push_back(cut + eps);
        }
        std::sort(ys.begin(), ys.end());
        densify(ys, 0.032f * u);

        std::vector<Ring> rings;
        for (float y : ys) {
            TorsoKey k = sample_torso(keys, y);
            Ring r;
            float forward = y < yN ? 0.020f * u : 0.010f * u;
            r.c = vec3(0.0f, y, spine_z(y) + forward);
            r.u = X;
            r.v = Z;
            float scale = 1.0f;
            if (y < belt_lo)       { r.color = p.bottom_color; r.mat = MAT_CLOTH; r.wrinkle = -0.5f; }
            else if (y < belt_hi)  { r.color = p.belt_color; scale = 1.035f; r.mat = MAT_LEATHER; }
            else if (y < neckline) {
                r.color = p.top_color * 0.85f; r.mat = MAT_CLOTH; r.wrinkle = -0.7f;
                scale = 1.015f + 0.012f * std::sin(y / u * 70.0f);
            }
            else                   { r.color = skin; r.mat = MAT_SKIN; }
            r.ru     = k.ru * scale;
            r.rv     = k.rvf * scale;
            r.rv_neg = k.rvb * scale;
            r.bulge  = k.bulge;
            r.w      = spine_weights(y);
            rings.push_back(r);
        }
        vec3 pole0(0.0f, yH - 0.135f * u, spine_z(yH) + 0.02f * u);
        vec3 pole1(0.0f, yHD + 0.035f * u, spine_z(yHD) + 0.01f * u);
        add_loft(m, rings, 20, pole0, pole1);

        const float zc = spine_z(yH) + 0.020f * u;
        const float wear = std::clamp(p.wear, 0.0f, 1.2f);
        auto column_hash = [](int j, int salt) {
            uint32_t hsh = (uint32_t)(j + 1) * 2654435761u ^ (uint32_t)salt * 40503u;
            hsh = (hsh ^ (hsh >> 15)) * 2246822519u;
            return (float)((hsh >> 9) & 0x3FFu) / 1023.0f;
        };
        auto finish_patch = [&](ClothPatch &patch, Mesh &pm) {
            for (int r = 0; r + 1 < patch.rows; ++r) {
                int span = patch.wrap ? patch.cols : patch.cols - 1;
                for (int c = 0; c < span; ++c) {
                    uint32_t a = (uint32_t)(r * patch.cols + c);
                    uint32_t b = (uint32_t)(r * patch.cols + (c + 1) % patch.cols);
                    uint32_t cc = a + (uint32_t)patch.cols, d = b + (uint32_t)patch.cols;
                    patch.indices.insert(patch.indices.end(), {a, b, d, a, d, cc});
                }
            }
            patch.vertices = std::move(pm.verts);
            out.cloth.push_back(std::move(patch));
        };

        {
            const float tl_base = belt_hi + 0.030f * u;
            const float tl_top  = yA - 0.030f * u;
            const int   steps   = 26;
            auto strap_point = [&](float a, vec3 &outward) {
                float ang = -PI * 0.5f + a * 2.0f * PI;
                float y   = glm::mix(tl_base, tl_top, 0.5f + 0.5f * std::cos(ang - PI * 0.18f));
                TorsoKey k = sample_torso(keys, y);
                float cs = std::cos(ang), sn = std::sin(ang);
                float rv = sn >= 0.0f ? k.rvf * (1.0f + k.bulge * sn * sn) : k.rvb;
                vec3 axis(0.0f, y, spine_z(y) + 0.020f * u);
                vec3 pt = axis + X * (k.ru * cs * 1.03f) + Z * (rv * sn * 1.03f);
                outward = glm::normalize(pt - axis);
                return pt;
            };
            std::vector<Ring> strap;
            for (int k = 0; k <= steps; ++k) {
                float a = (float)k / (float)steps;
                vec3 n0, n1, n;
                vec3 pt = strap_point(a, n);
                vec3 tangent = glm::normalize(strap_point(a + 0.01f, n1) - strap_point(a - 0.01f, n0));
                Ring r;
                r.c = pt + n * (0.006f * u);
                r.u = n;
                r.v = glm::normalize(glm::cross(tangent, n));
                r.ru = 0.008f * u;
                r.rv = 0.024f * u;
                r.color = p.belt_color * 0.8f;
                r.mat = MAT_LEATHER;
                r.w = spine_weights(pt.y);
                strap.push_back(r);
            }
            add_loft(m, strap, 6, strap.front().c, strap.back().c);
        }

        if (p.tunic_length > 0.03f) {
            const float tl     = std::min(p.tunic_length, 1.2f);
            // The skirt starts under the belt at the body's own girth and only then flares,
            // so it hangs from the waist as one garment with the rest of the tunic.
            const float top    = (belt_lo + belt_hi) * 0.5f;
            const float bottom = yH - (0.10f + 0.32f * tl) * u * (0.4f + 0.6f * p.leg_length);
            const int   C = 9, Rw = 7;
            for (int panel = 0; panel < 2; ++panel) {
                ClothPatch patch;
                patch.cols = C; patch.rows = Rw;
                Mesh pm;
                for (int r = 0; r < Rw; ++r) {
                    float t = (float)r / (float)(Rw - 1);
                    for (int c = 0; c < C; ++c) {
                        float ang = (float)panel * PI + PI * (float)c / (float)(C - 1);
                        float cs = std::cos(ang), sn = std::sin(ang);
                        float ragged = (column_hash(c, 11 + panel) - 0.5f) * 0.09f * u * wear;
                        float y  = glm::mix(top, bottom + ragged, t);
                        float flare_u = hip_r * (1.06f + 0.12f * t) + 0.014f * u * limb;
                        float flare_v = (sn >= 0.0f ? 0.120f : 0.128f) * u * td * (1.03f + 0.15f * t);
                        TorsoKey body = sample_torso(keys, y);
                        float body_u = body.ru * 1.02f;
                        float body_v = (sn >= 0.0f ? body.rvf * (1.0f + body.bulge * sn * sn) : body.rvb) * 1.02f;
                        float open = smooth01(0.0f, 0.45f, t);
                        float ru = std::max(glm::mix(body_u, flare_u, open), body_u);
                        float rv = std::max(glm::mix(body_v, flare_v, open), body_v);
                        vec3 pt(ru * cs, y, spine_z(y) + 0.020f * u + rv * sn);
                        add_vertex(pm, pt, p.top_color * (0.85f - 0.12f * t), spine_weights(y), 0.0f,
                                   MAT_CLOTH, wear * smooth01(0.45f, 1.0f, t), 0.7f);
                        patch.pinned.push_back(r <= 1 ? 1 : 0);
                    }
                }
                finish_patch(patch, pm);
            }
        }

        if (p.cloak_length > 0.03f) {
            const float cl     = std::min(p.cloak_length, 1.2f);
            const float knee   = pos[rig.side[0].leg].y;
            const float bottom = glm::mix(yS2, knee - 0.10f * u, cl);
            const float y_free = yA - 0.015f * u;
            const int   C = 17, Rw = 13;
            ClothPatch patch;
            patch.cols = C; patch.rows = Rw;
            Mesh pm;
            for (int r = 0; r < Rw; ++r) {
                float row_frac = (float)r / (float)(Rw - 1);
                float t  = r <= 2 ? 0.0f : (float)(r - 2) / (float)(Rw - 3);
                float phi_max, y_row, ru, rvb, rvf;
                if (r == 0) {
                    phi_max = glm::radians(155.0f); y_row = yN + 0.030f * u;
                    ru = rvb = rvf = 0.074f * u;
                } else if (r == 1) {
                    phi_max = glm::radians(135.0f); y_row = yA + 0.092f * u * limb;
                    ru = xA + 0.012f * u * limb; rvb = 0.128f * u * td; rvf = 0.122f * u * td;
                } else {
                    phi_max = glm::radians(r == 2 ? 122.0f : glm::mix(114.0f, 100.0f, t));
                    y_row = glm::mix(y_free, bottom, t);
                    ru  = (xA + 0.102f * u * limb) * (1.0f + 0.08f * t);
                    rvb = (0.150f + 0.050f * t) * u * td;
                    rvf = 0.135f * u * td;
                }
                for (int c = 0; c < C; ++c) {
                    float phi = phi_max * (2.0f * (float)c / (float)(C - 1) - 1.0f);
                    float sn = std::sin(phi), cs = std::cos(phi);
                    float ragged = r > 2 ? (column_hash(c, 3) - 0.5f) * 0.14f * u * wear * t : 0.0f;
                    float y = y_row + ragged;
                    float axis_z = spine_z(std::clamp(y, yH, yN)) + 0.020f * u;
                    vec3 pt(ru * sn, y, axis_z - (cs >= 0.0f ? rvb : rvf) * cs);
                    Weights w = r <= 1 ? w1(rig.spine2) : (y > yH ? spine_weights(y) : w1(rig.hips));
                    add_vertex(pm, pt, p.cloak_color * (1.0f - 0.22f * row_frac), w, 0.0f, MAT_CLOTH,
                               wear * smooth01(0.55f, 1.0f, row_frac), 1.0f);
                    patch.pinned.push_back(r <= 1 ? 1 : 0);
                }
            }
            finish_patch(patch, pm);
        }

        for (float sx : {1.0f, -1.0f}) {
            out.colliders.push_back({rig.hips, rig.spine2,
                                     vec3(sx * 0.060f * u * tw, yH - 0.03f * u, zc),
                                     vec3(sx * 0.072f * u * tw * shw, yS2 + 0.04f * u, spine_z(yS2) + 0.02f * u),
                                     0.104f * u * td, 0.108f * u * td});
        }
        out.colliders.push_back({rig.hips, rig.hips, vec3(-xL, yUL, zc), vec3(xL, yUL, zc),
                                 0.108f * u * td, 0.108f * u * td});
    }

    for (int sd = 0; sd < 2; ++sd) {
        const SideJoints &sj = rig.side[sd];

        {
            LimbSpec l;
            l.a = pos[sj.arm]; l.b = pos[sj.forearm]; l.c = pos[sj.hand];
            l.bone_a = sj.arm; l.bone_b = sj.forearm; l.bone_c = sj.hand;
            const float k = u * limb;
            l.keys = {
                {-0.11f, 0.034f * k},                  {-0.04f, (0.052f + 0.010f * mus) * k},
                {0.08f, (0.060f + 0.014f * mus) * k},
                {0.45f, (0.050f + 0.014f * mus) * k},  {0.90f, 0.042f * k},
                {1.00f, 0.041f * k},                   {1.25f, (0.045f + 0.008f * mus) * k},
                {1.70f, 0.037f * k},                   {2.00f, 0.031f * k},
            };
            l.pole_start = -0.16f; l.pole_end = 2.04f;
            l.cut = p.sleeve_length < 0.03f ? -1.0f : 2.0f * std::min(p.sleeve_length, 1.0f);
            l.cloth_scale = 1.07f;
            l.cloth_color = p.top_color * 0.85f; l.skin_color = skin;
            if (p.glove_length > 0.03f) {
                l.cut2 = 2.0f - 0.9f * std::min(p.glove_length, 1.0f);
                l.scale2 = 1.16f;
                l.color2 = p.shoe_color;
            }
            l.ref = Y; l.segs = 12;
            add_limb(m, l);
            out.colliders.push_back({sj.arm, sj.forearm, l.a, l.b, 0.064f * k * 1.07f, 0.046f * k * 1.07f});
            out.colliders.push_back({sj.forearm, sj.hand, l.b, l.c, 0.049f * k * 1.1f, 0.036f * k * 1.16f});
        }

        if (p.armor > 0.03f) {
            const float a  = std::min(p.armor, 1.5f);
            const float sx = sd == 0 ? 1.0f : -1.0f;
            const float k  = u * (0.75f + 0.25f * limb);
            vec3 c = pos[sj.arm] + vec3(sx * 0.012f, 0.030f, 0.0f) * u;
            Weights pw = sj.shoulder >= 0 ? w2(sj.shoulder, sj.arm, 0.35f) : w1(sj.arm);
            m.mat = MAT_METAL;
            add_ellipsoid(m, c, vec3(sx, 0.25f, 0.0f) * ((0.072f + 0.035f * a) * k),
                          Y * ((0.040f + 0.016f * a) * k), Z * ((0.074f + 0.020f * a) * k),
                          p.metal_color, pw, 5, 12, 1.0f);
            add_ellipsoid(m, c + vec3(sx * 0.055f, -0.030f, 0.0f) * k,
                          vec3(sx, -0.45f, 0.0f) * ((0.050f + 0.025f * a) * k),
                          Y * ((0.032f + 0.012f * a) * k), Z * ((0.066f + 0.016f * a) * k),
                          p.metal_color * 0.85f, w1(sj.arm), 4, 12, 1.0f);
            m.mat = MAT_SKIN;
        }

        bool has_fingers = true;
        for (int f = 0; f < 5; ++f)
            for (int j = 0; j < 4; ++j)
                if (sj.finger[f][j] < 0) has_fingers = false;

        if (has_fingers) {
            // A real hand: a palm to the knuckles, then three jointed segments per finger,
            // each riding its own bone so the hand can close round a grip.
            const vec3  wrist = pos[sj.hand];
            const bool  gloved = p.glove_length > 0.03f;
            const vec3  hand_color = gloved ? p.shoe_color : skin;
            const float hand_mat = gloved ? MAT_LEATHER : MAT_SKIN;
            const float wk = 0.75f + 0.25f * limb;

            vec3  d  = pos[sj.finger[2][0]] - wrist;
            float pl = std::max(glm::length(d), 1e-4f);
            d /= pl;
            vec3 across = pos[sj.finger[1][0]] - pos[sj.finger[4][0]];
            float span = glm::length(across);
            across = glm::normalize(across - d * glm::dot(across, d));
            vec3 up = glm::cross(across, d);
            if (up.y < 0.0f) up = -up;
            const float fr = 0.082f * pl * wk;                // finger radius
            const float hw = 0.5f * span + fr * 0.9f;         // palm half-width at the knuckles
            const float shift = glm::dot((pos[sj.finger[1][0]] + pos[sj.finger[4][0]]) * 0.5f - wrist, across);

            {
                const float st[4] = {0.03f, 0.32f, 0.68f, 0.97f};
                const float wd[4] = {0.60f, 0.90f, 1.00f, 0.97f};
                const float th[4] = {0.165f, 0.170f, 0.140f, 0.105f};
                std::vector<Ring> rings;
                for (int r = 0; r < 4; ++r) {
                    Ring ring;
                    ring.c = wrist + d * (st[r] * pl) + across * (shift * st[r]);
                    ring.u = across; ring.v = up;
                    ring.ru = hw * wd[r]; ring.rv = th[r] * pl * wk;
                    ring.color = hand_color; ring.mat = hand_mat; ring.w = w1(sj.hand);
                    rings.push_back(ring);
                }
                add_loft(m, rings, 12, wrist - d * (0.05f * pl), wrist + d * (1.03f * pl) + across * shift);
            }

            const float thick[5] = {1.22f, 1.00f, 1.04f, 0.97f, 0.86f};
            const float taper[3] = {1.00f, 0.90f, 0.80f};
            for (int f = 0; f < 5; ++f) {
                for (int j = 0; j < 3; ++j) {
                    vec3  a = pos[sj.finger[f][j]], b = pos[sj.finger[f][j + 1]];
                    vec3  e = b - a;
                    float el = glm::length(e);
                    if (el < 1e-5f) continue;
                    e /= el;
                    vec3 u_ = across - e * glm::dot(across, e);
                    u_ = glm::length(u_) > 1e-4f ? glm::normalize(u_) : up;
                    vec3 v_ = glm::cross(e, u_);
                    const float r0 = fr * thick[f] * taper[j];
                    const float ts[4] = {0.0f, 0.22f, 0.80f, 1.0f};
                    const float rs[4] = {0.94f, 1.0f, 0.95f, j == 2 ? 0.74f : 0.88f};
                    std::vector<Ring> rings;
                    for (int r = 0; r < 4; ++r) {
                        Ring ring;
                        ring.c = a + e * (ts[r] * el);
                        ring.u = u_; ring.v = v_;
                        ring.ru = r0 * rs[r]; ring.rv = r0 * rs[r] * 0.92f;
                        ring.color = hand_color; ring.mat = hand_mat; ring.w = w1(sj.finger[f][j]);
                        rings.push_back(ring);
                    }
                    // rounded ends overlap the neighbouring segment, so a bent joint stays closed
                    add_loft(m, rings, 6, a - e * (r0 * 0.75f), b + e * (r0 * (j == 2 ? 0.55f : 0.75f)));
                }
            }

            // the ball of the thumb
            {
                vec3  t0 = pos[sj.finger[0][0]], t1 = pos[sj.finger[0][1]];
                vec3  c  = glm::mix(wrist, t1, 0.55f);
                vec3  ax = t1 - wrist;
                float al = std::max(glm::length(ax), 1e-4f);
                ax /= al;
                vec3 tu = up - ax * glm::dot(up, ax);
                tu = glm::length(tu) > 1e-4f ? glm::normalize(tu) : across;
                vec3 tv = glm::cross(ax, tu);
                (void)t0;
                m.mat = hand_mat;
                add_ellipsoid(m, c, ax * (al * 0.52f), tu * (0.125f * pl * wk), tv * (0.15f * pl * wk),
                              hand_color, w1(sj.hand), 3, 8);
                m.mat = MAT_SKIN;
            }
        } else {
            const vec3 wrist = pos[sj.hand];
            vec3 tip = sj.middle_tip >= 0 ? pos[sj.middle_tip]
                                          : wrist + glm::normalize(wrist - pos[sj.forearm]) * 0.2f * u;
            vec3  d   = tip - wrist;
            float len = glm::length(d);
            if (len > 1e-4f) {
                d /= len;
                vec3 up   = glm::normalize(Y - d * glm::dot(Y, d));
                vec3 side = glm::cross(d, up);
                const float wk = 0.75f + 0.25f * limb;
                const float st[4] = {0.02f, 0.35f, 0.62f, 0.88f};
                const float wd[4] = {0.17f, 0.25f, 0.26f, 0.20f};
                const float th[4] = {0.13f, 0.13f, 0.11f, 0.08f};
                const vec3 hand_color = p.glove_length > 0.03f ? p.shoe_color : skin;
                std::vector<Ring> rings;
                for (int k = 0; k < 4; ++k) {
                    Ring r;
                    r.c = wrist + d * (st[k] * len);
                    r.u = side; r.v = up;
                    r.ru = wd[k] * len * wk; r.rv = th[k] * len * wk;
                    r.color = hand_color; r.w = w1(sj.hand);
                    r.mat = p.glove_length > 0.03f ? MAT_LEATHER : MAT_SKIN;
                    rings.push_back(r);
                }
                add_loft(m, rings, 12, wrist - d * (0.03f * len), wrist + d * (1.0f * len));

                if (sj.thumb1 >= 0 && sj.thumb_tip >= 0) {
                    vec3 t0 = pos[sj.thumb1], t1 = pos[sj.thumb_tip];
                    vec3 td_ = t1 - t0;
                    float tl = glm::length(td_);
                    if (tl > 1e-4f) {
                        td_ /= tl;
                        vec3 tu = glm::normalize(Y - td_ * glm::dot(Y, td_));
                        vec3 tv = glm::cross(td_, tu);
                        vec3 mid = (t0 + t1) * 0.5f;
                        float rr = 0.075f * len * wk;
                        m.mat = p.glove_length > 0.03f ? MAT_LEATHER : MAT_SKIN;
                        add_ellipsoid(m, mid, td_ * (tl * 0.62f), tu * rr, tv * rr,
                                      p.glove_length > 0.03f ? p.shoe_color : skin,
                                      w1(sj.hand), 3, 8);
                        m.mat = MAT_SKIN;
                    }
                }
            }
        }

        {
            LimbSpec l;
            l.a = pos[sj.upleg]; l.b = pos[sj.leg]; l.c = pos[sj.foot];
            l.bone_a = sj.upleg; l.bone_b = sj.leg; l.bone_c = sj.foot;
            const float k  = u * limb;
            const float th = 1.0f + 0.07f * fem;
            l.keys = {
                {-0.12f, 0.068f * k * th},                 {0.06f, (0.077f + 0.010f * mus) * k * th},
                {0.50f, (0.068f + 0.010f * mus) * k * th}, {0.90f, 0.056f * k},
                {1.00f, 0.054f * k},                       {1.25f, (0.058f + 0.008f * mus) * k},
                {1.70f, 0.042f * k},                       {2.00f, 0.037f * k},
            };
            l.pole_start = -0.20f; l.pole_end = 2.05f;
            l.cut = p.pant_length < 0.03f ? -1.0f : 2.0f * std::min(p.pant_length, 1.0f);
            l.cloth_scale = 1.07f;
            l.cloth_color = p.bottom_color; l.skin_color = skin;
            if (p.boot_height > 0.03f) {
                l.cut2 = 2.0f - 0.95f * std::min(p.boot_height, 1.0f);
                l.scale2 = 1.17f;
                l.color2 = p.shoe_color;
            }
            l.ref = X; l.segs = 12;
            add_limb(m, l);
            out.colliders.push_back({sj.upleg, sj.leg, l.a, l.b, 0.084f * k * th * 1.07f, 0.058f * k * 1.07f});
            out.colliders.push_back({sj.leg, sj.foot, l.b, l.c, 0.062f * k * 1.12f, 0.044f * k * 1.17f});
        }

        {
            const vec3 ankle = pos[sj.foot];
            vec3 toe  = sj.toe >= 0 ? pos[sj.toe] : ankle + vec3(0.0f, -0.09f, 0.13f) * u;
            vec3 tend = sj.toe_end >= 0 ? pos[sj.toe_end] : toe + vec3(0.0f, 0.0f, 0.06f) * u;
            vec3 fwd(tend.x - ankle.x, 0.0f, tend.z - ankle.z);
            float flen = glm::length(fwd);
            if (flen > 1e-4f) {
                fwd /= flen;
                vec3 side = glm::cross(Y, fwd);
                const float sole  = std::min(toe.y, tend.y) - 0.008f * u;
                const float fs    = u * p.foot_size * (0.8f + 0.2f * limb);
                const float ankle_top = ankle.y + 0.012f * u;
                const float ball  = glm::dot(toe - ankle, fwd);

                struct FootKey { float along, hw, top; int bone_a, bone_b; float t; };
                int toe_bone = sj.toe >= 0 ? sj.toe : sj.foot;
                const FootKey fk[5] = {
                    {-0.045f * fs, 0.034f * fs, sole + (ankle_top - sole) * 0.80f, sj.foot, sj.foot, 0.0f},
                    {0.0f, 0.041f * fs, ankle_top, sj.foot, sj.foot, 0.0f},
                    {ball * 0.5f, 0.049f * fs, sole + 0.078f * fs, sj.foot, sj.foot, 0.0f},
                    {ball, 0.054f * fs, sole + 0.062f * fs, sj.foot, toe_bone, 0.5f},
                    {flen, 0.046f * fs, sole + 0.050f * fs, sj.foot, toe_bone, 1.0f},
                };
                std::vector<Ring> rings;
                for (const FootKey &k : fk) {
                    Ring r;
                    vec3 base_pt = ankle + fwd * k.along;
                    r.c = vec3(base_pt.x, (k.top + sole) * 0.5f, base_pt.z);
                    r.u = side; r.v = Y;
                    r.ru = k.hw; r.rv = (k.top - sole) * 0.5f;
                    r.neg_exp = 0.55f;
                    r.color = p.shoe_color;
                    r.mat = MAT_LEATHER; r.wrinkle = -0.3f;
                    r.w = w2(k.bone_a, k.bone_b, k.t);
                    rings.push_back(r);
                }
                vec3 heel = ankle - fwd * (0.068f * fs);
                heel.y = sole + (ankle_top - sole) * 0.35f;
                vec3 tip = ankle + fwd * (flen + 0.022f * fs);
                tip.y = sole + 0.024f * fs;
                add_loft(m, rings, 12, heel, tip);
            }
        }
    }

    {
        const float hs   = u * p.head_size * (1.0f + 0.04f * p.weight);
        const vec3  hj   = pos[rig.head];
        const float jaw  = p.jaw_width * (1.0f + 0.08f * masc - 0.08f * fem);
        const Weights hw = w1(rig.head);
        const vec3 face_skin = p.hood ? skin * 0.62f : skin;
        auto hp = [&](float x, float y, float z) { return hj + vec3(x, y, z) * hs; };
        auto jaw_at = [&](float y) { return glm::mix(jaw, 1.0f, smooth01(0.03f, 0.12f, y)); };

        {
            std::vector<Ring> rings;
            const int skull_stacks = 12;
            for (int k = 0; k < skull_stacks; ++k) {
                const HeadKey hk = sample_skull(glm::mix(kSkull[0].y, kSkull[kSkullKeys - 1].y,
                                                         (float)k / (float)(skull_stacks - 1)));
                Ring r;
                r.c = hp(0.0f, hk.y, hk.cz);
                r.u = X; r.v = Z;
                r.ru = hk.ru * hs * jaw_at(hk.y);
                r.rv = hk.rv * hs;
                r.color = face_skin; r.w = hw;
                rings.push_back(r);
            }
            add_loft(m, rings, 18, hp(0.0f, kSkullChinY, 0.035f), hp(0.0f, kSkullTopY, 0.0f));
        }

        const vec3 eye_color = face_skin * 0.22f;
        for (float sx : {1.0f, -1.0f}) {
            add_ellipsoid(m, hp(sx * 0.033f, 0.132f, 0.093f), Z * (0.009f * hs),
                          X * (0.021f * hs), Y * (0.010f * hs), eye_color, hw, 2, 6);

            vec3 ear_base = hp(sx * 0.078f, 0.108f, 0.004f);
            vec3 round_ax = Y;
            vec3 point_ax = glm::normalize(vec3(sx * 0.75f, 0.55f, -0.45f));
            float ep      = std::clamp(p.ear_point, 0.0f, 1.5f);
            vec3  ax      = glm::normalize(glm::mix(round_ax, point_ax, std::min(ep, 1.0f)));
            float elen    = (0.042f + 0.085f * ep) * hs * p.ear_size;
            vec3  eu      = glm::normalize(glm::cross(ax, vec3(sx, 0.0f, 0.0f) + Z * 0.001f));
            vec3  ev      = glm::cross(ax, eu);
            const int stacks = 4;
            std::vector<Ring> rings;
            for (int k = 1; k <= stacks; ++k) {
                float t  = (float)k / (float)(stacks + 1);
                float sh = std::sin(PI * std::pow(t, 1.0f - 0.45f * std::min(ep, 1.0f)));
                Ring r;
                r.c = ear_base + ax * (elen * t);
                r.u = eu; r.v = ev;
                r.ru = 0.021f * hs * p.ear_size * sh;
                r.rv = 0.008f * hs * p.ear_size * sh;
                r.color = face_skin * 0.93f; r.w = hw;
                rings.push_back(r);
            }
            if (!p.hood || p.ear_point > 0.5f)
                add_loft(m, rings, 6, ear_base - ax * (0.004f * hs), ear_base + ax * elen);

            if (p.tusks > 0.02f) {
                vec3 tb = hp(sx * 0.030f, 0.040f, 0.084f);
                float tl = 0.040f * hs * p.tusks;
                add_ellipsoid(m, tb + Y * (tl * 0.6f), Y * tl, X * (0.008f * hs), Z * (0.008f * hs),
                              vec3(0.93f, 0.90f, 0.80f), hw, 2, 6);
            }
        }

        add_ellipsoid(m, hp(0.0f, 0.100f, 0.104f), Z * (0.015f * hs * p.nose_size),
                      X * (0.010f * hs * p.nose_size), Y * (0.020f * hs * p.nose_size),
                      face_skin * 0.90f, hw, 2, 6);

        if (p.beard > 0.04f) {
            float b = std::min(p.beard, 1.5f);
            add_ellipsoid(m, hp(0.0f, 0.030f - 0.035f * b, 0.050f),
                          Y * ((0.045f + 0.060f * b) * hs), X * (0.066f * hs * jaw),
                          Z * (0.058f * hs), p.hair_color, hw, 4, 10);
        }

        struct HairSpec { float front_y, back_y, thick; bool cap; };
        HairSpec hair{0.0f, 0.0f, 0.0f, false};
        const HairStyle style = p.hood ? HairStyle::Bald
                                       : (HairStyle)std::clamp(p.hair_style, 0, (int)HairStyle::Count - 1);

        if (p.hood) {
            // Loose cowl: a shell of revolution about the back-of-head axis, open at the
            // face, draped over the shoulders. Simulated; held at the crown and mantle.
            const int   C = 20, Rw = 13;
            const float wear = std::clamp(p.wear, 0.0f, 1.2f);
            const vec3  hc   = hp(0.0f, 0.125f, 0.008f);
            const vec3  ell(0.086f * hs, 0.120f * hs, 0.104f * hs);
            const float loose = 1.25f;
            const float y_bot = yN - 0.020f * u;
            const vec3  mantle_c(0.0f, y_bot, spine_z(yN) + 0.018f * u);
            const float mx = 0.150f * u, mz = 0.118f * u;
            const vec3  B  = glm::normalize(vec3(0.0f, 0.25f, -1.0f));
            const vec3  U  = glm::normalize(Y - B * glm::dot(Y, B));
            const float y_head = hc.y - 0.07f * hs, y_neck = yN + 0.02f * u;
            auto col_hash = [](int j, int salt) {
                uint32_t hsh = (uint32_t)(j + 1) * 2654435761u ^ (uint32_t)salt * 40503u;
                hsh = (hsh ^ (hsh >> 15)) * 2246822519u;
                return (float)((hsh >> 9) & 0x3FFu) / 1023.0f;
            };

            ClothPatch patch;
            patch.cols = C; patch.rows = Rw; patch.wrap = true;
            Mesh pm;
            for (int r = 0; r < Rw; ++r) {
                float rt = (float)r / (float)(Rw - 1);
                for (int c = 0; c < C; ++c) {
                    float az = 2.0f * PI * (float)c / (float)C;
                    float ragged = r == 0 ? (col_hash(c, 23) - 0.5f) * 9.0f * wear : 0.0f;
                    float theta = glm::radians(glm::mix(124.0f + ragged, 0.5f, std::pow(rt, 0.85f)));
                    vec3 d = glm::normalize(B * std::cos(theta)
                                            + (U * std::cos(az) + X * std::sin(az)) * std::sin(theta));
                    float brim = smooth01(glm::radians(98.0f), glm::radians(124.0f), theta);
                    float peak = 1.0f - smooth01(glm::radians(5.0f), glm::radians(45.0f), theta);

                    vec3  pt;
                    float sdown = 0.0f;
                    if (d.y >= 0.0f) {
                        float rad = 1.0f / std::sqrt(d.x * d.x / (ell.x * ell.x) + d.y * d.y / (ell.y * ell.y)
                                                     + d.z * d.z / (ell.z * ell.z));
                        pt = hc + d * rad * (loose + 0.20f * brim + 0.10f * peak);
                    } else {
                        sdown = std::asin(std::min(-d.y, 1.0f)) / (PI * 0.5f);
                        vec3 hdir(d.x, 0.0f, d.z);
                        float hl = glm::length(hdir);
                        hdir = hl > 1e-5f ? hdir / hl : vec3(0.0f, 0.0f, -1.0f);
                        float head_r = loose / std::sqrt(hdir.x * hdir.x / (ell.x * ell.x)
                                                         + hdir.z * hdir.z / (ell.z * ell.z));
                        float mant_r = 1.0f / std::sqrt(hdir.x * hdir.x / (mx * mx) + hdir.z * hdir.z / (mz * mz));
                        float rho = head_r * glm::mix(1.0f, 0.86f, smooth01(0.0f, 0.42f, sdown))
                                    * (1.0f + 0.14f * brim + 0.10f * peak);
                        rho = glm::mix(rho, mant_r, smooth01(0.38f, 0.74f, sdown));
                        rho *= 1.0f - smooth01(0.84f, 1.0f, sdown);
                        vec3 centre = glm::mix(vec3(hc.x, 0.0f, hc.z), vec3(mantle_c.x, 0.0f, mantle_c.z),
                                               smooth01(0.2f, 0.8f, sdown));
                        pt = centre + hdir * rho;
                        pt.y = glm::mix(hc.y, y_bot, sdown);
                    }

                    Weights w;
                    if (pt.y >= y_head)      w = hw;
                    else if (pt.y >= y_neck) w = w2(rig.neck, rig.head, (pt.y - y_neck) / (y_head - y_neck));
                    else                     w = w1(rig.spine2);

                    bool  pin    = sdown > 0.62f;
                    float follow = 0.03f;
                    follow = std::max(follow, 0.50f * smooth01(0.35f, 0.75f, d.y));
                    follow = std::max(follow, 0.50f * smooth01(0.42f, 0.62f, sdown));
                    follow = glm::mix(follow, 0.012f, brim);

                    float shade = 0.82f + 0.22f * smooth01(-0.4f, 0.8f, d.y);
                    float tear  = wear * 0.85f * (1.0f - smooth01(0.0f, 0.22f, rt));
                    add_vertex(pm, pt, p.cloak_color * shade, w, 0.0f, MAT_CLOTH, tear,
                               glm::mix(-0.5f, 0.9f, smooth01(0.0f, 0.5f, sdown)));
                    patch.pinned.push_back(pin ? 1 : 0);
                    patch.follow.push_back(pin ? 1.0f : follow);
                }
            }
            for (int r = 0; r + 1 < Rw; ++r) {
                for (int c = 0; c < C; ++c) {
                    uint32_t a0 = (uint32_t)(r * C + c), b0 = (uint32_t)(r * C + (c + 1) % C);
                    uint32_t c0 = a0 + (uint32_t)C, d0 = b0 + (uint32_t)C;
                    patch.indices.insert(patch.indices.end(), {a0, b0, d0, a0, d0, c0});
                }
            }
            patch.vertices = std::move(pm.verts);
            out.cloth.push_back(std::move(patch));
        }
        out.colliders.push_back({rig.head, rig.head, hp(0.0f, 0.085f, 0.014f), hp(0.0f, 0.150f, 0.008f),
                                 0.086f * hs, 0.088f * hs});
        out.colliders.push_back({rig.neck, rig.head, vec3(0.0f, yN, spine_z(yN) + 0.015f * u),
                                 hp(0.0f, 0.03f, 0.01f), 0.056f * u, 0.050f * u});
        switch (style) {
            case HairStyle::Short:   hair = {0.178f, 0.055f, 0.075f, true}; break;
            case HairStyle::Bob:     hair = {0.168f, 0.030f, 0.130f, true}; break;
            case HairStyle::Long:    hair = {0.172f, 0.030f, 0.100f, true}; break;
            case HairStyle::Topknot: hair = {0.182f, 0.070f, 0.055f, true}; break;
            default: break;
        }

        if (hair.cap) {
            const int   stacks = 10;
            const float y0 = hair.back_y - 0.025f;
            std::vector<Ring> rings;
            for (int k = 0; k < stacks; ++k) {
                float y = glm::mix(y0, 0.226f, (float)k / (float)(stacks - 1));
                HeadKey hk = sample_skull(y);
                Ring r;
                r.c = hp(0.0f, y, hk.cz);
                r.u = X; r.v = Z;
                r.ru = hk.ru * hs * jaw_at(y);
                r.rv = hk.rv * hs;
                r.color = p.hair_color; r.w = hw; r.mat = MAT_HAIR;
                HairSpec hsp = hair;
                r.mod = [hsp, y](float theta) {
                    float sn = std::sin(theta);
                    float hairline = glm::mix(hsp.back_y, hsp.front_y, smooth01(-0.35f, 0.75f, sn));
                    float covered  = smooth01(hairline - 0.014f, hairline + 0.004f, y);
                    return glm::mix(0.88f, 1.0f + hsp.thick, covered);
                };
                rings.push_back(r);
            }
            add_loft(m, rings, 18, hp(0.0f, y0 - 0.01f, 0.01f),
                     hp(0.0f, kSkullTopY + 0.004f + 0.09f * hair.thick, 0.0f));
        }

        if (style == HairStyle::Bob || style == HairStyle::Long) {
            const bool  is_long = style == HairStyle::Long;
            const float bottom  = is_long ? -0.250f : -0.035f;
            const int   stacks  = is_long ? 6 : 4;
            std::vector<Ring> rings;
            for (int k = 0; k < stacks; ++k) {
                float t = (float)k / (float)(stacks - 1);
                float y = glm::mix(0.110f, bottom, t);
                Ring r;
                r.c = hp(0.0f, y, -0.040f - 0.020f * t);
                r.u = X; r.v = Z;
                r.ru = (0.088f + 0.012f * std::sin(PI * t)) * hs;
                r.rv = (0.060f - 0.012f * t) * hs;
                r.color = p.hair_color; r.mat = MAT_HAIR;
                r.w = is_long ? w2(rig.head, rig.spine2, std::clamp((0.02f - y) / 0.3f, 0.0f, 0.75f))
                              : hw;
                rings.push_back(r);
            }
            add_loft(m, rings, 10, hp(0.0f, 0.125f, -0.03f), hp(0.0f, bottom - 0.015f, -0.06f));
        } else if (style == HairStyle::Topknot) {
            add_ellipsoid(m, hp(0.0f, 0.262f, -0.030f), Y * (0.040f * hs), X * (0.036f * hs),
                          Z * (0.036f * hs), p.hair_color, hw, 3, 8);
        } else if (style == HairStyle::Mohawk) {
            add_ellipsoid(m, hp(0.0f, 0.195f, -0.012f), Y * (0.095f * hs), X * (0.016f * hs),
                          Z * (0.110f * hs), p.hair_color, hw, 4, 10);
        }
    }

    compute_normals(m);

    float top = 0.0f;
    for (const SkinnedVertex &sv : m.verts) top = std::max(top, sv.position.y);

    auto apply_grime = [&](std::vector<SkinnedVertex> &verts) {
        if (p.grime <= 0.0f || top <= 0.0f) return;
        const float g = std::min(p.grime, 1.5f);
        for (SkinnedVertex &sv : verts) {
            glm::ivec3 q = glm::ivec3(glm::floor(sv.position * 23.0f));
            uint32_t hsh = (uint32_t)q.x * 374761393u ^ (uint32_t)q.y * 668265263u ^
                           (uint32_t)q.z * 2246822519u;
            hsh = (hsh ^ (hsh >> 13)) * 1274126177u;
            float noise = (float)((hsh >> 8) & 0xFFu) / 255.0f;
            float low   = 1.0f - smooth01(0.0f, 0.42f, sv.position.y / top);
            float dim   = 1.0f - g * (0.20f * noise + 0.30f * low);
            for (int k = 0; k < 3; ++k)
                sv.color[k] = (uint8_t)std::lround((float)sv.color[k] * std::clamp(dim, 0.0f, 1.0f));
        }
    };
    apply_grime(m.verts);
    for (ClothPatch &patch : out.cloth) apply_grime(patch.vertices);
    out.height_m = top;
    out.vertices = std::move(m.verts);
    out.indices  = std::move(m.idx);
    out.ok       = true;
    return out;
}
