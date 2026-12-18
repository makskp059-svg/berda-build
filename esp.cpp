#include <cstdint>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <cfloat>
#include <cstdlib>
#include <string>
#include <vector>
#include <mutex>
#include <atomic>
#include <algorithm>
#include <unordered_set>
#include <unordered_map>
#include <unistd.h>
#include <sys/mman.h>
#include <sys/system_properties.h>
#include <errno.h>
#include <jni.h>
#include <android/log.h>
#include <dobby.h>
#include <imgui.h>
#include <imgui_internal.h>

#define RVA_CAM_W2S             0x9804608
#define RVA_COMP_TRANSFORM      0x98588C4
#define RVA_TR_POSITION         0x986CBC8
#define RVA_TR_GET_EULER        0x986CDF0
#define RVA_TR_SET_EULER        0x986CEC8
#define RVA_ANIM_GET_BONE       0x97E2034
#define RVA_PHYSICS_LINECAST    0x98FEEC8
#define RVA_NP_AWAKE            0x52FAD7C
#define RVA_NP_GET_CLIENTSPAWNED 0x52FB274
#define RVA_NP_ONSTARTCLIENT    0x52FB2CC
#define RVA_NP_ONSTOPCLIENT     0x52FB950
#define RVA_PC_GET_LOCALCAM     0x52DB474
#define RVA_PC_GET_EMOTELOCAL   0x52A6AB0
#define RVA_CAM_GET_MAIN        0x98050B4
#define RVA_CAM_SET_CLEARFLAGS  0x9800C70
#define RVA_CAM_SET_BGCOLOR     0x9800AE8
#define RVA_RS_SET_AMBIENTMODE  0x981FB74
#define RVA_RS_SET_AMBIENTLIGHT 0x981FFA0
#define RVA_RS_SET_FOG          0x981F924
#define RVA_RS_SET_SKYBOX       0x982012C
#define RVA_DYNAMICGI_UPDATE    0x980D390
#define RVA_IC_UPDATE           0x475D2BC
#define RVA_CAMCTRL_LATEUPDATE  0x559A064
#define RVA_PSIM_INSTANCE       0x4481D08
#define RVA_NB_ONSTARTCLIENT    0x5C08B20
#define RVA_NB_ONSTOPCLIENT     0x5C08B38
#define RVA_NO_AWAKE            0x5C1435C
#define RVA_PC_ONSTARTCLIENT    0x52DD710
#define RVA_PC_ONSTOPCLIENT     0x52DF1B8
#define RVA_SYNCVAR_GET_VALUE   0x402E8A4

#define NP_PC                   0x110
#define NP_NICK_SV              0x168
#define NP_ISNPC_SV             0x188
#define NP_HOSTILE_SV           0x190
#define NP_CLAN_SV              0x198
#define NP_STATS                0x1C8
#define NP_TEAM                 0x1D0
#define PC_TEAM                 0xAD0
#define PC_ANIM1                0x628
#define PC_ANIM2                0x640
#define PA_ANIMATOR             0xC8
#define SS_ISDOWNED_SV          0x100
#define SS_VITALS_SV            0x1D0
#define SS_ISDEAD_SV            0x1E0
#define TM_TEAMID_SV            0x110
#define IC_OFF_MAX_DISTANCE     0x10C
#define IC_OFF_DOT_RADIUS       0x114
#define IC_OFF_AIM_CONE         0x118
#define PSIM_LIST               0x20
#define HQ_POSITION             0x10
#define HQ_PREVPOSITION         0x1C
#define HQ_VELOCITY             0x28
#define HQ_GRAVITY              0x34
#define HQ_TIMEALIVE            0x38
#define HQ_MAXLIFETIME          0x3C
#define HQ_MAXRANGE             0x40
#define HQ_ORIGIN               0x44
#define HQ_HITMASK              0x50
#define HQ_ISSERVERSIM          0x54
#define HQ_DAMAGE               0x58
#define HQ_SHOOTER              0x78
#define HQ_SHOOTERACCOUNT       0x80
#define STR_LEN                 0x10
#define STR_CHARS               0x14
#define LIST_ITEMS              0x10
#define LIST_SIZE               0x18
#define ARR_DATA                0x20
#define VS_HEALTH               0x10

extern "C" {
    void* il2cpp_domain_get();
    void* il2cpp_thread_attach(void* domain);
    void* il2cpp_domain_assembly_open(void* domain, const char* name);
    void* il2cpp_assembly_get_image(void* assembly);
    void* il2cpp_class_from_name(void* image, const char* ns, const char* name);
    void* il2cpp_class_get_method_from_name(void* klass, const char* name, int argsCount);
    void* il2cpp_class_get_field_from_name(void* klass, const char* name);
    size_t il2cpp_field_get_offset(void* field);
    void* il2cpp_method_get_pointer(void* method);
}

static void* g_image = nullptr;
static void* g_domain = nullptr;
using uptr = uintptr_t;
static std::atomic<uptr> g_base{0};
static std::atomic<bool> g_inited{false}, g_hook_ready{false};
static std::atomic<bool> g_sky_hack{false};
static std::atomic<float> g_sky_r{0}, g_sky_g{0}, g_sky_b{0};

