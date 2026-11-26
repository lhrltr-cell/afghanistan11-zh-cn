// HighFleet fuel mod — proxy winmm.dll
// 1) Ships granted to the player (GiveShip) get a random 30-80% fuel load.
// 2) Ships granted by the endgame Tarkhan event (GiveShip called from the
//    ENDWAR/KHIVA code) arrive fully fuelled.
// Diagnostic logging of fuel-related calls goes to HighFleetMod.log.
//
// Target: Highfleet.exe (Steam), image base 0x140000000, no ASLR.
// All patch sites are byte-verified before patching; on mismatch the mod
// disables itself and the game runs unmodified.

#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <stdint.h>
#include <stdio.h>
#include <stdarg.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* winmm forwarding (Highfleet.exe imports only these three)           */
/* ------------------------------------------------------------------ */
static HMODULE g_real;
static FARPROC p_begin, p_end, p_get;

static void load_real(void) {
    if (g_real) return;
    wchar_t path[MAX_PATH];
    UINT n = GetSystemDirectoryW(path, MAX_PATH);
    lstrcpyW(path + n, L"\\winmm.dll");
    g_real = LoadLibraryW(path);
    if (g_real) {
        p_begin = GetProcAddress(g_real, "timeBeginPeriod");
        p_end   = GetProcAddress(g_real, "timeEndPeriod");
        p_get   = GetProcAddress(g_real, "timeGetTime");
    }
}
UINT WINAPI my_timeBeginPeriod(UINT u) { load_real(); return p_begin ? ((UINT(WINAPI*)(UINT))p_begin)(u) : 0; }
UINT WINAPI my_timeEndPeriod(UINT u)   { load_real(); return p_end   ? ((UINT(WINAPI*)(UINT))p_end)(u)   : 0; }
DWORD WINAPI my_timeGetTime(void)      { load_real(); return p_get   ? ((DWORD(WINAPI*)(void))p_get)()    : GetTickCount(); }

/* ------------------------------------------------------------------ */
/* config + log                                                         */
/* ------------------------------------------------------------------ */
static double cfg_min = 0.30, cfg_max = 0.80, cfg_end = 1.00;
static int cfg_log = 1, cfg_enabled = 1;
static int cfg_allies = 1, cfg_ally_max = 3;
static int cfg_crew = 1, cfg_crew_price = 100, cfg_crew_per_press = 0;
static int cfg_view = 1, cfg_view_scale = 150, cfg_view_step = 10;
static FILE *g_log;
static char g_dir[MAX_PATH];

