// Trunk Plus by OfficerDoofy: more ammo packs and body armor in the trunk.
// GTA VI 1.0.2.1, VISE plugin. Where the game keeps an item's record was learned from VISE (MIT),
// how its scripts are written from OpenRAGE (MIT), and that trunk limits are in the script "shared" from Extended Trunk Outfits (MIT).
#include <vise.hpp>
#include <vise_game.hpp>
#ifndef NOMINMAX
#define NOMINMAX
#endif
#include <windows.h>
#include <cstdarg>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include <atomic>

namespace {
constexpr char NAME[] = "trunk-plus", VERSION[] = "0.1.0";
constexpr uint32_t PACK_SLOT = 0xD7E2D44Au;    // where ammo packs and explosives packs in the trunk are
constexpr uint32_t TRUNK_KIND = 0xDCFF1D3Eu;   // the trunk itself, a container with places for things
constexpr uint32_t HOOKS[] = {0x1D9BC810u, 0xF4C2765Eu, 0xC2CD9275u}; // its three places for vests, one in each
constexpr uint32_t VEST_KIND = 0x1D2C5001u;    // body armor: every color is an item of its own
constexpr uint32_t AMMO = 0xBFD0C5C4u, EXPLOSIVES = 0x083E46A4u;
constexpr uint32_t IMAGE_SIZE = 184995840u;    // 1.0.2.1
constexpr uint64_t RVA_ITEMS = 0x0ABB75A0u, RVA_LOOKUP = 0x03339ED0u;
constexpr uint8_t LOOKUP[] = {0x48, 0x83, 0xEC, 0x28, 0x48, 0x85, 0xD2, 0x75, 0x19, 0x48, 0x8B, 0x05, 0xC0, 0xD6, 0x87, 0x07};
constexpr uint64_t N_INV_ID = 0x5C09919CEC2DCB5Dull, N_QTY = 0x0368842118780FA2ull;

struct Item {
    uint32_t key, slot;
    const char* name;
    int64_t limit;      // what we want
    uint64_t where;     // the address of the limit
    int64_t game_limit; // what the game had there
    int64_t count;
    uint64_t who;
    bool told;
};
int g_packs = 10, g_vests = 10, g_explosives = 10;
int64_t hook_limit(int i) { return g_vests / 3 + (i < g_vests % 3 ? 1 : 0); } // the vests, spread over the three places
std::vector<Item> g_items;
size_t g_at = 0;

#include "sites.h"
constexpr uint32_t SHARED = 0x08D17348u; // the script
constexpr uint64_t CODE = 0x180;          // its code starts here
constexpr int NSITES = int(sizeof SITES / sizeof SITES[0]);

vise::Host g_host{nullptr};
vise_handle_t g_tick{};
uint64_t g_base = 0;
bool g_looked = false;
double g_clock = 0, g_next_look = 0;

void say(const char* fmt, ...) {
    char b[400]; va_list a; va_start(a, fmt); int n = vsnprintf(b, sizeof b, fmt, a); va_end(a);
    if (n > 0) g_host.log(VISE_LOG_INFO, std::string_view(b, size_t(n) < sizeof b ? size_t(n) : sizeof b - 1));
}
bool rd(uint64_t a, void* out, size_t n) {
    SIZE_T got = 0;
    return a > 0x10000 && ReadProcessMemory(GetCurrentProcess(), reinterpret_cast<const void*>(a), out, n, &got) && got == n;
}
bool wr(uint64_t a, const void* in, size_t n) {
    SIZE_T put = 0;
    return a > 0x10000 && WriteProcessMemory(GetCurrentProcess(), reinterpret_cast<void*>(a), in, n, &put) && put == n;
}
template <class T> T get(uint64_t a) { T v{}; if (!rd(a, &v, sizeof v)) v = T{}; return v; }

void settings() {
    char path[MAX_PATH]; HMODULE me = nullptr;
    if (!GetModuleHandleExA(GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT, reinterpret_cast<const char*>(&settings), &me)) return;
    DWORD n = GetModuleFileNameA(me, path, sizeof path);
    if (n < 5 || n >= sizeof path) return;
    memcpy(path + n - 4, ".ini", 5);
    if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES) return;
    auto one = [&](const char* name, int& v) {
        int x = int(GetPrivateProfileIntA("Trunk", name, v, path));
        v = x < 3 ? 3 : x > 99 ? 99 : x;
    };
    one("AmmoPacks", g_packs);
    one("Vests", g_vests);
    one("ExplosivesPacks", g_explosives);
}
// the game's image: by its size and by the first bytes of the function that reads the item table
void find_game() {
    g_looked = true;
    MEMORY_BASIC_INFORMATION m{};
    uint64_t last = 0;
    for (uint64_t a = 0x10000; VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m) == sizeof m;) {
        uint64_t b = reinterpret_cast<uint64_t>(m.AllocationBase), next = reinterpret_cast<uint64_t>(m.BaseAddress) + m.RegionSize;
        if (m.State == MEM_COMMIT && b && b != last) {
            last = b;
            uint32_t pe = get<uint16_t>(b) == 0x5A4D ? get<uint32_t>(b + 0x3C) : 0;
            uint8_t got[sizeof LOOKUP];
            if (pe && pe < 0x1000 && get<uint32_t>(b + pe) == 0x4550 && get<uint32_t>(b + pe + 0x50) == IMAGE_SIZE &&
                rd(b + RVA_LOOKUP, got, sizeof got) && !memcmp(got, LOOKUP, sizeof got)) { g_base = b; break; }
        }
        if (next <= a) break;
        a = next;
    }
    if (!g_base) say("%s: this is not GTA VI 1.0.2.1, the limits stay as they are", NAME);
}
// the item table: entries of 0x68 bytes, sorted by the item's hash; +0x48 a list of {limit, slot}, +0x50 how many
// which items to change: the two packs and all vests
bool list_items() {
    uint64_t mgr = get<uint64_t>(g_base + RVA_ITEMS), list = get<uint64_t>(mgr + 0x58);
    int n = get<uint16_t>(mgr + 0x60);
    if (!list || n < 1000) return false;
    std::vector<uint8_t> all(size_t(n) * 0x68);
    if (!rd(list, all.data(), all.size())) return false;
    int vests = 0;
    for (int i = 0; i < n; ++i) {
        uint32_t key, kind;
        memcpy(&key, &all[size_t(i) * 0x68], 4);
        memcpy(&kind, &all[size_t(i) * 0x68 + 0x14], 4);
        if (key == AMMO) g_items.push_back({key, PACK_SLOT, "ammo pack", g_packs, 0, 0, -1, 0, false});
        else if (key == EXPLOSIVES) g_items.push_back({key, PACK_SLOT, "explosives pack", g_explosives, 0, 0, -1, 0, false});
        else if (kind == VEST_KIND) {
            ++vests;
            for (int k = 0; k < 3; ++k) g_items.push_back({key, HOOKS[k], "vest", hook_limit(k), 0, 0, -1, 0, false});
        }
    }
    say("%s: %d packs and %d vests found", NAME, int(g_items.size()) - 3 * vests, vests);
    return !g_items.empty();
}
uint64_t find_limit(uint32_t item, uint32_t slot) {
    uint64_t mgr = get<uint64_t>(g_base + RVA_ITEMS), list = get<uint64_t>(mgr + 0x58);
    int lo = 0, hi = int(get<uint16_t>(mgr + 0x60)) - 1;
    while (list && lo <= hi) {
        int mid = (lo + hi) / 2;
        uint64_t e = list + uint64_t(mid) * 0x68;
        uint32_t key = get<uint32_t>(e);
        if (key < item) lo = mid + 1;
        else if (key > item) hi = mid - 1;
        else {
            uint64_t limits = get<uint64_t>(e + 0x48);
            int n = get<uint16_t>(e + 0x50);
            for (int i = 0; i < n && i < 16; ++i)
                if (get<uint32_t>(limits + i * 16 + 8) == slot) return limits + i * 16;
            return 0;
        }
    }
    return 0;
}
void keep_limit(Item& it) {
    uint64_t at = find_limit(it.key, it.slot);
    if (!at) return;
    int64_t now = get<int64_t>(at);
    if (now == it.limit) return;
    if (now < 1 || now > 1000) {
        if (!it.told) say("%s: %s: unexpected limit %lld, left alone", NAME, it.name, (long long)now);
        it.told = true;
        return;
    }
    if (wr(at, &it.limit, 8)) {
        if (!it.where) it.game_limit = now;
        it.where = at;
        if (it.slot == PACK_SLOT) say("%s: %s: limit %lld -> %lld", NAME, it.name, (long long)now, (long long)get<int64_t>(at));
    } else if (!it.told) {
        it.told = true;
        say("%s: %s: the limit could not be written", NAME, it.name);
    }
}