static void* ResolveClass(const char* ns, const char* name) {
    if (!g_image) return nullptr;
    return il2cpp_class_from_name(g_image, ns, name);
}
static void* ResolveMethod(const char* ns, const char* cls, const char* name, int argc) {
    void* k = ResolveClass(ns, cls);
    if (!k) return nullptr;
    void* m = il2cpp_class_get_method_from_name(k, name, argc);
    return m ? il2cpp_method_get_pointer(m) : nullptr;
}

template <typename T> static inline bool SafeRead(uptr addr, T* out) {
    if (!addr || !out) return false;
    memcpy(out, (const void*)addr, sizeof(T));
    return true;
}
static inline bool IsValidObj(uptr o) {
    if (!o || (o & 7)) return false;
    uptr k = 0; if (!SafeRead(o, &k)) return false;
    if (k < 0x10000 || (k & 7)) return false;
    return true;
}
static inline uptr follow(uptr p, int off) {
    uptr v = 0; if (!p || (p & 7)) return 0;
    if (!SafeRead(p + (uptr)off, &v)) return 0;
    return v;
}
static inline void* A(size_t rva) {
    uptr b = g_base.load(std::memory_order_acquire);
    return b ? (void*)(b + rva) : nullptr;
}
static inline float clampf(float v, float lo, float hi){ return v<lo?lo:(v>hi?hi:v); }

struct V3 { float x,y,z; };
struct UColor { float r,g,b,a; };
struct VitalStats { float health,burn,wound,bonus; };

static bool sv_get_bool(void* sv, bool* out) {
    if (!sv || !out) return false;
    uptr val = follow((uptr)sv, 0x10);
    if (val < 0x10000) { *out = false; return false; }
    unsigned char b = 0;
    if (!SafeRead(val, &b)) return false;
    *out = (b != 0); return true;
}
static bool sv_get_int(void* sv, int* out) {
    if (!sv || !out) return false;
    uptr val = follow((uptr)sv, 0x10);
    if (val < 0x10000) { *out = 0; return false; }
    int v = 0; if (!SafeRead(val, &v)) return false;
    *out = v; return true;
}
static std::string read_str(uptr s) {
    if (!IsValidObj(s)) return {};
    int len = 0; if (!SafeRead(s + STR_LEN, &len)) return {};
    if (len <= 0 || len > 64) return {};
    std::string out; out.reserve(len);
    const char16_t* w = (const char16_t*)(s + STR_CHARS);
    for (int i = 0; i < len; ++i) out.push_back(w[i] < 0x80 ? (char)w[i] : '?');
    return out;
}
static std::string sv_get_string(void* sv) {
    if (!sv) return {};
    uptr s = follow((uptr)sv, 0x10);
    return read_str(s);
}
static VitalStats sv_get_vital(void* sv) {
    VitalStats v{};
    if (!sv) return v;
    uptr val = follow((uptr)sv, 0x10);
    if (val < 0x10000) return v;
    SafeRead(val + VS_HEALTH, &v.health);
    SafeRead(val + VS_HEALTH + 4, &v.burn);
    SafeRead(val + VS_HEALTH + 8, &v.wound);
    SafeRead(val + VS_HEALTH + 12, &v.bonus);
    if (v.health < -1000.f || v.health > 100000.f) v.health = 0.f;
    return v;
}
static inline uptr local_player() {
    auto fn = (uptr(*)())ResolveMethod("", "TeamMember", "get_Local", 0);
    return fn ? fn() : 0;
}
static inline uptr safe_get_transform(uptr c) {
    if (!IsValidObj(c)) return 0;
    auto fn = (uptr(*)(uptr))A(RVA_COMP_TRANSFORM);
    if (!fn) return 0;
    uptr t = fn(c);
    return IsValidObj(t) ? t : 0;
}
static V3 safe_get_position(uptr t) {
    if (!IsValidObj(t)) return V3{};
    auto fn = (V3(*)(uptr))A(RVA_TR_POSITION);
    if (!fn) return V3{};
    V3 v = fn(t);
    return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) ? v : V3{};
}
static V3 safe_get_euler(uptr t) {
    if (!IsValidObj(t)) return V3{};
    auto fn = (V3(*)(uptr))A(RVA_TR_GET_EULER);
    if (!fn) return V3{};
    V3 v = fn(t);
    return (std::isfinite(v.x) && std::isfinite(v.y) && std::isfinite(v.z)) ? v : V3{};
}
static uptr safe_get_bone(uptr anim, int bone) {
    if (!IsValidObj(anim)) return 0;
    auto fn = (uptr(*)(uptr,int))A(RVA_ANIM_GET_BONE);
    if (!fn) return 0;
    uptr tr = fn(anim, bone);
    return IsValidObj(tr) ? tr : 0;
}
static inline V3 w2s(uptr cam, V3 w, float sh) {
    auto fn = (V3(*)(uptr,V3))A(RVA_CAM_W2S);
    if (!IsValidObj(cam) || !fn) return V3{};
    V3 s = fn(cam, w);
    s.y = sh - s.y;
    return s;
}
static bool IsVisible(V3 f, V3 t) {
    auto lc = (bool(*)(V3,V3,int,int))A(RVA_PHYSICS_LINECAST);
    if (!lc) return true;
    V3 d = {t.x-f.x, t.y-f.y, t.z-f.z};
    float len = sqrtf(d.x*d.x + d.y*d.y + d.z*d.z);
    if (len < 1.5f) return true;
    float st = len - 0.7f;
    V3 ef = {f.x+d.x/len*st, f.y+d.y/len*st, f.z+d.z/len*st};
    V3 eb = {t.x-d.x/len*st, t.y-d.y/len*st, t.z-d.z/len*st};
    if (lc(f, ef, -1, 1)) return false;
    if (lc(t, eb, -1, 1)) return false;
    return true;
}