static void logf_(const char *fmt, ...) {
    if (!g_log) return;
    SYSTEMTIME t; GetLocalTime(&t);
    fprintf(g_log, "[%02d:%02d:%02d.%03d] ", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(g_log, fmt, ap); va_end(ap);
    fputc('\n', g_log); fflush(g_log);
}

static void load_config(void) {
    char ini[MAX_PATH]; snprintf(ini, sizeof ini, "%s\\HighFleetMod.ini", g_dir);
    cfg_enabled = GetPrivateProfileIntA("General", "Enabled", 1, ini);
    cfg_log     = GetPrivateProfileIntA("General", "Log", 1, ini);
    int mn = GetPrivateProfileIntA("Fuel", "MinPercent", 30, ini);
    int mx = GetPrivateProfileIntA("Fuel", "MaxPercent", 80, ini);
    int en = GetPrivateProfileIntA("Fuel", "EndgamePercent", 100, ini);
    if (mn < 0) mn = 0; if (mx > 100) mx = 100; if (mx < mn) mx = mn;
    if (en < 0) en = 0; if (en > 100) en = 100;
    cfg_min = mn / 100.0; cfg_max = mx / 100.0; cfg_end = en / 100.0;
    cfg_allies   = GetPrivateProfileIntA("Allies", "Enabled", 1, ini);
    cfg_ally_max = GetPrivateProfileIntA("Allies", "MaxPerBattle", 3, ini);
    cfg_crew           = GetPrivateProfileIntA("Crew", "Enabled", 1, ini);
    cfg_crew_price     = GetPrivateProfileIntA("Crew", "PricePerCrew", 100, ini);
    cfg_crew_per_press = GetPrivateProfileIntA("Crew", "MaxPerPress", 0, ini);
    if (cfg_crew_price < 0) cfg_crew_price = 0;
    cfg_view       = GetPrivateProfileIntA("View", "Enabled", 1, ini);
    cfg_view_scale = GetPrivateProfileIntA("View", "ScalePercent", 150, ini);
    cfg_view_step  = GetPrivateProfileIntA("View", "StepPercent", 10, ini);
    if (cfg_view_scale < 50) cfg_view_scale = 50; if (cfg_view_scale > 400) cfg_view_scale = 400;
    if (cfg_view_step < 1) cfg_view_step = 1;
}

/* ------------------------------------------------------------------ */
/* game addresses (Highfleet.exe, base 0x140000000)                    */
/* ------------------------------------------------------------------ */
#define IMG 0x140000000ULL
static uintptr_t g_delta;
#define A(x) ((uintptr_t)(x) + g_delta)

#define ADDR_EMPTYFUEL     0x14006b4e0ULL  /* void (Ship*)                 zero ship + module fuel */
#define ADDR_ADDFUEL       0x140060d80ULL  /* double (Ship*, double)       add fuel, capped     */
#define ADDR_FILLFUEL      0x14006d930ULL  /* void (Ship*)                 fill to capacity     */
#define ADDR_CREATEDESIGN  0x140209b00ULL  /* Obj* (name, f, frac, b)      build ship from design */
#define ADDR_GIVESHIP      0x14021b8c0ULL  /* grant ship(s) to a fleet                          */
#define ADDR_GIVE_HOOK     0x14021bdf6ULL  /* inside GiveShip: call 0x1400712d0 (rcx = Ship*)  */
#define ADDR_STATUS_FN     0x1400712d0ULL  /* original target of that call                      */
#define RET_ENDGAME        0x1400432aeULL  /* return addr of GiveShip call in ENDWAR/KHIVA code */

#define OFF_FUEL     0x1638   /* double current fuel  (m_tele_fuel_total)    */
#define OFF_FUELCAP  0x1640   /* double capacity      (m_tele_fuel_capacity) */
#define OFF_NAME     0xa90    /* std::string design name                     */
#define OFF_SAVEDFUEL 0xbd0   /* float fuel restored by Rebuild on launch    */
#define OFF_PLAYABLE 0xad0    /* byte  m_playable                            */
#define OFF_ALIGN    0xad4    /* float m_alignment (side)                    */
#define OFF_AICTRL   0xbd4    /* byte  1 = AI driven, 0 = in a player slot   */
#define OFF_LOADTIME 0xc80    /* double shipLoadTime (<0: not in world)      */
#define OFF_FLAGSHIP 0xc18
#define OFF_HP       0x168c
#define OFF_HPMAX    0x1694
#define OFF_POS      0x1840   /* 2 x float                                   */

/* ---- combat / allies ---- */
#define ADDR_TICK_CALL   0x1401275f9ULL /* GameTask: call 0x1402ac970 (level script, once per frame) */
#define ADDR_GETPLAYERS  0x140292a90ULL /* -> obj: +0x50+i*0x18 slot creature, +0xa8 nPlayers      */
#define ADDR_REBUILD     0x14020ef30ULL /* (Creature*, bool) launch ship into battle, binds slot 0  */
#define ADDR_SETPLAYER   0x1402a7e30ULL /* (players*, Creature*, int idx) old->AI, new->player      */
#define ADDR_ITEM2CRE    0x14021b070ULL /* fleet list item -> Creature*                            */
#define ADDR_ROOT        0x140048fc0ULL
#define ADDR_ISGONE      0x140074080ULL
#define G_WORLDVEC       0x143faa5d8ULL /* vector<{?,Creature*,?}> all creatures in battle world   */
#define G_PLAYERESC      0x143a13eb0ULL /* Escadra* player fleet, ship list at +0x100, crew +0x4bc */

/* ---- crew recruiting in the supplies room (军械库) ---- */
#define ADDR_TICK_CALL2  0x140127600ULL /* GameTask editor branch: call 0x1400ddcd0               */
#define ADDR_ADDFLEETCREW 0x1400ea840ULL /* int (Escadra*, int n): add crew across fleet, capped   */
#define ADDR_CHANGEGOLD  0x14021b3f0ULL /* void (int delta, bool fx): players+0x2a8 += delta       */
#define G_SUPPLYMODE     0x147fc6fc9ULL /* byte: 1 while the supplies room is open                 */
#define OFF_GOLD         0x2a8          /* int gold, in object from ADDR_GETPLAYERS                */
#define OFF_CREW         0x17ec         /* int m_tele_crew_total                                   */
#define OFF_CREWCAP      0x17f0         /* int m_tele_crew_capacity                                */
#define G_CURSCRIPT      0x1403c2b80ULL /* std::string current level script (SCR_COMBAT ...)      */
#define G_CURLEVEL       0x147fc6f88ULL

/* ---- camera ---- */
#define G_ZOOM           0x1403c11c4ULL /* float: screen = (world - cam) * zoom / k ; smaller = wider view */
#define G_CAMMODE        0x1403c11ccULL /* int camera mode, 1 = combat; selects zoom in 0x14024f170 */
#define G_CAMPOS         0x148075ce8ULL /* 2 x float camera position                               */
#define K_ZOOM_COMBAT    0x14035ddf4ULL /* rdata const 7.0  : combat zoom (camera mode 1)          */
#define K_ZOOM_COMBAT2   0x1403547c8ULL /* rdata const 3.5  : combat zoom, mode 1 with flags set    */
#define K_ZOOM_MODE3     0x14037222cULL /* rdata const 0.7  : camera mode 3 = battle overview       */
#define G_BATTLEESC      0x1440158e0ULL /* vector<{?,Escadra*,?}> player-side battle groups (stride 0x18);
                                           ships chosen for the battle are moved here from the map fleet */

typedef void   (*fn_ship)(void *);
typedef double (*fn_addfuel)(void *, double);
typedef void  *(*fn_create)(const char *, float, float, uint64_t);
typedef int    (*fn_status)(void *);

static fn_ship    o_EmptyFuel, t_EmptyFuel, o_FillFuel, t_FillFuel;
static fn_addfuel o_AddFuel, t_AddFuel;
static fn_create  t_Create;
static fn_status  o_Status;

volatile uintptr_t g_giveCaller;   /* written by the GiveShip entry stub */

/* ------------------------------------------------------------------ */
/* helpers                                                              */
/* ------------------------------------------------------------------ */
static int safe_read(const void *p, void *out, size_t n) {
    SIZE_T got = 0;
    return ReadProcessMemory(GetCurrentProcess(), p, out, n, &got) && got == n;
}
static void ship_name(void *ship, char *buf, size_t n) {
    buf[0] = 0;
    if (!ship) return;
    unsigned char s[32];
    if (!safe_read((char *)ship + OFF_NAME, s, 32)) return;
    uint64_t cap = *(uint64_t *)(s + 0x18);
    const char *src = cap >= 16 ? *(const char **)s : (const char *)(ship) + OFF_NAME;
    char tmp[64] = {0};
    if (!safe_read(src, tmp, 48)) { if (cap < 16) memcpy(tmp, s, 16); else return; }
    tmp[63] = 0;
    for (char *c = tmp; *c; c++) if ((unsigned char)*c < 32 || (unsigned char)*c > 126) { *c = 0; break; }
    snprintf(buf, n, "%s", tmp);
}
static int ship_fuel(void *ship, double *f, double *c) {
    double v[2];
    if (!ship || !safe_read((char *)ship + OFF_FUEL, v, sizeof v)) return 0;
    *f = v[0]; *c = v[1]; return 1;
}

static uint64_t g_rng;
static double rnd01(void) {
    g_rng ^= g_rng << 13; g_rng ^= g_rng >> 7; g_rng ^= g_rng << 17;
    return (g_rng >> 11) * (1.0 / 9007199254740992.0);
}

/* ------------------------------------------------------------------ */
/* feature: set fuel on ships granted through GiveShip                 */
/* ------------------------------------------------------------------ */
static int __cdecl hook_give_status(void *ship) {
    if (ship && cfg_enabled) {
        double f0, cap;
        if (ship_fuel(ship, &f0, &cap) && cap > 0) {
            uintptr_t caller = g_giveCaller;
            int endgame = caller == A(RET_ENDGAME);
            double frac = endgame ? cfg_end : cfg_min + (cfg_max - cfg_min) * rnd01();
            o_EmptyFuel(ship);
            o_AddFuel(ship, cap * frac);
            double f1 = 0, c1 = 0; ship_fuel(ship, &f1, &c1);
            /* Rebuild (0x14020ef30) resets fuel to this saved value on every launch;
               a fresh ship has 0 here, which is why new ships always arrived empty */
            *(float *)((char *)ship + OFF_SAVEDFUEL) = (float)f1;
            char nm[64]; ship_name(ship, nm, sizeof nm);
            logf_("获得新船  ship=%p '%s' 调用者=%llx %s  燃油 %.0f -> %.0f / %.0f (%.0f%%)",
                  ship, nm, (unsigned long long)(caller - g_delta), endgame ? "[最终决战/塔尔汗赠船]" : "",
                  f0, f1, c1, c1 > 0 ? f1 * 100.0 / c1 : 0.0);
        }
    }
    return o_Status(ship);
}

/* ------------------------------------------------------------------ */
/* diagnostics                                                          */
/* ------------------------------------------------------------------ */
#define NCALLERS 64
static struct { uintptr_t ret; unsigned cnt; } g_cnt[NCALLERS];
static int should_log(uintptr_t ret) {
    for (int i = 0; i < NCALLERS; i++) {
        if (g_cnt[i].ret == ret || g_cnt[i].ret == 0) {
            g_cnt[i].ret = ret;
            unsigned c = ++g_cnt[i].cnt;
            return c <= 30 || c % 2000 == 0;
        }
    }
    return 0;
}

static void det_EmptyFuel(void *ship) {
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    double f0 = 0, c0 = 0; ship_fuel(ship, &f0, &c0);
    t_EmptyFuel(ship);
    if (should_log(ret)) { char nm[64]; ship_name(ship, nm, sizeof nm);
        logf_("清空燃油 ship=%p '%s' 调用者=%llx  燃油 %.0f -> 0 / %.0f", ship, nm, (unsigned long long)(ret - g_delta), f0, c0); }
}
static double det_AddFuel(void *ship, double amt) {
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    double f0 = 0, c0 = 0; ship_fuel(ship, &f0, &c0);
    double r = t_AddFuel(ship, amt);
    if (should_log(ret)) { double f1 = 0, c1 = 0; ship_fuel(ship, &f1, &c1); char nm[64]; ship_name(ship, nm, sizeof nm);
        logf_("加燃油  ship=%p '%s' 调用者=%llx  加入=%.0f  燃油 %.0f -> %.0f / %.0f", ship, nm, (unsigned long long)(ret - g_delta), amt, f0, f1, c1); }
    return r;
}
static void det_FillFuel(void *ship) {
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    double f0 = 0, c0 = 0; ship_fuel(ship, &f0, &c0);
    t_FillFuel(ship);
    if (should_log(ret)) { char nm[64]; ship_name(ship, nm, sizeof nm);
        logf_("加满燃油 ship=%p '%s' 调用者=%llx  燃油 %.0f -> %.0f", ship, nm, (unsigned long long)(ret - g_delta), f0, c0); }
}
static void *det_Create(const char *name, float a, float frac, uint64_t b) {
    uintptr_t ret = (uintptr_t)__builtin_return_address(0);
    void *r = t_Create(name, a, frac, b);
    if (should_log(ret)) { char nm[64] = {0}; if (name) safe_read(name, nm, 48); nm[48] = 0;
        for (char *c = nm; *c; c++) if ((unsigned char)*c < 32 || (unsigned char)*c > 126) { *c = 0; break; }
        logf_("建造舰船 '%s' 调用者=%llx 燃油比例=%.2f -> %p", nm, (unsigned long long)(ret - g_delta), frac, r); }
    return r;
}

/* ------------------------------------------------------------------ */
/* allies in combat (experimental)                                      */
/* runs on the game thread, from the per-frame level-script call        */
/* ------------------------------------------------------------------ */
typedef void      (*fn_void)(void);
typedef void     *(*fn_getp)(void);
typedef uint64_t  (*fn_rebuild)(void *, uint64_t);
typedef void     *(*fn_setplayer)(void *, void *, int);
typedef void     *(*fn_ptr1)(void *);
typedef char      (*fn_bool1)(void *);

static fn_void o_Dispatch;

static int read_stdstr(uintptr_t at, char *buf, size_t n) {
    unsigned char s[32]; buf[0] = 0;
    if (!safe_read((void *)at, s, 32)) return 0;
    uint64_t len = *(uint64_t *)(s + 0x10), cap = *(uint64_t *)(s + 0x18);
    if (len >= n) len = n - 1;
    if (cap >= 16) { if (!safe_read(*(void **)s, buf, len)) return 0; }
    else memcpy(buf, s, len < 16 ? len : 15);
    buf[len] = 0; return 1;
}
static int in_world(void *c) {
    uintptr_t v[2];
    if (!safe_read((void *)A(G_WORLDVEC), v, sizeof v)) return 0;
    for (uintptr_t p = v[0]; p && p < v[1]; p += 0x18) {
        void *e; if (safe_read((void *)(p + 8), &e, 8) && e == c) return 1;
    }
    return 0;
}
static void log_creature(const char *tag, void *c) {
    if (!c) { logf_("  %s (空)", tag); return; }
    char nm[64]; ship_name(c, nm, sizeof nm);
    unsigned char playable = 0, ai = 0, flag = 0, fs = 0; float al = 0, hp = 0, hpm = 0, pos[2] = {0};
    double lt = 0, f = 0, cap = 0;
    safe_read((char *)c + OFF_PLAYABLE, &playable, 1); safe_read((char *)c + OFF_ALIGN, &al, 4);
    safe_read((char *)c + OFF_AICTRL, &ai, 1);         safe_read((char *)c + OFF_LOADTIME, &lt, 8);
    safe_read((char *)c + 0x28, &flag, 1);             safe_read((char *)c + OFF_FLAGSHIP, &fs, 1);
    safe_read((char *)c + OFF_HP, &hp, 4);             safe_read((char *)c + OFF_HPMAX, &hpm, 4);
    safe_read((char *)c + OFF_POS, pos, 8);            ship_fuel(c, &f, &cap);
    void *root = ((fn_ptr1)A(ADDR_ROOT))(c); uintptr_t lvl = 0, cur = 0;
    if (root) safe_read((char *)root + 0x88, &lvl, 8);
    safe_read((void *)A(G_CURLEVEL), &cur, 8);
    char gone = ((fn_bool1)A(ADDR_ISGONE))(c);
    logf_("  %s %p '%s' 阵营=%.1f AI驾驶=%u 可操控=%u flags=%02x 旗舰=%u loadT=%.1f 耐久=%.0f/%.0f 燃油=%.0f/%.0f 位置=(%.0f,%.0f) 在战场=%d 在关卡=%d 已损毁=%d",
          tag, c, nm, al, ai, playable, flag, fs, lt, hp, hpm, f, cap, pos[0], pos[1], in_world(c), lvl && lvl == cur, gone);
}
static int escadra_ships(void *esc, void **out, int max) {
    int n = 0;
    if (!esc || max <= 0) return 0;
    uintptr_t head = 0, node = 0;
    if (!safe_read((char *)esc + 0x100, &head, 8) || !head) return 0;
    safe_read((void *)head, &node, 8);
    for (int guard = 0; node && node != head && guard < 128 && n < max; guard++) {
        void *item = NULL; safe_read((void *)(node + 0x10), &item, 8);
        void *c = item ? ((fn_ptr1)A(ADDR_ITEM2CRE))(item) : NULL;
        if (c) out[n++] = c;
        if (!safe_read((void *)node, &node, 8)) break;
    }
    return n;
}
/* ships still on the map (the fleet) */
static int fleet_creatures(void **out, int max) {
    void *esc = NULL;
    if (!safe_read((void *)A(G_PLAYERESC), &esc, 8)) return 0;
    return escadra_ships(esc, out, max);
}
/* ships the player took into the current battle (launched or waiting in reserve) */
static int battle_creatures(void **out, int max) {
    uintptr_t v[2] = {0}; int n = 0;
    if (!safe_read((void *)A(G_BATTLEESC), v, sizeof v)) return 0;
    for (uintptr_t p = v[0]; p && p < v[1] && p < v[0] + 0x18 * 16 && n < max; p += 0x18) {
        void *esc = NULL;
        if (safe_read((void *)(p + 8), &esc, 8) && esc) n += escadra_ships(esc, out + n, max - n);
    }
    return n;
}

static void dump_state(void) {
    char scr[64]; read_stdstr(A(G_CURSCRIPT), scr, sizeof scr);
    void *pl = ((fn_getp)A(ADDR_GETPLAYERS))();
    int np = 0; if (pl) safe_read((char *)pl + 0xa8, &np, 4);
    logf_("=== 状态记录  场景脚本='%s' 玩家对象=%p 玩家数=%d", scr, pl, np);
    { float z = 0, cp[2] = {0}; int m = 0;
      safe_read((void *)A(G_ZOOM), &z, 4); safe_read((void *)A(G_CAMMODE), &m, 4); safe_read((void *)A(G_CAMPOS), cp, 8);
      logf_(" 镜头：模式=%d 缩放=%.3f 位置=(%.0f,%.0f) 视野设置=%d%%", m, z, cp[0], cp[1], cfg_view_scale); }
    for (int i = 0; i < 4 && pl; i++) { void *c = NULL; safe_read((char *)pl + 0x50 + i * 0x18, &c, 8); if (c) { char t[16]; snprintf(t, 16, "玩家槽%d", i); log_creature(t, c); } }
    void *fl[64]; int n = fleet_creatures(fl, 64);
    logf_(" 舰队 (%d 艘):", n);
    for (int i = 0; i < n; i++) log_creature("舰队", fl[i]);
    n = battle_creatures(fl, 64);
    logf_(" 参战舰船（本场战斗带入的船，%d 艘）:", n);
    for (int i = 0; i < n; i++) log_creature("参战", fl[i]);
    uintptr_t v[2] = {0};
    safe_read((void *)A(G_WORLDVEC), v, sizeof v);
    logf_(" 战场上的舰船 (%d 艘):", v[1] > v[0] ? (int)((v[1] - v[0]) / 0x18) : 0);
    for (uintptr_t p = v[0]; p && p < v[1] && p < v[0] + 0x18 * 64; p += 0x18) {
        void *e = NULL; if (safe_read((void *)(p + 8), &e, 8) && e) log_creature("战场", e);
    }
}

static int is_combat_scene(const char *s);
static int g_allies_spawned;
static void spawn_ally(void) {
    char scr[64]; read_stdstr(A(G_CURSCRIPT), scr, sizeof scr);
    if (!is_combat_scene(scr)) { logf_("F9 无效：当前场景 '%s' 不是战斗", scr); return; }
    if (g_allies_spawned >= cfg_ally_max) { logf_("F9 无效：本场战斗已达到友军上限 %d 艘", cfg_ally_max); return; }
    void *pl = ((fn_getp)A(ADDR_GETPLAYERS))();
    void *cur = NULL; if (pl) safe_read((char *)pl + 0x50, &cur, 8);
    if (!pl || !cur) { logf_("F9 无效：找不到玩家正在操控的船"); return; }
    uintptr_t curlvl = 0; safe_read((void *)A(G_CURLEVEL), &curlvl, 8);
    void *fl[64]; int n = battle_creatures(fl, 64);
    if (n == 0) { logf_("F9：找不到本场战斗带入的舰船（参战编队为空）"); return; }
    for (int i = 0; i < n; i++) {
        void *c = fl[i];
        if (c == cur || ((fn_bool1)A(ADDR_ISGONE))(c) || in_world(c)) continue;
        float al = 0; safe_read((char *)c + OFF_ALIGN, &al, 4);
        if (al <= 0) continue;
        void *root = ((fn_ptr1)A(ADDR_ROOT))(c); uintptr_t lvl = 0;
        if (root) safe_read((char *)root + 0x88, &lvl, 8);
        if (!lvl || lvl != curlvl) { log_creature("跳过(不在本关卡)", c); continue; }
        logf_("F9：派遣友军入场");
        log_creature("入场前", c);
        uint64_t r = ((fn_rebuild)A(ADDR_REBUILD))(c, 0);
        ((fn_setplayer)A(ADDR_SETPLAYER))(pl, cur, 0);   /* control back to our ship, ally -> AI */
        log_creature("友军", c);
        log_creature("玩家", cur);
        logf_("F9：Rebuild 返回 %llx", (unsigned long long)r);
        g_allies_spawned++;
        return;
    }
    logf_("F9：没有可派遣的后备舰船。只有战前选进本场战斗、还没出场的船才能派出（按 F8 记录状态查看原因）");
}

/* F7 in the supplies room: hire crew for gold, filling the fleet up to capacity */
typedef int  (*fn_addfleetcrew)(void *, int);
typedef void (*fn_changegold)(int, int);
static void recruit_crew(void) {
    unsigned char sm = 0; safe_read((void *)A(G_SUPPLYMODE), &sm, 1);
    if (!sm) { logf_("F7 无效：只能在城市的军械库（补给室）界面里招募船员"); return; }
    void *esc = NULL; safe_read((void *)A(G_PLAYERESC), &esc, 8);
    void *pl = ((fn_getp)A(ADDR_GETPLAYERS))();
    if (!esc || !pl) { logf_("F7 无效：找不到玩家舰队"); return; }
    void *fl[64]; int n = fleet_creatures(fl, 64), need = 0;
    for (int i = 0; i < n; i++) {
        int cur = 0, cap = 0;
        safe_read((char *)fl[i] + OFF_CREW, &cur, 4); safe_read((char *)fl[i] + OFF_CREWCAP, &cap, 4);
        if (cap > cur) need += cap - cur;
    }
    int gold = 0; safe_read((char *)pl + OFF_GOLD, &gold, 4);
    if (need <= 0) { logf_("F7：舰队船员已满，无需招募"); return; }
    int want = need;
    if (cfg_crew_per_press > 0 && want > cfg_crew_per_press) want = cfg_crew_per_press;
    if (cfg_crew_price > 0 && want > gold / cfg_crew_price) want = gold / cfg_crew_price;
    if (want <= 0) { logf_("F7：资金不足（现有 %d，每名船员 %d）", gold, cfg_crew_price); return; }
    int added = ((fn_addfleetcrew)A(ADDR_ADDFLEETCREW))(esc, want);
    if (added > 0 && cfg_crew_price > 0) ((fn_changegold)A(ADDR_CHANGEGOLD))(-added * cfg_crew_price, 1);
    int gold2 = 0; safe_read((char *)pl + OFF_GOLD, &gold2, 4);
    logf_("F7：招募船员 %d 名（缺 %d 名），花费 %d，资金 %d -> %d", added, need, added * cfg_crew_price, gold, gold2);
}

static int key_edge(int vk, int *prev);
/* ---- wider combat view: scale the camera zoom while in battle ---- */
static float g_zoomSet, g_zoomBase;
static int is_combat_scene(const char *s) {
    return !strncmp(s, "SCR_COMBAT", 10) || !strcmp(s, "SCR_RANDOM_COMBAT") || !strcmp(s, "SCR_REINFORCE") ||
           !strcmp(s, "SCR_BOMBERS") || !strcmp(s, "SCR_MISSILE") || !strncmp(s, "SCR_CRAFTS", 10);
}
static void view_apply(int combat) {
    if (!cfg_view || !combat) return;
    int mode = 0; safe_read((void *)A(G_CAMMODE), &mode, 4);
    if (mode != 1 && mode != 3) return;                      /* 1 = launch close-up, 3 = battle overview */
    volatile float *z = (volatile float *)A(G_ZOOM);
    float cur = *z, k1 = *(float *)A(K_ZOOM_COMBAT), k2 = *(float *)A(K_ZOOM_COMBAT2), k3 = *(float *)A(K_ZOOM_MODE3);
    if (g_zoomSet != 0 && cur == g_zoomSet) { /* still our value */ }
    else if (cur == k1 || cur == k2 || cur == k3) g_zoomBase = cur;  /* game (re)set its stock zoom */
    else return;                                             /* some other zoom: leave it alone */
    float want = g_zoomBase * 100.0f / (float)cfg_view_scale;
    if (cur != want) *z = want;
    g_zoomSet = want;
}
static void view_hotkeys(int combat) {
    static int kup, kdn;
    int up = key_edge(VK_PRIOR, &kup), dn = key_edge(VK_NEXT, &kdn);
    if (!cfg_view || !combat || (!up && !dn)) return;
    int s = cfg_view_scale + (up ? cfg_view_step : -cfg_view_step);
    if (s < 50) s = 50; if (s > 400) s = 400;
    cfg_view_scale = s;
    logf_("视野：%d%%（PageUp 扩大 / PageDown 缩小）", s);
}

static int key_edge(int vk, int *prev) {
    int down = (GetAsyncKeyState(vk) & 0x8000) != 0;
    int fire = down && !*prev; *prev = down; return fire;
}
static int foreground_is_us(void) {
    DWORD pid = 0; GetWindowThreadProcessId(GetForegroundWindow(), &pid);
    return pid == GetCurrentProcessId();
}
static int g_combat;
static void tick_common(void) {
    static int k7, k8, k9, autodump = -1; static char last[64];
    char scr[64]; read_stdstr(A(G_CURSCRIPT), scr, sizeof scr);
    if (strcmp(scr, last)) {
        logf_("切换场景 -> '%s'", scr); memcpy(last, scr, sizeof last);
        g_allies_spawned = 0; autodump = 120; g_zoomSet = 0;
        g_combat = is_combat_scene(scr);
    }
    if (cfg_log && autodump > 0 && --autodump == 0) dump_state();   /* ~2 s after each scene change */
    view_apply(g_combat);
    if (!foreground_is_us()) return;
    view_hotkeys(g_combat);
    if (cfg_crew && key_edge(VK_F7, &k7)) recruit_crew();
    if (cfg_allies) {
        if (key_edge(VK_F8, &k8)) dump_state();
        if (key_edge(VK_F9, &k9)) spawn_ally();
    }
}
static fn_void o_DispatchEditor;
/* the level script may reset the zoom, so re-apply after it runs (before this frame renders) */
static void __cdecl tick(void)        { tick_common(); o_Dispatch(); view_apply(g_combat); }
static void __cdecl tick_editor(void) { tick_common(); o_DispatchEditor(); view_apply(g_combat); }

/* ------------------------------------------------------------------ */
/* patching                                                             */
/* ------------------------------------------------------------------ */
static uint8_t *g_near, *g_nearp;

static uint8_t *alloc_near(uintptr_t target) {
    SYSTEM_INFO si; GetSystemInfo(&si);
    uintptr_t gran = si.dwAllocationGranularity;
    for (uintptr_t d = gran; d < 0x70000000; d += gran) {
        uintptr_t lo = (target - d) & ~(gran - 1);
        void *p = VirtualAlloc((void *)lo, 0x2000, MEM_RESERVE | MEM_COMMIT, PAGE_EXECUTE_READWRITE);
        if (p) return p;
    }
    return NULL;
}
static uint8_t *near_take(size_t n) { uint8_t *p = g_nearp; g_nearp += (n + 15) & ~15; return p; }
static uint8_t *emit_absjmp(uint8_t *p, uintptr_t to) {
    p[0] = 0xFF; p[1] = 0x25; *(uint32_t *)(p + 2) = 0; *(uint64_t *)(p + 6) = to; return p + 14;
}
static int rel32_ok(uintptr_t from_next, uintptr_t to) {
    int64_t d = (int64_t)to - (int64_t)from_next; return d >= INT32_MIN && d <= INT32_MAX;
}
static void write_code(uintptr_t at, const void *src, size_t n) {
    DWORD old; VirtualProtect((void *)at, n, PAGE_EXECUTE_READWRITE, &old);
    memcpy((void *)at, src, n);
    VirtualProtect((void *)at, n, old, &old);
    FlushInstructionCache(GetCurrentProcess(), (void *)at, n);
}
/* redirect a 5-byte "call rel32" at site to a far function */
static uintptr_t redirect_call(uintptr_t site, void *fn) {
    uint8_t *gate = near_take(16); emit_absjmp(gate, (uintptr_t)fn);
    uintptr_t orig = site + 5 + *(int32_t *)(site + 1);
    uint8_t b[5] = {0xE8}; *(int32_t *)(b + 1) = (int32_t)((uintptr_t)gate - (site + 5));
    write_code(site, b, 5);
    return orig;
}
/* entry detour; stolen = whole-instruction byte count >= 5, no rip-relative */
static void *detour(uintptr_t fn, size_t stolen, void *det) {
    uint8_t *tr = near_take(stolen + 14);
    memcpy(tr, (void *)fn, stolen); emit_absjmp(tr + stolen, fn + stolen);
    uint8_t *gate = near_take(16); emit_absjmp(gate, (uintptr_t)det);
    uint8_t b[16]; b[0] = 0xE9; *(int32_t *)(b + 1) = (int32_t)((uintptr_t)gate - (fn + 5));
    for (size_t i = 5; i < stolen; i++) b[i] = 0x90;
    write_code(fn, b, stolen);
    return tr;
}

/* expected original bytes, checked before anything is touched */
static const struct { uint64_t addr; uint8_t n; uint8_t b[16]; } k_sig[] = {
    {ADDR_EMPTYFUEL,    14, {0x0f,0x57,0xc0,0x45,0x33,0xc9,0x66,0x0f,0x2f,0x81,0x80,0x0c,0x00,0x00}},
    {ADDR_ADDFUEL,      14, {0x40,0x57,0x48,0x83,0xec,0x50,0x0f,0x29,0x74,0x24,0x40,0x48,0x8b,0xf9}},
    {ADDR_FILLFUEL,     15, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x6c,0x24,0x18,0x56,0x48,0x83,0xec,0x30}},
    {ADDR_CREATEDESIGN, 15, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x74,0x24,0x20,0x57,0x48,0x83,0xec,0x70}},
    {ADDR_GIVESHIP,     12, {0x48,0x8b,0xc4,0x48,0x89,0x58,0x18,0x55,0x56,0x57,0x41,0x54}},
    {ADDR_GIVE_HOOK,     5, {0xe8,0xd5,0x54,0xe5,0xff}},
    {RET_ENDGAME - 5,    5, {0xe8,0x12,0x86,0x1d,0x00}},
    {ADDR_STATUS_FN,     8, {0xf2,0x0f,0x10,0x89,0x38,0x16,0x00,0x00}},
    {ADDR_TICK_CALL,     5, {0xe8,0x72,0x53,0x18,0x00}},
    {ADDR_REBUILD,      16, {0x48,0x89,0x5c,0x24,0x10,0x48,0x89,0x6c,0x24,0x18,0x48,0x89,0x74,0x24,0x20,0x57}},
    {ADDR_SETPLAYER,    16, {0x48,0x89,0x5c,0x24,0x10,0x57,0x48,0x83,0xec,0x20,0x48,0x8b,0xda,0x48,0x8b,0xf9}},
    {0x1402aca2a,        7, {0x4c,0x8d,0x35,0x4f,0x61,0x11,0x00}},   /* lea r14,[G_CURSCRIPT] */
    {ADDR_TICK_CALL2,    5, {0xe8,0xcb,0x66,0xfb,0xff}},
    {ADDR_ADDFLEETCREW, 15, {0x40,0x55,0x41,0x57,0x48,0x83,0xec,0x48,0x8b,0xea,0x4c,0x8b,0xf9,0x85,0xd2}},
    {ADDR_CHANGEGOLD,    8, {0x85,0xc9,0x0f,0x84,0xbd,0x04,0x00,0x00}},
    {0x14026905e,        7, {0xc6,0x05,0x64,0xdf,0xd5,0x07,0x01}},   /* mov byte [G_SUPPLYMODE],1 */
    {0x14024f170,       10, {0x48,0x63,0x05,0x55,0x20,0x17,0x00,0x83,0xf8,0x05}}, /* movsxd rax,[G_CAMMODE] */
    {0x140044b1b,        8, {0xf3,0x0f,0x11,0x05,0xa1,0xc6,0x37,0x00}},           /* movss [G_ZOOM],xmm0 */
    {0x1402b106e,       16, {0xf3,0x0f,0x10,0x0d,0x7e,0xcd,0x0a,0x00,0xf3,0x0f,0x11,0x0d,0x46,0x01,0x11,0x00}}, /* combat: zoom = 7.0 */
    {K_ZOOM_COMBAT,      4, {0x0f,0x00,0xe0,0x40}},
    {K_ZOOM_COMBAT2,     4, {0x0f,0x00,0x60,0x40}},
    {K_ZOOM_MODE3,       4, {0x3f,0x33,0x33,0x3f}},
    {0x14024f1db,        8, {0xf3,0x0f,0x10,0x05,0x49,0x30,0x12,0x00}},           /* mode 3 -> 0.7 */
    {0x1402c3a71,       14, {0x48,0x8b,0x05,0x70,0x1e,0x75,0x03,0x48,0x39,0x05,0x61,0x1e,0x75,0x03}}, /* G_BATTLEESC vector */
};

