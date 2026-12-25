// Slime MoriMori 3 JP / 000400000005C300 - experimental, offline only.
// Original plugin code. CTRPF template/toolchain required for 3GX build.
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <climits>
#include <cstdio>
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
// Diagnostic-only data. Identical checks to v0.1.1; no writes here.
struct Probe {
    U p=0,h=0,addr=0,actual=0,expected=0;
    unsigned reason=0;
    bool readable=false;
};
static bool match(Memory &m,U addr,U expected,Probe *d,unsigned reason) {
    U value=0;
    bool ok=m.read(addr,value);
    if (ok&&value==expected) return true;
    if(d) { d->reason=reason; d->addr=addr; d->actual=value;
        d->expected=expected; d->readable=ok; }
    return false;
}
static U resolve(Memory &m,const Snapshot &s,U originalAtk,U originalSpd,Probe *d=nullptr) {
    if(d) *d=Probe();
    U p=0;
    if (!m.read(PTR,p)) { if(d) d->reason=1; return 0; }
    if(d) d->p=p;
    if(p<0x08400024||p>0x085FFFD8||(p&3)) { if(d) d->reason=2; return 0; }
    U h=p-0x24;
    if(d) d->h=h;
    if (!m.writable(h)||!m.writable(h+4)) { if(d) d->reason=3; return 0; }
    if (!match(m,h,s.cur,d,4)||!match(m,h+4,s.max,d,5)||
        !match(m,h+8,2,d,6)||!match(m,h+12,2,d,6)||
        !match(m,h+16,0,d,6)||!match(m,h+20,0,d,6)||
        !match(m,h+24,originalAtk,d,7)||!match(m,h+28,originalSpd,d,8)||
        !match(m,h+32,0,d,6)||!match(m,h+36,0x5544,d,6)||
        !match(m,h+40,0x140,d,6)) return 0;
    return h;
}
struct Settings { U hp=3000, atk=500, spd=300; bool hpOn=false, statsOn=true; };
// One application per battle, not a constant freeze. Invalid snapshots suppress writes.
struct Engine {
    Settings cfg;
    bool armed=false, statsDone=false,hpDone=false, fault=false;
    U good=0, absent=0, hPrev=0, prevCur=0, baseAtk=0,baseSpd=0;
    bool live=false, changed=false;
    Probe probe;
    Snapshot last{};
    U validSamples=0, invalidSamples=0, candidateSamples=0, hpChanges=0;
    bool hasSnapshot=false;
    const char *status="自動反映：停止中";
    void resetBattle() {
        good=absent=hPrev=prevCur=baseAtk=baseSpd=0;
        live=changed=statsDone=hpDone=false;
        probe=Probe(); last=Snapshot(); hasSnapshot=false;
        validSamples=invalidSamples=candidateSamples=hpChanges=0;
    }
    void arm(bool enable) {
        armed=enable; fault=false; resetBattle();
        status=enable?"船バトル待ち":"自動反映：停止中";
    }
    bool guardedWrite(Memory &m,U addr,U old,U value) {
        return m.writable(addr)&&eq(m,addr,old)&&
            (old==value||(m.write(addr,value)&&eq(m,addr,value)));
    }
    void fail() { fault=true; armed=false; status="書き込み失敗：停止しました"; }
    // Call from the menu game callback, not a background thread.
    void tick(Memory &m) {
        if (!armed||fault) return;
        Snapshot s;
        if (!battle(m,s)) {
            ++invalidSamples;
            good=0; hPrev=prevCur=0; live=changed=false;
            // Invalid HP mirrors are not proof of battle exit.
            if (!signature(m)) {
                if (++absent>=45) { resetBattle(); status="船バトル待ち"; }
            } else { absent=0; status="戦闘データ不一致：変更なし"; }
            return;
        }
        absent=0; last=s; hasSnapshot=true; ++validSamples;
        if (!good&&!statsDone&&!hpDone) { baseAtk=s.atk; baseSpd=s.spd; }
        if (good<60) ++good;
        // HP confirmation: same pointer, same record, and a real HP change.
        // On mismatch, lose liveness rather than guess.
        U h=0;
        if (cfg.hpOn&&!hpDone) {
            h=resolve(m,s,baseAtk,baseSpd,&probe);
            if(h) ++candidateSamples;
            if (!h||h!=hPrev) { live=changed=false; hPrev=h; prevCur=s.cur; }
            else if (s.cur!=prevCur) { changed=true; prevCur=s.cur; ++hpChanges; }
            live=h&&changed;
        }
        if (good<12) { status="船バトルを確認中"; return; }
        if (cfg.statsOn&&!statsDone) {
            Snapshot again;
            if (!battle(m,again)||!same(s,again)) return;
            if (!m.writable(ATK)||!m.writable(SPD)) { fail(); return; }
            if (!guardedWrite(m,ATK,s.atk,bits(float(cfg.atk)/100.0f))||
                !guardedWrite(m,SPD,s.spd,bits(float(cfg.spd)/100.0f))) { fail(); return; }
            statsDone=true;
            status="こうげき・はやさ反映済み";
            // Obtain a new snapshot before HP operation.
            return;
        }
        if (cfg.hpOn&&!hpDone) {
            status=h?"HP変動の確認待ち":"HP候補不一致：診断を確認";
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
            hpDone=true; status="HP反映済み（表示更新待ち）";
        }
        if ((!cfg.statsOn||statsDone)&&(!cfg.hpOn||hpDone)) status="反映済み：次の戦闘待ち";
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
    if (engine.armed) { MessageBox("設定前に自動反映を停止してください。")(); return; }
    Keyboard kb(label);
    kb.IsHexadecimal(false);
    U n=v;
    if (kb.Open(n,v)!=0) return;
    if (n==0||n>INT_MAX) { MessageBox("1～2147483647を入力してください。")(); return; }
    v=n;
}
void hp(MenuEntry*) { edit(engine.cfg.hp,"最大HP（10進数）"); }
void atk(MenuEntry*) { edit(engine.cfg.atk,"こうげき（10進数）"); }
void spd(MenuEntry*) { edit(engine.cfg.spd,"はやさ（10進数）"); }
void toggleHp(MenuEntry*) {
    if(engine.armed) { MessageBox("先に自動反映を停止してください。")(); return; }
    engine.cfg.hpOn=!engine.cfg.hpOn;
    MessageBox(engine.cfg.hpOn?"HP変更：ON":"HP変更：OFF")();
}
void toggleStats(MenuEntry*) {
    if(engine.armed) { MessageBox("先に自動反映を停止してください。")(); return; }
    engine.cfg.statsOn=!engine.cfg.statsOn;
    MessageBox(engine.cfg.statsOn?"こうげき・はやさ変更：ON":"こうげき・はやさ変更：OFF")();
}
void report(MenuEntry*) {
    std::string s=engine.status;
    s+="\n最大HP："+std::to_string(engine.cfg.hp)+(engine.cfg.hpOn?" (ON)":" (OFF)");
    s+="\nこうげき："+std::to_string(engine.cfg.atk)+"\nはやさ："+std::to_string(engine.cfg.spd);
    s+=engine.cfg.statsOn?" (ON)":" (OFF)";
    MessageBox box(s); box();
}
static std::string hex8(U n) {
    char buf[12];
    std::snprintf(buf,sizeof(buf),"%08lX",(unsigned long)n);
    return std::string(buf);
}
static const char *reasonName(unsigned n) {
    switch(n) {
        case 1: return "ポインタ読取失敗";
        case 2: return "ポインタ範囲・整列不一致";
        case 3: return "書込可能領域ではない";
        case 4: return "現在HP不一致";
        case 5: return "最大HP不一致";
        case 6: return "構造体の固定値不一致";
        case 7: return "こうげき元値不一致";
        case 8: return "はやさ元値不一致";
        default: return "候補照合OK";
    }
}
void diagnose(MenuEntry*) {
    const ship::Probe &d=engine.probe;
    std::string s="HP診断：読み取り結果";
    if(!engine.hasSnapshot) s+="\n有効な戦闘データなし";
    else if(!engine.cfg.hpOn) s+="\nHP変更がOFFです";
    else if(engine.hpDone) s+="\nHPは反映済み";
    else s+="\n"+std::string(reasonName(d.reason));
    s+="\nP: "+hex8(d.p)+"\nH: "+hex8(d.h);
    s+="\n不一致アドレス: "+hex8(d.addr);
    s+="\n実際: "+(d.readable?hex8(d.actual):std::string("--------"));
    s+="\n期待: "+hex8(d.expected);
    MessageBox box(s); box();
}
void diagnose2(MenuEntry*) {
    std::string s="HP診断：戦闘データ";
    if(!engine.hasSnapshot) s+="\n有効な戦闘データなし";
    else {
        s+="\n最大: "+std::to_string(engine.last.max);
        s+=" / 現在: "+std::to_string(engine.last.cur);
    }
    s+="\n有効回数: "+std::to_string(engine.validSamples);
    s+=" / 無効: "+std::to_string(engine.invalidSamples);
    s+="\n候補一致: "+std::to_string(engine.candidateSamples);
    s+="\nHP変動確認: "+std::to_string(engine.hpChanges);
    s+="\n元攻撃: "+hex8(engine.baseAtk);
    s+="\n元速度: "+hex8(engine.baseSpd);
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
    PluginMenu *m=new PluginMenu("船ステータス変更",0,1,2,"Ship Stats JP - test\n日本版専用・試作版\nセーブのバックアップを推奨します。");
    m->SynchronizeWithFrame(true);
    *m += new MenuEntry("最大HPを設定",nullptr,hp);
    *m += new MenuEntry("こうげきを設定",nullptr,atk);
    *m += new MenuEntry("はやさを設定",nullptr,spd);
    *m += new MenuEntry("HP変更 ON/OFF",nullptr,toggleHp);
    *m += new MenuEntry("こうげき・はやさ ON/OFF",nullptr,toggleStats);
    *m += new MenuEntry("自動反映 ON/OFF",nullptr,arm);
    *m += new MenuEntry("設定・動作状態を確認",nullptr,report);
    *m += new MenuEntry("HP診断1：ポインタ",nullptr,diagnose);
    *m += new MenuEntry("HP診断2：戦闘データ",nullptr,diagnose2);
    runner=new MenuEntry("自動処理（操作不要）",run);
    *m += runner;
    m->Run();
    engine.arm(false);
    delete m;
    runner=nullptr;
    return 0;
}
}
#endif