static std::vector<uptr> CollectFromClientSpawned() {
    std::vector<uptr> out;
    auto fn = (uptr(*)())A(RVA_NP_GET_CLIENTSPAWNED);
    if (!fn) return out;
    uptr list = fn();
    if (!IsValidObj(list)) return out;
    uptr items = follow(list, LIST_ITEMS);
    int count = 0;
    if (!SafeRead(list + LIST_SIZE, &count)) return out;
    if (count <= 0 || count > 512) return out;
    if (!items) return out;
    const char* data = (const char*)(items + ARR_DATA);
    out.reserve(count);
    for (int i = 0; i < count; ++i) {
        uptr np = 0;
        if (!SafeRead((uptr)(data + i * 8), &np)) continue;
        if (!IsValidObj(np)) continue;
        out.push_back(np);
    }
    return out;
}

static std::mutex g_np_mtx;
static std::vector<uptr> g_nameplates;
static std::unordered_set<uptr> g_ic_patched;
static std::atomic<bool> g_interact_on{false};
static std::atomic<float> g_interact_range{6.f}, g_interact_dot{3.f};
static float g_ic_last_range = -1.f, g_ic_last_dot = -1.f;

static void AddNameplate(uptr np) {
    if (!np) return;
    std::lock_guard<std::mutex> lk(g_np_mtx);
    if (g_nameplates.size() >= 512) return;
    for (uptr p : g_nameplates) if (p == np) return;
    g_nameplates.push_back(np);
}
static void hk_NP_Awake(void* s) {
    using F = void(*)(void*);
    static F o = nullptr;
    if (!o) o = (F)A(RVA_NP_AWAKE);
    if (o) o(s);
    if (s) AddNameplate((uptr)s);
}
static void hk_NP_OnStartClient(void* s) {
    using F = void(*)(void*);
    static F o = nullptr;
    if (!o) o = (F)A(RVA_NP_ONSTARTCLIENT);
    if (o) o(s);
    if (s) AddNameplate((uptr)s);
}
static void hk_NP_OnStopClient(void* s) {
    using F = void(*)(void*);
    static F o = nullptr;
    if (!o) o = (F)A(RVA_NP_ONSTOPCLIENT);
    if (o) o(s);
    if (!s) return;
    std::lock_guard<std::mutex> lk(g_np_mtx);
    auto& v = g_nameplates;
    v.erase(std::remove(v.begin(), v.end(), (uptr)s), v.end());
}
static void PruneNameplates() {
    std::lock_guard<std::mutex> lk(g_np_mtx);
    auto& v = g_nameplates;
    v.erase(std::remove_if(v.begin(), v.end(), [](uptr p){ return !IsValidObj(p) || follow(p, NP_PC) == 0; }), v.end());
}static uptr g_localTeam = 0;
static V3 g_camPos{};

static void hk_IC_Update(void* s) {
    using F = void(*)(void*);
    static F o = nullptr;
    if (!o) o = (F)A(RVA_IC_UPDATE);
    if (o) o(s);
    if (!g_interact_on.load()) return;
    if (!s) return;
    uptr p = (uptr)s;
    if (!IsValidObj(p)) return;
    float wr = g_interact_range.load(), wd = g_interact_dot.load();
    bool rc = (wr != g_ic_last_range || wd != g_ic_last_dot);
    bool np_ = (g_ic_patched.find(p) == g_ic_patched.end());
    if (rc || np_) {
        uptr pc = local_player();
        uptr pt = IsValidObj(pc) ? safe_get_transform(pc) : 0;
        uptr it = safe_get_transform(p);
        if (IsValidObj(pt) && IsValidObj(it)) {
            V3 pp = safe_get_position(pt), ip = safe_get_position(it);
            float dx = pp.x - ip.x, dy = pp.y - ip.y, dz = pp.z - ip.z;
            if (dx*dx+dy*dy+dz*dz < 4.f) {
                memcpy((void*)(p + IC_OFF_MAX_DISTANCE), &wr, 4);
                memcpy((void*)(p + IC_OFF_DOT_RADIUS), &wd, 4);
                float cone = 60.f;
                memcpy((void*)(p + IC_OFF_AIM_CONE), &cone, 4);
                g_ic_patched.insert(p);
                if (rc) { g_ic_last_range = wr; g_ic_last_dot = wd; }
            }
        }
    }
}