static DWORD WINAPI worker(LPVOID _) {
    (void)_;
    /* Steam DRM decrypts .text in pieces after we are loaded: wait until
       every patch site shows the expected original bytes (max ~60 s) */
    size_t nsig = sizeof k_sig / sizeof k_sig[0], bad = 0;
    DWORD t0 = GetTickCount();
    for (;;) {
        bad = (size_t)-1;
        for (size_t i = 0; i < nsig; i++) {
            uint8_t cur[16];
            if (!safe_read((void *)A(k_sig[i].addr), cur, k_sig[i].n) || memcmp(cur, k_sig[i].b, k_sig[i].n)) { bad = i; break; }
        }
        if (bad == (size_t)-1) break;
        if (GetTickCount() - t0 > 60000) {
            logf_("错误：地址 %llx 处代码与预期不符，游戏版本不受支持，mod 已停用。", (unsigned long long)k_sig[bad].addr);
            return 0;
        }
        Sleep(1);
    }
    Sleep(50);   /* let the DRM finish before we write */

    g_near = g_nearp = alloc_near(A(IMG));
    if (!g_near || !rel32_ok(A(ADDR_GIVESHIP) + 5, (uintptr_t)g_near)) { logf_("错误：无法分配补丁内存，mod 已停用。"); return 0; }

    o_EmptyFuel = (fn_ship)A(ADDR_EMPTYFUEL);
    o_AddFuel   = (fn_addfuel)A(ADDR_ADDFUEL);
    o_FillFuel  = (fn_ship)A(ADDR_FILLFUEL);

    /* GiveShip entry: remember caller (return address) then run original prologue */
    {
        uintptr_t fn = A(ADDR_GIVESHIP);
        uint8_t *st = near_take(64), *p = st;
        *p++ = 0x4C; *p++ = 0x8B; *p++ = 0x14; *p++ = 0x24;                 /* mov r10,[rsp]      */
        *p++ = 0x49; *p++ = 0xBB; *(uint64_t *)p = (uint64_t)&g_giveCaller; p += 8; /* mov r11,&caller */
        *p++ = 0x4D; *p++ = 0x89; *p++ = 0x13;                              /* mov [r11],r10      */
        memcpy(p, (void *)fn, 7); p += 7;                                   /* stolen: mov rax,rsp; mov [rax+18h],rbx */
        p = emit_absjmp(p, fn + 7);
        uint8_t b[7] = {0xE9, 0, 0, 0, 0, 0x90, 0x90};
        *(int32_t *)(b + 1) = (int32_t)((uintptr_t)st - (fn + 5));
        write_code(fn, b, 7);
    }
    /* fuel point inside GiveShip */
    o_Status = (fn_status)redirect_call(A(ADDR_GIVE_HOOK), (void *)hook_give_status);
    /* per-frame hook on the game thread (hotkeys F8 dump / F9 ally) */
    o_Dispatch = (fn_void)redirect_call(A(ADDR_TICK_CALL), (void *)tick);
    o_DispatchEditor = (fn_void)redirect_call(A(ADDR_TICK_CALL2), (void *)tick_editor);

    if (cfg_log) {
        t_EmptyFuel = (fn_ship)detour(A(ADDR_EMPTYFUEL), 6, (void *)det_EmptyFuel);
        t_AddFuel   = (fn_addfuel)detour(A(ADDR_ADDFUEL), 6, (void *)det_AddFuel);
        t_FillFuel  = (fn_ship)detour(A(ADDR_FILLFUEL), 5, (void *)det_FillFuel);
        t_Create    = (fn_create)detour(A(ADDR_CREATEDESIGN), 5, (void *)det_Create);
        /* the feature must call the real functions, not the logging detours */
        o_EmptyFuel = t_EmptyFuel;
        o_AddFuel   = t_AddFuel;
    }
    logf_("Mod 已启用。新船燃油 %.0f%%-%.0f%%，最终决战塔尔汗赠船燃油 %.0f%%，战斗视野 %s%d%%，诊断日志 %s",
          cfg_min * 100, cfg_max * 100, cfg_end * 100, cfg_view ? "" : "关闭 ", cfg_view_scale, cfg_log ? "开" : "关");
    return 0;
}

