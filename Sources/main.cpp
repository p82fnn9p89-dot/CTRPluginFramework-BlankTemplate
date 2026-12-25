// Slime MoriMori 3 JP / 000400000005C300 - experimental, offline only.
// Original plugin code. CTRPF template/toolchain required for 3GX build.
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <climits>
#ifndef SHIP_HOST_TEST
#include "CTRPluginFramework.hpp"
#include <3ds.h>
#endif

namespace ship {
using U = uint32_t;
constexpr uint64_t TITLE = 0x000400000005C300ULL;
constexpr U MAX=0x08215DEC, ATK=0x08215DF0, SPD=0x08215DF4;
constexpr U CUR=0x08215E7C, MIR=0x08215E80, PTR=0x0814D018;
struct Memory {
    virtual bool read(U a,U &v)=0;
    virtual bool writable(U a)=0;
    virtual bool write(U a,U v)=0;
    virtual ~Memory() {}
};
static U bits(float f) { U v; std::memcpy(&v,&f,4); return v; }
static float number(U v) { float f; std::memcpy(&f,&v,4); return f; }
static bool plausibleFloat(U v) { float f=number(v); return std::isfinite(f)&&f>0&&f<=float(INT_MAX)/100.0f; }
static bool eq(Memory &m,U a,U expected) { U v; return m.read(a,v)&&v==expected; }
struct Snapshot { U max,cur,atk,spd; };
static bool signature(Memory &m) {
    return eq(m,0x08215DE8,0x08151190) &&
        eq(m,0x08215DFC,0x3F800000) &&
        eq(m,0x08215E00,0x3F000000) &&
        eq(m,0x08215E1C,0xFFFFFFFF);
}
static bool battle(Memory &m,Snapshot &s) {
    return signature(m) && m.read(MAX,s.max)&&m.read(CUR,s.cur)&&eq(m,MIR,s.cur)&&
        m.read(ATK,s.atk)&&m.read(SPD,s.spd)&&
        s.max>0&&s.max<=INT_MAX&&s.cur>0&&s.cur<=s.max&&
        plausibleFloat(s.atk)&&plausibleFloat(s.spd);
}
static bool same(const Snapshot &a,const Snapshot &b) {
    return a.max==b.max&&a.cur==b.cur&&a.atk==b.atk&&a.spd==b.spd;
}
// No arbitrary scanning, no allocator metadata writes, no writes to mirrors.
// Pointer and complete observed record must match; then track real HP change.
static U resolve(Memory &m,const Snapshot &s,U originalAtk,U originalSpd) {
    U p;
    if (!m.read(PTR,p)||p<0x08400024||p>0x085FFFD8||(p&3)) return 0;
    U h=p-0x24;
    if (!m.writable(h)||!m.writable(h+4)) return 0;
    if (!eq(m,h,s.cur)||!eq(m,h+4,s.max)||
        !eq(m,h+8,2)||!eq(m,h+12,2)||
        !eq(m,h+16,0)||!eq(m,h+20,0)||
        !eq(m,h+24,originalAtk)||!eq(m,h+28,originalSpd)||
        !eq(m,h+32,0)||!eq(m,h+36,0x5544)||!eq(m,h+40,0x140)) return 0;
    return h;
}
struct Settings { U hp=3000, atk=500, spd=300; bool hpOn=false, statsOn=true; };
// One application per battle, not a constant freeze. Invalid snapshots suppress writes.
struct Engine {
    Settings cfg;
    bool armed=false, statsDone=false,hpDone=false, fault=false;
    U good=0, absent=0, hPrev=0, prevCur=0, baseAtk=0,baseSpd=0;
    bool live=false, changed=false;
    const char *status="DISARMED";
    void resetBattle() {
        good=absent=hPrev=prevCur=baseAtk=baseSpd=0;
        live=changed=statsDone=hpDone=false;
    }
    void arm(bool enable) {
        armed=enable; fault=false; resetBattle();
        status=enable?"Waiting for battle":"DISARMED";
    }
    bool guardedWrite(Memory &m,U addr,U old,U value) {
        return m.writable(addr)&&eq(m,addr,old)&&
            (old==value||(m.write(addr,value)&&eq(m,addr,value)));
    }
    void fail() { fault=true; armed=false; status="WRITE CHECK FAILED - DISARMED"; }
    // Call from the menu game callback, not a background thread.
    void tick(Memory &m) {
        if (!armed||fault) return;
        Snapshot s;
        if (!battle(m,s)) {
            good=0; hPrev=prevCur=0; live=changed=false;
            // Invalid HP mirrors are not proof of battle exit.
            if (!signature(m)) {
                if (++absent>=45) { resetBattle(); status="Waiting for battle"; }
            } else { absent=0; status="Battle data inconsistent; no writes"; }
            return;
        }
        absent=0;
        if (!good&&!statsDone&&!hpDone) { baseAtk=s.atk; baseSpd=s.spd; }
        if (good<60) ++good;
        // HP confirmation: same pointer, same record, and a real HP change.
        // On mismatch, lose liveness rather than guess.
        U h=0;
        if (cfg.hpOn&&!hpDone) {
            h=resolve(m,s,baseAtk,baseSpd);
            if (!h||h!=hPrev) { live=changed=false; hPrev=h; prevCur=s.cur; }
            else if (s.cur!=prevCur) { changed=true; prevCur=s.cur; }
            live=h&&changed;
        }
        if (good<12) { status="Checking battle"; return; }
        if (cfg.statsOn&&!statsDone) {
            Snapshot again;
            if (!battle(m,again)||!same(s,again)) return;
            if (!m.writable(ATK)||!m.writable(SPD)) { fail(); return; }
            if (!guardedWrite(m,ATK,s.atk,bits(float(cfg.atk)/100.0f))||
                !guardedWrite(m,SPD,s.spd,bits(float(cfg.spd)/100.0f))) { fail(); return; }
            statsDone=true;
            status="ATK / SPD applied";
            // Obtain a new snapshot before HP operation.
            return;
        }
        if (cfg.hpOn&&!hpDone) {
            status="HP waiting for verified damage/heal";
            if (!live) return;
            Snapshot again;
            if (!battle(m,again)||!same(s,again)||resolve(m,again,baseAtk,baseSpd)!=h) return;
            // Preserve health system consistency: raise maximum first;
            // for lower maximum, lower current first. Refill once only.
            if (cfg.hp>=s.max) {
                if (!guardedWrite(m,h+4,s.max,cfg.hp)||!guardedWrite(m,h,s.cur,cfg.hp)) { fail(); return; }
            } else {
                if (!guardedWrite(m,h,s.cur,cfg.hp)||!guardedWrite(m,h+4,s.max,cfg.hp)) { fail(); return; }
            }
            hpDone=true; status="HP applied (display may lag)";
        }
        if ((!cfg.statsOn||statsDone)&&(!cfg.hpOn||hpDone)) status="Applied once; waiting for next battle";
    }
};
}
#ifndef SHIP_HOST_TEST
using namespace CTRPluginFramework;
namespace {
using ship::U;
class GameMemory final: public ship::Memory {
    // Check mapping and permission for each complete 32-bit access.
    bool access(U a,U perm) {
        if ((a&3)||a<0x08000000||a>0x085FFFFC) return false;
        MemInfo info; PageInfo page;
        if (R_FAILED(svcQueryMemory(&info,&page,a))) return false;
        return (static_cast<U>(info.perm)&perm)==perm&&a>=info.base_addr&&
            uint64_t(a)+4<=uint64_t(info.base_addr)+info.size;
    }
public:
    bool read(U a,U &v) override { return access(a,1)&&Process::Read32(a,v); }
    bool writable(U a) override { return access(a,3); }
    bool write(U a,U v) override { return access(a,3)&&Process::Write32(a,v); }
};
GameMemory memory;
ship::Engine engine;
MenuEntry *runner=nullptr;
void arm(MenuEntry*) {
    if (engine.armed) { engine.arm(false); if(runner) runner->Disable(); }
    else { engine.arm(true); if(runner) runner->Enable(); }
    MessageBox(engine.status)();
}
void edit(U &v,const char *label) {
    if (engine.armed) { MessageBox("Disarm before changing settings.")(); return; }
    Keyboard kb(label);
    kb.IsHexadecimal(false);
    U n=v;
    if (kb.Open(n,v)!=0) return;
    if (n==0||n>INT_MAX) { MessageBox("Enter 1 to 2147483647.")(); return; }
    v=n;
}
void hp(MenuEntry*) { edit(engine.cfg.hp,"Max HP (decimal)"); }
void atk(MenuEntry*) { edit(engine.cfg.atk,"Attack (decimal)"); }
void spd(MenuEntry*) { edit(engine.cfg.spd,"Speed (decimal)"); }
void toggleHp(MenuEntry*) {
    if(engine.armed) { MessageBox("Disarm first.")(); return; }
    engine.cfg.hpOn=!engine.cfg.hpOn;
    MessageBox(engine.cfg.hpOn?"Experimental HP: ON":"Experimental HP: OFF")();
}
void toggleStats(MenuEntry*) {
    if(engine.armed) { MessageBox("Disarm first.")(); return; }
    engine.cfg.statsOn=!engine.cfg.statsOn;
    MessageBox(engine.cfg.statsOn?"ATK/SPD: ON":"ATK/SPD: OFF")();
}
void report(MenuEntry*) {
    std::string s=engine.status;
    s+="\nHP: "+std::to_string(engine.cfg.hp)+(engine.cfg.hpOn?" (ON)":" (OFF)");
    s+="\nATK: "+std::to_string(engine.cfg.atk)+" / SPD: "+std::to_string(engine.cfg.spd);
    s+=engine.cfg.statsOn?" (ON)":" (OFF)";
    MessageBox box(s); box();
}
void run(MenuEntry *e) {
    if(!engine.armed) { e->Disable(); return; }
    engine.tick(memory);
    if(engine.fault) e->Disable();
}
}
namespace CTRPluginFramework {
void PatchProcess(FwkSettings &) {}
void OnProcessExit(void) {}
int main(void) {
    if (Process::GetTitleID()!=ship::TITLE) return 0;
    PluginMenu *m=new PluginMenu("Ship Stats JP - test",0,1,0,"Experimental. Backup save. Offline only.");
    m->SynchronizeWithFrame(true);
    *m += new MenuEntry("Set max HP",nullptr,hp);
    *m += new MenuEntry("Set attack",nullptr,atk);
    *m += new MenuEntry("Set speed",nullptr,spd);
    *m += new MenuEntry("Toggle experimental HP",nullptr,toggleHp);
    *m += new MenuEntry("Toggle ATK / SPD",nullptr,toggleStats);
    *m += new MenuEntry("ARM / DISARM automatic apply",nullptr,arm);
    *m += new MenuEntry("Status / settings",nullptr,report);
    runner=new MenuEntry("Automatic engine (use ARM above)",run);
    *m += runner;
    m->Run();
    engine.arm(false);
    delete m;
    runner=nullptr;
    return 0;
}
}
#endif