static std::atomic<bool> g_aim_ready{false};
static V3 g_aim_world_atomic{};
static std::atomic<uptr> g_aim_cam{0};
static std::atomic<float> g_aim_speed{0.35f};

static void hk_CamCtrl_LateUpdate(void* self) {
    using F = void(*)(void*);
    static F o = nullptr;
    if (!o) o = (F)A(RVA_CAMCTRL_LATEUPDATE);
    if (o) o(self);
    if (!g_aim_ready.load()) return;
    uptr ctrl_tr = safe_get_transform((uptr)self);
    if (!IsValidObj(ctrl_tr)) return;
    uptr main_cam = g_aim_cam.load();
    uptr cam_tr = IsValidObj(main_cam) ? safe_get_transform(main_cam) : 0;
    if (!IsValidObj(cam_tr)) return;
    auto setE = (void(*)(uptr,V3))A(RVA_TR_SET_EULER);
    auto getE = (V3(*)(uptr))A(RVA_TR_GET_EULER);
    if (!setE || !getE) return;
    V3 cp2 = safe_get_position(cam_tr);
    V3 tgt = g_aim_world_atomic;
    float ddx = tgt.x-cp2.x, ddy = tgt.y-cp2.y, ddz = tgt.z-cp2.z;
    float horiz = sqrtf(ddx*ddx + ddz*ddz);
    if (horiz <= 0.1f) return;
    float want_yaw = atan2f(ddx, ddz) * 57.29578f;
    float want_pitch = -atan2f(ddy, horiz) * 57.29578f;
    V3 cur = getE(cam_tr);
    float dyaw = want_yaw - cur.y;
    while (dyaw > 180.f) dyaw -= 360.f;
    while (dyaw < -180.f) dyaw += 360.f;
    float dpitch = want_pitch - cur.x;
    float t = g_aim_speed.load();
    float ms = 15.f * t;
    if (dyaw > ms) dyaw = ms; if (dyaw < -ms) dyaw = -ms;
    if (dpitch > ms) dpitch = ms; if (dpitch < -ms) dpitch = -ms;
    float np = cur.x + dpitch, ny = cur.y + dyaw;
    if (np > 89.f) np = 89.f; if (np < -89.f) np = -89.f;
    setE(ctrl_tr, V3{np, ny, 0.f});
    setE(cam_tr, V3{np, ny, 0.f});
}

struct Config {
    bool enabled=true, draw_box=true, draw_name=true, draw_clan=true, draw_distance=true;
    bool draw_hp_bar=true, draw_fill=true, show_teammates=true, show_enemies=true;
    bool show_npcs=true, show_dead=false, show_downed=true, draw_snaplines=false;
    bool esp_visible_check=true, esp_360_arrows=true, esp_scale_by_distance=true;
    float snaplines_y_ratio=0.92f, snaplines_thickness=1.5f, max_distance=500.f, box_padding=1.15f;
    float esp_scale_min=0.6f;
    float col_team[4]={0.31f,1.00f,0.47f,1.00f};
    float col_enemy[4]={1.00f,0.31f,0.31f,1.00f};
    float col_npc[4]={1.00f,0.78f,0.16f,1.00f};
    float col_neutral[4]={0.90f,0.90f,0.90f,1.00f};
    float col_hidden[4]={0.55f,0.55f,0.55f,0.85f};
    bool aim_enabled=false, aim_silent=false, aim_draw_fov=true, aim_draw_target=true;
    int aim_bone=0; float aim_fov=120.f, aim_smooth=0.35f;
};
static Config g_cfg;

struct EspCfgView {
    bool enabled, draw_box, draw_name, draw_hp_bar, draw_clan, draw_distance;
    bool draw_fill, show_teammates, show_enemies, show_npcs, show_dead, show_downed;
    bool draw_snaplines;
    float snaplines_y_ratio, snaplines_thickness, max_distance, box_padding;
    bool esp_visible_check, esp_360_arrows, esp_scale_by_distance;
    float esp_scale_min;
    bool aim_enabled, aim_silent, aim_draw_fov, aim_draw_target;
    int aim_bone; float aim_fov, aim_smooth;
};