// how many vests each of the three places in the trunk takes: kinds are entries of 0x38 bytes, sorted; +0x18 a list of
// {place, how many (16 bit), flags}, +0x20 how many places
struct Hook { uint64_t at; int16_t was; } g_hooks[3];
bool g_hooks_told = false;
void keep_hooks() {
    uint64_t mgr = get<uint64_t>(g_base + RVA_ITEMS), list = get<uint64_t>(mgr + 8);
    int lo = 0, hi = int(get<uint16_t>(mgr + 0x10)) - 1;
    uint64_t kind = 0;
    while (list && lo <= hi && !kind) {
        int mid = (lo + hi) / 2;
        uint32_t key = get<uint32_t>(list + uint64_t(mid) * 0x38);
        if (key < TRUNK_KIND) lo = mid + 1;
        else if (key > TRUNK_KIND) hi = mid - 1;
        else kind = list + uint64_t(mid) * 0x38;
    }
    if (!kind) return;
    uint64_t places = get<uint64_t>(kind + 0x18);
    int n = get<uint16_t>(kind + 0x20), done = 0;
    for (int i = 0; i < n && i < 32; ++i)
        for (int k = 0; k < 3; ++k) {
            uint64_t at = places + uint64_t(i) * 12;
            if (get<uint32_t>(at) != HOOKS[k]) continue;
            int16_t now = get<int16_t>(at + 4), want = int16_t(hook_limit(k));
            if (now == want) continue;
            if (now < 1 || now > 100) continue; // not what we know
            if (wr(at + 4, &want, 2)) {
                if (!g_hooks[k].at) g_hooks[k].was = now;
                g_hooks[k].at = at + 4;
                ++done;
            }
        }
    if (done && !g_hooks_told) { g_hooks_told = true; say("%s: vests: %d of 3 places in the trunk changed", NAME, done); }
}

