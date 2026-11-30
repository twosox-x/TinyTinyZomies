// [VEHICLES HOOK] r18 #1: knockable street furniture (CityProps.h).
#include "city/CityProps.h"

#include "city/CityVehicles.h"

#include <algorithm>
#include <cmath>
#include <cstring>

namespace ttz {
namespace {
constexpr float kBucket = 8.f;   // m (spatial buckets of propAt)
constexpr float kHalfPi = 1.57079633f;

struct TypeRule { const char* name; bool knockable; PropMaterial m; };
// Small street furniture the Humvee bulldozes; shelters, kiosks, dumpsters, parked food trucks and trees stay.
constexpr TypeRule kRules[] = {
    {"bags1", true, PropMaterial::Soft},       {"bags2", true, PropMaterial::Soft},       {"bags3", true, PropMaterial::Soft},
    {"bench", true, PropMaterial::Wood},       {"bikerack", true, PropMaterial::Metal},   {"bikerackBike", true, PropMaterial::Metal},
    {"bollard", true, PropMaterial::Metal},    {"busSign", true, PropMaterial::Metal},    {"busstop", false, PropMaterial::Glass},
    {"cabinet", true, PropMaterial::Metal},    {"cafe", true, PropMaterial::Wood},        {"hotdog", true, PropMaterial::Metal},
    {"hydrant", true, PropMaterial::Metal},    {"lamp", true, PropMaterial::Metal},       {"lamp2", true, PropMaterial::Metal},
    {"mailbox", true, PropMaterial::Metal},    {"meter", true, PropMaterial::Metal},      {"meterKiosk", true, PropMaterial::Metal},
    {"news3", true, PropMaterial::Plastic},    {"news4", true, PropMaterial::Plastic},    {"newsstand", false, PropMaterial::Wood},
    {"recycle", true, PropMaterial::Plastic},  {"rolloff", false, PropMaterial::Metal},   {"rolloffBlue", false, PropMaterial::Metal},
    {"signal", true, PropMaterial::Metal},     {"signalLong", true, PropMaterial::Metal}, {"stop", true, PropMaterial::Metal},
    {"trashNYC", true, PropMaterial::Plastic}, {"trashSteel", true, PropMaterial::Metal}, {"trashWire", true, PropMaterial::Metal},
    {"tree", false, PropMaterial::Wood},       {"truck", false, PropMaterial::Metal},     {"truckBlue", false, PropMaterial::Metal},
    {"truckGreen", false, PropMaterial::Metal}, {"utilbox", true, PropMaterial::Metal},   {"van", false, PropMaterial::Metal},
    {"vanBlue", false, PropMaterial::Metal},   {"vanGrey", false, PropMaterial::Metal},
};

// quaternion helpers (x, y, z, w)
void qmul(const float* a, const float* b, float* o) {
    const float r[4] = {a[3] * b[0] + a[0] * b[3] + a[1] * b[2] - a[2] * b[1], a[3] * b[1] - a[0] * b[2] + a[1] * b[3] + a[2] * b[0],
                        a[3] * b[2] + a[0] * b[1] - a[1] * b[0] + a[2] * b[3], a[3] * b[3] - a[0] * b[0] - a[1] * b[1] - a[2] * b[2]};
    std::memcpy(o, r, sizeof(r));
}
void qrot(const float* q, const float* v, float* o) {   // o = q v q^-1
    const float t[3] = {2.f * (q[1] * v[2] - q[2] * v[1]), 2.f * (q[2] * v[0] - q[0] * v[2]), 2.f * (q[0] * v[1] - q[1] * v[0])};
    o[0] = v[0] + q[3] * t[0] + (q[1] * t[2] - q[2] * t[1]);
    o[1] = v[1] + q[3] * t[1] + (q[2] * t[0] - q[0] * t[2]);
    o[2] = v[2] + q[3] * t[2] + (q[0] * t[1] - q[1] * t[0]);
}
const std::string kNone;
} // namespace

void CityProps::init(const CityAsset& city) {
    types_.assign(city.props.size(), {});
    for (size_t k = 0; k < city.props.size(); ++k) {
        CityPropType& t = types_[k];
        t.name = city.props[k].name;
        // unknown types: knockable when small (< 2.5 m footprint, < 7 m tall)
        bool known = false;
        for (const TypeRule& r : kRules)
            if (t.name == r.name) { t.knockable = r.knockable; t.material = r.m; known = true; }
        const CityMesh& m = city.props[k].lod0;
        if (m.bmax[0] > m.bmin[0]) { std::memcpy(t.bmin, m.bmin, sizeof(t.bmin)); std::memcpy(t.bmax, m.bmax, sizeof(t.bmax)); }
        if (!known) t.knockable = std::max(t.bmax[0] - t.bmin[0], t.bmax[2] - t.bmin[2]) < 2.5f && t.bmax[1] - t.bmin[1] < 7.f;
    }
}

void CityProps::clear() {
    all_.clear(); tiles_.clear(); grid_.clear(); falling_.clear(); propTile_.clear(); fx_.clear();
    down_ = 0; ++serial_;
}

void CityProps::registerTile(int key, const std::vector<CityInstance>& instances, const TileCPU& tile) {
    if (types_.empty() || tiles_.count(key)) return;
    Tile T{(uint32_t)all_.size(), 0, 0, 0};
    uint32_t n = 0;
    while (n < instances.size() && instances[n].kind == 0) ++n;   // vehicles first
    T.instFirst = n;
    for (; n < instances.size(); ++n) {
        const CityInstance& in = instances[n];
        CityProp p{};
        p.x = in.x; p.y = in.y; p.z = in.z;
        std::memcpy(p.q, in.q, sizeof(p.q));
        p.yaw = 2.f * std::atan2(in.q[1], in.q[3]);
        p.type = in.kind == 1 && in.variant < types_.size() ? in.variant : (uint16_t)0xFFFF;
        p.top = -1e9f;
        // the bake's blocking sample: the 0.5 m HGT0 cell at the prop base, raised to its ground + 1 m
        if (!tile.heightCm.empty() && tile.gcell > 0.f) {
            const int gi = (int)std::floor((in.x - tile.gx0) / tile.gcell), gj = (int)std::floor((in.z - tile.gz0) / tile.gcell);
            if (gi >= 0 && gj >= 0 && gi < tile.gw && gj < tile.gh) {
                const float top = tile.heightCm[(size_t)gj * tile.gw + gi] * 0.01f;
                if (top - in.y > 0.6f && top - in.y < 1.4f) {   // raised by the prop (a building there: higher, stays)
                    p.cellX = tile.gx0 + (gi + 0.5f) * tile.gcell; p.cellZ = tile.gz0 + (gj + 0.5f) * tile.gcell;
                    p.top = top;
                }
            }
        }
        const uint32_t id = (uint32_t)all_.size();
        all_.push_back(p);
        propTile_.push_back(key);
        if (p.type != 0xFFFF)
            grid_[bucket((int)std::floor(p.x / kBucket), (int)std::floor(p.z / kBucket))].push_back(id);
        ++T.count;
    }
    tiles_[key] = T;
}

void CityProps::groundBox(uint32_t id, float& cx, float& cz, float& hx, float& hz, float& yaw) const {
    const CityProp& p = all_[id];
    const CityPropType& t = types_[p.type < types_.size() ? p.type : 0];
    yaw = p.yaw;
    const float lx = 0.5f * (t.bmin[0] + t.bmax[0]), lz = 0.5f * (t.bmin[2] + t.bmax[2]);
    const float c = std::cos(yaw), s = std::sin(yaw);
    cx = p.x + lx * c + lz * s; cz = p.z - lx * s + lz * c;
    hx = std::max(0.05f, 0.5f * (t.bmax[0] - t.bmin[0]));
    hz = std::max(0.05f, 0.5f * (t.bmax[2] - t.bmin[2]));
}

uint32_t CityProps::propAt(float x, float z, float r, bool any) const {
    uint32_t best = UINT32_MAX;
    float bd = r;
    const int bx0 = (int)std::floor((x - r - 2.f) / kBucket), bx1 = (int)std::floor((x + r + 2.f) / kBucket);
    const int bz0 = (int)std::floor((z - r - 2.f) / kBucket), bz1 = (int)std::floor((z + r + 2.f) / kBucket);
    for (int bz = bz0; bz <= bz1; ++bz)
        for (int bx = bx0; bx <= bx1; ++bx) {
            auto it = grid_.find(bucket(bx, bz));
            if (it == grid_.end()) continue;
            for (uint32_t id : it->second) {
                const CityProp& p = all_[id];
                if (p.down || (!any && !types_[p.type].knockable)) continue;
                float cx, cz, hx, hz, yaw;
                groundBox(id, cx, cz, hx, hz, yaw);
                const float c = std::cos(yaw), s = std::sin(yaw), dx = x - cx, dz = z - cz;
                const float u = std::fabs(dx * c - dz * s) - hx, w = std::fabs(dx * s + dz * c) - hz;
                float d = std::hypot(std::max(0.f, u), std::max(0.f, w));
                if (p.top > -1e8f) d = std::min(d, std::hypot(x - p.cellX, z - p.cellZ) - 0.25f);   // its blocking cell
                d = std::max(d, 0.f);
                if (d < bd || (d == 0.f && bd == 0.f && best == UINT32_MAX)) { bd = d; best = id; }
            }
        }
    return best;
}

const std::string& CityProps::name(uint32_t id) const { return id < all_.size() && all_[id].type < types_.size() ? types_[all_[id].type].name : kNone; }
PropMaterial CityProps::material(uint32_t id) const { return id < all_.size() && all_[id].type < types_.size() ? types_[all_[id].type].material : PropMaterial::Metal; }
float CityProps::height(uint32_t id) const {
    if (id >= all_.size() || all_[id].type >= types_.size()) return 0.f;
    const CityPropType& t = types_[all_[id].type];
    return t.bmax[1] - t.bmin[1];
}

void CityProps::pose(CityProp& p) const {
    // tip about the base edge on the fall side: angle 0 -> 90 deg (accelerating like a falling pole), then slide
    const float a = std::clamp(p.t, 0.f, 1.f);
    const float th = kHalfPi * a * a;
    const float slideNow = p.slide * std::clamp((p.t - 0.6f) / 0.4f, 0.f, 1.f);
    const float e = p.lift, c = std::cos(th), s = std::sin(th);
    p.rp[0] = p.x + p.dirX * (e * (1.f - c) + slideNow);
    p.rp[1] = p.y + e * s;
    p.rp[2] = p.z + p.dirZ * (e * (1.f - c) + slideNow);
    const float h = std::sin(0.5f * th), k[4] = {p.dirZ * h, 0.f, -p.dirX * h, std::cos(0.5f * th)};   // axis Y x dir
    qmul(k, p.q, p.rq);
}

bool CityProps::knock(uint32_t id, float dirX, float dirZ, float speed, bool force) {
    if (id >= all_.size()) return false;
    CityProp& p = all_[id];
    if (p.down || p.type >= types_.size() || (!force && !types_[p.type].knockable)) return false;
    const CityPropType& T = types_[p.type];
    float l = std::hypot(dirX, dirZ);
    if (!(l > 1e-4f)) { dirX = std::cos(p.yaw); dirZ = -std::sin(p.yaw); l = 1.f; }
    p.dirX = dirX / l; p.dirZ = dirZ / l;
    p.down = true;
    p.t = 0.f;
    const float h = std::max(0.3f, T.bmax[1] - T.bmin[1]);
    speed = std::clamp(speed, 0.f, 30.f);
    p.dur = std::clamp(0.36f * std::sqrt(h) / (1.f + speed / 12.f), 0.2f, 1.0f);
    const bool light = T.material == PropMaterial::Plastic || T.material == PropMaterial::Soft;
    p.slide = std::min(light ? 3.f : 1.2f, (light ? 0.15f : 0.05f) * speed + (light ? 0.3f : 0.1f));
    // support of the model box along the fall direction (model frame): the side that ends up on the ground
    const float qi[4] = {-p.q[0], -p.q[1], -p.q[2], p.q[3]}, dw[3] = {p.dirX, 0.f, p.dirZ};
    float dl[3];
    qrot(qi, dw, dl);
    float e = 0.f;
    for (float bx : {T.bmin[0], T.bmax[0]}) for (float bz : {T.bmin[2], T.bmax[2]}) e = std::max(e, bx * dl[0] + bz * dl[2]);
    p.lift = std::max(0.04f, e);
    pose(p);
    falling_.push_back(id);
    ++down_;
    ++serial_;
    auto it = tiles_.find(propTile_[id]);
    if (it != tiles_.end()) ++it->second.down;
    if (vehicles_ && p.top > -1e8f) vehicles_->addGroundPatch(p.cellX, p.cellZ, p.top - 1.f, p.top);
    fx_.push_back({p.x, p.y, p.z, p.dirX, p.dirZ, h, T.material});
    return true;
}

void CityProps::update(float dt) {
    if (falling_.empty() || dt <= 0.f) return;
    for (size_t k = 0; k < falling_.size();) {
        CityProp& p = all_[falling_[k]];
        p.t = std::min(1.f, p.t + dt / std::max(0.05f, p.dur));
        pose(p);
        if (p.t >= 1.f) { falling_[k] = falling_.back(); falling_.pop_back(); } else ++k;
    }
}

const CityProp* CityProps::tileDown(int key, uint32_t& instFirst, uint32_t& count) const {
    auto it = tiles_.find(key);
    if (it == tiles_.end() || !it->second.down) return nullptr;
    instFirst = it->second.instFirst;
    count = it->second.count;
    return &all_[it->second.first];
}

} // namespace ttz