extern "C" void Esp_GetCfg(EspCfgView* o) {
    if (!o) return;
    o->enabled=g_cfg.enabled; o->draw_box=g_cfg.draw_box; o->draw_name=g_cfg.draw_name; o->draw_hp_bar=g_cfg.draw_hp_bar; o->draw_clan=g_cfg.draw_clan; o->draw_distance=g_cfg.draw_distance; o->draw_fill=g_cfg.draw_fill; o->show_teammates=g_cfg.show_teammates; o->show_enemies=g_cfg.show_enemies; o->show_npcs=g_cfg.show_npcs; o->show_dead=g_cfg.show_dead; o->show_downed=g_cfg.show_downed; o->draw_snaplines=g_cfg.draw_snaplines; o->snaplines_y_ratio=g_cfg.snaplines_y_ratio; o->snaplines_thickness=g_cfg.snaplines_thickness; o->max_distance=g_cfg.max_distance; o->box_padding=g_cfg.box_padding; o->esp_visible_check=g_cfg.esp_visible_check; o->esp_360_arrows=g_cfg.esp_360_arrows; o->esp_scale_by_distance=g_cfg.esp_scale_by_distance; o->esp_scale_min=g_cfg.esp_scale_min; o->aim_enabled=g_cfg.aim_enabled; o->aim_silent=g_cfg.aim_silent; o->aim_draw_fov=g_cfg.aim_draw_fov; o->aim_draw_target=g_cfg.aim_draw_target; o->aim_bone=g_cfg.aim_bone; o->aim_fov=g_cfg.aim_fov; o->aim_smooth=g_cfg.aim_smooth;
}
extern "C" void Esp_SetCfg(const EspCfgView* i) {
    if (!i) return;
    g_cfg.enabled=i->enabled; g_cfg.draw_box=i->draw_box; g_cfg.draw_name=i->draw_name; g_cfg.draw_hp_bar=i->draw_hp_bar; g_cfg.draw_clan=i->draw_clan; g_cfg.draw_distance=i->draw_distance; g_cfg.draw_fill=i->draw_fill; g_cfg.show_teammates=i->show_teammates; g_cfg.show_enemies=i->show_enemies; g_cfg.show_npcs=i->show_npcs; g_cfg.show_dead=i->show_dead; g_cfg.show_downed=i->show_downed; g_cfg.draw_snaplines=i->draw_snaplines; g_cfg.snaplines_y_ratio=clampf(i->snaplines_y_ratio,0.10f,0.99f); g_cfg.snaplines_thickness=clampf(i->snaplines_thickness,0.5f,6.f); g_cfg.max_distance=clampf(i->max_distance,10.f,2000.f); g_cfg.box_padding=clampf(i->box_padding,1.f,2.f); g_cfg.esp_visible_check=i->esp_visible_check; g_cfg.esp_360_arrows=i->esp_360_arrows; g_cfg.esp_scale_by_distance=i->esp_scale_by_distance; g_cfg.esp_scale_min=clampf(i->esp_scale_min,0.4f,1.f); g_cfg.aim_enabled=i->aim_enabled; g_cfg.aim_silent=i->aim_silent; g_cfg.aim_draw_fov=i->aim_draw_fov; g_cfg.aim_draw_target=i->aim_draw_target; g_cfg.aim_bone=(i->aim_bone==1)?1:0; g_cfg.aim_fov=clampf(i->aim_fov,20.f,500.f); g_cfg.aim_smooth=clampf(i->aim_smooth,0.05f,1.f);
    g_aim_speed.store(g_cfg.aim_smooth);
}
extern "C" void ESP_SetAimSpeed(float v) { g_aim_speed.store(clampf(v,0.02f,1.f)); }
extern "C" void ESP_SyncAimSpeed() { g_aim_speed.store(g_cfg.aim_smooth); }
extern "C" void ESP_SetSkyHack(bool on) { g_sky_hack.store(on); }
extern "C" void ESP_SetSkyColor(float r, float g, float b) { g_sky_r.store(r); g_sky_g.store(g); g_sky_b.store(b); }
extern "C" void ESP_SetInteractRange(bool on, float r, float d) { if (!on) g_ic_patched.clear(); g_interact_on.store(on); if (r>0.5f) g_interact_range.store(r); if (d>0.f) g_interact_dot.store(d); }
extern "C" void ESP_SetHookReady() { g_hook_ready.store(true); }

struct EspEnt {
    uptr np=0, teamId=0;
    V3 pos{}, head{}, scr{}, aimHead{}, aimChest{};
    std::string nick, clan;
    float hp=0, dist=0, angle=0;
    bool isNpc=false, isHost=false, isD=false, isDown=false, isTeam=false, vis=true;
};
struct VisCache { V3 lc{}, lp{}; bool v=false; double t=0; };
struct StrCache { std::string n, c; double t=0; };
static std::unordered_map<uptr, VisCache> g_vis_cache;
static std::unordered_map<uptr, StrCache> g_str_cache;
static double now_sec(){ struct timespec ts; clock_gettime(CLOCK_MONOTONIC,&ts); return ts.tv_sec + ts.tv_nsec/1e9; }
static inline ImU32 to_col(const float c[4]){ return IM_COL32((int)(c[0]*255),(int)(c[1]*255),(int)(c[2]*255),(int)(c[3]*255)); }