BOOL WINAPI DllMain(HINSTANCE h, DWORD reason, LPVOID r) {
    (void)h; (void)r;
    if (reason == DLL_PROCESS_ATTACH) {
        DisableThreadLibraryCalls(h);
        GetModuleFileNameA(NULL, g_dir, MAX_PATH);
        char *s = strrchr(g_dir, '\\'); if (s) *s = 0;
        g_delta = (uintptr_t)GetModuleHandleA(NULL) - IMG;
        load_config();
        LARGE_INTEGER q; QueryPerformanceCounter(&q);
        g_rng = (uint64_t)q.QuadPart ^ ((uint64_t)GetCurrentProcessId() << 32) ^ 0x9E3779B97F4A7C15ULL;
        if (!g_rng) g_rng = 1;
        if (cfg_enabled) {
            if (cfg_log) {
                char lp[MAX_PATH]; snprintf(lp, sizeof lp, "%s\\HighFleetMod.log", g_dir);
                /* append: Steam's DRM launcher process loads us too, then relaunches the game */
                WIN32_FILE_ATTRIBUTE_DATA fa;
                if (GetFileAttributesExA(lp, GetFileExInfoStandard, &fa) && fa.nFileSizeLow > 4u * 1024 * 1024)
                    DeleteFileA(lp);
                g_log = fopen(lp, "a");
                if (g_log) { fseek(g_log, 0, SEEK_END); if (ftell(g_log) == 0) { static const char bom[3] = {(char)0xEF, (char)0xBB, (char)0xBF}; fwrite(bom, 1, 3, g_log); } }
            }
            logf_("---- HighFleetMod 已加载，进程 %lu (image delta %llx)", GetCurrentProcessId(), (unsigned long long)g_delta);
            HANDLE t = CreateThread(NULL, 0, worker, NULL, 0, NULL);
            if (t) CloseHandle(t);
        }
    }
    return TRUE;
}