// body armor: the 3 is written in the script "shared", at three places
uint64_t fnv(const uint8_t* p, size_t n) {
    uint64_t x = 0xCBF29CE484222325ull;
    for (size_t i = 0; i < n; ++i) x = (x ^ p[i]) * 0x100000001B3ull;
    return x;
}
void put_number(uint8_t* to, uint32_t v) { // as the script keeps the four bytes of a number
    for (uint32_t i = 0; i < 4; ++i) to[i] = uint8_t(uint8_t((v >> (8 * i)) & 255) * 0x65u) ^ uint8_t(0x85u ^ (0x11u * i));
}
enum { OTHER, GAME, OURS };
int state(uint64_t script) {
    if (get<uint32_t>(script + 0x10) != SHARED) return OTHER;
    int game = 0, ours = 0;
    for (const Site& t : SITES) {
        uint8_t b[128], want[128];
        if (!rd(script + CODE + t.at, b, t.len)) return OTHER;
        memcpy(want, t.put, t.len);
        put_number(want + t.hole, uint32_t(g_vests));
        if (fnv(b, t.len) == t.hash) ++game;
        else if (!memcmp(b, want, t.len)) ++ours;
    }
    return game == NSITES ? GAME : ours == NSITES ? OURS : OTHER;
}
uint8_t g_was[NSITES][128];
bool g_have = false;
bool put_sites(uint64_t script, bool back) {
    bool ok = true;
    uint8_t now[NSITES][128];
    if (!back) {
        for (int i = 0; i < NSITES; ++i) if (!rd(script + CODE + SITES[i].at, now[i], SITES[i].len)) return false;
        memcpy(g_was, now, sizeof now);
        g_have = true;
    } else if (!g_have) return false;
    for (int i = 0; i < NSITES; ++i) {
        const Site& t = SITES[i];
        const uint64_t at = script + CODE + t.at;
        uint8_t b[128];
        if (back) memcpy(b, g_was[i], t.len);
        else {
            memcpy(b, t.put, t.len);
            put_number(b + t.hole, uint32_t(g_vests));
        }
        ok = wr(at, b, t.len) && ok;
    }
    return ok;
}
std::atomic<uint64_t> g_found{0};
std::atomic<bool> g_stop{false};
HANDLE g_thread = nullptr;
uint64_t g_script = 0;
double g_next_script = 0, g_since = 0, g_next_search = 0;
bool g_script_told = false;
// the script file lies at a round address: looks at one number every 64 KB
DWORD WINAPI search(void*) {
    MEMORY_BASIC_INFORMATION m{};
    for (uint64_t a = 0x10000; !g_stop && VirtualQuery(reinterpret_cast<void*>(a), &m, sizeof m) == sizeof m;) {
        const uint64_t from = reinterpret_cast<uint64_t>(m.BaseAddress), to = from + m.RegionSize;
        if (to <= a) break;
        if (m.State == MEM_COMMIT && m.Type != MEM_IMAGE && !(m.Protect & (PAGE_GUARD | PAGE_NOACCESS | PAGE_NOCACHE | PAGE_WRITECOMBINE)))
            for (uint64_t b = (from + 0xFFFF) & ~0xFFFFull; b + 0x1000 <= to && !g_stop; b += 0x10000)
                if (get<uint32_t>(b + 0x10) == SHARED && state(b) != OTHER) { g_found = b; return 0; }
        a = to;
    }
    return 0;
}
void keep_vests() {
    if (g_vests == 3) return;
    if (!g_script) {
        if (const uint64_t f = g_found.exchange(0)) { g_script = f; g_since = g_clock; }
        else if (g_clock >= g_next_search) {
            if (g_thread) {
                if (WaitForSingleObject(g_thread, 0) != WAIT_OBJECT_0) return;
                CloseHandle(g_thread);
                g_thread = nullptr;
            }
            g_next_search = g_clock + 10;
            g_thread = CreateThread(nullptr, 0, &search, nullptr, 0, nullptr);
        }
        return;
    }
    const int st = state(g_script);
    if (st == OTHER) { g_script = 0; g_next_search = g_clock + 2; return; }
    if (st == OURS || g_clock - g_since < 5) return; // not while the game still loads it
    const bool ok = put_sites(g_script, false) && state(g_script) == OURS;
    if (ok) say("%s: vests in all: limit 3 -> %d", NAME, g_vests);
    else {
        put_sites(g_script, true);
        if (!g_script_told) say("%s: vests: the limit could not be written", NAME);
        g_script_told = true;
        g_since = g_clock + 60;
    }
}
void VISE_CALL on_tick(void*, double dt) {
    if (!g_host || !(dt > 0) || dt > 10) return;
    g_clock += dt;
    const vise::game::NativeInvoker inv(g_host);
    if (!inv.ready()) return;
    if (!g_looked) find_game();
    if (!g_base) return;
    if (g_clock >= g_next_script) { g_next_script = g_clock + 1; keep_vests(); }
    if (g_items.empty()) {
        if (g_clock < g_next_look) return;
        g_next_look = g_clock + 2;
        if (!list_items()) return;
        for (auto& it : g_items) keep_limit(it); // all at once: before a save is loaded
        keep_hooks();
    }
    // one item in each tick
    Item& it = g_items[g_at];
    g_at = (g_at + 1) % g_items.size();
    if (!g_at) keep_hooks();
    keep_limit(it);
    if (it.slot != PACK_SLOT) return;
    const auto ped = vise::game::Player::local(inv).ped();
    if (!ped.valid()) return;
    auto id = inv.try_call<int32_t>(N_INV_ID, ped.handle());
    if (!id || *id == 0 || *id == -1) return;
    auto q = inv.try_call<int64_t>(N_QTY, *id, it.key, false);
    if (!q || *q < 0 || *q > 100000) return;
    const uint64_t who = uint32_t(*id);
    if (who != it.who) { if (*q) say("%s: inventory %08X has %lld x %s %08X", NAME, unsigned(who), (long long)*q, it.name, unsigned(it.key)); }
    else if (*q != it.count) say("%s: %s %08X: %lld -> %lld", NAME, it.name, unsigned(it.key), (long long)it.count, (long long)*q);
    it.who = who;
    it.count = *q;
}
} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    const vise::Host api(host);
    if (const auto st = api.check(); st != VISE_OK) return st;
    if (g_host) return VISE_ERR_ALREADY_REGISTERED;
    if (!api.has_capability("script_tick")) return VISE_ERR_NOT_SUPPORTED;
    if (const auto st = vise::fill_info(info, NAME, VERSION, "OfficerDoofy"); st != VISE_OK) return st;
    g_host = api;
    settings();
    if (const auto st = api.register_tick(&on_tick, nullptr, &g_tick); st != VISE_OK) { g_host = vise::Host{nullptr}; return st; }
    say("%s: v%s loaded, up to %d ammo packs, %d vests, %d explosives packs", NAME, VERSION, g_packs, g_vests, g_explosives);
    return VISE_OK;
}
VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    if (!g_host || g_host.get() != host) return;
    if (vise_handle_valid(g_tick)) g_host.unregister_tick(g_tick);
    g_stop = true;
    if (g_thread) { WaitForSingleObject(g_thread, 5000); CloseHandle(g_thread); g_thread = nullptr; }
    if (g_script && state(g_script) == OURS) put_sites(g_script, true);
    for (int k = 0; k < 3; ++k)
        if (g_hooks[k].at && get<int16_t>(g_hooks[k].at) == hook_limit(k)) wr(g_hooks[k].at, &g_hooks[k].was, 2);
    for (auto& it : g_items)
        if (it.where && get<int64_t>(it.where) == it.limit) wr(it.where, &it.game_limit, 8);
    g_host = vise::Host{nullptr};
}