extern "C" void ESP_Render(ImDrawList* dl, int W, int H) {
    if (!dl || W<=0 || H<=0) return;
    if (!g_inited.load() || !g_hook_ready.load() || !g_cfg.enabled) return;
    if (!ImGui::GetCurrentContext()) return;
    double nowt = now_sec();
    auto gm = (uptr(*)())A(RVA_CAM_GET_MAIN);
    if (!gm) return;
    uptr cam = gm(); if (!IsValidObj(cam)) return;
    uptr cam_tr = safe_get_transform(cam); if (!IsValidObj(cam_tr)) return;
    V3 cp = safe_get_position(cam_tr);
    if (!std::isfinite(cp.x)) return;
    g_camPos = cp;

    static double s_team = 0, s_prune = 0;
    if (nowt - s_team > 5.0) {
        uptr lp = local_player();
        if (IsValidObj(lp)) {
            uptr tm = follow(lp, PC_TEAM);
            if (tm) { int id=0; if (sv_get_int((void*)(tm+TM_TEAMID_SV), &id) && id) g_localTeam=(uptr)id; }
        }
        s_team = nowt;
    }
    if (nowt - s_prune > 5.0) { PruneNameplates(); s_prune = nowt; }

    std::vector<uptr> list = CollectFromClientSpawned();
    if (list.empty()) { std::lock_guard<std::mutex> lk(g_np_mtx); list = g_nameplates; }

    std::vector<EspEnt> ents; ents.reserve(list.size());
    float sh = (float)H;

    for (uptr np : list) {
        if (!IsValidObj(np)) continue;
        uptr pc = follow(np, NP_PC); if (!IsValidObj(pc)) continue;
        uptr stats = follow(np, NP_STATS);
        bool isD=false, isDown=false;
        if (IsValidObj(stats)) {
            sv_get_bool((void*)(stats+SS_ISDEAD_SV), &isD);
            if (isD && !g_cfg.show_dead) continue;
            sv_get_bool((void*)(stats+SS_ISDOWNED_SV), &isDown);
            if (isDown && !g_cfg.show_downed) continue;
        }
        bool isNpc=false; sv_get_bool((void*)(np+NP_ISNPC_SV), &isNpc);
        if (isNpc && !g_cfg.show_npcs) continue;
        int tid=0; uptr tm = follow(np, NP_TEAM);
        if (IsValidObj(tm)) sv_get_int((void*)(tm+TM_TEAMID_SV), &tid);
        bool isTeam = (g_localTeam && tid && (uptr)tid == g_localTeam);
        if (isTeam && !g_cfg.show_teammates) continue;
        if (!isTeam && !isNpc && !g_cfg.show_enemies) continue;
        uptr tr = safe_get_transform(pc); if (!IsValidObj(tr)) continue;
        V3 pos = safe_get_position(tr);
        if (!std::isfinite(pos.x)) continue;
        float dx=pos.x-cp.x, dy=pos.y-cp.y, dz=pos.z-cp.z;
        float dist = sqrtf(dx*dx+dy*dy+dz*dz);
        if (dist > g_cfg.max_distance) continue;
        EspEnt e{}; e.np=np; e.pos=pos; e.dist=dist; e.teamId=(uptr)tid;
        e.isTeam=isTeam; e.isNpc=isNpc;
        if (isNpc) sv_get_bool((void*)(np+NP_HOSTILE_SV), &e.isHost);
        e.isD=isD; e.isDown=isDown;
        if (IsValidObj(stats)) e.hp = sv_get_vital((void*)(stats+SS_VITALS_SV)).health;
        e.head = pos; e.head.y += 1.70f;
        e.aimHead = {pos.x, pos.y+1.65f, pos.z};
        e.aimChest = {pos.x, pos.y+1.10f, pos.z};
        if (g_cfg.aim_enabled) {
            uptr pa = follow(pc, PC_ANIM1); if (!IsValidObj(pa)) pa = follow(pc, PC_ANIM2);
            uptr anim = IsValidObj(pa) ? follow(pa, PA_ANIMATOR) : 0;
            if (IsValidObj(anim)) {
                uptr ht = safe_get_bone(anim, 10);
                uptr ct = safe_get_bone(anim, 8);
                if (IsValidObj(ht)) { V3 h = safe_get_position(ht); if (std::isfinite(h.x)) e.aimHead = h; }
                if (IsValidObj(ct)) { V3 c2 = safe_get_position(ct); if (std::isfinite(c2.x)) e.aimChest = c2; }
            }
        }
        if (g_cfg.esp_visible_check) {
            VisCache& vc = g_vis_cache[pc];
            float cdx=vc.lc.x-cp.x, cdy=vc.lc.y-cp.y, cdz=vc.lc.z-cp.z;
            bool cam_stable = (cdx*cdx+cdy*cdy+cdz*cdz) < 9.f;
            if (vc.t > 0 && cam_stable && (nowt-vc.t) < 0.4) { e.vis = vc.v; }
            else { e.vis = IsVisible(cp, e.head); vc.lc=cp; vc.lp=pos; vc.v=e.vis; vc.t=nowt; }
        }
        e.scr = w2s(cam, pos, sh);
        if (e.scr.z < 0.10f) continue;
        float fl = sqrtf(dx*dx+dz*dz);
        if (fl > 0.1f) {
            V3 ce = safe_get_euler(cam_tr);
            float yaw = ce.y * 0.0174532924f;
            float fwdX=sinf(yaw), fwdZ=cosf(yaw), rgtX=cosf(yaw), rgtZ=-sinf(yaw);
            float fx=dx/fl, fz=dz/fl;
            e.angle = atan2f(fx*rgtX+fz*rgtZ, fx*fwdX+fz*fwdZ);
        }
        StrCache& sc = g_str_cache[pc];
        if (sc.t <= 0 || (nowt-sc.t) > 2.0) {
            sc.n = sv_get_string((void*)(np+NP_NICK_SV));
            if (g_cfg.draw_clan) sc.c = sv_get_string((void*)(np+NP_CLAN_SV));
            sc.t = nowt;
        }
        e.nick = sc.n; e.clan = sc.c;
        ents.push_back(std::move(e));
    }
    std::sort(ents.begin(), ents.end(), [](const EspEnt&a, const EspEnt&b){ return a.dist > b.dist; });
    float cx=(float)W*0.5f, cy=(float)H*0.5f, snap_y=(float)H*g_cfg.snaplines_y_ratio;
    static uptr s_last_target=0; uptr s_aim_target=0; V3 s_aim_world{};
    float scx=cx, scy=cy, fovPx=g_cfg.aim_fov*((float)W/1080.f);
    if (g_cfg.aim_enabled) {
        float bestScore = fovPx;
        for (const EspEnt& e : ents) {
            if (e.isTeam || e.isD || !e.vis) continue;
            V3 aw = (g_cfg.aim_bone==0) ? e.aimHead : e.aimChest;
            V3 s = w2s(cam, aw, sh);
            if (s.z < 0.10f) continue;
            float ddx=s.x-scx, ddy=s.y-scy, dd=sqrtf(ddx*ddx+ddy*ddy);
            if (dd > fovPx) continue;
            float score = (e.np==s_last_target) ? dd*0.6f : dd;
            if (score < bestScore) { bestScore=score; s_aim_target=e.np; s_aim_world=aw; }
        }
        if (s_aim_target) s_last_target = s_aim_target;
    }
    if (s_aim_target) { g_aim_world_atomic=s_aim_world; g_aim_cam.store(cam); g_aim_ready.store(true); }
    else g_aim_ready.store(false);

    for (const EspEnt& e : ents) {
        const float* col = e.isD?g_cfg.col_neutral:(e.isHost?g_cfg.col_enemy:(e.isNpc?g_cfg.col_npc:(e.isTeam?g_cfg.col_team:g_cfg.col_neutral)));
        if (g_cfg.esp_visible_check && !e.vis) col = g_cfg.col_hidden;
        ImU32 c = to_col(col);
        V3 s_head = w2s(cam, e.head, sh);
        V3 s_feet = w2s(cam, {e.pos.x,e.pos.y+0.10f,e.pos.z}, sh);
        if (s_head.z < 0.10f || s_feet.z < 0.10f) continue;
        float bh = fabsf(s_feet.y - s_head.y); if (bh<4.f || bh>(float)H) continue;
        float ui_scale=1.f; if (g_cfg.esp_scale_by_distance) ui_scale=clampf(150.f/std::max(e.dist,1.f), g_cfg.esp_scale_min, 1.f);
        float bw = bh*0.5f*g_cfg.box_padding;
        float x = s_head.x - bw*0.5f;
        ImVec2 a(x, s_head.y), b(x+bw, s_feet.y);
        bool onScreen = (s_head.x > -bw && s_head.x < W+bw && s_feet.y > -50.f && s_head.y < H+50.f);
        if (onScreen) {
            if (g_cfg.draw_box) {
                if (g_cfg.draw_fill) dl->AddRectFilledMultiColor(a, b, IM_COL32(255,255,255,20), IM_COL32(255,255,255,20), IM_COL32(255,255,255,180), IM_COL32(255,255,255,180));
                dl->AddRect(a, b, c, 0, 0, 2.f);
            }
            if (g_cfg.draw_hp_bar && e.hp > 0.f) {
                float hp = clampf(e.hp/100.f, 0, 1);
                ImU32 hc = hp>0.5f?IM_COL32(70,200,70,255):(hp>0.25f?IM_COL32(220,180,40,255):IM_COL32(220,60,60,255));
                float bx=a.x-6.f*ui_scale, barW=std::max(2.5f,3.2f*ui_scale);
                dl->AddRectFilled({bx,a.y},{bx+barW,b.y},IM_COL32(0,0,0,180));
                dl->AddRectFilled({bx,b.y-(b.y-a.y)*hp},{bx+barW,b.y},hc);
            }
            if (g_cfg.draw_name) {
                std::string text;
                if (!e.clan.empty() && g_cfg.draw_clan) text += "["+e.clan+"] ";
                text += e.nick.empty()?"?":e.nick;
                ImVec2 sz = ImGui::CalcTextSize(text.c_str());
                dl->AddText(ImVec2(s_head.x-sz.x*0.5f, a.y-sz.y-4.f), c, text.c_str());
            }
            if (g_cfg.draw_distance) {
                char db[16]; snprintf(db,sizeof(db),"%.0fm",e.dist);
                ImVec2 sz = ImGui::CalcTextSize(db);
                dl->AddText(ImVec2(s_head.x-sz.x*0.5f, b.y+2.f), c, db);
            }
            if (g_cfg.draw_snaplines && e.dist < 150.f)
                dl->AddLine(ImVec2(cx,snap_y), ImVec2(e.scr.x,s_feet.y), c, g_cfg.snaplines_thickness);
            if (g_cfg.aim_enabled && g_cfg.aim_draw_target && s_aim_target == e.np) {
                V3 aw = (g_cfg.aim_bone==0)?e.aimHead:e.aimChest;
                V3 ts = w2s(cam, aw, sh);
                if (ts.z > 0.10f) {
                    float r = 14.f*(float)W/1080.f;
                    ImU32 mc = IM_COL32(255,60,60,255);
                    dl->AddCircle(ImVec2(ts.x,ts.y), r, mc, 20, 2.f);
                    dl->AddCircle(ImVec2(ts.x,ts.y), r*0.4f, mc, 16, 1.5f);
                }
            }
        }
        if (g_cfg.esp_360_arrows && !onScreen) {
            float radius = std::min((float)W,(float)H)*0.42f;
            float ax=cx+sinf(e.angle)*radius, ay=cy-cosf(e.angle)*radius;
            float pad=30.f; ax=std::max(pad,std::min((float)W-pad,ax)); ay=std::max(pad,std::min((float)H-pad,ay));
            float dx2=ax-cx, dy2=ay-cy, dl2=sqrtf(dx2*dx2+dy2*dy2);
            if (dl2<0.001f){dx2=0;dy2=-1;} else {dx2/=dl2;dy2/=dl2;}
            float size=11.f*clampf(120.f/std::max(e.dist,1.f),0.55f,1.f);
            float px=-dy2, py=dx2;
            ImVec2 tip(ax+dx2*size, ay+dy2*size);
            ImVec2 b1(ax-dx2*size*0.55f+px*size*0.85f, ay-dy2*size*0.55f+py*size*0.85f);
            ImVec2 b2(ax-dx2*size*0.55f-px*size*0.85f, ay-dy2*size*0.55f-py*size*0.85f);
            dl->AddTriangleFilled(tip,b1,b2,IM_COL32(180,15,15,255));
        }
    }
    if (g_cfg.aim_enabled && g_cfg.aim_draw_fov) {
        dl->AddCircle(ImVec2(scx,scy), fovPx, IM_COL32(255,255,255,55), 72, 1.5f);
    }
    if (g_cfg.aim_enabled && g_cfg.aim_silent && g_aim_ready.load()) {
        auto getInst = (uptr(*)())A(RVA_PSIM_INSTANCE);
        if (getInst) {
            uptr inst = getInst();
            if (IsValidObj(inst)) {
                uptr list2 = follow(inst, PSIM_LIST);
                if (IsValidObj(list2)) {
                    uptr items = follow(list2, LIST_ITEMS);
                    int count=0; SafeRead(list2+LIST_SIZE, &count);
                    if (count>0 && count<256 && items) {
                        const char* data=(const char*)(items+ARR_DATA);
                        uptr lp=local_player(); V3 myPos=IsValidObj(lp)?safe_get_position(safe_get_transform(lp)):V3{};
                        V3 target=g_aim_world_atomic;
                        for (int i=0;i<count;i++){
                            uptr hi=0; if(!SafeRead((uptr)(data+i*8),&hi))continue;
                            if(!IsValidObj(hi))continue;
                            V3 vel{}, origin{}; float alive=0, grav=0; bool srv=false;
                            SafeRead(hi+HQ_VELOCITY,&vel); SafeRead(hi+HQ_ORIGIN,&origin);
                            SafeRead(hi+HQ_TIMEALIVE,&alive); SafeRead(hi+HQ_GRAVITY,&grav);
                            SafeRead(hi+HQ_ISSERVERSIM,&srv);
                            if (srv || alive<0 || alive>0.30f) continue;
                            float dx3=origin.x-myPos.x, dy3=origin.y-myPos.y, dz3=origin.z-myPos.z;
                            if (dx3*dx3+dy3*dy3+dz3*dz3 > 9.f) continue;
                            float speed=sqrtf(vel.x*vel.x+vel.y*vel.y+vel.z*vel.z);
                            if (speed<1.f||speed>5000.f)continue;
                            V3 dir={target.x-origin.x,target.y-origin.y,target.z-origin.z};
                            float dist2=sqrtf(dir.x*dir.x+dir.y*dir.y+dir.z*dir.z);
                            if (dist2<1.f||dist2>1000.f)continue;
                            dir.x/=dist2;dir.y/=dist2;dir.z/=dist2;
                            V3 nv={dir.x*speed,dir.y*speed,dir.z*speed};
                            memcpy((void*)(hi+HQ_VELOCITY),&nv,12);
                        }
                    }
                }
            }
        }
    }
}

static bool HookAt(size_t rva, void* hook, void** orig, const char* name) {
    void* p = A(rva);
    if (!p) return false;
    int rc = DobbyHook(p, hook, orig);
    return rc == 0 && *o
