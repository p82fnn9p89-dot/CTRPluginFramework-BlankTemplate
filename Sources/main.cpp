// Slime MoriMori 3 JP / 000400000005C300 - experimental, offline only.
// Original plugin code. CTRPF template/toolchain required for 3GX build.
#include <cstdint>
#include <cstring>
#include <cmath>
#include <string>
#include <vector>
#include <climits>
#include <cstdio>
#include <utility>
#include <algorithm>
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
    virtual bool readSpan(U, U*, U) { return false; }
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
// Variant 1 was observed with matching 5000 -> 4928 live HP.
 // Preserve the original variant 2 gate; variant 1 additionally requires
 // the observed backlink to the pointer owner. Never write these fields.
static bool battleVariant(Memory &m,U h,Probe *d) {
    if(eq(m,h+12,2)) return true;
    if(eq(m,h+12,1)) return match(m,h+0x30,PTR-8,d,9);
    return match(m,h+12,2,d,6);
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
        !match(m,h+8,2,d,6)||!battleVariant(m,h,d)||
        !match(m,h+16,0,d,6)||!match(m,h+20,0,d,6)||
        !match(m,h+24,originalAtk,d,7)||!match(m,h+28,originalSpd,d,8)||
        !match(m,h+32,0,d,6)||!match(m,h+36,0x5544,d,6)||
        !match(m,h+40,0x140,d,6)) return 0;
    return h;
}

// Equipment data is also present in the port. These constants identify the
// observed record, NOT the equipment screen. Only a confirmed manual action
// may write it. Never call this from Engine::tick.
constexpr U EQ_HP=0x0817D6BC, EQ_ATK=0x0817D6C0, EQ_SPD=0x0817D6C4;
struct Equip { U hp,atk,spd; };
static bool equipSame(const Equip &a,const Equip &b) {
    return a.hp==b.hp&&a.atk==b.atk&&a.spd==b.spd;
}
static bool equipSignature(Memory &m) {
    return !signature(m) &&
        eq(m,0x0817D6B8,0x1194) && eq(m,0x0817D6C8,0x5544) &&
        eq(m,0x0817D6CC,0x168) && eq(m,0x0817D6D0,0x0816CC3C) &&
        eq(m,0x0817D6D4,0x0817BCB4);
}
static bool equipFloat(U v) {
    float f=number(v);
    return std::isfinite(f)&&f>=0&&double(f)<=1000.0;
}
static bool equipRead(Memory &m,Equip &s) {
    return equipSignature(m) && m.read(EQ_HP,s.hp) &&
        m.read(EQ_ATK,s.atk)&&m.read(EQ_SPD,s.spd) &&
        s.hp<=100000 && equipFloat(s.atk)&&equipFloat(s.spd);
}

// Read-only equipment display resolver. Scan only the observed 64 KiB
// neighborhood on explicit request; require a unique linked pair.
constexpr U DISPLAY_MIN=0x081D0000, DISPLAY_END=0x081E0000;
struct Display { U a,b; Equip raw,shown; };
static bool displayFloat(U v,U &n) {
    double x=double(number(v))*100.0;
    if(!std::isfinite(x)||x<1||x>100000) return false;
    double rounded=std::floor(x+0.5);
    // Only integer-like values verified in the observed game records.
    if(std::fabs(x-rounded)>0.1) return false;
    n=U(rounded);
    return true;
}
static bool displayAt(Memory &m,U b,Display &d) {
    if(b<DISPLAY_MIN+0x40||b>DISPLAY_END-0x34||(b&3)) return false;
    // Record B: observed invariant constants and relative pointers.
    if(!eq(m,b+0x20,0x5544)||!eq(m,b+0x24,0x1564)||
       !eq(m,b+0x10,0x3F800000)||!eq(m,b+0x14,0x3F000000)||
       !eq(m,b+0x28,b-0x40)||!eq(m,b+0x2C,b+0x1594)) return false;
    U p;
    if(!m.read(b+0x30,p)||p<DISPLAY_MIN+0x10||p>DISPLAY_END-0x19C||(p&3)) return false;
    U a=p+0x154;
    if(a==b||!eq(m,a+0xC,0x5544)||!eq(m,a+0x10,0x20)||
       !eq(m,a+0x14,p-0x10)||!eq(m,a+0x18,a+0x3C)||
       !eq(m,a+0x1C,0x00430910)||!eq(m,a+0x20,0x004B7394)||
       !eq(m,a+0x3C,0x5544)||!eq(m,a+0x40,8)||!eq(m,a+0x44,a+0xC)) return false;
    Equip r;
    if(!m.read(b,r.hp)||!m.read(b+4,r.atk)||!m.read(b+8,r.spd)||
       !eq(m,a,r.hp)||!eq(m,a+4,r.atk)||!eq(m,a+8,r.spd)) return false;
    Equip shown{r.hp,0,0};
    if(!r.hp||r.hp>100000||!displayFloat(r.atk,shown.atk)||!displayFloat(r.spd,shown.spd)) return false;
    d={a,b,r,shown};
    return true;
}
static bool displayFind(Memory &m,Display &d) {
    if(!equipSignature(m)) return false;
    unsigned found=0;
    for(U b=DISPLAY_MIN+0x40;b<=DISPLAY_END-0x34;b+=4) {
        Display candidate;
        if(displayAt(m,b,candidate)) {
            if(++found>1) return false;
            d=candidate;
        }
    }
    return found==1;
}
static bool displaySame(Memory &m,const Display &d) {
    Display now;
    return equipSignature(m)&&displayAt(m,d.b,now)&&now.a==d.a&&
        equipSame(now.raw,d.raw)&&equipSame(now.shown,d.shown);
}

// Derive delta from displayed stats, not assumed part bonuses.
// v0.1.6 experimental equipment limits; battle input range is unchanged.
constexpr U EQUIP_MAX_HP=30000, EQUIP_MAX_ATK=5000, EQUIP_MAX_SPD=1000;
static bool equipTarget(const Equip &old,const Equip &screen,const Equip &target,Equip &out) {
    // Conservative experimental limits for this separate persistent record.
    if (!screen.hp||!screen.atk||!screen.spd ||
        screen.hp>100000||screen.atk>100000||screen.spd>100000 ||
        !target.hp||!target.atk||!target.spd ||
        target.hp>EQUIP_MAX_HP||target.atk>EQUIP_MAX_ATK||target.spd>EQUIP_MAX_SPD) return false;
    int64_t hp=int64_t(old.hp)+int64_t(target.hp)-screen.hp;
    double a=double(number(old.atk))+(double(target.atk)-screen.atk)/100.0;
    double b=double(number(old.spd))+(double(target.spd)-screen.spd)/100.0;
    // Small negative rounding error at exactly zero is harmless.
    if (a<0&&a>-0.000001) a=0;
    if (b<0&&b>-0.000001) b=0;
    if (hp<0||hp>100000||!std::isfinite(a)||!std::isfinite(b)||
        a<0||a>1000||b<0||b>1000) return false;
    out={U(hp),bits(float(a)),bits(float(b))};
    return true;
}
// 0=success, 1=refused before write or rolled back, 2=rollback uncertain.
static unsigned equipWrite(Memory &m,const Equip &old,const Equip &next) {
    Equip now;
    if (!equipRead(m,now)||!equipSame(old,now)) return 1;
    const U addr[]={EQ_HP,EQ_ATK,EQ_SPD};
    const U before[]={old.hp,old.atk,old.spd};
    const U after[]={next.hp,next.atk,next.spd};
    for (unsigned i=0;i<3;++i) if(!m.writable(addr[i])) return 1;
    bool attempted[3]={false,false,false};
    unsigned i=0;
    for (;i<3;++i) {
        if (!equipSignature(m)||!m.writable(addr[i])||!eq(m,addr[i],before[i])) break;
        if (before[i]!=after[i]) {
            attempted[i]=true;
            if(!m.write(addr[i],after[i])||!eq(m,addr[i],after[i])) break;
        }
    }
    if(i==3&&equipRead(m,now)&&equipSame(now,next)) return 0;
    // Undo only our own recognized values, do not overwrite unrelated changes.
    bool restored=true;
    for (int j=int(i<3?i:2);j>=0;--j) {
        if(!attempted[j]) continue;
        U v=0;
        if(!equipSignature(m)||!m.read(addr[j],v)) { restored=false; continue; }
        if(v==before[j]) continue;
        if(v!=after[j]||!m.writable(addr[j])||!m.write(addr[j],before[j])||
            !eq(m,addr[j],before[j])) restored=false;
    }
    return restored&&equipRead(m,now)&&equipSame(now,old)?1:2;
}

// Crew roster (port): observed with three independent in-game slot changes.
// These record guards are not a proof of the current screen. Require explicit
// confirmation that the ship member menu is open and never write automatically.
constexpr U CREW_BASE=0x0817E35C;
struct Crew { U id[3]; };
static bool crewSame(const Crew &a,const Crew &b) {
    return a.id[0]==b.id[0]&&a.id[1]==b.id[1]&&a.id[2]==b.id[2];
}
static bool crewRead(Memory &m,Crew &c) {
    if(signature(m)||!eq(m,0x0817E354,0)||!eq(m,0x0817E358,0x64)||
        !eq(m,0x0817E368,0)) return false;
    for(unsigned i=0;i<3;++i)
        if(!m.read(CREW_BASE+4*i,c.id[i])||c.id[i]>0xFF) return false;
    return true;
}
static bool crewInput(U id) { return id>=1&&id<=0xFE; }
// Confirmed offline on the user's 3DS; not a complete game character table.
static bool enemyKnown(U id) {
    return id==0x48||id==0x4C||id==0x54||id==0x55||id==0x56;
}
static bool crewKnown(U id) {
    return id==0x0A||id==0x0D||id==0x33||id==0x35||id==0x36||enemyKnown(id);
}
static bool historicalCandidate(U id) {
    return id==0x49||id==0x01||id==0x18||id==0x1B;
}
static const char *crewName(U id) {
    switch(id) {
        case 0x00: return "00（選択不可）";
        case 0x0A: return "ゴースト";
        case 0x0D: return "ガメゴン";
        case 0x33: return "ミイホン";
        case 0x35: return "ドラお";
        case 0x36: return "スライバ";
        case 0x48: return "敵専用48";
        case 0x4C: return "敵専用4C";
        case 0x54: return "敵専用54";
        case 0x55: return "敵専用55";
        case 0x56: return "敵専用56";
        case 0xFF: return "FF（選択不可）";
        default: return "名前未確認";
    }
}
static bool aliasValid(const std::string &name) {
    if(name.empty()||name.size()>16) return false;
    bool meaningful=false;
    for(unsigned char c:name) {
        if(c<32||c>126) return false;
        if(c!=' ') meaningful=true;
    }
    return meaningful;
}
// Return at most 16 entries per page, including every candidate 01..FE.
static std::vector<U> catalogPage(unsigned page) {
    std::vector<U> ids;
    if(page>=16) return ids;
    U first=U(page)*16;
    for(U id=first;id<first+16;++id)
        if(crewInput(id)) ids.push_back(id);
    return ids;
}
// Read-only name diagnostics. No writer or protection-change API.
struct NameReader {
    virtual bool read(U a,void *out,U size)=0;
    virtual ~NameReader() {}
};
constexpr U NAME_STATIC_MIN=0x003E0000, NAME_STATIC_END=0x004B0000;
constexpr U NAME_RAM_MIN=0x08170000, NAME_RAM_END=0x08230000;
constexpr U NAME_LAYOUT_MIN=0x081F0000, NAME_LAYOUT_END=0x08230000;
constexpr U NAME_STRIDE=0xDC0;
static uint16_t name16(const uint8_t *p) {
    return uint16_t(p[0])|(uint16_t(p[1])<<8);
}
static U name32(const uint8_t *p) {
    return U(name16(p))|(U(name16(p+2))<<16);
}
struct NameKey { U id; unsigned length; uint16_t text[4]; };
static const NameKey nameKeys[]={
    {0x0A,4,{0x30B4,0x30FC,0x30B9,0x30C8}},
    {0x0D,4,{0x30AC,0x30E1,0x30B4,0x30F3}},
    {0x33,4,{0x30DF,0x30A4,0x30DB,0x30F3}},
    {0x35,3,{0x30C9,0x30E9,0x304A,0}},
    {0x36,4,{0x30B9,0x30E9,0x30A4,0x30D0}}
};
static constexpr unsigned NAME_KEYS=sizeof(nameKeys)/sizeof(nameKeys[0]);
static bool nameMatch(const uint8_t *p,const NameKey &key) {
    for(unsigned j=0;j<key.length;++j) if(name16(p+j*2)!=key.text[j]) return false;
    return true;
}

// Native name pointer table validated on the Japanese game, not a save editor.
constexpr U NATIVE_BASE=0x004C1090, NATIVE_LAST=0x5B, NATIVE_DASH=0x004AF328;
constexpr U NATIVE_POOL_MIN=0x00488000, NATIVE_POOL_END=0x004B0000;
static const U nativeIds[]={0x48,0x4C,0x54,0x55,0x56};
struct NativeText { uint16_t chars[9]{}; unsigned length=0; };
static int nativeIndex(U id) {
    for(unsigned i=0;i<5;++i) if(nativeIds[i]==id) return int(i);
    return -1;
}
static U nativeAddress(U id) { return NATIVE_BASE+4*id; }
static bool nativeChar(uint16_t c) {
    return (c>=0x20&&c<=0x7E)||(c>=0x3000&&c<=0x30FF)||
           (c>=0x3400&&c<=0x9FFF)||(c>=0xFF01&&c<=0xFF60);
}
static bool nativeParse(const std::string &s,bool hex,NativeText &out) {
    out=NativeText{};
    if(s.empty()||(hex&&s.size()%4)||s.size()>(hex?32:8)) return false;
    unsigned step=hex?4:1;
    for(unsigned i=0;i<s.size();i+=step) {
        unsigned v=0;
        if(hex) {
            for(unsigned j=0;j<4;++j) {
                char c=s[i+j]; unsigned d;
                if(c>='0'&&c<='9') d=c-'0';
                else if(c>='A'&&c<='F') d=c-'A'+10;
                else if(c>='a'&&c<='f') d=c-'a'+10;
                else return false;
                v=v*16+d;
            }
        } else v=static_cast<unsigned char>(s[i]);
        if(!nativeChar(uint16_t(v))||(!hex&&v>0x7E)) return false;
        out.chars[out.length++]=uint16_t(v);
    }
    bool visible=false;
    for(unsigned i=0;i<out.length;++i) if(out.chars[i]!=0x20&&out.chars[i]!=0x3000) visible=true;
    return visible;
}
static void nativeUtf8Append(std::string &s,uint16_t c) {
    if(c<0x80) s+=char(c);
    else if(c<0x800) { s+=char(0xC0|(c>>6)); s+=char(0x80|(c&63)); }
    else { s+=char(0xE0|(c>>12)); s+=char(0x80|((c>>6)&63)); s+=char(0x80|(c&63)); }
}
static std::string nativeUtf8(const NativeText &t) {
    std::string out;
    for(unsigned i=0;i<t.length&&i<8;++i) nativeUtf8Append(out,t.chars[i]);
    return out;
}
struct NativeIO : NameReader {
    virtual unsigned writePointer(U a,U expected,U value)=0;
};
static bool nativeWord(NameReader &r,U a,U &out) {
    uint8_t b[4];
    if(!r.read(a,b,4)) return false;
    out=name32(b); return true;
}
static bool nativePoolText(NameReader &r,U p,std::string &out) {
    out.clear();
    if((p&1)||p<NATIVE_POOL_MIN||p>=NATIVE_POOL_END) return false;
    for(unsigned i=0;i<=16;++i) {
        uint8_t b[2];
        if(uint64_t(p)+2*i+2>NATIVE_POOL_END||!r.read(p+2*i,b,2)) return false;
        uint16_t c=name16(b);
        if(!c) return !out.empty();
        if(i==16||!nativeChar(c)) return false;
        nativeUtf8Append(out,c);
    }
    return false;
}
static bool nativeGuard(NameReader &r) {
    const U ids[]={8,9,0xA,0xB,0xC,0xD,0xE,0xF};
    const U ptr[]={0x0048832A,0x00488358,0x00488968,0x00488BA0,0x00488496,0x00488AE8,0x00488710,0x00488BAA};
    for(unsigned i=0;i<8;++i) {
        U v; if(!nativeWord(r,nativeAddress(ids[i]),v)||v!=ptr[i]) return false;
    }
    U dash; std::string ghost,gamagon;
    return nativeWord(r,NATIVE_DASH,dash)&&dash==0x2D&&
        nativePoolText(r,ptr[2],ghost)&&ghost=="ゴースト"&&
        nativePoolText(r,ptr[5],gamagon)&&gamagon=="ガメゴン";
}
struct NativeJournal {
    U active[5]{};
    bool fault=false;
    unsigned set(NativeIO &r,U id,U target) {
        int i=nativeIndex(id); U old;
        if(fault||i<0||active[i]||!target||(target&1)||target==NATIVE_DASH||
           !nativeGuard(r)||!nativeWord(r,nativeAddress(id),old)||old!=NATIVE_DASH) return 1;
        unsigned rc=r.writePointer(nativeAddress(id),old,target);
        if(rc==0) active[i]=target;
        if(rc==2) { active[i]=target; fault=true; }
        return rc;
    }
    unsigned restore(NativeIO &r,U id) {
        int i=nativeIndex(id); U old;
        if(fault||i<0||!active[i]||!nativeGuard(r)||
           !nativeWord(r,nativeAddress(id),old)||old!=active[i]) return 1;
        unsigned rc=r.writePointer(nativeAddress(id),old,NATIVE_DASH);
        if(rc==0) active[i]=0;
        if(rc==2) fault=true;
        return rc;
    }
};


// Portable profile: only IDs and UTF-16 units, never saved RAM pointers.
struct NativeProfile { U generation=0; NativeText names[5]; };
constexpr unsigned PROFILE_SIZE=116;
static void put32(uint8_t *p,U v) { for(unsigned i=0;i<4;++i) p[i]=uint8_t(v>>(i*8)); }
static U profileCRC(const uint8_t *p,unsigned n) {
    U v=0xFFFFFFFF;
    for(unsigned i=0;i<n;++i) { v^=p[i]; for(unsigned j=0;j<8;++j) v=(v>>1)^((v&1)?0xEDB88320:0); }
    return ~v;
}
static bool profileNameValid(const NativeText &t) {
    if(t.length>8) return false;
    bool visible=false;
    for(unsigned j=0;j<9;++j) {
        uint16_t c=t.chars[j];
        if(j<t.length) { if(!nativeChar(c)) return false; if(c!=0x20&&c!=0x3000) visible=true; }
        else if(c) return false;
    }
    return !t.length||visible;
}
static bool profileEncode(const NativeProfile &p,uint8_t *b) {
    if(!p.generation) return false;
    std::memset(b,0,PROFILE_SIZE);
    std::memcpy(b,"SM3NJP01",8); put32(b+8,p.generation);
    for(unsigned i=0;i<5;++i) {
        const NativeText &t=p.names[i]; if(!profileNameValid(t)) return false;
        unsigned off=12+i*20; b[off]=uint8_t(nativeIds[i]); b[off+1]=uint8_t(t.length);
        for(unsigned j=0;j<9;++j) { b[off+2+j*2]=uint8_t(t.chars[j]); b[off+3+j*2]=uint8_t(t.chars[j]>>8); }
    }
    put32(b+112,profileCRC(b,112)); return true;
}
static bool profileDecode(const uint8_t *b,NativeProfile &out) {
    if(std::memcmp(b,"SM3NJP01",8)||name32(b+112)!=profileCRC(b,112)) return false;
    NativeProfile p; p.generation=name32(b+8); if(!p.generation) return false;
    for(unsigned i=0;i<5;++i) {
        unsigned off=12+i*20; if(b[off]!=nativeIds[i]) return false;
        p.names[i].length=b[off+1];
        for(unsigned j=0;j<9;++j) p.names[i].chars[j]=name16(b+off+2+j*2);
        if(!profileNameValid(p.names[i])) return false;
    }
    out=p; return true;
}
struct AbilityRecord { U a,word[7]; };
static std::vector<AbilityRecord> abilityCandidates(NameReader &r,U id,U expected) {
    std::vector<AbilityRecord> result;
    // Observed 0x1C-byte candidate records near 003F6480 / 003F6B64.
    // No assertion that these fields are tactics or skills.
    for(U a=0x003F6000;a+28<=0x003F8000;a+=4) {
        uint8_t b[28]; if(!r.read(a,b,4)||name32(b)!=id||!r.read(a,b,28)) continue;
        if(name32(b+4)!=expected) continue;
        U ref=name32(b+8);
        if(ref<0x00450000||ref>=0x004B0000) continue;
        if(result.size()>=24) break;
        AbilityRecord rec{}; rec.a=a;
        for(unsigned i=0;i<7;++i) rec.word[i]=name32(b+i*4);
        result.push_back(rec);
    }
    return result;
}


// Battle tactics A-B-A-B differential. Reads only checked pages and compares bytes,
// including unaligned flags. No assumptions about index or bit-field encoding.
struct TacticRange { U start,end; const char *label; };
static const TacticRange tacticRanges[]={
    {0x08170000,0x08230000,"帯域1：0817～0822（768KB）"},
    {0x08170000,0x081B0000,"帯域1a：0817～081A"},
    {0x081B0000,0x081F0000,"帯域1b：081B～081E"},
    {0x081F0000,0x08230000,"帯域1c：081F～0822"},
    {0x08100000,0x08170000,"帯域2：0810～0816"},
    {0x08400000,0x08480000,"帯域3a：0840～0847"},
    {0x08480000,0x08500000,"帯域3b：0848～084F"},
    {0x08500000,0x08580000,"帯域3c：0850～0857"},
    {0x08580000,0x08600000,"帯域3d：0858～085F"}
};
static constexpr unsigned TACTIC_RANGES=sizeof(tacticRanges)/sizeof(tacticRanges[0]);
static bool tacticReadAllowed(U a,U size) {
    if(!size) return false;
    uint64_t end=uint64_t(a)+size;
    for(const auto &r:tacticRanges) if(a>=r.start&&end<=r.end) return true;
    return false;
}
struct TacticCandidate { U addr; uint8_t a,b; };
constexpr unsigned TACTIC_CAP=32768;
struct TacticDiff {
    unsigned phase=0, unread=0, overflow=0, controls=0;
    U start=0,end=0;
    std::vector<uint8_t> baseline,valid;
    std::vector<TacticCandidate> hits;
    void reset() {
        phase=unread=overflow=controls=0; start=end=0;
        std::vector<uint8_t>().swap(baseline); std::vector<uint8_t>().swap(valid);
        std::vector<TacticCandidate>().swap(hits);
    }
    bool capture(NameReader &r,unsigned range) {
        reset(); if(range>=TACTIC_RANGES) return false;
        start=tacticRanges[range].start; end=tacticRanges[range].end;
        baseline.resize(end-start); valid.resize((end-start)/4096);
        unsigned good=0;
        for(U off=0;off<end-start;off+=4096) {
            bool ok=r.read(start+off,baseline.data()+off,4096);
            valid[off/4096]=ok; if(ok) ++good; else ++unread;
        }
        if(!good) {reset();return false;}
        phase=1; return true;
    }
    bool compare(NameReader &r) {
        if(!phase||phase==UINT_MAX) return false;
        unread=0;
        uint8_t page[4096];
        if(phase==1) {
            hits.reserve(TACTIC_CAP); overflow=0;
            for(U off=0;off<end-start;off+=4096) {
                if(!valid[off/4096]||!r.read(start+off,page,4096)) {++unread;continue;}
                for(unsigned i=0;i<4096;++i) if(baseline[off+i]!=page[i]) {
                    if(hits.size()<TACTIC_CAP) hits.push_back({start+off+i,baseline[off+i],page[i]});
                    else ++overflow;
                }
            }
            std::vector<uint8_t>().swap(baseline); std::vector<uint8_t>().swap(valid);
            if(overflow) { hits.clear(); phase=0; return false; }
        } else {
            filter(r,(phase%2)==0); // even phase currently B, next is A
        }
        ++phase; return true;
    }
    void filter(NameReader &r,bool expectA) {
        uint8_t page[4096];
        U prev=0; bool good=false; size_t kept=0;
        unread=0;
        for(const auto &c:hits) {
            U p=c.addr&~U(0xFFF);
            if(p!=prev) {prev=p;good=r.read(p,page,4096);if(!good)++unread;}
            if(good&&page[c.addr-p]==(expectA?c.a:c.b)) hits[kept++]=c;
        }
        hits.resize(kept);
    }
    bool control(NameReader &r) {
        if(phase<2) return false;
        filter(r,(phase%2)==1); // same tactic as recorded, no switch
        ++controls; return true;
    }
    bool currentA() const { return (phase%2)==1; }

};


// Read-only text reference diagnostics within explicitly bounded game regions.
// Each page is permission-checked by the reader before it is copied.
struct TextRange { U start,end; };
static const TextRange tacticTextRanges[]={
    {0x003E0000,0x004D0000}, {0x08100000,0x08230000}, {0x08400000,0x08600000}
};
static bool tacticTextAllowed(U a,U size) {
    if(!size) return false;
    uint64_t end=uint64_t(a)+size;
    for(const auto &r:tacticTextRanges) if(a>=r.start&&end<=r.end) return true;
    return false;
}
struct TacticTextKey { const char *label; const char16_t *text; unsigned count; };
static const TacticTextKey tacticTextKeys[]={
    {"A_PREFIX",u"やまなりに",5}, {"A_TAIL",u"ぶっぱなせ",5},
    {"B_PREFIX",u"テキせんに",5}, {"B_TAIL",u"ダメージ",4}
};
constexpr unsigned TACTIC_TEXT_KEYS=4, TACTIC_TEXT_CAP=128, TACTIC_REF_CAP=512;
struct TacticTextHit { U addr; unsigned key,units; bool phrase,exclamation,zero; };
struct TacticTextRef { U addr,target; };
struct TacticTextResults {
    std::vector<TacticTextHit> hits;
    std::vector<TacticTextRef> refs;
    unsigned match[4]{},saved[4]{},full[2]{},readPages=0,unreadPages=0,refRead=0,refUnread=0,refTotal=0;
};
static bool tacticTextMatch(const uint8_t *b,unsigned available,const TacticTextKey &key) {
    if(available<key.count*2) return false;
    for(unsigned i=0;i<key.count;++i) if(name16(b+i*2)!=uint16_t(key.text[i])) return false;
    return true;
}
static TacticTextHit tacticTextHit(U a,unsigned k,const uint8_t *b,unsigned available) {
    unsigned units=tacticTextKeys[k].count;
    bool phrase=false,exclamation=false;
    if(k==0||k==2) {
        unsigned pos=units;
        while(pos<units+3&&2*pos+2<=available) {
            uint16_t c=name16(b+2*pos);
            if(c!=0x20&&c!=0x3000) break;
            ++pos;
        }
        if(2*pos<=available&&tacticTextMatch(b+2*pos,available-2*pos,tacticTextKeys[k+1])) {
            units=pos+tacticTextKeys[k+1].count;
            phrase=true;
        }
    }
    if(2*units+2<=available) {
        uint16_t c=name16(b+2*units);
        if(c==0x21||c==0xFF01) {exclamation=true;++units;}
    }
    bool zero=2*units+2<=available&&name16(b+2*units)==0;
    return {a,k,units,phrase,exclamation,zero};
}
static void tacticTextScan(NameReader &r,TacticTextResults &out,bool runtime) {
    out=TacticTextResults{};
    std::vector<uint8_t> bytes(4096+64);
    unsigned count=runtime?3:1;
    for(unsigned ri=0;ri<count;++ri) {
        auto range=tacticTextRanges[ri];
        for(U a=range.start;a<range.end;a+=4096) {
            if(!r.read(a,bytes.data(),4096)) {++out.unreadPages;continue;}
            ++out.readPages; unsigned available=4096;
            if(a+4096<range.end&&r.read(a+4096,bytes.data()+4096,64)) available+=64;
            for(unsigned i=0;i<4096;i+=2) {
                uint16_t first=name16(bytes.data()+i);
                for(unsigned k=0;k<TACTIC_TEXT_KEYS;++k) {
                    if(first!=uint16_t(tacticTextKeys[k].text[0])||
                       !tacticTextMatch(bytes.data()+i,available-i,tacticTextKeys[k])) continue;
                    ++out.match[k];
                    auto hit=tacticTextHit(a+i,k,bytes.data()+i,available-i);
                    if(hit.phrase) ++out.full[k/2];
                    if(out.saved[k]<TACTIC_TEXT_CAP) {
                        out.hits.push_back(hit);++out.saved[k];
                    } else if(hit.phrase) {
                        // Prefer a complete phrase over an earlier partial match.
                        for(auto &old:out.hits) if(old.key==k&&!old.phrase) {old=hit;break;}
                    }
                }
            }
        }
    }
    std::sort(out.hits.begin(),out.hits.end(),[](const TacticTextHit &a,const TacticTextHit &b){return a.addr<b.addr;});
    std::vector<U> targets;
    // Leading text is a more useful pointer target than a common suffix.
    // If a leading string is missing, keep suffixes as fallback for that tactic.
    for(const auto &h:out.hits)
        if(h.key%2==0||!out.match[h.key-1]) targets.push_back(h.addr);
    if(targets.empty()) return;
    std::sort(targets.begin(),targets.end());
    targets.erase(std::unique(targets.begin(),targets.end()),targets.end());
    std::vector<unsigned> perTarget(targets.size(),0);
    for(unsigned ri=0;ri<count;++ri) {
        auto range=tacticTextRanges[ri];
        for(U a=range.start;a<range.end;a+=4096) {
            if(!r.read(a,bytes.data(),4096)) {++out.refUnread;continue;}
            ++out.refRead;
            for(unsigned i=0;i<4096;i+=4) {
                U v=name32(bytes.data()+i);
                if(v<targets.front()||v>targets.back())continue;
                auto it=std::lower_bound(targets.begin(),targets.end(),v);
                if(it==targets.end()||*it!=v) continue;
                ++out.refTotal;
                size_t idx=it-targets.begin();
                if(perTarget[idx]<16&&out.refs.size()<TACTIC_REF_CAP) {
                    out.refs.push_back({a+i,v});++perTarget[idx];
                }
            }
        }
    }
}

// v0.2.6: static text pointer neighborhood + character record cross-reference.
// All addresses are observations in this game revision. Relative indices are
// diagnostic offsets, not confirmed tactic numbers.
constexpr U TABLE_FIRST=0x004C2F00,TABLE_END=0x004C3500;
constexpr U TABLE_A=0x004C3178,TABLE_B=0x004C3164;
constexpr U TEXT_A=0x0048E10E,TEXT_B=0x0048FB5A;
struct TableRow { U slot,value; bool readable=false,textOK=false; std::string text; };
struct TableRecord { U address; unsigned layout; std::vector<U> words; std::string name,detail; std::vector<U> nameIds; };
struct TableReference { U address,target; bool toSlot; };
struct TableReport {
    std::vector<TableRow> rows;
    std::vector<TableRecord> records;
    std::vector<TableReference> refs;
    unsigned unread=0,refRead=0,refUnread=0,refTotal=0,runStart=0,runEnd=0;
    unsigned layoutA=0,layoutB=0;
    bool anchors=false;
};
static bool tableText(NameReader &r,U a,std::string &out) {
    out.clear();
    if((a&1)||a<0x00450000||a>=0x004B2000)return false;
    for(unsigned i=0;i<=64;++i) {
        uint8_t b[2];
        if(a+2*i+2>0x004B2000||!r.read(a+2*i,b,2))return false;
        uint16_t c=name16(b);
        if(!c)return !out.empty();
        if(i==64||!nativeChar(c))return false;
        nativeUtf8Append(out,c);
    }
    return false;
}
static bool tableAnchors(NameReader &r) {
    U a,b;std::string x,y;
    return nativeWord(r,TABLE_A,a)&&a==TEXT_A&&nativeWord(r,TABLE_B,b)&&b==TEXT_B&&
        tableText(r,a,x)&&tableText(r,b,y)&&
        x=="やまなりに　ぶっぱなせ！"&&y=="テキせんに　ダメージ！";
}
static void tableCollectRecords(NameReader &r,TableReport &d) {
    U names[NATIVE_LAST+1]{};
    for(U id=1;id<=NATIVE_LAST;++id) {
        if(!nativeWord(r,nativeAddress(id),names[id]))++d.unread;
        if(nativeIndex(id)>=0)names[id]=NATIVE_DASH; // use original pointer
    }
    // 28-byte records from screenshots; gap 46 -> 59 is allowed.
    // 36-byte records use a different first ID; map by name pointer only.
    struct Layout { U begin,end,anchor; unsigned words; U anchorId,anchorName; };
    const Layout ls[]={
        {0x003F6314,0x003F7000,0x003F6480,7,0x0D,0x00488AE8},
        {0x004096B4,0x0040A000,0x004098F4,9,0x10,0x00488AE8}
    };
    for(unsigned k=0;k<2;++k) {
        const auto &l=ls[k]; U id,n;
        if(!nativeWord(r,l.anchor,id)||!nativeWord(r,l.anchor+4,n)||
           id!=l.anchorId||n!=l.anchorName)continue;
        for(U p=l.begin;p+4*l.words<=l.end;p+=4*l.words) {
            uint8_t b[36];
            if(!r.read(p,b,l.words*4)){++d.unread;continue;}
            U first=name32(b),np=name32(b+4),dp=name32(b+8);
            if(!first||first>0x1000||np<0x00480000||np>=0x004B0000||
                dp<0x00450000||dp>=0x004B8000||(np&1)||(dp&1))continue;
            TableRecord rec;rec.address=p;rec.layout=l.words;
            if(!tableText(r,np,rec.name))continue;
            if(!tableText(r,dp,rec.detail))rec.detail="(not decoded)";
            for(unsigned i=0;i<l.words;++i)rec.words.push_back(name32(b+4*i));
            // The placeholder may correspond to many IDs. Do not assign a
            // character from "-" alone. ID first word remains visible.
            if(np!=NATIVE_DASH)for(U j=1;j<=NATIVE_LAST;++j)if(names[j]==np)rec.nameIds.push_back(j);
            if(k==0)++d.layoutA;else ++d.layoutB;
            d.records.push_back(rec);
        }
    }
}
static void tableCollect(NameReader &r,TableReport &d,bool runtime) {
    d=TableReport{};
    d.anchors=tableAnchors(r);
    if(!d.anchors)return;
    for(U p=TABLE_FIRST;p<TABLE_END;p+=4) {
        TableRow row;row.slot=p;row.value=0;
        row.readable=nativeWord(r,p,row.value);
        if(!row.readable)++d.unread;
        row.textOK=row.readable&&tableText(r,row.value,row.text);
        if(!row.textOK)row.text.clear();
        d.rows.push_back(row);
    }
    unsigned a=(TABLE_A-TABLE_FIRST)/4,b=(TABLE_B-TABLE_FIRST)/4;
    unsigned lo=b,hi=a+1;
    bool contiguous=true;
    for(unsigned i=b;i<=a;++i)if(!d.rows[i].textOK)contiguous=false;
    if(contiguous) {
        while(lo&&d.rows[lo-1].textOK)--lo;
        while(hi<d.rows.size()&&d.rows[hi].textOK)++hi;
        d.runStart=d.rows[lo].slot;d.runEnd=TABLE_FIRST+4*hi;
    }
    tableCollectRecords(r,d);
    // Exact pointers to either anchor string or the slots of decoded rows.
    // Only search the already-tested v0.2.5 mapped ranges.
    std::vector<U> targets;
    for(const auto &row:d.rows)if(row.textOK)targets.push_back(row.slot);
    targets.push_back(TEXT_A);targets.push_back(TEXT_B);
    std::sort(targets.begin(),targets.end());
    std::vector<unsigned> per(targets.size(),0);
    std::vector<uint8_t> page(4096);
    for(unsigned j=0;j<(runtime?3u:1u);++j) {
        auto range=tacticTextRanges[j];
        for(U p=range.start;p<range.end;p+=4096) {
            if(!r.read(p,page.data(),4096)){++d.refUnread;continue;}
            ++d.refRead;
            for(unsigned i=0;i<4096;i+=4) {
                U addr=p+i,v=name32(page.data()+i);
                if(addr>=TABLE_FIRST&&addr<TABLE_END)continue;
                if(v<targets.front()||v>targets.back())continue;
                auto it=std::lower_bound(targets.begin(),targets.end(),v);
                if(it==targets.end()||*it!=v)continue;
                ++d.refTotal;
                unsigned q=unsigned(it-targets.begin());
                if(per[q]<16&&d.refs.size()<512) {
                    d.refs.push_back({addr,v,v!=TEXT_A&&v!=TEXT_B});++per[q];
                }
            }
        }
    }
}

// v0.2.7: intersect the six observed commands, not transient UI flags.
// ID assignments from the screen: 0A Ghost, 0D Gamagon, 36 Slaiva.
// Numeric values are relative to the "なし" slot, NOT confirmed game indices.
static const U pairIds[3]={0x0A,0x0D,0x36};
static const U pairNames[3]={0x00488968,0x00488AE8,0x004889AE};
static const U pairIndex[3][2]={{5,14},{12,7},{9,8}};
static const U pairSlots[3][2]={{0x004C315C,0x004C3180},{0x004C3178,0x004C3164},{0x004C316C,0x004C3168}};
static const U pairTexts[3][2]={{0x0048F4BA,0x0048DC30},{0x0048E10E,0x0048FB5A},{0x0048E0DC,0x0048DFC2}};
enum PairKind { PAIR_INDEX,PAIR_OFFSET,PAIR_SLOT,PAIR_TEXT };
struct PairEncoding { unsigned kind,width,gap; int bias; };
struct PairHit {
    U addr[3],anchor[3],values[3][2];
    PairEncoding enc; unsigned stride,score;
    int anchorDelta;
};
struct PairResults {
    std::vector<PairHit> hits;
    unsigned read=0,unread=0,indexed=0,keyed=0,dropped=0,anchorDropped=0;
    bool guards=false;
};
struct PairBuffer {
    U start=0,end=0;
    std::vector<uint8_t> bytes,valid;
    void capture(NameReader &r,const TextRange &rg,PairResults &out) {
        start=rg.start;end=rg.end;
        bytes.assign(end-start,0);valid.assign((end-start)/4096,0);
        for(U p=0;p<end-start;p+=4096) {
            if(r.read(start+p,bytes.data()+p,4096)){valid[p/4096]=1;++out.read;}
            else ++out.unread;
        }
    }
    bool get(U addr,unsigned w,U &v) const {
        if(addr<start||uint64_t(addr)+w>end||(w!=1&&w!=2&&w!=4)||(addr%w))return false;
        U p=addr-start;
        if(!valid[p/4096]||!valid[(p+w-1)/4096])return false;
        v=bytes[p];
        if(w>=2)v|=U(bytes[p+1])<<8;
        if(w==4)v|=(U(bytes[p+2])<<16)|(U(bytes[p+3])<<24);
        return true;
    }
};
static bool pairExpected(const PairEncoding &e,unsigned k,U &a,U &b) {
    if(e.kind==PAIR_SLOT){a=pairSlots[k][0];b=pairSlots[k][1];return true;}
    if(e.kind==PAIR_TEXT){a=pairTexts[k][0];b=pairTexts[k][1];return true;}
    int scale=e.kind==PAIR_OFFSET?4:1;
    int x=int(pairIndex[k][0])*scale+e.bias,y=int(pairIndex[k][1])*scale+e.bias;
    // Wide values up to 16 bits are permitted so a global message index can
    // also be found. Upper bytes of 32-bit values must be zero.
    int max=e.width==1?255:65535;
    if(x<0||y<0||x>max||y>max)return false;
    a=U(x);b=U(y);return true;
}
static bool pairAt(const PairBuffer &b,U p,const PairEncoding &e,unsigned k,U &x,U &y) {
    U a,c;
    return pairExpected(e,k,a,c)&&b.get(p,e.width,x)&&b.get(p+e.gap,e.width,y)&&
        ((x==a&&y==c)||(x==c&&y==a));
}
static bool pairDecode(U x,U y,unsigned w,unsigned gap,unsigned kind,PairEncoding &out) {
    out={kind,w,gap,0};
    if(kind==PAIR_SLOT||kind==PAIR_TEXT) {
        if(w!=4)return false;
    } else {
        U lo=std::min(x,y),hi=std::max(x,y);
        unsigned scale=kind==PAIR_OFFSET?4:1;
        if(hi>65535||hi-lo!=9*scale||lo%scale)return false;
        out.bias=int(lo)-5*int(scale);
    }
    U a,b;
    return pairExpected(out,0,a,b)&&((x==a&&y==b)||(x==b&&y==a));
}
static unsigned pairScore(const PairBuffer &b,PairHit &h) {
    unsigned score=(h.enc.kind>=PAIR_SLOT?30:0)+(h.enc.bias==0?8:0);
    if(h.anchor[0])score+=25;
    // Identical relative position of explicit IDs or name pointers across all
    // three records is additional evidence, not proof.
    for(int delta=-32;delta<=32;++delta) {
        unsigned idMatches=0,nameMatches=0;
        for(unsigned k=0;k<3;++k) {
            U v;U p=U(int64_t(h.addr[k])+delta);
            if(b.get(p,4,v)&&v==pairIds[k])++idMatches;
            if(b.get(p,4,v)&&v==pairNames[k])++nameMatches;
        }
        if(idMatches==3)score+=20;
        if(nameMatches==3)score+=20;
    }
    return score;
}
static void pairSaveHit(const PairBuffer &b,PairResults &d,PairHit h) {
    h.score=pairScore(b,h);
    if(h.stride)++d.indexed;else ++d.keyed;
    // Preserve best 256 by confidence; no assertion that a candidate is valid.
    if(d.hits.size()<256){d.hits.push_back(h);return;}
    ++d.dropped;
    auto it=std::min_element(d.hits.begin(),d.hits.end(),[](const PairHit&a,const PairHit&b){return a.score<b.score;});
    if(h.score>it->score)*it=h;
}
static void pairCheckStride(const PairBuffer &b,PairResults &d,U p,const PairEncoding &e,U x,U y) {
    for(unsigned stride=e.gap+e.width;stride<=128;stride+=e.width) {
        U g=p+3*stride,s=p+44*stride;
        U gx,gy,sx,sy;
        if(!pairAt(b,g,e,1,gx,gy)||!pairAt(b,s,e,2,sx,sy))continue;
        PairHit h{};h.addr[0]=p;h.addr[1]=g;h.addr[2]=s;
        h.values[0][0]=x;h.values[0][1]=y;h.values[1][0]=gx;h.values[1][1]=gy;h.values[2][0]=sx;h.values[2][1]=sy;
        h.enc=e;h.stride=stride;pairSaveHit(b,d,h);
    }
}
static void pairIndexed(const PairBuffer &b,PairResults &d) {
    // Use the three known ID distances; scan aligned 8/16/32 bit fields,
    // first pair separation 1..16 bytes, stride 2..128 bytes.
    for(unsigned w=1;w<=4;w*=2)for(U p=b.start;p+w<=b.end;p+=w) {
        U x;
        if(!b.get(p,w,x))continue;
        bool num=x<=65535;
        bool ptr=w==4&&(x==pairSlots[0][0]||x==pairSlots[0][1]||x==pairTexts[0][0]||x==pairTexts[0][1]);
        if(!num&&!ptr)continue;
        for(unsigned gap=w;gap<=16;gap+=w) {
            U y;if(!b.get(p+gap,w,y))continue;
            if(num) {
                U dif=x>y?x-y:y-x;
                unsigned kind=dif==9?PAIR_INDEX:(dif==36?PAIR_OFFSET:99);
                PairEncoding e;
                if(kind!=99&&pairDecode(x,y,w,gap,kind,e))pairCheckStride(b,d,p,e,x,y);
            }
            if(ptr)for(unsigned kind=PAIR_SLOT;kind<=PAIR_TEXT;++kind) {
                PairEncoding e;
                if(pairDecode(x,y,w,gap,kind,e))pairCheckStride(b,d,p,e,x,y);
            }
        }
    }
}
static void pairKeyed(const PairBuffer &b,PairResults &d) {
    // Name pointers can anchor records whose physical order is not ID order.
    std::vector<U> anchor[3];
    for(U p=b.start;p+4<=b.end;p+=4) {
        U v;if(!b.get(p,4,v))continue;
        for(unsigned k=0;k<3;++k)if(v==pairNames[k]) {
            if(anchor[k].size()<96)anchor[k].push_back(p);else ++d.anchorDropped;
        }
    }
    if(anchor[0].empty()||anchor[1].empty()||anchor[2].empty())return;
    for(U a:anchor[0])for(int delta=-64;delta<=64;++delta) {
        U p=U(int64_t(a)+delta);
        for(unsigned w=1;w<=4;w*=2) {
            U x;if(!b.get(p,w,x))continue;
            for(unsigned gap=w;gap<=16;gap+=w) {
                U y;if(!b.get(p+gap,w,y))continue;
                for(unsigned kind=0;kind<4;++kind) {
                    PairEncoding e;if(!pairDecode(x,y,w,gap,kind,e))continue;
                    // Pair each independently ordered character by exact name
                    // pointer and the same field offset from that pointer.
                    for(U ga:anchor[1]) {
                        U g=U(int64_t(ga)+delta),gx,gy;
                        if(!pairAt(b,g,e,1,gx,gy))continue;
                        for(U sa:anchor[2]) {
                            U s=U(int64_t(sa)+delta),sx,sy;
                            if(!pairAt(b,s,e,2,sx,sy)||p==g||p==s||g==s)continue;
                            PairHit h{};h.addr[0]=p;h.addr[1]=g;h.addr[2]=s;
                            h.anchor[0]=a;h.anchor[1]=ga;h.anchor[2]=sa;h.anchorDelta=delta;
                            h.values[0][0]=x;h.values[0][1]=y;h.values[1][0]=gx;h.values[1][1]=gy;h.values[2][0]=sx;h.values[2][1]=sy;
                            h.enc=e;pairSaveHit(b,d,h);
                        }
                    }
                }
            }
        }
    }
}
static void pairCollect(NameReader &r,PairResults &d,bool runtime) {
    d=PairResults{};
    d.guards=tableAnchors(r);
    if(!d.guards)return;
    for(unsigned k=0;k<3;++k)for(unsigned j=0;j<2;++j) {
        U v;if(!nativeWord(r,pairSlots[k][j],v)||v!=pairTexts[k][j]){d.guards=false;return;}
    }
    for(unsigned i=0;i<(runtime?3u:1u);++i) {
        PairBuffer b;b.capture(r,tacticTextRanges[i],d);
        pairIndexed(b,d);pairKeyed(b,d);
    }
    std::stable_sort(d.hits.begin(),d.hits.end(),[](const PairHit &a,const PairHit &b){return a.score>b.score;});
}

// v0.2.8: bounded read-only ARM/Thumb reference candidates.
// No code is executed, patched, hooked, or exported wholesale.
constexpr U CODE_MIN=0x00100000,CODE_END=0x004D0000;
struct CodePages: NameReader {
    virtual bool page(U address,uint8_t *out,bool &executable)=0;
};
static bool codeAllowed(U a,U size) {
    return size&&a>=CODE_MIN&&uint64_t(a)+size<=CODE_END;
}
// v0.9.2: instruction-pattern candidates only, not identified functions.
static int cameraStoreOffset(U w) {
    if((w>>28)==15)return -1;
    if((w&0x0FF00000)==0x05800000)return int(w&0xFFF); // STR
    if((w&0x0FB00F00)==0x0D800A00)return int((w&0xFF)*4); // VSTR single
    return -1;
}
static bool cameraAdd(U w,U off) {
    return (w>>28)!=15&&(w&0x0FF00FFF)==(0x02800000|off);
}
static bool cameraLoad(U w,U off) {
    return (w>>28)!=15&&(w&0x0FF00FFF)==(0x05900000|off);
}
static bool cameraBranchLink(U w){
    return (w>>28)!=15&&(w&0x0F000000)==0x0B000000;
}
static bool cameraMultiStore(U w,U reg){
    if((w>>28)==15||((w>>16)&15)!=reg)return false;
    if((w&0x0FD00000)==0x08800000){
        U list=w&0xFFFF;unsigned n=0;
        while(list){list&=list-1;++n;}
        return n>=3;
    }
    return (w&0x0F900F00)==0x0C800A00&&(w&0xFF)>=3;
}
// Classify within one readable code page; no reads outside the input buffer.
static U cameraWriterPattern(const U *p,unsigned count,unsigned i) {
    const U w=p[i],base=(w>>16)&15,dst=(w>>12)&15;
    const unsigned end=std::min(count,i+13);
    U flags=0;
    int off=cameraStoreOffset(w);
    if(base<13&&(off==0x2C||off==0x30||off==0x34)){
        U mask=0;
        for(unsigned j=i>12?i-12:0;j<end;++j){
            const U q=p[j];if(((q>>16)&15)!=base)continue;
            int o=cameraStoreOffset(q);
            if(o>=0x2C&&o<=0x40&&!(o&3))mask|=1u<<((o-0x2C)/4);
        }
        if((mask&7)==7)flags|=1;
        if((mask&7)==7&&(mask&0x38)==0x38)flags|=2;
    }
    if(base<13&&dst<13&&cameraAdd(w,0x2C)){
        for(unsigned j=i+1;j<std::min(count,i+7);++j){
            if(cameraMultiStore(p[j],dst)||cameraBranchLink(p[j]))flags|=4;
        }
        for(unsigned j=i+1;j<end;++j)
            if(((p[j]>>16)&15)==base&&cameraAdd(p[j],0x38))flags|=8;
    }
    if(base<13&&dst<13&&cameraLoad(w,0x2C)){
        for(unsigned j=i+1;j<std::min(count,i+5);++j){
            if(((p[j]>>16)&15)!=dst||!cameraLoad(p[j],4))continue;
            for(unsigned k=j+1;k<std::min(count,j+9);++k)
                if(cameraBranchLink(p[k]))flags|=16;
        }
    }
    return flags;
}

struct CodeLiteral {U addr,value;unsigned rank;bool exec;};
enum CodeKind { ARM_LITERAL,THUMB_LITERAL,ARM_ADR,THUMB_ADR,ARM_BUILD,ARM_INDEXED,ARM_FIXED_OFFSET };
struct CodeRef {U addr,target,literal,op,op2,follow;unsigned kind,rank;};
struct CodeReport {
    std::vector<CodeLiteral> literals;
    std::vector<CodeRef> refs;
    std::vector<U> textTargets;
    U runStart=0,runEnd=0;
    unsigned pages=0,unread=0,exec=0,secondUnread=0,rawTotal=0,refTotal=0,rawDropped=0,refDropped=0;
    unsigned decoded=0,indexed=0;
    bool guards=false,fallback=false;
};
static bool codePoolPtr(U v){return !(v&1)&&v>=0x00450000&&v<0x004B8000;}
static unsigned codeRank(const CodeReport &d,U v) {
    if(std::find(d.textTargets.begin(),d.textTargets.end(),v)!=d.textTargets.end())return 4;
    if(!(v&3)&&v>=0x004C3148&&v<0x004C31BC)return 5;
    if(v==d.runStart&&v)return 3;
    if(!(v&3)&&v>=0x004C3100&&v<0x004C3200)return 2;
    // Broader candidate table addresses, not an assumption that the table starts here.
    if(!(v&3)&&v>=0x004BFC00&&v<0x004C5000)return 1;
    return 0;
}
static U codeRor(U v,unsigned n){return n?(v>>n)|(v<<(32-n)):v;}
static U codeArmImm(U v){return codeRor(v&255,2*((v>>8)&15));}
static bool codeArmLiteral(U op,U addr,U &literal) {
    if((op>>28)==15||(op&0x0F7F0000)!=0x051F0000||((op>>12)&15)==15)return false;
    U offset=op&0xFFF;
    literal=(op&(1u<<23))?addr+8+offset:addr+8-offset;
    return !(literal&3)&&codeAllowed(literal,4);
}
static bool codeThumbLiteral(uint16_t op,U addr,U &literal) {
    if((op&0xF800)!=0x4800)return false;
    literal=((addr+4)&~U(3))+4*(op&255);
    return codeAllowed(literal,4);
}
static bool codeArmAdr(U op,U addr,U &dest) {
    if((op>>28)==15||((op>>12)&15)==15)return false;
    U k=op&0x0FFF0000;
    if(k!=0x028F0000&&k!=0x024F0000)return false;
    U imm=codeArmImm(op);
    dest=k==0x028F0000?addr+8+imm:addr+8-imm;return true;
}
static bool codeThumbAdr(uint16_t op,U addr,U &dest) {
    if((op&0xF800)!=0xA000)return false;
    dest=((addr+4)&~U(3))+4*(op&255);return true;
}
static bool codeArmBuild(U first,U second,U &dest) {
    // ARMv6-compatible adjacent MOV/MVN + ORR/ADD/SUB/BIC immediate.
    if((first>>28)==15||(first>>28)!=(second>>28))return false;
    U k=first&0x0FFF0000,reg=(first>>12)&15;
    if((k!=0x03A00000&&k!=0x03E00000)||reg==15)return false;
    if(((second>>12)&15)!=reg||((second>>16)&15)!=reg)return false;
    U a=codeArmImm(first),v=codeArmImm(second);
    if(k==0x03E00000)a=~a;
    switch(second&0x0FF00000) {
        case 0x03800000:dest=a|v;return true;
        case 0x02800000:dest=a+v;return true;
        case 0x02400000:dest=a-v;return true;
        case 0x03C00000:dest=a&~v;return true;
    }
    return false;
}
static void codeAddRef(CodeReport &d,U addr,U dest,U literal,U op,U op2,unsigned kind,U follow=0) {
    unsigned rank=codeRank(d,dest);
    if(!rank)return;
    ++d.refTotal;
    if(kind==ARM_INDEXED){rank+=10;++d.indexed;}
    if(kind==ARM_FIXED_OFFSET)rank+=6;
    CodeRef h{addr,dest,literal,op,op2,follow,kind,rank};
    if(d.refs.size()<512){d.refs.push_back(h);return;}
    ++d.refDropped;
    auto it=std::min_element(d.refs.begin(),d.refs.end(),[](const CodeRef&a,const CodeRef&b){return a.rank<b.rank;});
    if(rank>it->rank)*it=h;
}
static const CodeLiteral *codeFindLiteral(const CodeReport &d,U addr) {
    auto it=std::lower_bound(d.literals.begin(),d.literals.end(),addr,[](const CodeLiteral &a,U b){return a.addr<b;});
    return it!=d.literals.end()&&it->addr==addr?&*it:nullptr;
}
// A second instruction may use a base loaded from a literal or built using
// immediates. Scan only the next 4 words in the copied page. This does not
// prove control flow or register liveness; record both addresses for review.
static void codeFollow(CodeReport &d,const uint8_t *page,U start,unsigned i,
                       U base,U literal,U first,unsigned reg) {
    if(reg>=15||base<0x004BFC00||base>=0x004C5000||(base&3))return;
    for(unsigned step=1;step<=4&&i+4*step+4<=4096;++step) {
        unsigned off=i+4*step;U op=name32(page+off);
        if((op>>28)==15)continue;
        // LDR Rt,[Rn,Rm,LSL #2] (word-table lookup), condition may differ.
        if((op&0x0FF00FF0)==0x07900100&&((op>>16)&15)==reg&&((op>>12)&15)!=15) {
            codeAddRef(d,start+i,base,literal,first,op,ARM_INDEXED,start+off);
            break;
        }
        // LDR immediate, positive offset, no writeback. Resolve actual slot.
        if((op&0x0FF00000)==0x05900000&&((op>>16)&15)==reg&&((op>>12)&15)!=15) {
            U dest=base+(op&0xFFF);
            if(codeRank(d,dest)>=2)codeAddRef(d,start+i,dest,literal,first,op,ARM_FIXED_OFFSET,start+off);
            break;
        }
        // Stop on a branch or a plausible destination-register overwrite.
        if((op&0x0E000000)==0x0A000000||((op>>12)&15)==reg)break;
    }
}
static void codeCollect(CodePages &r,CodeReport &d) {
    d=CodeReport{};
    if(!tableAnchors(r))return;
    for(unsigned k=0;k<3;++k)for(unsigned j=0;j<2;++j) {
        U v;if(!nativeWord(r,pairSlots[k][j],v)||v!=pairTexts[k][j])return;
    }
    d.guards=true;
    for(U a=0x004C3148;a<0x004C31BC;a+=4) {
        U v;if(nativeWord(r,a,v)&&codePoolPtr(v)&&v!=NATIVE_DASH&&v!=0x004AFAFC)d.textTargets.push_back(v);
    }
    // Raw pointer continuity, not proof of actual table start.
    d.runStart=0x004C3148;d.runEnd=0x004C314C;
    U v;
    while(d.runStart>0x004BE000&&nativeWord(r,d.runStart-4,v)&&codePoolPtr(v))d.runStart-=4;
    while(d.runEnd<0x004C4000&&nativeWord(r,d.runEnd,v)&&codePoolPtr(v))d.runEnd+=4;
    std::vector<uint8_t> page(4096);
    std::vector<uint8_t> exec((CODE_END-CODE_MIN)/4096,0);
    // Search one page at a time, never read beyond the bounded image.
    for(U p=CODE_MIN;p<CODE_END;p+=4096) {
        bool x=false;
        if(!r.page(p,page.data(),x)){++d.unread;continue;}
        ++d.pages;exec[(p-CODE_MIN)/4096]=x?2:1;if(x)++d.exec;
        for(unsigned i=0;i<4096;i+=4) {
            U addr=p+i,val=name32(page.data()+i);
            // Exclude self-references from the known pointer table slots.
            if(addr>=0x004C3100&&addr<0x004C3200)continue;
            unsigned rank=codeRank(d,val);
            if(rank) {
                ++d.rawTotal;
                if(d.literals.size()<8192)d.literals.push_back({addr,val,rank,x});
                else ++d.rawDropped;
            }
        }
    }
    // The v0.2.8 real-device report had zero execute bits despite plausible
    // ARM words. If every execute bit is absent, analyze readable pages
    // strictly below the observed character table area. No permission change.
    d.fallback=d.exec==0;
    for(U p=CODE_MIN;p<CODE_END;p+=4096) {
        unsigned known=exec[(p-CODE_MIN)/4096];
        if(d.fallback?(!known||p>=0x003F7000):(known!=2))continue;
        bool x=false;
        if(!r.page(p,page.data(),x)||(!d.fallback&&!x)){++d.secondUnread;continue;}
        ++d.decoded;
        for(unsigned i=0;i<4096;i+=4) {
            U addr=p+i,op=name32(page.data()+i),target;
            if(codeArmLiteral(op,addr,target)) {
                auto l=codeFindLiteral(d,target);
                if(l) {
                    codeAddRef(d,addr,l->value,target,op,0,ARM_LITERAL);
                    codeFollow(d,page.data(),p,i,l->value,target,op,(op>>12)&15);
                }
            }
            if(codeArmAdr(op,addr,target)&&codeRank(d,target)) {
                codeAddRef(d,addr,target,0,op,0,ARM_ADR);
                codeFollow(d,page.data(),p,i,target,0,op,(op>>12)&15);
            }
            // Adjacent instructions within page; never read beyond its copy.
            if(i+8<=4096) {
                U op2=name32(page.data()+i+4);
                if(codeArmBuild(op,op2,target)&&codeRank(d,target)) {
                    codeAddRef(d,addr,target,0,op,op2,ARM_BUILD);
                    codeFollow(d,page.data(),p,i+4,target,0,op2,(op2>>12)&15);
                }
            }
        }
        for(unsigned i=0;i<4096;i+=2) {
            U addr=p+i,target;uint16_t op=name16(page.data()+i);
            if(codeThumbLiteral(op,addr,target)) {
                auto l=codeFindLiteral(d,target);
                if(l)codeAddRef(d,addr,l->value,target,op,0,THUMB_LITERAL);
            }
            if(codeThumbAdr(op,addr,target))codeAddRef(d,addr,target,0,op,0,THUMB_ADR);
        }
    }
    std::stable_sort(d.refs.begin(),d.refs.end(),[](const CodeRef&a,const CodeRef&b){return a.rank>b.rank;});
}

// v0.3.0: candidate global message-table indices and pointer chains.
// The base is a hypothesis verified against the user's observed memory bytes;
// no conclusion about tactic/action IDs is made.
constexpr U MSG_BASE=0x004C07F8;
static U msgIndex(unsigned k,unsigned j){return (pairSlots[k][j]-MSG_BASE)/4;}
static U msgNumber(unsigned cls) {
    if(cls==7)return (0x004C3148-MSG_BASE)/4;
    if(cls<=6)return msgIndex((cls-1)/2,(cls-1)%2);
    return 4*msgNumber(cls-7); // 8..14 byte-offset equivalents
}
static unsigned msgClass(U v) {
    if(v<0xA50||v>0x29A0)return 0;
    for(unsigned i=1;i<=14;++i)if(msgNumber(i)==v)return i;
    return 0;
}
static unsigned msgPtr(U v) {
    if(v==MSG_BASE)return 1;
    if(!(v&3)&&v>=0x004C07E8&&v<=0x004C0810)return 2;
    if(v==0x004C3148)return 3;
    for(unsigned k=0;k<3;++k)for(unsigned j=0;j<2;++j) {
        if(v==pairSlots[k][j])return 3;
        if(v==pairTexts[k][j])return 4;
    }
    return 0;
}
struct MsgRaw {U addr,value;unsigned width,cls;};
struct MsgCode {U addr,value,op,op2,literal;unsigned cls,kind;bool pointer;};
struct MsgChain {U addr,via,target;};
struct MsgPair {U a,b,va,vb;unsigned width,character;};
struct MsgReport {
    std::vector<MsgRaw> pointers,numbers;
    std::vector<MsgCode> code;
    std::vector<MsgChain> chains;
    std::vector<MsgPair> pairs;
    unsigned num16[15]{},num32[15]{},numSaved[3][15]{},wideSaved[3][15]{},codeSaved[19]{},ptrSaved[3][5]{},pairSaved[3]{};
    unsigned pages=0,unread=0,chainPages=0,chainUnread=0,codeTotal=0,ptrTotal=0,chainTotal=0,pairTotal=0;
    bool guard=false;
};
static bool msgGuard(NameReader &r) {
    if(!tableAnchors(r))return false;
    const U addresses[]={0x004C07F0,0x004C07F4,MSG_BASE,MSG_BASE+4,MSG_BASE+8};
    const U expected[]={0xFFFFFFFF,0xFFFFFFFF,0x004ADB9E,0x004A8E44,0x004ACA88};
    for(unsigned i=0;i<5;++i){U v;if(!nativeWord(r,addresses[i],v)||v!=expected[i])return false;}
    for(unsigned k=0;k<3;++k)for(unsigned j=0;j<2;++j){U v;if(!nativeWord(r,pairSlots[k][j],v)||v!=pairTexts[k][j])return false;}
    return true;
}
static void msgAddCode(MsgReport &d,U addr,U v,U op,U op2,U literal,unsigned kind) {
    unsigned cls=msgClass(v),p=msgPtr(v);
    if(!cls&&!p)return;
    if(p)cls=p;
    ++d.codeTotal;
    unsigned bucket=p?14+p:cls;
    if(d.codeSaved[bucket]>=40)return;
    ++d.codeSaved[bucket];
    d.code.push_back({addr,v,op,op2,literal,cls,kind,p!=0});
}
static bool msgImmediate(U op,U &v) {
    if((op>>28)==15||(op&0x0E000000)!=0x02000000)return false;
    unsigned k=(op>>21)&15;
    if(k!=2&&k!=4&&k!=10&&k!=12&&k!=13)return false;
    v=codeArmImm(op);return true;
}
static void msgScanCode(NameReader &r,MsgReport &d,U p,const uint8_t *b) {
    for(unsigned i=0;i<4096;i+=4) {
        U a=p+i,op=name32(b+i),v,lit;
        if(codeArmLiteral(op,a,lit)) {
            bool ok=false;
            if(lit>=p&&lit+4<=p+4096){v=name32(b+lit-p);ok=true;}
            else ok=nativeWord(r,lit,v);
            if(ok)msgAddCode(d,a,v,op,0,lit,0);
        }
        if(msgImmediate(op,v))msgAddCode(d,a,v,op,0,0,1);
        if(i+8<=4096) {
            U op2=name32(b+i+4);
            if(codeArmBuild(op,op2,v))msgAddCode(d,a,v,op,op2,0,2);
        }
        if(codeArmAdr(op,a,v))msgAddCode(d,a,v,op,0,0,3);
    }
    for(unsigned i=0;i<4096;i+=2) {
        U a=p+i,v,lit;uint16_t op=name16(b+i);
        if(codeThumbLiteral(op,a,lit)) {
            bool ok=false;
            if(lit>=p&&lit+4<=p+4096){v=name32(b+lit-p);ok=true;}
            else ok=nativeWord(r,lit,v);
            if(ok)msgAddCode(d,a,v,op,0,lit,4);
        }
    }
}
static void msgScanPairs(MsgReport &d,U p,const uint8_t *b,unsigned w,unsigned region) {
    for(unsigned i=0;i+w<=4096;i+=w) {
        U v=w==2?name16(b+i):name32(b+i);
        unsigned c=msgClass(v);
        if(!c||c==7||c==14)continue;
        unsigned z=(c-1)%7,k=z/2,j=z%2;
        if(k>=3)continue;
        U other=msgIndex(k,1-j)*(c>7?4:1);
        for(unsigned gap=w;gap<=32&&i+gap+w<=4096;gap+=w) {
            U n=w==2?name16(b+i+gap):name32(b+i+gap);
            if(n!=other)continue;
            ++d.pairTotal;
            if(d.pairSaved[region]<96){++d.pairSaved[region];d.pairs.push_back({p+i,p+i+gap,v,n,w,k});}
        }
    }
}
static void msgCollect(NameReader &r,MsgReport &d,bool runtime) {
    d=MsgReport{};
    if(!msgGuard(r))return;
    d.guard=true;
    const TextRange ranges[]={{CODE_MIN,CODE_END}, {0x08100000,0x08230000},{0x08400000,0x08600000}};
    std::vector<uint8_t> page(4096);
    unsigned count=runtime?3:1;
    for(unsigned j=0;j<count;++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
        if(!r.read(p,page.data(),4096)){++d.unread;continue;}
        ++d.pages;
        for(unsigned i=0;i<4096;i+=2) {
            U v=name16(page.data()+i);unsigned c=msgClass(v);
            if(c) {
                ++d.num16[c];
                if(d.numSaved[j][c]<24){++d.numSaved[j][c];d.numbers.push_back({p+i,v,2,c});}
            }
            if(i&3)continue;
            v=name32(page.data()+i);c=msgClass(v);
            if(c) {
                ++d.num32[c];
                // Separate cap for wide values so they are not hidden by halfwords.
                if(d.wideSaved[j][c]<24){++d.wideSaved[j][c];d.numbers.push_back({p+i,v,4,c});}
            }
            unsigned k=msgPtr(v);
            if(k) {
                ++d.ptrTotal;
                if(d.ptrSaved[j][k]<64){++d.ptrSaved[j][k];d.pointers.push_back({p+i,v,4,k});}
            }
        }
        msgScanPairs(d,p,page.data(),2,j);msgScanPairs(d,p,page.data(),4,j);
        if(j==0&&p<0x003F7000)msgScanCode(r,d,p,page.data());
    }
    // Second pass: reference an address containing a base/slot pointer,
    // not the text itself. Search only checked pages in same known ranges.
    std::vector<MsgRaw> targets;
    for(const auto &h:d.pointers)if(h.cls<=3)targets.push_back(h);
    std::sort(targets.begin(),targets.end(),[](const MsgRaw&a,const MsgRaw&b){return a.addr<b.addr;});
    if(targets.empty())return;
    std::vector<unsigned> saved(targets.size(),0);
    for(unsigned j=0;j<count;++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
        if(!r.read(p,page.data(),4096)){++d.chainUnread;continue;}
        ++d.chainPages;
        for(unsigned i=0;i<4096;i+=4) {
            U v=name32(page.data()+i);
            if(v<targets.front().addr||v>targets.back().addr||v==p+i)continue;
            auto t=std::lower_bound(targets.begin(),targets.end(),v,[](const MsgRaw&a,U b){return a.addr<b;});
            if(t==targets.end()||t->addr!=v)continue;
            ++d.chainTotal;
            unsigned q=unsigned(t-targets.begin());
            if(saved[q]<16&&d.chains.size()<256){++saved[q];d.chains.push_back({p+i,v,t->value});}
        }
    }
}

// v0.3.1: confirmed count/base layout, bounded descriptor and lookup analysis.
// The instruction patterns are diagnostic evidence, not executable hooks.
constexpr U DESC=0x004C4778, DESC_SECOND=0x004C4760, DESC_COUNT=0xFDA;
struct DescRaw {U addr,value;};
struct DescRef {U addr,target,literal,op,entry;unsigned kind;};
struct DescUse {U origin,addr,op,base,field,value;unsigned kind;};
struct DescCall {U addr,target,op;};
struct DescReport {
    bool guard=false;
    unsigned pages=0,unread=0,tableRead=0,tableUnread=0,tablePointers=0,tableZero=0,rawTotal=0,refTotal=0,useTotal=0,callTotal=0,callUnread=0,indexed=0;
    std::vector<DescRaw> layout,raw;
    std::vector<DescRef> refs;
    std::vector<DescUse> uses;
    std::vector<DescCall> calls;
    std::vector<U> entries;
};
static bool descGuard(NameReader &r) {
    if(!msgGuard(r)||MSG_BASE+4*DESC_COUNT!=DESC_SECOND)return false;
    U n,p,m,q;
    return nativeWord(r,DESC,n)&&n==DESC_COUNT&&nativeWord(r,DESC+4,p)&&p==MSG_BASE&&
           nativeWord(r,DESC+8,m)&&m==6&&nativeWord(r,DESC+12,q)&&q==DESC_SECOND;
}
static bool descTarget(U v) {
    return v==MSG_BASE||v==DESC_SECOND||(!(v&3)&&v>=DESC&&v<=DESC+12);
}
static bool descField(U v) {
    return !(v&3)&&v>=DESC&&v<=DESC+12;
}
static U descEntry(NameReader &r,U a) {
    // Nearest plausible ARM prologue only; never claim an actual function boundary.
    for(unsigned i=0;i<128&&a>=CODE_MIN+4*i;++i) {
        U p=a-4*i,w;if(!nativeWord(r,p,w))break;
        if((w&0xFFFF4000)==0xE92D4000)return p;
        if(i&&((w&0x0FFFFFFF)==0x012FFF1E||(w&0xFFFF8000)==0xE8BD8000))break;
    }
    return 0;
}
static void descUse(DescReport &d,U origin,U a,U op,U base,U field,U value,unsigned kind) {
    ++d.useTotal;if(kind==2)++d.indexed;
    if(d.uses.size()<256)d.uses.push_back({origin,a,op,base,field,value,kind});
}
static void descFollow(NameReader &r,DescReport &d,U origin,U start,U target,unsigned reg) {
    if(reg>=15)return;
    U known[16]{};bool valid[16]{};
    known[reg]=target;valid[reg]=true;
    for(unsigned i=0;i<24;++i) {
        U a=start+4*i,op;if(!codeAllowed(a,4)||a>=0x003F7000||!nativeWord(r,a,op))break;
        unsigned cond=op>>28,rn=(op>>16)&15,rd=(op>>12)&15,rm=op&15;
        if(cond==15||(op&0x0E000000)==0x0A000000||(op&0x0FFFFFF0)==0x012FFF10||(op&0x0FFFFFF0)==0x012FFF30)break;
        // LDR Rt,[Rn,Rm,LSL #2], only with a known actual table base.
        if((op&0x0FF00FF0)==0x07900100&&rd<15&&rn<15&&valid[rn]&&
           (known[rn]==MSG_BASE||known[rn]==DESC_SECOND)) {
            descUse(d,origin,a,op,known[rn],0,0,2);valid[rd]=false;continue;
        }
        // LDR Rt,[Rn,+/-imm], no writeback, word access.
        if((op&0x0F700000)==0x05100000&&rd<15&&rn<15&&valid[rn]) {
            U base=known[rn],at=(op&(1u<<23))?base+(op&0xFFF):base-(op&0xFFF),v=0;
            bool read=descField(at)&&nativeWord(r,at,v);
            if(read)descUse(d,origin,a,op,base,at,v,1);
            else if(at>=MSG_BASE&&at<DESC_SECOND&&!(at&3))
                descUse(d,origin,a,op,base,at,0,3);
            valid[rd]=read&&cond==14;known[rd]=v;continue;
        }
        // MOV Rd,Rm (no shift), and ADD/SUB immediate without flags.
        if((op&0x0FFF0FF0)==0x01A00000&&rd<15) {
            bool ok=valid[rm]&&cond==14;U v=known[rm];valid[rd]=ok;known[rd]=v;continue;
        }
        U key=op&0x0FF00000;
        if((key==0x02800000||key==0x02400000)&&rd<15&&rn<15&&valid[rn]&&cond==14) {
            U v=codeArmImm(op);known[rd]=key==0x02800000?known[rn]+v:known[rn]-v;valid[rd]=true;continue;
        }
        // TST/TEQ/CMP/CMN (data-processing with S set) do not alter registers.
        unsigned alu=(op>>21)&15;
        if((op&0x0C000000)==0&&(op&(1u<<20))&&alu>=8&&alu<=11&&
           ((op&(1u<<25))||!(op&0x10)))continue;
        // Independent immediate word loads invalidate only their destination.
        if((op&0x0F700000)==0x05100000&&rd<15&&rn<15){valid[rd]=false;continue;}
        // Immediate MOV/MVN invalidates its destination, without affecting others.
        if((key==0x03A00000||key==0x03E00000)&&rd<15){valid[rd]=false;continue;}
        // Do not propagate through unrecognized control or multi-register operations.
        if((op&0x0E000000)==0x08000000||rd==15)break;
        // Unknown instructions could overwrite tracked registers; conservative stop.
        break;
    }
}
static void descAddRef(NameReader &r,DescReport &d,U a,U v,U lit,U op,unsigned kind,unsigned reg) {
    if(!descTarget(v))return;
    ++d.refTotal;
    if(d.refs.size()>=192)return;
    U entry=kind<3?descEntry(r,a):0;
    d.refs.push_back({a,v,lit,op,entry,kind});
    if(entry&&std::find(d.entries.begin(),d.entries.end(),entry)==d.entries.end())d.entries.push_back(entry);
    if(kind<3&&(op>>28)==14)descFollow(r,d,a,a+(kind==2?8:4),v,reg);
}
static bool descBranch(U a,U op,U &target) {
    if((op>>28)==15||(op&0x0F000000)!=0x0B000000)return false;
    int64_t x=op&0xFFFFFF;if(x&0x800000)x-=0x1000000;
    int64_t p=int64_t(a)+8+4*x;if(p<CODE_MIN||p>=0x003F7000)return false;
    target=U(p);return true;
}
static void descCollect(NameReader &r,DescReport &d,bool runtime) {
    d=DescReport{};if(!descGuard(r))return;d.guard=true;
    // Capture just the management structure and its adjacent words, not all strings.
    for(U a=DESC_SECOND;a<DESC+0x40;a+=4) {
        U v;if(nativeWord(r,a,v))d.layout.push_back({a,v});
    }
    for(U a=MSG_BASE;a<DESC_SECOND;a+=4) {
        U v;if(!nativeWord(r,a,v)){++d.tableUnread;continue;}
        ++d.tableRead;if(!v)++d.tableZero;else if(codePoolPtr(v))++d.tablePointers;
    }
    const TextRange ranges[]={{CODE_MIN,CODE_END},{0x08100000,0x08230000},{0x08400000,0x08600000}};
    std::vector<uint8_t> pbuf(4096);
    for(unsigned j=0;j<(runtime?3u:1u);++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
        if(!r.read(p,pbuf.data(),4096)){++d.unread;continue;}++d.pages;
        for(unsigned i=0;i<4096;i+=4) {
            U a=p+i,op=name32(pbuf.data()+i),lit,v;
            if(descTarget(op)){++d.rawTotal;if(d.raw.size()<256)d.raw.push_back({a,op});}
            if(j||p>=0x003F7000)continue;
            if(codeArmLiteral(op,a,lit)) {
                bool ok=lit>=p&&lit+4<=p+4096;
                if(ok)v=name32(pbuf.data()+lit-p);else ok=nativeWord(r,lit,v);
                if(ok)descAddRef(r,d,a,v,lit,op,0,(op>>12)&15);
            }
            if(codeArmAdr(op,a,v))descAddRef(r,d,a,v,0,op,1,(op>>12)&15);
            if(i+8<=4096&&codeArmBuild(op,name32(pbuf.data()+i+4),v))
                descAddRef(r,d,a,v,0,op,2,(op>>12)&15);
        }
        if(j||p>=0x003F7000)continue;
        for(unsigned i=0;i<4096;i+=2) {
            U a=p+i,lit,v;uint16_t op=name16(pbuf.data()+i);
            if(codeThumbLiteral(op,a,lit)) {
                bool ok=lit>=p&&lit+4<=p+4096;
                if(ok)v=name32(pbuf.data()+lit-p);else ok=nativeWord(r,lit,v);
                if(ok)descAddRef(r,d,a,v,lit,op,3,0);
            }
            if(codeThumbAdr(op,a,v))descAddRef(r,d,a,v,0,op,4,0);
        }
    }
    if(d.entries.empty())return;
    std::sort(d.entries.begin(),d.entries.end());
    for(U p=CODE_MIN;p<0x003F7000;p+=4096) {
        if(!r.read(p,pbuf.data(),4096)){++d.callUnread;continue;}
        for(unsigned i=0;i<4096;i+=4) {
            U a=p+i,op=name32(pbuf.data()+i),v;
            if(descBranch(a,op,v)&&std::binary_search(d.entries.begin(),d.entries.end(),v)) {
                ++d.callTotal;if(d.calls.size()<256)d.calls.push_back({a,v,op});
            }
        }
    }
}

// v0.3.2: direct callers of the observed leaf function and bounded second-hop candidates.
constexpr U LOOKUP_ENTRY=0x002B21F0;
struct LookupHit {U addr,target,op,entry,literal;unsigned kind,depth;};
struct LookupLiteral {U call,addr,value,op;unsigned kind;};
struct LookupReport {
    bool guard=false;
    unsigned pages[2]{},unread[2]{},total[2]{},ptrTotal=0,litTotal=0;
    std::vector<LookupHit> hits,pointers;
    std::vector<LookupLiteral> literals;
    std::vector<U> entries;
};
static bool lookupGuard(NameReader &r) {
    if(!descGuard(r))return false;
    const U w[]={0xE59F1004,0xE0810180,0xE12FFF1E,DESC};
    for(unsigned i=0;i<4;++i){U v;if(!nativeWord(r,LOOKUP_ENTRY+4*i,v)||v!=w[i])return false;}
    return true;
}
static bool lookupArmBranch(U a,U op,U &v,unsigned &kind) {
    if((op>>28)==15||(op&0x0E000000)!=0x0A000000)return false;
    int64_t off=op&0xFFFFFF;if(off&0x800000)off-=0x1000000;
    int64_t p=int64_t(a)+8+off*4;
    if(p<CODE_MIN||p>=0x003F7000)return false;
    v=U(p);kind=(op&(1u<<24))?0:1;return true; // BL, B
}
static bool lookupThumbBlx(U a,uint16_t hi,uint16_t lo,U &v) {
    if((hi&0xF800)!=0xF000||(lo&0xF801)!=0xE800)return false;
    int64_t off=hi&0x7FF;if(off&0x400)off-=0x800;
    int64_t p=int64_t((a+4)&~U(3))+off*4096+((lo&0x7FF)*2);
    if(p<CODE_MIN||p>=0x003F7000||(p&3))return false;
    v=U(p);return true;
}
static bool lookupTarget(const LookupReport &d,U v,unsigned depth) {
    if(!depth)return v==LOOKUP_ENTRY;
    return v!=LOOKUP_ENTRY&&std::binary_search(d.entries.begin(),d.entries.end(),v);
}
static void lookupEntry(LookupReport &d,U v) {
    if(v&&v!=LOOKUP_ENTRY&&d.entries.size()<64&&std::find(d.entries.begin(),d.entries.end(),v)==d.entries.end())
        d.entries.push_back(v);
}
static bool lookupReadLiteral(NameReader &r,U a,U op,U &lit,U &v) {
    return codeArmLiteral(op,a,lit)&&nativeWord(r,lit,v);
}
static void lookupCaptureLiterals(NameReader &r,LookupReport &d,U call,unsigned kind) {
    // Nearby candidate argument loads; no claim they actually reach the call.
    if(kind==2)return; // Thumb is reported separately with raw surrounding words.
    for(int i=-12;i<=6;++i) {
        U a=U(int64_t(call)+4*i),op,v,lit;
        if(!codeAllowed(a,4)||!nativeWord(r,a,op))continue;
        unsigned k=0;
        if(lookupReadLiteral(r,a,op,lit,v))k=1;
        else if(msgImmediate(op,v))k=2;
        else if(codeArmAdr(op,a,v))k=3;
        else {U op2;if(!nativeWord(r,a+4,op2)||!codeArmBuild(op,op2,v))continue;k=4;}
        // Keep exact known candidate IDs/offsets and pointer-like arguments, and all nearby literal loads.
        if(k!=1&&!msgClass(v)&&!descTarget(v)&&!(v>=CODE_MIN&&v<CODE_END))continue;
        ++d.litTotal;
        if(d.literals.size()<512)d.literals.push_back({call,a,v,op,k});
    }
}
static void lookupAdd(NameReader &r,LookupReport &d,U a,U v,U op,unsigned kind,unsigned depth,U lit=0) {
    ++d.total[depth];
    if(d.hits.size()>=384)return;
    U entry=kind==2?0:descEntry(r,a);
    d.hits.push_back({a,v,op,entry,lit,kind,depth});
    if(!depth) {
        lookupEntry(d,entry);
        // A direct unconditional tail jump can itself serve as a callable thunk.
        if(kind==1&&(op>>28)==14)lookupEntry(d,a);
        // LDR pc,[pc,...] makes a direct pointer trampoline.
        if(kind==3&&(op>>28)==14)lookupEntry(d,a);
    }
    lookupCaptureLiterals(r,d,a,kind);
}
static void lookupCollect(NameReader &r,LookupReport &d,bool runtime) {
    d=LookupReport{};if(!lookupGuard(r))return;d.guard=true;
    const TextRange ranges[]={{CODE_MIN,CODE_END},{0x08100000,0x08230000},{0x08400000,0x08600000}};
    std::vector<uint8_t> buf(4096);
    for(unsigned depth=0;depth<2;++depth) {
        if(depth) {
            if(d.entries.empty())break;
            std::sort(d.entries.begin(),d.entries.end());
        }
        for(unsigned j=0;j<(!depth&&runtime?3u:1u);++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
            if(depth&&p>=0x003F7000)continue;
            if(!r.read(p,buf.data(),4096)){++d.unread[depth];continue;}++d.pages[depth];
            for(unsigned i=0;i<4096;i+=4) {
                U a=p+i,op=name32(buf.data()+i),v,lit;
                unsigned k;
                if(!depth&&op==LOOKUP_ENTRY) {
                    ++d.ptrTotal;if(d.pointers.size()<128)d.pointers.push_back({a,op,0,0,0,5,depth});
                }
                if(j||p>=0x003F7000)continue;
                if(lookupArmBranch(a,op,v,k)&&lookupTarget(d,v,depth))lookupAdd(r,d,a,v,op,k,depth);
                // ARM literal loads into any register, including PC (trampoline).
                U rd=(op>>12)&15;
                if((op>>28)!=15&&(op&0x0F7F0000)==0x051F0000) {
                    U off=op&0xFFF;lit=(op&(1u<<23))?a+8+off:a+8-off;
                    if((lit&3)||!codeAllowed(lit,4))continue;
                    bool ok=lit>=p&&lit+4<=p+4096;
                    if(ok)v=name32(buf.data()+lit-p);else ok=nativeWord(r,lit,v);
                    if(ok&&lookupTarget(d,v,depth))lookupAdd(r,d,a,v,op,rd==15?3:4,depth,lit);
                }
            }
            if(j||p>=0x003F7000)continue;
            for(unsigned i=0;i<4096;i+=2) {
                uint16_t hi=name16(buf.data()+i),lo;
                if((hi&0xF800)!=0xF000)continue;
                if(i+4<=4096)lo=name16(buf.data()+i+2);
                else {uint8_t x[2];if(!r.read(p+i+2,x,2))continue;lo=name16(x);}
                U a=p+i,v;
                if(lookupThumbBlx(a,hi,lo,v)&&lookupTarget(d,v,depth))
                    lookupAdd(r,d,a,v,U(hi)|(U(lo)<<16),2,depth);
            }
        }
    }
}

// v0.3.4: local message IDs and two 32-bit fields at candidate base +18/+1C.
constexpr U LOCAL_LOOKUP=0x0026AFDC;
struct LocalHit {
    U base,a,b;unsigned character,region,score;bool swapped,exact;
    U words[24]{};uint32_t valid=0;
};
struct LocalRef {U address,base;unsigned character;};
struct LocalChange {U base,address,oldValue,newValue;unsigned character;};
struct LocalReport {
    bool guard=false;
    unsigned pages=0,unread=0,refPages=0,refUnread=0,refTotal=0,total[3][3]{},exact[3][3]{},changesTotal=0,compareUnread=0;
    std::vector<LocalHit> hits;
    std::vector<LocalRef> refs;
    std::vector<LocalChange> changes;
};
static bool localGuard(NameReader &r) {
    if(!lookupGuard(r))return false;
    const U addresses[]={LOCAL_LOOKUP,LOCAL_LOOKUP+4,LOCAL_LOOKUP+8,LOCAL_LOOKUP+12,LOCAL_LOOKUP+16,LOCAL_LOOKUP+20,LOCAL_LOOKUP+24,LOCAL_LOOKUP+28,0x0026B440,0x0026B448,0x0026B44C,0x0026B468,0x0026B474,0x0026B47C};
    const U values[]={0xE92D4010,0xE2804B02,0xE2844F95,0xE3A00000,0xEB011C7F,0xE5900004,0xE7900104,0xE8BD8010,0xE5970018,0xE6BF0070,0xEBFFFEE2,0xE597001C,0xE6BF0070,0xEBFFFED6};
    for(unsigned i=0;i<sizeof(addresses)/sizeof(addresses[0]);++i){U v;if(!nativeWord(r,addresses[i],v)||v!=values[i])return false;}
    return true;
}
static U localID(unsigned k,unsigned j){return msgIndex(k,j)-msgNumber(7);}
static bool localMatch(U a,U b,unsigned &k,bool &swap) {
    U x=a&0xFFFF,y=b&0xFFFF;
    if(!x||x>0x20||!y||y>0x20)return false;
    for(unsigned i=0;i<3;++i) {
        if(x==localID(i,0)&&y==localID(i,1)){k=i;swap=false;return true;}
        if(y==localID(i,0)&&x==localID(i,1)){k=i;swap=true;return true;}
    }
    return false;
}
static void localReadHit(NameReader &r,LocalHit &h) {
    h.valid=0;h.score=h.exact?6:0;
    // Window = base - 0x10 through base + 0x4C. Pair is words 10,11.
    for(unsigned i=0;i<24;++i) {
        U a=h.base-16+i*4,v;
        if(!nativeWord(r,a,v))continue;
        h.valid|=1u<<i;h.words[i]=v;
        if(i==10||i==11)continue;
        if(v==pairIds[h.character])h.score+=i==4?10:2;
        if(v==pairNames[h.character])h.score+=12;
    }
}
static void localAdd(NameReader &r,LocalReport &d,U a,U x,U y,unsigned region) {
    unsigned k=0;bool swapped=false;if(!localMatch(x,y,k,swapped))return;
    if(a<24)return;
    ++d.total[region][k];
    bool exact=x<=0xffff&&y<=0xffff;
    if(exact)++d.exact[region][k];
    LocalHit h{};h.base=a-24;h.a=x;h.b=y;h.character=k;h.region=region;h.swapped=swapped;h.exact=exact;
    // Retain bounded samples per character/region; prefer exact, ID/name evidence.
    localReadHit(r,h);
    unsigned n=0;size_t weakest=d.hits.size();
    for(size_t i=0;i<d.hits.size();++i)if(d.hits[i].character==k&&d.hits[i].region==region) {
        ++n;if(weakest==d.hits.size()||d.hits[i].score<d.hits[weakest].score)weakest=i;
    }
    if(n<48)d.hits.push_back(h);
    else if(weakest<d.hits.size()&&h.score>d.hits[weakest].score)d.hits[weakest]=h;
}
static void localCollect(NameReader &r,LocalReport &d) {
    d=LocalReport{};if(!localGuard(r))return;d.guard=true;
    const TextRange ranges[]={{0x003F7000,CODE_END},{0x08100000,0x08230000},{0x08400000,0x08600000}};
    std::vector<uint8_t> buf(4096);
    for(unsigned j=0;j<3;++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
        if(!r.read(p,buf.data(),4096)){++d.unread;continue;}++d.pages;
        for(unsigned i=0;i<4096;i+=4) {
            U a=p+i,x=name32(buf.data()+i),y;
            U low=x&0xffff;if(!low||low>0x20)continue;
            if(i+8<=4096)y=name32(buf.data()+i+4);
            else if(a+8>ranges[j].end||!nativeWord(r,a+4,y))continue;
            localAdd(r,d,a,x,y,j);
        }
    }
    std::sort(d.hits.begin(),d.hits.end(),[](const LocalHit&a,const LocalHit&b){return a.base<b.base;});
    if(d.hits.empty())return;
    // Scan exact base pointers, not arbitrary pointer dereferences.
    for(unsigned j=0;j<3;++j)for(U p=ranges[j].start;p<ranges[j].end;p+=4096) {
        if(!r.read(p,buf.data(),4096)){++d.refUnread;continue;}++d.refPages;
        for(unsigned i=0;i<4096;i+=4) {
            U v=name32(buf.data()+i);
            if(v<d.hits.front().base||v>d.hits.back().base)continue;
            auto it=std::lower_bound(d.hits.begin(),d.hits.end(),v,[](const LocalHit&h,U a){return h.base<a;});
            if(it==d.hits.end()||it->base!=v)continue;
            ++d.refTotal;if(d.refs.size()<256)d.refs.push_back({p+i,v,it->character});
        }
    }
}
static void localCompare(NameReader &r,const LocalReport &before,LocalReport &current) {
    // Recheck previous addresses even if a pair disappeared after a tactic change.
    for(const auto &h:before.hits)for(unsigned i=0;i<24;++i) {
        if(!(h.valid&(1u<<i)))continue;
        U a=h.base-16+i*4,v;
        if(!nativeWord(r,a,v)){++current.compareUnread;continue;}
        if(v==h.words[i])continue;
        ++current.changesTotal;
        if(current.changes.size()<1024)current.changes.push_back({h.base,a,h.words[i],v,h.character});
    }
}

// v0.4.2: verified four byte equipment switch; manual, session-only undo.
// Do not change runtime class tables or call enemy methods on the smaller player object.
constexpr U SHIP_PARTS=0x0817E330, SPECIAL_PARTS=0x12121212;
constexpr U SHIP_PLAYER=0x08215DBC, SHIP_ENEMY=0x08215EB8;
constexpr U SHIP_NORMAL_TABLE=0x00419C1C, SHIP_SPECIAL_TABLE=0x004239E8;
static bool shipClass(U v) { return v==SHIP_NORMAL_TABLE||v==SHIP_SPECIAL_TABLE; }
static bool shipRuntimePresent(Memory &m) {
    U a=0,b=0;
    // Conservative: refuse even if the battle object is stale.
    return signature(m)||
        (m.read(SHIP_PLAYER,a)&&shipClass(a)&&eq(m,SHIP_PLAYER+0x50,SHIP_ENEMY))||
        (m.read(SHIP_ENEMY,b)&&shipClass(b)&&eq(m,SHIP_ENEMY+0x50,SHIP_PLAYER));
}
static bool shipPartsValid(U x) {
    // Observed normal and special equipment IDs, no arbitrary IDs.
    for(unsigned i=0;i<4;++i) if(((x>>(8*i))&0xFF)>0x2A)return false;
    return true;
}
static bool shipPartsRead(Memory &m,U &parts) {
    Crew c{};
    return !shipRuntimePresent(m)&&crewRead(m,c)&&m.read(SHIP_PARTS,parts)&&shipPartsValid(parts);
}
struct ShipPartsJournal {
    U original=0;
    bool active=false,fault=false;
    // 0 success, 1 refused, 2 uncertain write: stop for this session.
    unsigned change(Memory &m,U expected,U value) {
        U now=0;
        if(fault||!shipPartsValid(value)||!shipPartsRead(m,now)||now!=expected||
           !m.writable(SHIP_PARTS))return 1;
        if(now==value)return 0;
        bool wrote=m.write(SHIP_PARTS,value);
        if(shipPartsRead(m,now)&&now==value&&wrote)return 0;
        if(shipPartsRead(m,now)&&now==expected)return 1;
        // Unknown result: no further write, no repeat, no speculative rollback.
        fault=true;return 2;
    }
    unsigned apply(Memory &m,U expected) {
        if(active||expected==SPECIAL_PARTS)return 1;
        unsigned r=change(m,expected,SPECIAL_PARTS);
        if(!r){original=expected;active=true;}
        return r;
    }
    unsigned restore(Memory &m) {
        if(!active)return 1;
        unsigned r=change(m,SPECIAL_PARTS,original);
        if(!r)active=false;
        return r;
    }
};

// v0.4.0: paired ship records and read-only pointer discovery.
// The known stat structures are anchors, not confirmed model/layout IDs.
struct ShipWord {U addr,value;bool ok;};
struct ShipWindow {U base;unsigned kind;std::vector<ShipWord> words;};
struct ShipMatch {U addr;unsigned side,kind,score;};
struct ShipLink {U addr,target;unsigned kind,side;};
struct ShipSeed {U addr;unsigned side,kind;};
struct ShipSurvey {
    bool guard=false,validSide[2]{},ownerValid=false;
    unsigned failMask=0; U mirror[2]{};
    U max[2]{},cur[2]{},atk[2]{},spd[2]{},owner=0;
    U crew[2][4]{};
    unsigned pages=0,unread=0,refPages=0,refUnread=0,matchTotal[2][3]{},linkTotal=0;
    std::vector<ShipWindow> windows;
    std::vector<ShipMatch> matches;
    std::vector<ShipSeed> seeds;
    std::vector<ShipLink> links;
};
static bool shipSurveyGuard(NameReader &r,ShipSurvey &d) {
    const U a[]={0x08215DE8,0x08215DFC,0x08215E00,0x08215E1C};
    const U v[]={0x08151190,0x3F800000,0x3F000000,0xFFFFFFFF};
    for(unsigned i=0;i<4;++i){U x=0;if(!nativeWord(r,a[i],x)||x!=v[i])d.failMask|=1u<<i;}
    for(unsigned k=0;k<2;++k) {
        U base=MAX+k*0xFC,mirror=0;
        bool mh=nativeWord(r,base,d.max[k]),at=nativeWord(r,base+4,d.atk[k]),
             sp=nativeWord(r,base+8,d.spd[k]),ch=nativeWord(r,CUR+k*0xFC,d.cur[k]),
             mi=nativeWord(r,MIR+k*0xFC,mirror);
        d.mirror[k]=mirror;
        d.validSide[k]=mh&&ch&&mi&&mirror==d.cur[k]&&d.max[k]>0&&d.max[k]<=INT_MAX&&d.cur[k]>0&&d.cur[k]<=d.max[k];
        if(!d.validSide[k])d.failMask|=1u<<(4+k);
        if(!at||!sp||(k==0&&(!plausibleFloat(d.atk[k])||!plausibleFloat(d.spd[k]))))d.failMask|=1u<<(6+k);
        for(unsigned j=0;j<(k?4u:3u);++j) {
            bool ok=nativeWord(r,0x0817F25C+k*0x48+j*4,d.crew[k][j])&&d.crew[k][j]<=0xFF;
            if(!k){U x=0;ok=nativeWord(r,CREW_BASE+j*4,x)&&x==d.crew[k][j]&&ok;}
            if(!ok)d.failMask|=1u<<(8+k);
        }
    }
    d.ownerValid=nativeWord(r,PTR,d.owner)&&d.owner>=0x08400024&&d.owner<0x08600000&&!(d.owner&3);
    if(!d.ownerValid)d.failMask|=1u<<10;
    return d.failMask==0;
}
static bool shipSurveyPtr(U v) {
    return !(v&3)&&(codeAllowed(v,4)||tacticTextAllowed(v,4));
}
static bool shipSurveyRam(U v) {
    return !(v&3)&&((v>=0x08100000&&v<0x08230000)||(v>=0x08400000&&v<0x08600000));
}
static void shipSurveySeed(ShipSurvey &d,U addr,unsigned side,unsigned kind) {
    if(!shipSurveyPtr(addr)||d.seeds.size()>=192)return;
    for(const auto &s:d.seeds)if(s.addr==addr)return;
    d.seeds.push_back({addr,side,kind});
}
static void shipSurveyWindow(NameReader &r,ShipSurvey &d,U base,unsigned bytes,unsigned kind,bool follow,unsigned side) {
    if(d.windows.size()>=96)return;
    for(const auto &w:d.windows)if(w.base==base&&w.words.size()==bytes/4)return;
    ShipWindow w{};w.base=base;w.kind=kind;
    for(unsigned i=0;i<bytes;i+=4) {
        U a=base+i,v=0;bool ok=nativeWord(r,a,v);
        w.words.push_back({a,v,ok});
        if(follow&&ok&&shipSurveyRam(v))shipSurveySeed(d,v,side,2);
    }
    d.windows.push_back(std::move(w));
}
static void shipSurveyAdd(ShipSurvey &d,U a,unsigned side,unsigned kind,unsigned score) {
    ++d.matchTotal[side][kind];
    unsigned n=0;size_t weak=d.matches.size();
    for(size_t i=0;i<d.matches.size();++i)if(d.matches[i].side==side&&d.matches[i].kind==kind) {
        ++n;if(weak==d.matches.size()||d.matches[i].score<d.matches[weak].score)weak=i;
    }
    ShipMatch h{a,side,kind,score};
    if(n<24)d.matches.push_back(h);
    else if(weak<d.matches.size()&&score>d.matches[weak].score)d.matches[weak]=h;
}
static void shipSurveyFind(ShipSurvey &d,U addr,const uint8_t *b,unsigned n) {
    if(n<8)return;
    U x=name32(b),y=name32(b+4);
    for(unsigned k=0;k<2;++k) {
        if(!d.validSide[k])continue;
        bool stats=plausibleFloat(d.atk[k])&&plausibleFloat(d.spd[k]);
        // (HP now,max) with known heap header layout. Score signatures separately.
        if(x==d.cur[k]&&y==d.max[k]) {
            unsigned score=1;
            if(n>=44) {
                if(name32(b+8)==2&&(name32(b+12)==1||name32(b+12)==2))score+=4;
                if(name32(b+16)==0&&name32(b+20)==0)score+=2;
                if(stats&&name32(b+24)==d.atk[k]&&name32(b+28)==d.spd[k])score+=6;
                if(name32(b+36)==0x5544&&name32(b+40)==0x140)score+=8;
            }
            shipSurveyAdd(d,addr,k,0,score);
        }
        // Max HP followed by exact observed/candidate attack and speed words.
        if(n>=12&&stats&&x==d.max[k]&&y==d.atk[k]&&name32(b+8)==d.spd[k])shipSurveyAdd(d,addr,k,1,10);
        if(d.max[k]!=d.cur[k]&&x==d.max[k]&&y==d.cur[k])shipSurveyAdd(d,addr,k,2,1);
    }
}
static void shipSurveyCollect(NameReader &r,ShipSurvey &d) {
    d=ShipSurvey{};d.guard=shipSurveyGuard(r,d);
    // Always take fixed windows, even when original layout guard does not match.
    // In partial mode, no metadata pointer following; scan only independently mirrored HP sides.
    // Capture narrow records for equipment IDs, battle descriptors, and linked HP records.
    shipSurveyWindow(r,d,0x0817E300,0x100,0,false,0);
    shipSurveyWindow(r,d,0x0817F240,0xC0,1,d.guard,2);
    shipSurveyWindow(r,d,0x08215DC0,0x240,2,d.guard,2);
    shipSurveyWindow(r,d,PTR-0x20,0x80,3,d.guard,0);
    if(d.guard&&d.ownerValid)shipSurveyWindow(r,d,d.owner-0x24,0x100,4,true,0);
    if(!d.validSide[0]&&!d.validSide[1])return;
    if(d.guard) {
    for(unsigned k=0;k<2;++k) {
        U a=MAX+k*0xFC;
        shipSurveySeed(d,a-4,k,0);shipSurveySeed(d,a,k,0);
        shipSurveySeed(d,CUR+k*0xFC,k,0);
        shipSurveySeed(d,0x0817F25C+k*0x48,k,0);
    }
    shipSurveySeed(d,d.owner,0,0);shipSurveySeed(d,d.owner-0x24,0,0);
    }
    const TextRange ranges[]={{0x08100000,0x08230000},{0x08400000,0x08600000}};
    std::vector<uint8_t> buf(4096);
    for(const auto &rg:ranges)for(U p=rg.start;p<rg.end;p+=4096) {
        if(!r.read(p,buf.data(),4096)){++d.unread;continue;}++d.pages;
        for(unsigned i=0;i<4096;i+=4) {
            U x=name32(buf.data()+i);
            if(x!=d.cur[0]&&x!=d.cur[1]&&x!=d.max[0]&&x!=d.max[1])continue;
            if(i+44<=4096)shipSurveyFind(d,p+i,buf.data()+i,44);
            else {uint8_t tail[44];unsigned n=unsigned(std::min<uint64_t>(44,uint64_t(rg.end)-(p+i)));
                if(n>=8&&r.read(p+i,tail,n))shipSurveyFind(d,p+i,tail,n);}
        }
    }
    std::stable_sort(d.matches.begin(),d.matches.end(),[](const ShipMatch&a,const ShipMatch&b){return a.score>b.score;});
    // Only follow the best anchored matches, never memcpy a whole ship object or asset.
    unsigned saved[2]{};
    for(const auto &h:d.matches)if(h.score>=8&&saved[h.side]<12) {
        ++saved[h.side];
        shipSurveyWindow(r,d,h.addr-0x20,0xC0,5,d.guard,h.side);
        if(!d.guard)continue;
        shipSurveySeed(d,h.addr,h.side,1);
        if(h.kind==0){shipSurveySeed(d,h.addr+0x24,h.side,1);}
    }
    if(!d.guard)return;
    // Bounded first-level pointed-to metadata, no recursive pointer chasing.
    unsigned linked=0;
    for(const auto &s:d.seeds)if(s.kind==2&&linked<48&&shipSurveyRam(s.addr)) {
        shipSurveyWindow(r,d,s.addr,0x40,6,false,s.side);++linked;
    }
    std::sort(d.seeds.begin(),d.seeds.end(),[](const ShipSeed&a,const ShipSeed&b){return a.addr<b.addr;});
    if(d.seeds.empty())return;
    for(const auto &rg:ranges)for(U p=rg.start;p<rg.end;p+=4096) {
        if(!r.read(p,buf.data(),4096)){++d.refUnread;continue;}++d.refPages;
        for(unsigned i=0;i<4096;i+=4) {
            U v=name32(buf.data()+i);
            if(v<d.seeds.front().addr||v>d.seeds.back().addr)continue;
            auto it=std::lower_bound(d.seeds.begin(),d.seeds.end(),v,[](const ShipSeed&s,U a){return s.addr<a;});
            if(it==d.seeds.end()||it->addr!=v)continue;
            ++d.linkTotal;if(d.links.size()<384)d.links.push_back({p+i,v,it->kind,it->side});
        }
    }
}

struct NameHit { U address; uint16_t next; bool hasNext; };
struct NameResults {
    std::vector<NameHit> hits[NAME_KEYS];
    unsigned total[NAME_KEYS]{},zero[NAME_KEYS]{};
    unsigned scanned=0,skipped=0;
};
constexpr unsigned NAME_HIT_CAP=128;
// Every 2-byte-aligned spelling, including occurrences crossing a page boundary.
// Only the two observed bounded ranges, no reads from kernel or GPU registers.
static void nameScanRange(NameReader &r,U start,U end,NameResults &result) {
    if(!((start==NAME_STATIC_MIN&&end==NAME_STATIC_END)||
         (start==NAME_RAM_MIN&&end==NAME_RAM_END))) return;
    std::vector<uint8_t> bytes(4096+10);
    for(U a=start;a<end;a+=4096) {
        if(!r.read(a,bytes.data(),4096)) { ++result.skipped; continue; }
        ++result.scanned;
        unsigned available=4096;
        if(a+4096<end&&r.read(a+4096,bytes.data()+4096,10)) available+=10;
        for(unsigned i=0;i<4096;i+=2) {
            for(unsigned k=0;k<NAME_KEYS;++k) {
                const NameKey &key=nameKeys[k];
                unsigned len=key.length*2;
                if(i+len>available||!nameMatch(bytes.data()+i,key)) continue;
                bool has=i+len+2<=available;
                uint16_t next=has?name16(bytes.data()+i+len):0;
                ++result.total[k];
                if(has&&!next) ++result.zero[k];
                if(result.hits[k].size()<NAME_HIT_CAP)
                    result.hits[k].push_back(NameHit{a+i,next,has});
            }
        }
    }
}
struct NameSlot {
    U address,length,nextObject,linkedA,linkedB;
    uint16_t chars[9];
};
static bool readNameSlot(NameReader &r,U n,NameSlot &s) {
    if((n&3)||n<NAME_LAYOUT_MIN+0x18||n>NAME_LAYOUT_END-0x38) return false;
    uint8_t b[0x50];
    if(!r.read(n-0x18,b,sizeof(b))) return false;
    // Two observed allocator headers, size, self-relative links and capacity.
    if(name32(b+4)!=n+0x24||name32(b+8)!=0x5544||
       name32(b+0xC)!=0x14||name32(b+0x14)!=n+0x14||
       name32(b+0x2C)!=0x5544||name32(b+0x30)!=0xC14||
       name32(b+0x34)!=n-0x10||name32(b+0x3C)!=8||
       name32(b+0x38)!=n+0xC38) return false;
    U length=name32(b+0x40);
    if((length>>16)!=0xFFFF||(length&0xFFFF)>8) return false;
    length &= 0xFFFF;
    s.address=n; s.length=length;
    s.nextObject=name32(b+0x38);
    s.linkedA=name32(b+0x48); s.linkedB=name32(b+0x4C);
    for(unsigned i=0;i<9;++i) s.chars[i]=name16(b+0x18+i*2);
    if(s.chars[length]!=0) return false;
    for(unsigned i=0;i<length;++i) if(!s.chars[i]) return false;
    return true;
}
static bool nameSlotMatches(const NameSlot &s,U id) {
    for(const auto &key:nameKeys) if(key.id==id) {
        if(s.length!=key.length) return false;
        for(unsigned i=0;i<key.length;++i) if(s.chars[i]!=key.text[i]) return false;
        return true;
    }
    if(enemyKnown(id)) return s.length==1&&s.chars[0]==0x2D;
    return false;
}
struct NameLayout { NameSlot slots[3]; unsigned matches=0; unsigned skipped=0; };
static NameLayout findNameLayout(NameReader &r,const Crew &c) {
    NameLayout out{};
    std::vector<uint8_t> page(4096);
    for(U a=NAME_LAYOUT_MIN;a<NAME_LAYOUT_END;a+=4096) {
        if(!r.read(a,page.data(),4096)) { ++out.skipped; continue; }
        for(unsigned i=0;i<4096;i+=4) {
            if(name32(page.data()+i)!=0x5544) continue;
            U n=a+i+0x10; // first allocation header
            if(n+2*NAME_STRIDE>NAME_LAYOUT_END-0x38) continue;
            NameSlot s[3]{};
            bool good=true;
            for(unsigned j=0;j<3;++j) {
                if(!readNameSlot(r,n+j*NAME_STRIDE,s[j])||
                   !nameSlotMatches(s[j],c.id[j])) { good=false; break; }
            }
            if(!good) continue;
            if(++out.matches==1) for(unsigned j=0;j<3;++j) out.slots[j]=s[j];
        }
    }
    return out;
}

static bool crewDuplicate(const Crew &c,unsigned slot,U id) {
    for(unsigned i=0;i<3;++i) if(i!=slot&&c.id[i]==id) return true;
    return false;
}
// 0=success, 1=refused before write, 2=write/readback uncertain.
// Only one aligned 32-bit roster word is ever written.
static unsigned crewWrite(Memory &m,const Crew &old,unsigned slot,U value) {
    Crew now{};
    if(slot>=3||value>0xFF||!crewRead(m,now)||!crewSame(now,old)) return 1;
    U addr=CREW_BASE+4*slot;
    if(!m.writable(addr)||!eq(m,addr,old.id[slot])) return 1;
    if(old.id[slot]==value) return 0;
    Crew next=old; next.id[slot]=value;
    if(!m.write(addr,value)||!crewRead(m,now)||!crewSame(now,next)) return 2;
    return 0;
}
struct CrewUndo { bool active=false; U original=0,applied=0; };
struct CrewJournal {
    CrewUndo slot[3];
    bool fault=false;
    unsigned change(Memory &m,const Crew &old,unsigned n,U value) {
        if(fault||n>=3||!crewInput(value)||crewDuplicate(old,n,value)) return 1;
        CrewUndo &u=slot[n];
        if(u.active&&old.id[n]!=u.applied) return 1;
        unsigned result=crewWrite(m,old,n,value);
        if(result==2) fault=true;
        if(result==0&&old.id[n]!=value) {
            if(!u.active) u.original=old.id[n];
            u.applied=value;
            u.active=value!=u.original;
        }
        return result;
    }
    unsigned restore(Memory &m,const Crew &old,unsigned n) {
        if(fault||n>=3||!slot[n].active||old.id[n]!=slot[n].applied) return 1;
        CrewUndo &u=slot[n];
        if(crewDuplicate(old,n,u.original)) return 1;
        unsigned result=crewWrite(m,old,n,u.original);
        if(result==2) fault=true;
        if(result==0) u=CrewUndo();
        return result;
    }
};

// Enemy-side record, observed 0x4C bytes after the player's record.
// Read-only candidate discovery; no enemy memory writes.
constexpr U ENEMY_BASE=0x0817F2A4;
constexpr U ENEMY_MAX=0x08215EE8, ENEMY_CUR=0x08215F78, ENEMY_MIR=0x08215F7C;
struct Enemy { U id[4]; U max,cur; };
static bool enemySame(const Enemy &a,const Enemy &b) {
    for(unsigned i=0;i<4;++i) if(a.id[i]!=b.id[i]) return false;
    return a.max==b.max&&a.cur==b.cur;
}
static unsigned enemyRead(Memory &m,Enemy &e) {
    Snapshot s{};
    if(!battle(m,s)) return 1;
    // Cross-check the observed player and enemy battle records against
    // independently located HP mirrors. Either of the two HP words may
    // denote max HP; its exact order need not be assumed.
    if(!eq(m,0x0817F258,0x64)||
       (!eq(m,0x0817F28C,s.max)&&!eq(m,0x0817F290,s.max))) return 2;
    for(unsigned i=0;i<3;++i) {
        U id;
        if(!m.read(CREW_BASE+4*i,id)||id>0xFF||
           !eq(m,0x0817F25C+4*i,id)) return 2;
    }
    if(!m.read(ENEMY_MAX,e.max)||!m.read(ENEMY_CUR,e.cur)||
       !eq(m,ENEMY_MIR,e.cur)||!e.max||e.max>INT_MAX||!e.cur||e.cur>e.max||
       (!eq(m,0x0817F2D8,e.max)&&!eq(m,0x0817F2DC,e.max))) return 3;
    U a,b;
    if(!m.read(0x0817F2E0,a)||!m.read(0x0817F2E4,b)||
       !plausibleFloat(a)||!plausibleFloat(b)) return 4;
    bool usable=false;
    for(unsigned i=0;i<4;++i) {
        if(!m.read(ENEMY_BASE+4*i,e.id[i])||e.id[i]>0xFF) return 5;
        if(crewInput(e.id[i])) usable=true;
    }
    return usable?0:5;
}
struct EnemyLog {
    Enemy latest{};
    bool captured=false;
    bool seen[256]{};
    unsigned capture(Memory &m) {
        Enemy a{},b{};
        unsigned r=enemyRead(m,a);
        if(r) return r;
        r=enemyRead(m,b);
        if(r) return r;
        if(!enemySame(a,b)) return 6;
        latest=b; captured=true;
        for(unsigned i=0;i<4;++i)
            if(crewInput(b.id[i])) seen[b.id[i]]=true;
        return 0;
    }
};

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
// v0.4.7: ally-side retaliation via the verified enemy pending-damage queue.
// The native game update consumes the queue, clamps HP and refreshes the gauge.
// No direct HP writes, native calls, code patches or object extensions.
struct ReflectSnapshot {
    U root=0,side[2]={},model[2]={},instance[2]={};
    U type[2]={};
    U hp[2]={},max[2]={},hits=0;
};
enum ReflectRead { ReflectInvalid, ReflectWait, ReflectReady };
static bool reflectRam(U a,U size) {
    return !(a&3)&&a>=0x08100000&&uint64_t(a)+size<=0x08600000;
}
// v0.6.3: bounded snapshot reads for the hot battle checks; never
// cache memory permissions or contents across checks or game frames.
// A backend without a readable contiguous range falls back to guarded words.
template<U Bytes> struct ReflectWindow {
    Memory &m;U base;U words[Bytes/4];bool bulk;
    ReflectWindow(Memory &mem,U addr):m(mem),base(addr),bulk(mem.readSpan(addr,words,Bytes)){}
    bool read(U offset,U &v){
        if((offset&3)||offset>=Bytes)return false;
        if(bulk){v=words[offset/4];return true;}
        return m.read(base+offset,v);
    }
    bool eq(U offset,U value){U v=0;return read(offset,v)&&v==value;}
};
static ReflectRead reflectRead(Memory &m,U root,ReflectSnapshot &s,bool allowZeroHP=false) {
    s=ReflectSnapshot();s.root=root;
    if(!reflectRam(root,12)||!eq(m,SHIP_PARTS,SPECIAL_PARTS))return ReflectInvalid;
    ReflectWindow<8> sides(m,root+4);
    if(!sides.read(0,s.side[0])||!sides.read(4,s.side[1])||
       !reflectRam(s.side[0],0x140)||!reflectRam(s.side[1],0x140)||
       // v0.6.2: separate allocations (challenge log: +0x270).
       // Both ranges must be distinct and non-overlapping. Actual side
       // identity is validated by the ship flags, HP and queue pointers.
       !(uint64_t(s.side[0])+0x140<=s.side[1]||uint64_t(s.side[1])+0x140<=s.side[0]))return ReflectInvalid;
    bool sync=true;
    for(unsigned i=0;i<2;++i) {
        U base=i?SHIP_ENEMY:SHIP_PLAYER,peer=i?SHIP_PLAYER:SHIP_ENEMY;
        U flag=0,hp=0,mirror=0,max=0;
        ReflectWindow<0xE4> shipData(m,base);
        ReflectWindow<8> hpData(m,s.side[i]+0x11C);
        // The player still uses the normal runtime class, even with the
        // special hull. Only the enemy may use the verified special class.
        if(!shipData.read(0,s.type[i])||
           (i==0?s.type[i]!=SHIP_NORMAL_TABLE:!shipClass(s.type[i]))||
           !shipData.eq(0x2C,0x08151190)||
           !shipData.eq(0x50,peer)||!shipData.read(0x4C,flag)||((flag>>8)&0xFF)!=i||
           !shipData.read(4,s.model[i])||!reflectRam(s.model[i],4)||
           !shipData.read(0x58,s.instance[i])||
           !shipData.read(0x30,max)||!max||max>INT_MAX||
           !shipData.read(0xC0,hp)||!shipData.read(0xC4,mirror)||
           !hpData.read(0,s.hp[i])||!hpData.read(4,s.max[i])||
           s.max[i]!=max||s.hp[i]>max||hp>max||mirror>max||
           (!allowZeroHP&&(!s.hp[i]||!hp)))return ReflectInvalid;
        if(hp!=s.hp[i]||mirror!=hp)sync=false;
        if(i==0&&(!shipData.read(0xE0,s.hits)||s.hits>1000000))return ReflectInvalid;
    }
    return sync?ReflectReady:ReflectWait;
}
static bool reflectSameBattle(const ReflectSnapshot &a,const ReflectSnapshot &b) {
    return a.root==b.root&&a.side[0]==b.side[0]&&a.side[1]==b.side[1]&&
        a.type[0]==b.type[0]&&a.type[1]==b.type[1]&&
        a.model[0]==b.model[0]&&a.model[1]==b.model[1]&&
        a.instance[0]==b.instance[0]&&a.instance[1]==b.instance[1]&&
        a.max[0]==b.max[0]&&a.max[1]==b.max[1];
}
// Native queue object: side records at +0x14 and +0x30, each 0x1C bytes.
// +0x14/+0x30 are the corresponding HP-manager sides. Enemy pending/rate
// are +0x44/+0x48. Never replace nonzero pending damage or healing.
static bool reflectQueueRead(Memory &m,U queue,const ReflectSnapshot &s,U &pending,U &rate) {
    if(!reflectRam(queue,0x4C))return false;
    ReflectWindow<0x4C> w(m,queue);
    return w.eq(0,0x004284E4)&&w.eq(0x14,s.side[0])&&w.eq(0x30,s.side[1])&&
        w.read(0x44,pending)&&w.read(0x48,rate);
}
struct ReflectTrial {
    bool active=false,fault=false;
    U lastHits=0,next=12,remaining=0,wait=0,bursts=0,shots=0,lastEnemy=0,queue=0;
    U pollDelay=0;
    // Cumulative hit count permits a four-callback poll interval.
    // Keep the eight-callback pulse wait in real callback units.
    bool pollDue(){
        if(!active)return false;
        if(wait)--wait;
        if(pollDelay){--pollDelay;return false;}
        pollDelay=3;return true;
    }
    ReflectSnapshot battle;
    void stop(bool bad=false){active=false;fault=bad;remaining=0;}
    bool start(Memory &m,U root,U q) {
        ReflectSnapshot s;U pending=0,rate=0;
        if(reflectRead(m,root,s)!=ReflectReady||s.hits!=0||
           !reflectQueueRead(m,q,s,pending,rate))return false;
        *this=ReflectTrial();battle=s;queue=q;lastEnemy=s.hp[1];active=true;return true;
    }
    bool observe(Memory &m,U root,U q) {
        if(!active)return false;
        ReflectSnapshot s;ReflectRead r=reflectRead(m,root,s);
        U pending=0,rate=0;
        if(r==ReflectInvalid||!reflectSameBattle(battle,s)||q!=queue||
           !reflectQueueRead(m,q,s,pending,rate)||s.hits<lastHits||
           s.hits-lastHits>128){stop();return false;}
        lastHits=s.hits;lastEnemy=s.hp[1];
        if(!remaining&&lastHits>=next){remaining=5;next+=12;++bursts;wait=0;}
        if(!remaining)return false;
        return r==ReflectReady&&wait==0&&pending==0;
    }
    // The callback uses the native queue, not HP itself. Stage the rate while
    // pending is zero, then commit pending. Native rendering follows naturally.
    bool apply(Memory &m,U root,U q) {
        if(!active||!remaining||wait)return false;
        ReflectSnapshot s;ReflectRead r=reflectRead(m,root,s);
        U pending=0,rate=0;
        if(r==ReflectInvalid||!reflectSameBattle(battle,s)||q!=queue||
           !reflectQueueRead(m,q,s,pending,rate)||s.hits<lastHits||
           s.hits-lastHits>128){stop();return false;}
        if(r!=ReflectReady||pending!=0)return false;
        const U p=q+0x44, a=q+0x48, amount=50;
        if(!m.writable(p)||!m.writable(a)){stop(true);return false;}
        if(!eq(m,p,0))return false;
        // 50 per native update: one visible HP change for each queued pulse.
        if(rate!=amount&&(!m.write(a,amount)||!eq(m,a,amount))){
            stop(true);return false;
        }
        // Check queue identity, HP manager and zero pending again before commit.
        if(!eq(m,root+8,s.side[1])||!reflectQueueRead(m,q,s,pending,rate)||
           pending!=0||rate!=amount){stop(true);return false;}
        if(!m.write(p,amount)){stop(true);return false;}
        // Zero or a partial positive amount is valid if native consumption
        // occurred before readback. Never retry a possibly consumed pulse.
        if(!m.read(p,pending)||pending>amount){stop(true);return false;}
        --remaining;++shots;wait=8;
        return true;
    }
};
// v0.5.3: verified ordinary launch states, including both observed +0xA8 values.
static U ammoLaunchFrame(const U *w) {
    auto near=[](U v,float n,float tol){float f=number(v);return std::isfinite(f)&&std::fabs(f-n)<=tol;};
    if(!(w[0]==0x00447FA0&&w[1]==0x004B7394&&w[2]==0x00424B7C&&
        w[0xF0/4]==0x0044CCCC&&w[0xF4/4]==0x24&&w[0xF8/4]==0x2E&&
        (near(w[0x14/4],5.5f,0.10f)||near(w[0x14/4],8.5f,0.10f))&&
        w[0x14/4]==w[0x20/4]&&w[0x24/4]==0x3F800000&&
        w[0x28/4]==0&&w[0x2C/4]==0&&w[0x3C/4]==0x3E19999A&&
        (w[0xA8/4]==6||w[0xA8/4]==7)&&
        w[0x1F4/4]==0x3E99999A&&w[0x1F8/4]==0x3D4CCCCD&&w[0x1FC/4]==0))return 0;
    const float x[]={0.25f,0.40f,0.55f,0.70f};
    const float y[]={1.80f,2.00f,2.15f,2.25f};
    const float vy[]={0.0f,0.20f,0.15f,0.10f};
    for(U f=1;f<=3;++f)if(near(w[0x0C/4],x[f],0.015f)&&near(w[0x10/4],y[f],0.015f)&&
        near(w[0x18/4],x[f-1],0.015f)&&near(w[0x1C/4],y[f-1],0.015f)&&
        near(w[0x60/4],vy[f],0.015f)&&near(w[0x1F0/4],vy[f],0.001f))return f;
    return 0;
}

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
    bool readSpan(U a,U *out,U size) override {
        if(!out||!size||size>0x200||(size&3)||(a&3)||
           a<0x08100000||uint64_t(a)+size>0x08600000)return false;
        MemInfo info;PageInfo page;
        if(R_FAILED(svcQueryMemory(&info,&page,a))||
           !(static_cast<U>(info.perm)&MEMPERM_READ)||a<info.base_addr||
           uint64_t(a)+size>uint64_t(info.base_addr)+info.size)return false;
        std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(a)),size);return true;
    }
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
        case 9: return "戦闘ポインタの参照元不一致";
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

ship::Equip equipOriginal{}, equipApplied{};
bool equipUndo=false;
bool readDisplayed(U &n,const char *label,U example) {
    Keyboard kb(label); kb.IsHexadecimal(false);
    n=example;
    return kb.Open(n,example)==0&&n>0&&n<=100000;
}
void equipApplyCommon(bool automatic) {
    if(engine.armed) { MessageBox("先に自動反映を停止してください。")(); return; }
    if(equipUndo) { MessageBox("前回の変更を戻すか、再起動してから実行してください。")(); return; }
    if(!MessageBox(automatic?
        "装備画面でのみ実行してください。\n現在値を自動取得します。\nセーブに残る可能性があります。":
        "装備画面でのみ実行してください。\nセーブに残る可能性があります。\n現在の表示値を入力します。",DialogType::DialogYesNo)()) return;
    ship::Equip old,screen,next;
    if(!ship::equipRead(memory,old)) { MessageBox("装備データ不一致：変更なし")(); return; }
    ship::Display display{};
    if(automatic) {
        if(!ship::displayFind(memory,display)) {
            MessageBox("表示値を特定できません。\n書き込みはしていません。\n手動反映を使用してください。")(); return;
        }
        screen=display.shown;
    } else if(!readDisplayed(screen.hp,"装備画面に表示されているHP",2150)||
       !readDisplayed(screen.atk,"装備画面に表示されているこうげき",260)||
       !readDisplayed(screen.spd,"装備画面に表示されているはやさ",160)) return;
    ship::Equip target{engine.cfg.hp,engine.cfg.atk,engine.cfg.spd};
    if(!ship::equipTarget(old,screen,target,next)) {
        MessageBox("試作版の範囲外、または内部値が負になります。\nHP 1～30000 / 攻撃 1～5000 / 速度 1～1000")(); return;
    }
    std::string s=automatic?"取得値が実際の表示と同じ時だけYes。\n":"3項目を一度だけ変更します。\n";
    s+="HP: "+std::to_string(screen.hp)+" → "+std::to_string(target.hp);
    s+="\n攻撃: "+std::to_string(screen.atk)+" → "+std::to_string(target.atk);
    s+="\n速度: "+std::to_string(screen.spd)+" → "+std::to_string(target.spd);
    if(!MessageBox(s,DialogType::DialogYesNo)()) return;
    if(automatic&&!ship::displaySame(memory,display)) {
        MessageBox("表示データが変化しました。変更なし")(); return;
    }
    unsigned result=ship::equipWrite(memory,old,next);
    if(result==0) {
        equipOriginal=old; equipApplied=next; equipUndo=true;
        MessageBox("装備データ変更済み。\nメニューを閉じて表示を確認してください。\nまだセーブしないでください。")();
    } else if(result==1) MessageBox("変更を中止しました。")();
    else MessageBox("書き込み／復元を確認できません。\nセーブせず再起動してください。")();
}
void equipApply(MenuEntry*) { equipApplyCommon(false); }
void equipAuto(MenuEntry*) { equipApplyCommon(true); }
void equipRestore(MenuEntry*) {
    if(engine.armed||!equipUndo) { MessageBox("自動反映を停止し、復元可能な変更を確認してください。")(); return; }
    if(!MessageBox("装備画面にいることを確認し、\n今回の変更前に戻しますか？",DialogType::DialogYesNo)()) return;
    unsigned result=ship::equipWrite(memory,equipApplied,equipOriginal);
    if(result==0) {
        equipUndo=false; MessageBox("変更前の内部値に戻しました。")();
    } else MessageBox("復元を確認できません。\nセーブせず再起動してください。")();
}

ship::CrewJournal crewJournal;
static std::string crewHex(U id) {
    char buf[12]; std::snprintf(buf,sizeof(buf),"%02lX",(unsigned long)id);
    return std::string(buf);
}
// Session-only plugin labels and native name display cache.
static std::string aliases[256], tableNames[256], nativeNames[256];
static std::string crewLabel(U id) {
    std::string name=ship::crewName(id);
    if(id<=0xFF) {
        if(!nativeNames[id].empty()) name=nativeNames[id];
        else if(!aliases[id].empty()) name=aliases[id];
        else if(!tableNames[id].empty()) name=tableNames[id];
    }
    return crewHex(id)+" ("+std::to_string(id)+") "+name;
}
void crewReport(MenuEntry*) {
    ship::Crew now{};
    if(!ship::crewRead(memory,now)) {
        MessageBox("仲間データ不一致。\n港の仲間画面で確認してください。")(); return;
    }
    std::string msg="仲間ID：HEX（10進数）";
    for(unsigned i=0;i<3;++i) {
        msg+="\n"+std::to_string(i+1)+": "+crewLabel(now.id[i]);
    }
    MessageBox box(msg);
    box();
}
bool crewReady(ship::Crew &now) {
    if(engine.armed) { MessageBox("先に自動反映を停止してください。")(); return false; }
    if(crewJournal.fault) { MessageBox("書き込み確認に失敗しています。\nセーブせず再起動してください。")(); return false; }
    if(!MessageBox("港の仲間変更画面でのみ実行。\nセーブに残る可能性があります。\n続けますか？",DialogType::DialogYesNo)()) return false;
    if(!ship::crewRead(memory,now)) { MessageBox("仲間データ不一致：変更なし")(); return false; }
    return true;
}
void crewResult(unsigned result) {
    if(result==0) MessageBox("変更済み。仲間画面を開き直してください。\nまだセーブしないでください。")();
    else if(result==1) MessageBox("データ不一致・重複などのため中止。\n書き込みはしていません。")();
    else MessageBox("書き込み結果を確認できません。\n仲間変更を停止しました。\nセーブせず再起動してください。")();
}
static bool crewApplyId(const ship::Crew &now,unsigned n,U id) {
    if(n>=3||!ship::crewInput(id)) { MessageBox("01～FEを入力してください。")(); return false; }
    if(crewJournal.slot[n].active&&crewJournal.slot[n].applied!=now.id[n]) {
        MessageBox("前回の変更後に値が変わっています。\nセーブせず再起動してください。")(); return false;
    }
    if(id==now.id[n]) { MessageBox("変更なし")(); return false; }
    if(ship::crewDuplicate(now,n,id)) { MessageBox("同じIDの仲間は重複指定できません。")(); return false; }
    if(!ship::crewKnown(id)&&!MessageBox("味方としては未確認のIDです。\nフリーズやセーブ破損の恐れがあります。\n試しますか？",DialogType::DialogYesNo)()) return false;
    std::string msg=std::to_string(n+1)+"人目を変更します。\n"+crewLabel(now.id[n])+"\n → "+crewLabel(id)+"\nセーブしないでください。";
    if(!MessageBox(msg,DialogType::DialogYesNo)()) return false;
    unsigned result=crewJournal.change(memory,now,n,id);
    crewResult(result);
    return result==0;
}
void crewEdit(unsigned n) {
    ship::Crew now{};
    if(!crewReady(now)) return;
    Keyboard kb("仲間ID（16進数 01～FE）\n敵専用テスト済み：48/4C/54/55/56\n現在："+crewLabel(now.id[n]));
    kb.IsHexadecimal(true);
    U id=now.id[n];
    if(kb.Open(id,now.id[n])!=0) return;
    crewApplyId(now,n,id);
}
void crew1(MenuEntry*) { crewEdit(0); }
void crew2(MenuEntry*) { crewEdit(1); }
void crew3(MenuEntry*) { crewEdit(2); }
void crewRestore(MenuEntry*) {
    ship::Crew now{};
    if(!crewReady(now)) return;
    Keyboard kb("復元する仲間枠",std::vector<std::string>{"1人目","2人目","3人目"});
    int n=kb.Open();
    if(n<0||n>=3) return;
    const ship::CrewUndo &u=crewJournal.slot[n];
    if(!u.active||now.id[n]!=u.applied) { MessageBox("復元できる変更がありません。\nまたは変更後のIDが一致しません。")(); return; }
    if(!MessageBox(crewLabel(u.applied)+"\n → "+crewLabel(u.original)+"\n変更前に戻しますか？",DialogType::DialogYesNo)()) return;
    crewResult(crewJournal.restore(memory,now,unsigned(n)));
}
ship::EnemyLog enemyLog;
static std::string catalogLabel(U id) {
    std::string label=crewLabel(id);
    if(ship::crewKnown(id)) label+=" [確認済]";
    else if(enemyLog.seen[id]||ship::historicalCandidate(id)) label+=" [敵候補]";
    else label+=" [未検証]";
    return label;
}
static bool pickCatalog(U &selected,unsigned mode) {
    std::vector<U> ids;
    if(mode==2) {
        std::vector<std::string> pages;
        for(unsigned p=0;p<16;++p) {
            std::vector<U> page=ship::catalogPage(p);
            pages.push_back(crewHex(page.front())+" - "+crewHex(page.back()));
        }
        Keyboard pagePicker("ID範囲（存在未確認の値も含む）",pages);
        int page=pagePicker.Open();
        if(page<0||page>=16) return false;
        ids=ship::catalogPage(unsigned(page));
    } else {
        for(U id=1;id<=0xFE;++id) {
            if(mode==0&&ship::crewKnown(id)) ids.push_back(id);
            if(mode==1&&(ship::enemyKnown(id)||ship::historicalCandidate(id)||enemyLog.seen[id])) ids.push_back(id);
        }
    }
    if(ids.empty()) return false;
    std::vector<std::string> choices;
    for(U id:ids) choices.push_back(catalogLabel(id));
    Keyboard picker("ID：HEX（10進数）・確認状態",choices);
    int n=picker.Open();
    if(n<0||unsigned(n)>=ids.size()) return false;
    selected=ids[n];
    return true;
}
static void catalogDetail(U id) {
    std::string msg=crewLabel(id);
    if(ship::enemyKnown(id)) msg+="\n敵専用：味方動作確認済み";
    else if(ship::crewKnown(id)) msg+="\n通常仲間：確認済み";
    else if(enemyLog.seen[id]||ship::historicalCandidate(id)) msg+="\n敵側取得候補：味方未検証";
    else msg+="\n存在・味方動作とも未確認";
    if(id<=0xFF&&!aliases[id].empty()) msg+="\n表示名は仮名（起動中のみ）";
    MessageBox box(msg); box();
}
void crewIds(MenuEntry*) {
    U id;
    if(pickCatalog(id,0)) catalogDetail(id);
}
static std::string enemyLabel(U id) {
    std::string label=crewLabel(id);
    if(id==0||id==0xFF) label+="（コピー不可）";
    return label;
}
static void enemyShow() {
    if(!enemyLog.captured) { MessageBox("まだ敵側IDを取得していません。")(); return; }
    const ship::Enemy &e=enemyLog.latest;
    std::string msg="敵側ID候補（直近） HP:"+std::to_string(e.max);
    const char *roles[]={"リーダー候補","仲間1候補","仲間2候補","仲間3候補"};
    for(unsigned i=0;i<4;++i) msg+="\n"+std::string(roles[i])+": "+enemyLabel(e.id[i]);
    MessageBox box(msg); box();
}
void enemyCapture(MenuEntry*) {
    if(engine.armed) { MessageBox("自動反映を停止してから取得してください。")(); return; }
    unsigned result=enemyLog.capture(memory);
    if(result==0) { enemyShow(); return; }
    const char *why[]={"OK","戦闘データ不一致","味方データ不一致","敵HP不一致","敵の性能値不一致","敵ID不一致","取得中に変化"};
    std::string msg="敵ID取得失敗："+std::string(why[result])+"\n過去の取得結果は維持します。\n書き込みはしていません。";
    MessageBox box(msg); box();
}
void enemyLast(MenuEntry*) { enemyShow(); }
static void copySelected(U id) {
    if(!ship::crewInput(id)) { MessageBox("コピーできないIDです。")(); return; }
    ship::Crew now{};
    if(!crewReady(now)) return;
    std::vector<std::string> options;
    for(unsigned i=0;i<3;++i) options.push_back(std::to_string(i+1)+": "+crewLabel(now.id[i]));
    Keyboard kb("コピー先の味方枠",options);
    int n=kb.Open();
    if(n<0||n>=3) return;
    crewApplyId(now,unsigned(n),id);
}
void enemyCopy(MenuEntry*) {
    if(!enemyLog.captured) { MessageBox("先に船バトルで敵側IDを取得してください。")(); return; }
    std::vector<std::string> choices;
    const char *roles[]={"リーダー候補","仲間1候補","仲間2候補","仲間3候補"};
    for(unsigned i=0;i<4;++i) choices.push_back(std::string(roles[i])+": "+enemyLabel(enemyLog.latest.id[i]));
    Keyboard kb("コピーする敵ID候補",choices);
    int n=kb.Open();
    if(n<0||n>=4) return;
    copySelected(enemyLog.latest.id[n]);
}
static bool chooseCatalog(U &id) {
    Keyboard kb("一覧の種類",std::vector<std::string>{
        "動作確認済み", "敵専用・敵側取得候補", "全ID候補（01～FE）"});
    int mode=kb.Open();
    return mode>=0&&mode<3&&pickCatalog(id,unsigned(mode));
}
void crewCatalog(MenuEntry*) {
    U id;
    if(!chooseCatalog(id)) return;
    catalogDetail(id);
    if(!MessageBox("選択したID："+crewLabel(id)+"\n港の仲間枠へコピーしますか？",DialogType::DialogYesNo)()) return;
    copySelected(id);
}
void crewBrowse(MenuEntry*) {
    U id;
    if(chooseCatalog(id)) catalogDetail(id);
}
void crewAlias(MenuEntry*) {
    U id;
    if(!chooseCatalog(id)) return;
    Keyboard action("表示名："+crewLabel(id),std::vector<std::string>{
        "仮名を入力（英数字）", "仮名を解除"});
    int n=action.Open();
    if(n==1) aliases[id].clear();
    else if(n==0) {
        Keyboard kb("プラグイン内の仮名（半角16文字まで）");
        kb.SetMaxLength(16);
        std::string name;
        if(kb.Open(name)!=0) return;
        if(!ship::aliasValid(name)) {
            MessageBox("半角の英数字・記号で入力してください。")(); return;
        }
        aliases[id]=name;
    } else return;
    std::string msg=crewLabel(id)+"\nプラグイン内だけの表示です。\n再起動で仮名は消えます。";
    MessageBox box(msg); box();
}

// Bounded reader and dedicated five-entry pointer writer. Game must be paused.
// Never call CheckAddress/ProtectRegion for this path; no permission changes.
class GameNameReader final: public ship::NativeIO {
public:
    bool read(U a,void *out,U size) override {
        if(!size||!out||!Process::IsPaused()) return false;
        uint64_t end=uint64_t(a)+size;
        if(!((a>=ship::NAME_STATIC_MIN&&end<=ship::NAME_STATIC_END)||
             (a>=ship::NAME_RAM_MIN&&end<=ship::NAME_RAM_END)||
             (a>=ship::NATIVE_BASE&&end<=ship::nativeAddress(ship::NATIVE_LAST)+4)||ship::tacticReadAllowed(a,size))) return false;
        MemInfo info; PageInfo page;
        if(R_FAILED(svcQueryMemory(&info,&page,a))) return false;
        if(!(static_cast<U>(info.perm)&1)||a<info.base_addr||
           end>uint64_t(info.base_addr)+info.size) return false;
        // The plugin executes inside the game address space (CTRPF).
        // The whole requested span has been checked for read permission.
        std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(a)),size);
        return true;
    }

    unsigned writePointer(U a,U expected,U value) override {
        bool allowed=false;
        for(U id:ship::nativeIds) if(a==ship::nativeAddress(id)) allowed=true;
        if(!allowed||!Process::IsPaused()) return 1;
        MemInfo info; PageInfo page;
        if(R_FAILED(svcQueryMemory(&info,&page,a))||
           (static_cast<U>(info.perm)&3)!=3||a<info.base_addr||
           uint64_t(a)+4>uint64_t(info.base_addr)+info.size) return 1;
        U old;
        if(!ship::nativeWord(*this,a,old)||old!=expected) return 1;
        *reinterpret_cast<volatile U*>(uintptr_t(a))=value;
        U actual;
        return ship::nativeWord(*this,a,actual)&&actual==value?0:2;
    }
};
GameNameReader nameMemory;
ship::NativeJournal nativeJournal;
// Static session-lifetime memory: never point to a temporary keyboard string.
// Each edit uses a fresh buffer; previously referenced strings are never overwritten.
alignas(4) static uint16_t nativeBuffers[5][16][10]{};
static unsigned nativeUsed[5]{};
static ship::NativeText currentNames[5];

ship::NameResults nameResults;
ship::NameLayout lastNameLayout{};
ship::Crew nameLayoutCrew{};
bool nameScanReady=false, nameLayoutReady=false;
static bool nameDiagnosticReady(bool roster,ship::Crew *c=nullptr) {
    if(engine.armed) { MessageBox("先に自動反映を停止してください。")(); return false; }
    if(!Process::IsPaused()) { MessageBox("ゲーム停止状態を確認できません。診断を中止します。")(); return false; }
    if(roster&&(!c||!ship::crewRead(memory,*c))) {
        MessageBox("港の仲間編成画面で実行してください。")(); return false;
    }
    return true;
}

static bool nativeReady() {
    if(!nameDiagnosticReady(false)) return false;
    if(nativeJournal.fault) { MessageBox("名前変更を停止しました。セーブせずゲームを再起動してください。")(); return false; }
    if(!ship::nativeGuard(nameMemory)) { MessageBox("名前テーブルが実機確認値と一致しません。変更しません。")(); return false; }
    return true;
}
static int chooseNative(const char *prompt) {
    std::vector<std::string> items;
    for(U id:ship::nativeIds) {
        int i=ship::nativeIndex(id);
        items.push_back(crewLabel(id)+(nativeJournal.active[i]?" [変更中]":""));
    }
    Keyboard kb(prompt,items);
    int n=kb.Open(); return n>=0&&n<5?n:-1;
}
static void nativeResult(unsigned rc,const char *success) {
    if(rc==0) { MessageBox box(success); box(); }
    else if(rc==1) MessageBox("アドレス・元の値・書込権限の確認に失敗しました。書き込み中止。")();
    else MessageBox("書き込み結果を確認できません。セーブせず再起動してください。")();
}
static bool nativeBufferPointer(uint16_t *p,U &out) {
    uintptr_t a=reinterpret_cast<uintptr_t>(p);
    if(!a||a>UINT32_MAX||(a&1)) return false;
    out=U(a);
    MemInfo info; PageInfo page;
    if(R_FAILED(svcQueryMemory(&info,&page,out))) return false;
    return (static_cast<U>(info.perm)&1)&&out>=info.base_addr&&
        uint64_t(out)+20<=uint64_t(info.base_addr)+info.size;
}
void nativeSet(MenuEntry*) {
    if(!nativeReady()) return;
    int i=chooseNative("名前を変更する敵専用ID"); if(i<0) return;
    U id=ship::nativeIds[i];
    if(nativeJournal.active[i]) { MessageBox("先にこのIDの名前を元に戻してください。")(); return; }
    Keyboard mode("ゲーム内表示名（試作）",std::vector<std::string>{
        "既存名：ガメゴン（確認済み方式）","既存名：ゴースト","半角文字（最大8）","日本語：UTF16 16進数（最大8文字）"});
    int m=mode.Open(); if(m<0||m>3) return;
    ship::NativeText t; U ptr=0;
    std::string name;
    if(m<2) {
        ptr=m==0?0x00488AE8:0x00488968;
        ship::nativeParse(m==0?"30AC30E130B430F3":"30B430FC30B930C8",true,t);
        name=ship::nativeUtf8(t);
    }
    else {
        Keyboard kb(m==2?"半角1～8文字":"UTF16：例 30AB30E1（カメ）");
        kb.SetMaxLength(m==2?8:32);
        std::string input;
        if(kb.Open(input)!=0) return;
        if(!ship::nativeParse(input,m==3,t)) { MessageBox("入力形式が正しくありません。")(); return; }
        name=ship::nativeUtf8(t);
        if(nativeUsed[i]>=16) { MessageBox("このIDの自由入力は1起動16回までです。再起動してください。")(); return; }
        uint16_t *buf=nativeBuffers[i][nativeUsed[i]];
        if(!nativeBufferPointer(buf,ptr)) { MessageBox("名前用メモリを確認できません。")(); return; }
    }
    std::string msg=crewHex(id)+" → "+name+"\nゲーム内の名前参照を変更します。\nセーブせず試し、終了前に復元してください。";
    if(!MessageBox(msg,DialogType::DialogYesNo)()) return;
    if(!nativeReady()) return;
    if(m>=2) {
        uint16_t *buf=nativeBuffers[i][nativeUsed[i]++];
        std::memcpy(buf,t.chars,sizeof(t.chars));
    }
    unsigned rc=nativeJournal.set(nameMemory,id,ptr);
    if(rc==0) { nativeNames[id]=name; currentNames[i]=t; nameLayoutReady=false; }
    nativeResult(rc,"変更しました。港の仲間画面を閉じ、開き直して確認してください。");
}
void nativeRestore(MenuEntry*) {
    if(!nativeReady()) return;
    int i=chooseNative("名前を元に戻すID"); if(i<0) return;
    U id=ship::nativeIds[i];
    if(!nativeJournal.active[i]) { MessageBox("この起動中の変更はありません。")(); return; }
    if(!MessageBox("このIDの名前を「-」に戻しますか？",DialogType::DialogYesNo)()) return;
    if(!nativeReady()) return;
    unsigned rc=nativeJournal.restore(nameMemory,id);
    if(rc==0) { nativeNames[id].clear(); tableNames[id].clear(); currentNames[i]=ship::NativeText{}; nameLayoutReady=false; }
    nativeResult(rc,"元に戻しました。仲間画面を開き直してください。");
}
void nativeScan(MenuEntry*) {
    if(!nativeReady()) return;
    unsigned found=0;
    for(U id=1;id<=ship::NATIVE_LAST;++id) {
        if(!nativeNames[id].empty()) continue;
        U ptr; std::string name;
        tableNames[id].clear();
        if(ship::nativeWord(nameMemory,ship::nativeAddress(id),ptr)&&
           ship::nativePoolText(nameMemory,ptr,name)&&name!="-") { tableNames[id]=name; ++found; }
    }
    MessageBox("名前取得："+std::to_string(found)+"件\n対象：ID 01～5B\n全ID一覧に反映しました。存在・仲間化は未確認です。")();
}
void nativeStatus(MenuEntry*) {
    std::string msg="今回の名前変更";
    for(unsigned i=0;i<5;++i) {
        U id=ship::nativeIds[i];
        msg+="\n"+crewHex(id)+": "+(nativeJournal.active[i]?"変更中 "+nativeNames[id]:std::string("未変更"));
    }
    if(nativeJournal.fault) msg+="\n異常：再起動してください";
    MessageBox box(msg); box();
}


// Two alternating SD files; write and verify the inactive copy first.
// Deliberately separate from the game's save data.
static const char *profilePaths[2]={
    "/luma/plugins/000400000005C300/shipnames.a",
    "/luma/plugins/000400000005C300/shipnames.b"
};
static int profileSlot=-1;
static bool profileLoaded=false,profileError=false;
static ship::NativeProfile savedProfile;
static std::string profileStatus="未読込";
static int profileReadFile(int slot,ship::NativeProfile &p) {
    int exists=File::Exists(profilePaths[slot]);
    if(exists==0) return 0;
    if(exists!=1) return -1;
    File f;
    if(File::Open(f,profilePaths[slot],File::READ)!=0) return -1;
    uint8_t raw[ship::PROFILE_SIZE];
    bool ok=f.GetSize()==sizeof(raw)&&f.Read(raw,sizeof(raw))==0;
    if(f.Close()!=0) ok=false;
    return ok&&ship::profileDecode(raw,p)?1:-1;
}
static bool profileLoad() {
    ship::NativeProfile a,b;
    int ra=profileReadFile(0,a),rb=profileReadFile(1,b);
    profileLoaded=true; profileSlot=-1; savedProfile=ship::NativeProfile{};
    // A damaged copy could be a newer clear operation: never auto-load stale data.
    profileError=ra<0||rb<0||(ra==1&&rb==1&&a.generation==b.generation);
    if(profileError) { profileStatus="SD設定異常：自動適用停止"; return false; }
    if(ra==1&&(rb!=1||a.generation>b.generation)) { savedProfile=a; profileSlot=0; }
    else if(rb==1) { savedProfile=b; profileSlot=1; }
    profileStatus=profileSlot<0?"保存なし":"読込済み";
    return true;
}
static bool profileWrite(const ship::NativeProfile &requested) {
    if(!profileLoaded&&!profileLoad()) return false;
    if(profileError||savedProfile.generation==UINT32_MAX) return false;
    ship::NativeProfile next=requested; next.generation=savedProfile.generation+1;
    uint8_t raw[ship::PROFILE_SIZE]; if(!ship::profileEncode(next,raw)) return false;
    int target=profileSlot==0?1:0;
    File f;
    if(File::Open(f,profilePaths[target],File::RWC|File::TRUNCATE|File::SYNC)!=0) {profileLoaded=false;return false;}
    bool ok=f.Write(raw,sizeof(raw))==0;
    if(ok) ok=f.Flush()==0;
    if(f.Close()!=0) ok=false;
    ship::NativeProfile check; uint8_t back[ship::PROFILE_SIZE];
    if(!ok||profileReadFile(target,check)!=1||!ship::profileEncode(check,back)||
       std::memcmp(raw,back,sizeof(raw))) { profileLoaded=false; profileStatus="保存確認失敗"; return false; }
    savedProfile=next; profileSlot=target; profileStatus="保存済み"; return true;
}
static unsigned applyProfileOne(unsigned i,const ship::NativeText &t) {
    if(!t.length||!ship::profileNameValid(t)||nativeJournal.active[i]||nativeUsed[i]>=16) return 1;
    uint16_t *buf=nativeBuffers[i][nativeUsed[i]];
    U ptr; if(!nativeBufferPointer(buf,ptr)) return 1;
    ++nativeUsed[i]; std::memcpy(buf,t.chars,sizeof(t.chars));
    U id=ship::nativeIds[i];
    unsigned rc=nativeJournal.set(nameMemory,id,ptr);
    if(rc==0) { currentNames[i]=t; nativeNames[id]=ship::nativeUtf8(t); nameLayoutReady=false; }
    return rc;
}
static void profileApply() {
    if(!profileLoaded&&!profileLoad()) return;
    if(profileError) return;
    if(profileSlot<0) { profileStatus="保存なし"; return; }
    if(!Process::IsPaused()||engine.armed||nativeJournal.fault||!ship::nativeGuard(nameMemory)) {
        profileStatus="適用保留：メニューで再適用"; return;
    }
    unsigned done=0,skip=0;
    for(unsigned i=0;i<5;++i) if(savedProfile.names[i].length) {
        if(nativeJournal.active[i]) {
            if(currentNames[i].length==savedProfile.names[i].length&&
               !std::memcmp(currentNames[i].chars,savedProfile.names[i].chars,sizeof(currentNames[i].chars))) ++done;
            else ++skip;
            continue;
        }
        unsigned rc=applyProfileOne(i,savedProfile.names[i]);
        if(!rc) ++done; else ++skip;
        if(rc==2) { profileStatus="適用異常：セーブせず再起動"; return; }
    }
    profileStatus="適用 "+std::to_string(done)+"件 / 保留 "+std::to_string(skip)+"件";
}
void profileFirstOpening() { if(profileLoad()) profileApply(); }
void profileSave(MenuEntry*) {
    if(!nativeReady()) return;
    ship::NativeProfile p; unsigned count=0;
    for(unsigned i=0;i<5;++i) if(nativeJournal.active[i]) {
        U actual;
        if(!ship::nativeWord(nameMemory,ship::nativeAddress(ship::nativeIds[i]),actual)||
           actual!=nativeJournal.active[i]||!currentNames[i].length||!ship::profileNameValid(currentNames[i])) {
            MessageBox("変更中の名前が現在の参照と一致しません。保存中止。")(); return;
        }
        p.names[i]=currentNames[i]; ++count;
    }
    if(!count) { MessageBox("変更中の名前がありません。削除は保存名の消去を選んでください。")(); return; }
    if(!MessageBox("現在変更中の"+std::to_string(count)+"件で保存設定を置き換えます。\n次回起動後の最初のSELECTで再適用しますか？",DialogType::DialogYesNo)()) return;
    if(profileWrite(p)) MessageBox("SDに保存しました。仲間画面を開き直して確認してください。")();
    else MessageBox("SD保存失敗。設定ファイルの状態を確認してください。")();
}
void profileManual(MenuEntry*) {
    if(!nativeReady()) return;
    if(profileLoad()) profileApply();
    MessageBox box(profileStatus+"\n仲間画面を開き直してください。"); box();
}
void profileClear(MenuEntry*) {
    if(!MessageBox("保存設定のみ消去しますか？\n現在変更中の名前は別途復元してください。",DialogType::DialogYesNo)()) return;
    ship::NativeProfile empty;
    if(profileWrite(empty)) MessageBox("保存名を消去しました。次回の自動適用なし。")();
    else MessageBox("消去失敗：SD設定ファイルを確認してください。")();
}
void profileReport(MenuEntry*) {
    if(!profileLoaded) profileLoad();
    std::string msg=profileStatus;
    for(unsigned i=0;i<5;++i) msg+="\n"+crewHex(ship::nativeIds[i])+": "+(savedProfile.names[i].length?ship::nativeUtf8(savedProfile.names[i]):"未保存");
    MessageBox box(msg); box();
}
void abilityRecord(MenuEntry*) {
    if(!nativeReady()) return;
    U id; if(!chooseCatalog(id)||id>ship::NATIVE_LAST) return;
    // Search original pointer; native name changes do not change this table's records.
    U expected;
    int i=ship::nativeIndex(id);
    if(i>=0) expected=ship::NATIVE_DASH;
    else if(!ship::nativeWord(nameMemory,ship::nativeAddress(id),expected)) return;
    auto results=ship::abilityCandidates(nameMemory,id,expected);
    if(results.empty()) { MessageBox("構造候補が見つかりません。読み取りのみ。")(); return; }
    std::vector<std::string> choices;
    for(const auto &r:results) choices.push_back(hex8(r.a)+"  "+hex8(r.word[2]));
    Keyboard kb("ID "+crewHex(id)+" の構造候補（読取のみ）",choices);
    int n=kb.Open(); if(n<0||unsigned(n)>=results.size()) return;
    const auto &r=results[n]; std::string msg="候補: "+hex8(r.a);
    for(unsigned j=0;j<7;++j) msg+="\n+"+crewHex(j*4)+": "+hex8(r.word[j]);
    MessageBox box(msg); box();
}
constexpr U TACTIC_START=0x0817E300, TACTIC_SIZE=0x200;
static uint8_t tacticBefore[TACTIC_SIZE];
static ship::Crew tacticCrew{};
static bool tacticCaptured=false;
static std::vector<std::string> tacticChanges;
void tacticCapture(MenuEntry*) {
    ship::Crew c{};
    if(!nameDiagnosticReady(true,&c)) return;
    tacticCaptured=nameMemory.read(TACTIC_START,tacticBefore,TACTIC_SIZE);
    tacticCrew=c; tacticChanges.clear();
    if(tacticCaptured) MessageBox("比較前を記録しました。\nゲーム内で作戦を1つ変更し、比較を実行してください。")();
    else MessageBox("読み取り失敗")();
}
void tacticCompare(MenuEntry*) {
    ship::Crew c{};
    if(!tacticCaptured||!nameDiagnosticReady(true,&c)||!ship::crewSame(c,tacticCrew)) { MessageBox("同じ編成で比較前の記録を実行してください。")(); return; }
    uint8_t after[TACTIC_SIZE];
    if(!nameMemory.read(TACTIC_START,after,TACTIC_SIZE)) { MessageBox("読み取り失敗")(); return; }
    tacticChanges.clear();
    for(unsigned i=0;i<TACTIC_SIZE;i+=4) {
        U a=ship::name32(tacticBefore+i),b=ship::name32(after+i);
        if(a!=b) tacticChanges.push_back(hex8(TACTIC_START+i)+": "+hex8(a)+" → "+hex8(b));
    }
    MessageBox("変化 "+std::to_string(tacticChanges.size())+"件\n作戦の値と確定はしていません。\n読み取りのみ。")();
}
void tacticList(MenuEntry*) {
    if(tacticChanges.empty()) { MessageBox("変化候補なし")(); return; }
    Keyboard kb("変化した4バイト値",tacticChanges); kb.Open();
}


// A stable battle fingerprint: do not compare two different crew compositions,
// ship records or battles deliberately. Current HP is not part of the stamp.
struct TacticStamp { ship::Crew crew; U ptr,max,enemyMax,enemy[4]; };
static ship::TacticDiff battleDiff;
static TacticStamp battleStamp{};
static bool battleTacticStamp(TacticStamp &out) {
    if(!nameDiagnosticReady(false)) return false;
    ship::Snapshot snap{};
    if(!ship::battle(memory,snap)||!memory.read(ship::PTR,out.ptr)||
       out.ptr<0x08400000||out.ptr>=0x08600000||(out.ptr&3)||
       !memory.read(ship::ENEMY_MAX,out.enemyMax)||!out.enemyMax||out.enemyMax>INT_MAX) {
        MessageBox("船バトルデータを確認できません。船バトル中に実行してください。")(); return false;
    }
    out.max=snap.max;
    for(unsigned i=0;i<3;++i) {
        if(!memory.read(ship::CREW_BASE+i*4,out.crew.id[i])||out.crew.id[i]>0xFF||
           !ship::eq(memory,0x0817F25C+i*4,out.crew.id[i])) {
            MessageBox("味方編成データが一致しません。")();return false;
        }
    }
    for(unsigned i=0;i<4;++i) if(!memory.read(ship::ENEMY_BASE+i*4,out.enemy[i])||out.enemy[i]>0xFF) {
        MessageBox("敵編成データを確認できません。")();return false;
    }
    return true;
}
static bool tacticSameStamp(const TacticStamp &a,const TacticStamp &b) {
    return a.ptr==b.ptr&&a.max==b.max&&a.enemyMax==b.enemyMax&&
        ship::crewSame(a.crew,b.crew)&&!std::memcmp(a.enemy,b.enemy,sizeof(a.enemy));
}
void battleTacticStart(MenuEntry*) {
    TacticStamp a{};
    if(!battleTacticStamp(a)) return;
    std::vector<std::string> options;
    for(const auto &r:ship::tacticRanges) options.push_back(r.label);
    Keyboard kb("記録するメモリ範囲",options);
    int n=kb.Open();
    if(n<0||unsigned(n)>=ship::TACTIC_RANGES) return;
    if(!MessageBox("通常の仲間1人を作戦1に設定した状態で記録します。\n同じ船バトル内だけで比較してください。\n読み取りのみ。",DialogType::DialogYesNo)()) return;
    if(!battleTacticStamp(a)) return;
    battleStamp=a;
    if(!battleDiff.capture(nameMemory,unsigned(n))) {
        MessageBox("記録できません。読み取り可能な範囲がありません。")();return;
    }
    MessageBox("作戦1 記録完了\n未読ページ: "+std::to_string(battleDiff.unread)+"\n次は同じ仲間の作戦2に変更し、比較1を実行。")();
}
static void battleTacticStep(unsigned phase) {
    if(battleDiff.phase!=phase) {MessageBox("前の手順を先に実行してください。")();return;}
    TacticStamp b{};
    if(!battleTacticStamp(b)) return;
    if(!tacticSameStamp(battleStamp,b)) {
        battleDiff.reset(); MessageBox("戦闘データが変わりました。最初から記録してください。")();return;
    }
    if(!battleDiff.compare(nameMemory)) {
        if(battleDiff.overflow) MessageBox("変化が多すぎます。より狭い帯域で最初から試してください。")();
        else MessageBox("比較失敗")();
        return;
    }
    std::string msg="比較"+std::to_string(phase)+": "+std::to_string(battleDiff.hits.size())+"件";
    msg+="\n未読ページ: "+std::to_string(battleDiff.unread)+"\n";
    if(phase==1) msg+="同じ仲間を作戦1に戻して比較2。";
    else if(phase==2) msg+="同じ仲間を作戦2へ変更して比較3。";
    else msg+="次は同じ作戦のまま対照比較、または追加切替比較。\n現在の記録：作戦"+std::string(battleDiff.currentA()?"1":"2");
    MessageBox box(msg); box();
}
void battleTacticB(MenuEntry*) {battleTacticStep(1);}
void battleTacticA(MenuEntry*) {battleTacticStep(2);}
void battleTacticB2(MenuEntry*) {battleTacticStep(3);}
void battleTacticList(MenuEntry*) {
    if(!battleDiff.phase||battleDiff.hits.empty()) {MessageBox("候補なし。必要なら別の帯域を調査してください。")();return;}
    unsigned count=battleDiff.hits.size(), pages=(count+15)/16;
    // Up to 2048 pages; select via numeric input instead of constructing thousands of labels.
    U page=1;
    if(pages>1) {
        Keyboard kb("候補 "+std::to_string(count)+"件\nページ番号 1～"+std::to_string(pages));
        kb.IsHexadecimal(false);
        if(kb.Open(page,1)!=0||page<1||page>pages) return;
    }
    std::vector<std::string> labels;
    for(unsigned i=(page-1)*16;i<count&&i<page*16;++i) {
        const auto &c=battleDiff.hits[i];
        labels.push_back(hex8(c.addr)+" "+crewHex(c.a)+" → "+crewHex(c.b));
    }
    Keyboard kb("作戦1 → 2 の変化候補 / 未確定",labels);
    kb.Open();
}

static bool repeatStampReady() {
    TacticStamp b{};
    if(!battleTacticStamp(b)) return false;
    if(!tacticSameStamp(battleStamp,b)) {
        battleDiff.reset(); MessageBox("戦闘データが変わりました。最初から記録してください。")(); return false;
    }
    return true;
}
static std::string tacticState() {
    unsigned small=0;
    for(const auto &c:battleDiff.hits) if((c.a==0&&c.b==1)||(c.a==1&&c.b==0)) ++small;
    std::string msg="候補 "+std::to_string(battleDiff.hits.size())+"件";
    msg+="\n00/01往復 "+std::to_string(small)+"件（未確定）";
    msg+="\n切替比較 "+std::to_string(battleDiff.phase-1)+"回 / 対照 "+std::to_string(battleDiff.controls)+"回";
    msg+="\n未読ページ "+std::to_string(battleDiff.unread);
    msg+="\n記録中の作戦："+std::string(battleDiff.currentA()?"1":"2");
    return msg;
}
void battleTacticMore(MenuEntry*) {
    if(battleDiff.phase<4||battleDiff.hits.empty()) { MessageBox("先に1～4の比較を完了してください。候補0件なら別帯域へ。")();return; }
    std::string msg="同じ仲間を作戦"+std::string(battleDiff.currentA()?"2":"1")+"へ切り替え、作戦画面を閉じましたか？";
    if(!MessageBox(msg,DialogType::DialogYesNo)()||!repeatStampReady()) return;
    if(!battleDiff.compare(nameMemory)) {MessageBox("比較失敗")();return;}
    MessageBox box(tacticState()); box();
}
void battleTacticControl(MenuEntry*) {
    if(battleDiff.phase<2||battleDiff.hits.empty()) { MessageBox("先に比較1を実行してください。候補0件なら別帯域へ。")();return; }
    std::string msg="作戦"+std::string(battleDiff.currentA()?"1":"2")+"のまま、作戦画面を閉じて少し時間を進めましたか？\n作戦を変更せずに比較します。";
    if(!MessageBox(msg,DialogType::DialogYesNo)()||!repeatStampReady()) return;
    if(!battleDiff.control(nameMemory)) {MessageBox("対照比較失敗")();return;}
    MessageBox box(tacticState()); box();
}
void battleTacticStatus(MenuEntry*) {
    if(battleDiff.phase<2) {MessageBox("比較データなし")();return;}
    MessageBox box(tacticState()); box();
}
static bool tacticExportFile(const std::string &path,const std::string &header) {
    // Unique filename only; never truncate a pre-existing file.
    if(File::Exists(path)!=0) return false;
    File f;
    if(File::Open(f,path,File::RWC|File::SYNC)!=0) return false;
    std::string chunk=header;
    uint64_t size=0;
    bool ok=true;
    for(const auto &c:battleDiff.hits) {
        chunk+=hex8(c.addr)+" "+crewHex(c.a)+" "+crewHex(c.b)+"\n";
        if(chunk.size()>=4096) {
            if(f.Write(chunk.data(),U(chunk.size()))!=0) {ok=false;break;}
            size+=chunk.size();chunk.clear();
        }
    }
    if(ok&&!chunk.empty()) {
        if(f.Write(chunk.data(),U(chunk.size()))!=0) ok=false;
        else size+=chunk.size();
    }
    if(ok) ok=f.Flush()==0&&f.GetSize()==size;
    if(f.Close()!=0) ok=false;
    return ok;
}
void battleTacticExport(MenuEntry*) {
    if(battleDiff.phase<2) {MessageBox("先に比較を実行してください。")();return;}
    std::string header="Slime MoriMori 3 JP - tactics diagnostic v0.2.4\n";
    header+="TITLE=000400000005C300\nRANGE="+hex8(battleDiff.start)+"-"+hex8(battleDiff.end)+" (end exclusive)\n";
    header+="SWITCH_COMPARISONS="+std::to_string(battleDiff.phase-1)+"\nCONTROL_COMPARISONS="+std::to_string(battleDiff.controls)+"\n";
    header+="UNREAD_LAST="+std::to_string(battleDiff.unread)+"\nCANDIDATES="+std::to_string(battleDiff.hits.size())+"\n";
    header+="ALLY_IDS="; for(unsigned i=0;i<3;++i) header+=crewHex(battleStamp.crew.id[i])+" ";
    header+="\nADDRESS  TACTIC1  TACTIC2 (byte hex; unverified candidates)\n";
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactics_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0) break;
        if(exists!=1) {MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()) {MessageBox("出力先が満杯です。古いTXTを移動してください。")();return;}
    if(!MessageBox("候補"+std::to_string(battleDiff.hits.size())+"件をSDへ書き出しますか？\nゲーム内データへの書き込みなし。",DialogType::DialogYesNo)()) return;
    if(tacticExportFile(path,header)) {
        MessageBox box("TXT保存成功\n"+filename+"\n/luma/plugins/000400000005C300/"); box();
    } else MessageBox("TXT保存失敗。途中のファイルが残る場合があります。")();
}

void battleTacticReset(MenuEntry*) { battleDiff.reset(); MessageBox("戦闘比較をリセットしました。")(); }


class TacticTextReader final: public ship::NameReader {
public:
    bool read(U a,void *out,U size) override {
        if(!out||!Process::IsPaused()||!ship::tacticTextAllowed(a,size)) return false;
        MemInfo info; PageInfo page;
        if(R_FAILED(svcQueryMemory(&info,&page,a)))return false;
        if(!(static_cast<U>(info.perm)&1)||a<info.base_addr||
           uint64_t(a)+size>uint64_t(info.base_addr)+info.size) return false;
        std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(a)),size);
        return true;
    }
};
static TacticTextReader tacticTextMemory;
static ship::TacticTextResults tacticTextData;
static bool tacticTextReady=false,tacticTextRuntime=false;
static std::string tacticTextSummary() {
    const auto &d=tacticTextData;
    return "作戦1：前半 "+std::to_string(d.match[0])+" / 完全語句 "+std::to_string(d.full[0])+
           "\n作戦2：前半 "+std::to_string(d.match[2])+" / 完全語句 "+std::to_string(d.full[1])+
           "\n直接参照 "+std::to_string(d.refTotal)+"件"+
           "\n未読ページ "+std::to_string(d.unreadPages)+"/"+std::to_string(d.refUnread)+
           "\n上限あり・読み取りのみ";
}
void tacticTextSearch(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("作戦名・参照元検索",std::vector<std::string>{
        "固定データのみ（003E～004C）","固定＋戦闘RAM（推奨：船バトル中）"});
    int n=kb.Open(); if(n<0||n>1)return;
    if(!MessageBox("やまなりに／テキせんに など4語句を検索します。\n数秒～数十秒かかることがあります。\nゲームの作戦画面で実行してください。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    tacticTextReady=false;tacticTextRuntime=n==1;
    ship::tacticTextScan(tacticTextMemory,tacticTextData,tacticTextRuntime);
    tacticTextReady=true;
    MessageBox box(tacticTextSummary());box();
}
void tacticTextReport(MenuEntry*) {
    if(!tacticTextReady) {MessageBox("先に作戦名検索を実行してください。")();return;}
    MessageBox box(tacticTextSummary());box();
}
static std::string tacticTextKeyName(unsigned k) {
    switch(k) {case 0:return "やまなりに";case 1:return "ぶっぱなせ";case 2:return "テキせんに";default:return "ダメージ";}
}
void tacticTextList(MenuEntry*) {
    if(!tacticTextReady||tacticTextData.hits.empty()) {MessageBox("文字列候補なし。")();return;}
    std::vector<std::string> items;
    for(unsigned k=0;k<4;++k) items.push_back(tacticTextKeyName(k)+" "+std::to_string(tacticTextData.match[k])+"件");
    Keyboard kb("表示する候補",items);int k=kb.Open();if(k<0||k>=4)return;
    items.clear();
    for(const auto &h:tacticTextData.hits) if(h.key==unsigned(k)) items.push_back(hex8(h.addr)+(h.phrase?" 全体":" 部分"));
    if(items.empty()) {MessageBox("候補なし")();return;}
    Keyboard list("検索結果（最大128件）",items);list.Open();
}
static std::string textContext(U a,unsigned words,unsigned before) {
    // The report stores only a short bounded neighborhood around matched words.
    std::string out;
    for(unsigned i=0;i<words;++i) {
        U pos=a-before+i*4,v;
        if(i)out+=" ";
        out+=ship::nativeWord(tacticTextMemory,pos,v)?hex8(v):"????????";
    }
    return out;
}
static bool tacticTextWrite(const std::string &path) {
    std::string data="Slime MoriMori 3 JP v0.2.5 - tactic text references\nTITLE=000400000005C300\nMODE=";
    data+=(tacticTextRuntime?"STATIC_AND_RAM":"STATIC_ONLY");
    const auto &d=tacticTextData;
    data+="\nTEXT_PAGES_READ="+std::to_string(d.readPages)+" SKIPPED="+std::to_string(d.unreadPages);
    data+="\nREF_PAGES_READ="+std::to_string(d.refRead)+" SKIPPED="+std::to_string(d.refUnread);
    for(unsigned k=0;k<4;++k) {
        data+="\n"+std::string(ship::tacticTextKeys[k].label)+" MATCHES="+std::to_string(d.match[k])+" SAVED="+std::to_string(d.saved[k]);
    }
    data+="\nFULL_A="+std::to_string(d.full[0])+" FULL_B="+std::to_string(d.full[1]);
    data+="\nREF_TOTAL="+std::to_string(d.refTotal)+" REF_SAVED="+std::to_string(d.refs.size());
    data+="\nTEXT: address key FULL PHRASE_EXCL ZERO context (4 bytes, begins at address-8)\n";
    // Capture contexts at search time? Recheck the actual text before including live context.
    // Text/refs remain read-only, report moved addresses explicitly.
    for(const auto &h:d.hits) {
        uint8_t buf[64]; unsigned length=h.units*2;
        bool live=length<=sizeof(buf)&&tacticTextMemory.read(h.addr,buf,length)&&
                  ship::tacticTextMatch(buf,length,ship::tacticTextKeys[h.key]);
        data+=hex8(h.addr)+" "+ship::tacticTextKeys[h.key].label+" "+(h.phrase?"1":"0")+" "+(h.exclamation?"1":"0")+" "+(h.zero?"1":"0");
        data+=" "+(live?textContext(h.addr,10,8):std::string("STALE_OR_UNREADABLE"))+"\n";
    }
    data+="REF: address -> target  context (4 bytes, begins at address-16)\n";
    for(const auto &r:d.refs) {
        U now;
        bool live=ship::nativeWord(tacticTextMemory,r.addr,now)&&now==r.target;
        data+=hex8(r.addr)+" -> "+hex8(r.target)+" "+(live?textContext(r.addr,12,16):std::string("STALE_OR_UNREADABLE"))+"\n";
    }
    if(File::Exists(path)!=0)return false;
    File f;if(File::Open(f,path,File::RWC|File::SYNC)!=0)return false;
    bool ok=true;
    for(size_t pos=0;pos<data.size();pos+=4096) {
        U n=U(std::min<size_t>(4096,data.size()-pos));
        if(f.Write(data.data()+pos,n)!=0){ok=false;break;}
    }
    if(ok)ok=f.Flush()==0&&f.GetSize()==data.size();
    if(f.Close()!=0)ok=false;
    return ok;
}
void tacticTextExport(MenuEntry*) {
    if(!tacticTextReady||!nameDiagnosticReady(false)) {MessageBox("先に作戦名検索を実行してください。")();return;}
    std::string path,filename;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactic_text_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    if(!MessageBox("作戦名と参照候補をSDに保存しますか？\n検索後の同じ画面で実行してください。",DialogType::DialogYesNo)())return;
    if(tacticTextWrite(path)) {
        MessageBox box("TXT保存成功\n"+filename+"\n/luma/plugins/000400000005C300/");box();
    } else MessageBox("TXT保存失敗。途中のファイルが残る場合があります。")();
}

// v0.2.6 diagnostic export; capture and write while the game remains paused.
static std::string tableSummary(const ship::TableReport &d) {
    unsigned decoded=0;
    for(const auto &row:d.rows)if(row.textOK)++decoded;
    return "作戦名候補 "+std::to_string(decoded)+"件\nキャラ構造 28B: "+std::to_string(d.layoutA)+
        " / 36B: "+std::to_string(d.layoutB)+"\n直接参照 "+std::to_string(d.refTotal)+
        "件\n未読 "+std::to_string(d.unread+d.refUnread)+"\n作戦番号・行動は未確定";
}
static std::string tableReportText(const ship::TableReport &d,bool runtime) {
    std::string out="Slime MoriMori 3 JP v0.2.6 - tactic table diagnostic\nTITLE=000400000005C300\nMODE=";
    out+=(runtime?"STATIC_AND_RAM":"STATIC_ONLY");
    out+="\nANCHORS_OK=1\nANCHOR_A_SLOT=004C3178 TARGET=0048E10E\nANCHOR_B_SLOT=004C3164 TARGET=0048FB5A";
    out+="\nTABLE_WINDOW="+hex8(ship::TABLE_FIRST)+"-"+hex8(ship::TABLE_END)+" (end exclusive)";
    out+="\nCONTIGUOUS_TEXT_RUN="+hex8(d.runStart)+"-"+hex8(d.runEnd)+" (candidate, clipped to window)";
    out+="\nTABLE: slot pointer relative_word_from_A candidate_run_index text (not confirmed tactic IDs)\n";
    for(const auto &row:d.rows) {
        int relative=(int(row.slot)-int(ship::TABLE_A))/4;
        out+=hex8(row.slot)+" "+(row.readable?hex8(row.value):std::string("????????"))+
            " rel="+std::to_string(relative);
        if(d.runStart&&row.slot>=d.runStart&&row.slot<d.runEnd)
            out+=" idx="+std::to_string((row.slot-d.runStart)/4);
        else out+=" idx=-";
        if(row.textOK)out+=" "+row.text;
        else out+=" (not decoded)";
        out+="\n";
    }
    out+="\nRECORDS: suspected structures, not confirmed tactic fields. name_ids derived from pointer equality only.\n";
    out+="LAYOUT28_COUNT="+std::to_string(d.layoutA)+" LAYOUT36_COUNT="+std::to_string(d.layoutB)+"\n";
    for(const auto &rec:d.records) {
        out+=hex8(rec.address)+" bytes="+std::to_string(rec.layout*4)+" first="+hex8(rec.words[0])+
            " name="+rec.name+" name_ids=";
        for(U id:rec.nameIds)out+=crewHex(id)+",";
        out+=" detail="+rec.detail+"\n  RAW";
        for(U w:rec.words)out+=" "+hex8(w);
        out+="\n";
        // Check every raw field against the *actual* table slot or text
        // pointer, not against arbitrary small numbers.
        for(unsigned i=0;i<rec.words.size();++i)for(const auto &row:d.rows)
            if(row.textOK&&(rec.words[i]==row.slot||rec.words[i]==row.value)) {
                out+="  MATCH +"+crewHex(i*4)+(rec.words[i]==row.slot?" SLOT ":" TEXT ")+
                    hex8(row.slot)+" "+row.text+"\n";
            }
    }
    out+="\nREF_PAGES_READ="+std::to_string(d.refRead)+" SKIPPED="+std::to_string(d.refUnread)+
        " READ_FAILURES="+std::to_string(d.unread)+" REF_TOTAL="+std::to_string(d.refTotal)+
        " REF_SAVED="+std::to_string(d.refs.size())+"\n";
    out+="REF: address target kind context (4-byte words from address-16)\n";
    for(const auto &ref:d.refs) {
        U now;bool live=ship::nativeWord(tacticTextMemory,ref.address,now)&&now==ref.target;
        out+=hex8(ref.address)+" -> "+hex8(ref.target)+(ref.toSlot?" SLOT ":" TEXT ")+
            (live?textContext(ref.address,12,16):std::string("STALE_OR_UNREADABLE"))+"\n";
    }
    return out;
}
static bool tableSave(const std::string &path,const std::string &data) {
    if(File::Exists(path)!=0)return false;
    File f;if(File::Open(f,path,File::RWC|File::SYNC)!=0)return false;
    bool ok=true;
    for(size_t p=0;p<data.size();p+=4096) {
        U len=U(std::min<size_t>(4096,data.size()-p));
        if(f.Write(data.data()+p,len)!=0){ok=false;break;}
    }
    if(ok)ok=f.Flush()==0&&f.GetSize()==data.size();
    if(f.Close()!=0)ok=false;
    return ok;
}
void tacticTableExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("作戦テーブル診断",std::vector<std::string>{
       "固定データのみ","固定＋戦闘RAM（船バトル中・推奨）"});
    int mode=kb.Open();if(mode<0||mode>1)return;
    if(!MessageBox("固定作戦名テーブルとキャラ構造を読み取り、TXTを保存します。\n数秒～数十秒かかることがあります。\nゲームデータの書き換えなし。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactic_table_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::TableReport report;
    ship::tableCollect(tacticTextMemory,report,mode==1);
    if(!report.anchors){MessageBox("固定作戦名の確認値が一致しません。診断中止。")();return;}
    if(tableSave(path,tableReportText(report,mode==1))) {
        MessageBox msg("TXT保存成功\n"+filename+"\n"+tableSummary(report));msg();
    } else MessageBox("TXT保存に失敗しました。途中のファイルが残る場合があります。")();
}

// v0.2.7 single-action capture and TXT export.
static std::string pairKindName(unsigned k) {
    switch(k){case ship::PAIR_INDEX:return "INDEX";case ship::PAIR_OFFSET:return "BYTE_OFFSET";
    case ship::PAIR_SLOT:return "SLOT_POINTER";default:return "TEXT_POINTER";}
}
static std::string pairReportText(const ship::PairResults &d,bool runtime) {
    std::string out="Slime MoriMori 3 JP v0.2.7 - tactic pair intersection\nTITLE=000400000005C300\nMODE=";
    out+=(runtime?"STATIC_AND_RAM":"STATIC_ONLY");
    out+="\nANCHORS_OK=1\nOBSERVED_PAIRS (relative to assumed none slot; NOT confirmed IDs)\n0A 05 0E\n0D 0C 07\n36 09 08\n";
    out+="PAGES_READ="+std::to_string(d.read)+" SKIPPED="+std::to_string(d.unread)+
        "\nINDEXED="+std::to_string(d.indexed)+" NAME_KEYED="+std::to_string(d.keyed)+
        " SAVED="+std::to_string(d.hits.size())+" DROPPED="+std::to_string(d.dropped)+
        " ANCHORS_DROPPED="+std::to_string(d.anchorDropped)+"\n";
    out+="INDEXED: same offsets, id gaps 3 and 44, stride <=128 bytes. NAME_KEYED: same relative offset from known name pointers.\n";
    out+="WIDTH=bytes GAP=bytes BIAS=signed (index or offset). Both tactic orders allowed. SCORE is heuristic.\n";
    for(const auto &h:d.hits) {
        out+="\n"+std::string(h.stride?"INDEXED":"NAME_KEYED")+" SCORE="+std::to_string(h.score)+
            " KIND="+pairKindName(h.enc.kind)+" WIDTH="+std::to_string(h.enc.width)+
            " GAP="+std::to_string(h.enc.gap)+" BIAS="+std::to_string(h.enc.bias);
        if(h.stride)out+=" STRIDE="+std::to_string(h.stride)+" BASE_AT_ID0="+hex8(h.addr[0]-10*h.stride);
        else out+=" NAME_DELTA="+std::to_string(h.anchorDelta);
        out+="\n";
        for(unsigned k=0;k<3;++k) {
            out+="  ID="+crewHex(ship::pairIds[k])+" PAIR="+hex8(h.addr[k])+
                ","+hex8(h.addr[k]+h.enc.gap)+" VAL="+hex8(h.values[k][0])+","+hex8(h.values[k][1]);
            if(h.anchor[k])out+=" NAME_PTR="+hex8(h.anchor[k]);
            // Aligned context words for manual analysis, re-read while paused.
            U start=h.addr[k]&~U(3);
            out+=" CONTEXT="+hex8(start-16)+" "+textContext(start,12,16)+"\n";
        }
    }
    return out;
}
void tacticPairExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("3キャラ作戦ペア検索",std::vector<std::string>{
        "固定データのみ（先にこちら）","固定＋戦闘RAM（船バトル中・時間長め）"});
    int mode=kb.Open();if(mode<0||mode>1)return;
    if(!MessageBox("ゴースト・ガメゴン・スライバの作戦ペアを照合します。\n数十秒以上かかる場合があります。\nゲームデータは変更しません。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactic_pairs_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::PairResults report;
    ship::pairCollect(tacticTextMemory,report,mode==1);
    if(!report.guards){MessageBox("6作戦の固定参照が一致しません。診断中止。")();return;}
    if(tableSave(path,pairReportText(report,mode==1))) {
        MessageBox msg("TXT保存成功\n"+filename+"\nID順 "+std::to_string(report.indexed)+
            " / 名前基準 "+std::to_string(report.keyed)+"\n未読ページ "+std::to_string(report.unread)+
            "\n候補・未確定");msg();
    } else MessageBox("TXT保存失敗。途中のファイルが残る場合があります。")();
}

// v0.2.8 code image reader, only a bounded process region, permission checked.
class GameCodeReader final: public ship::CodePages {
    bool checked(U a,void *out,U size,bool *exec) {
        if(!out||!Process::IsPaused()||!ship::codeAllowed(a,size))return false;
        MemInfo info;PageInfo page;
        if(R_FAILED(svcQueryMemory(&info,&page,a)))return false;
        U perm=static_cast<U>(info.perm);
        if(!(perm&MEMPERM_READ)||a<info.base_addr||
            uint64_t(a)+size>uint64_t(info.base_addr)+info.size)return false;
        if(exec)*exec=(perm&MEMPERM_EXECUTE)!=0;
        std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(a)),size);
        return true;
    }
public:
    bool read(U a,void *out,U size)override{return checked(a,out,size,nullptr);}
    bool page(U a,uint8_t *out,bool &exec)override {
        exec=false;return !(a&0xFFF)&&checked(a,out,4096,&exec);
    }
};
static GameCodeReader codeMemory;
static std::string codeKindName(unsigned kind) {
    switch(kind) {
        case ship::ARM_LITERAL:return "ARM_LDR_LITERAL";
        case ship::THUMB_LITERAL:return "THUMB_LDR_LITERAL";
        case ship::ARM_ADR:return "ARM_ADR";
        case ship::THUMB_ADR:return "THUMB_ADR";
        case ship::ARM_INDEXED:return "ARM_INDEXED_LOOKUP";
        case ship::ARM_FIXED_OFFSET:return "ARM_FIXED_OFFSET";
        default:return "ARM_IMMEDIATE_PAIR";
    }
}
static std::string codeContext(U a) {
    std::string out;
    U aligned=a&~U(3);
    for(unsigned i=0;i<12;++i) {
        U p=aligned-16+i*4,v;
        if(i)out+=" ";
        out+=ship::nativeWord(codeMemory,p,v)?hex8(v):"????????";
    }
    return out;
}
static std::string codeReportText(const ship::CodeReport &d) {
    std::string out="Slime MoriMori 3 JP v0.2.9 - code reference diagnostic\nTITLE=000400000005C300\n";
    out+="RANGE=00100000-004D0000 (end exclusive)\nANCHORS_OK=1\n";
    out+="POINTER_RUN="+hex8(d.runStart)+"-"+hex8(d.runEnd)+" (raw continuity, bounds may clip)\n";
    out+="READ_PAGES="+std::to_string(d.pages)+" SKIPPED="+std::to_string(d.unread)+
        " EXEC_PAGES="+std::to_string(d.exec)+" DECODED_PAGES="+std::to_string(d.decoded)+
        " RECHECK_FAILED="+std::to_string(d.secondUnread)+"\n";
    out+="MODE="+std::string(d.fallback?"READABLE_FALLBACK_BELOW_003F7000":"EXEC_FLAG_ONLY")+"\n";
    out+="BROAD_TABLE=004BFC00-004C5000 (candidate) INDEXED_LOOKUPS="+std::to_string(d.indexed)+"\n";
    out+="RAW_TOTAL="+std::to_string(d.rawTotal)+" RAW_SAVED_FOR_LOOKUP="+std::to_string(d.literals.size())+
        " RAW_DROPPED="+std::to_string(d.rawDropped)+"\n";
    out+="CODE_TOTAL="+std::to_string(d.refTotal)+" CODE_SAVED="+std::to_string(d.refs.size())+
        " CODE_DROPPED="+std::to_string(d.refDropped)+"\n";
    out+="Ranks: 5 tactic slots, 4 tactic text targets, 3 candidate run start, 2 near slots, 1 broad table. +10 indexed LDR, +6 fixed offset LDR.\n";
    out+="ARM/Thumb mode and control flow unverified; data in readable pages can produce false positives.\n";
    out+="CODE: address kind target literal instruction instruction2 rank follow context (words from aligned address-16)\n";
    for(const auto &h:d.refs) {
        out+=hex8(h.addr)+" "+codeKindName(h.kind)+" "+hex8(h.target)+" "+hex8(h.literal)+" "+
            hex8(h.op)+" "+hex8(h.op2)+" rank="+std::to_string(h.rank)+" follow="+hex8(h.follow)+" "+codeContext(h.addr)+"\n";
    }
    auto raw=d.literals;
    std::stable_sort(raw.begin(),raw.end(),[](const ship::CodeLiteral&a,const ship::CodeLiteral&b){return a.rank>b.rank;});
    out+="RAW_TOP: address value rank executable context (top 128, raw pointers not code proof)\n";
    for(unsigned i=0;i<raw.size()&&i<128;++i) {
        const auto &h=raw[i];
        out+=hex8(h.addr)+" "+hex8(h.value)+" rank="+std::to_string(h.rank)+" X="+(h.exec?"1":"0")+" "+codeContext(h.addr)+"\n";
    }
    return out;
}
void tacticCodeExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    if(!MessageBox("ゲームのプログラム領域を限定検索します。\nARM/Thumb参照候補をTXT保存。\n数十秒かかる場合があります。\n読み取りのみ・コード改変なし。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactic_code2_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::CodeReport report;
    ship::codeCollect(codeMemory,report);
    if(!report.guards){MessageBox("固定作戦名の確認値が一致しません。診断中止。")();return;}
    if(tableSave(path,codeReportText(report))) {
        MessageBox msg("TXT保存成功\n"+filename+"\n命令候補 "+std::to_string(report.refTotal)+
            " / 生参照 "+std::to_string(report.rawTotal)+"\n実行ページ "+std::to_string(report.exec)+
            " / 解析 "+std::to_string(report.decoded)+"\n索引候補 "+std::to_string(report.indexed)+"\n候補・未確定");msg();
    } else MessageBox("TXT保存失敗。途中ファイルが残る場合があります。")();
}

// v0.3.0. Dispatch only to the existing bounded, permission-checked readers.
class MessageTableReader final: public ship::NameReader {
public:
    bool read(U a,void *out,U n)override {
        if(ship::codeAllowed(a,n))return codeMemory.read(a,out,n);
        if(ship::tacticTextAllowed(a,n))return tacticTextMemory.read(a,out,n);
        return false;
    }
};
static MessageTableReader messageMemory;
static std::string messageContext(U a) {
    U aligned=a&~U(3);std::string out;
    for(unsigned i=0;i<12;++i) {
        U p=aligned-16+i*4,v;
        if(i)out+=" ";
        out+=ship::nativeWord(messageMemory,p,v)?hex8(v):"????????";
    }
    return out;
}
static std::string messageCodeKind(unsigned kind) {
    switch(kind) {
        case 0:return "ARM_LITERAL";
        case 1:return "ARM_IMMEDIATE";
        case 2:return "ARM_IMMEDIATE_PAIR";
        case 3:return "ARM_ADR";
        default:return "THUMB_LITERAL";
    }
}
static std::string messageReportText(const ship::MsgReport &d,bool runtime) {
    std::string out="Slime MoriMori 3 JP v0.3.0 - candidate global message IDs\nTITLE=000400000005C300\nMODE=";
    out+=(runtime?"STATIC_AND_RAM":"STATIC_ONLY");
    out+="\nBASE_CANDIDATE=004C07F8 GUARD_OK=1 (not confirmed engine base)\n";
    out+="ID=0A 0A59 0A62\nID=0D 0A60 0A5B\nID=36 0A5D 0A5C\nNONE=0A54\n";
    out+="READ_PAGES="+std::to_string(d.pages)+" SKIPPED="+std::to_string(d.unread)+
        " CHAIN_PAGES="+std::to_string(d.chainPages)+" CHAIN_SKIPPED="+std::to_string(d.chainUnread)+"\n";
    out+="POINTER_TOTAL="+std::to_string(d.ptrTotal)+" POINTER_SAVED="+std::to_string(d.pointers.size())+
        " CHAIN_TOTAL="+std::to_string(d.chainTotal)+" CHAIN_SAVED="+std::to_string(d.chains.size())+"\n";
    out+="CODE_TOTAL="+std::to_string(d.codeTotal)+" CODE_SAVED="+std::to_string(d.code.size())+
        " PAIR_TOTAL="+std::to_string(d.pairTotal)+" PAIR_SAVED="+std::to_string(d.pairs.size())+"\n";
    out+="CODE candidates use unverified ARM/Thumb interpretations of readable static pages below 003F7000.\n";
    out+="NUMBER_COUNTS: class value width16 width32 (class 1..7 index; 8..14 byte offset)\n";
    for(unsigned i=1;i<=14;++i)out+=std::to_string(i)+" "+hex8(ship::msgNumber(i))+" "+std::to_string(d.num16[i])+" "+std::to_string(d.num32[i])+"\n";
    out+="\nPOINTERS: address target class (1 base, 2 near base, 3 slot, 4 text) context from aligned address-16\n";
    for(const auto &h:d.pointers)out+=hex8(h.addr)+" -> "+hex8(h.value)+" class="+std::to_string(h.cls)+" "+messageContext(h.addr)+"\n";
    out+="\nCHAINS: address -> pointer location -> target (two levels, not verified runtime use)\n";
    for(const auto &h:d.chains)out+=hex8(h.addr)+" -> "+hex8(h.via)+" -> "+hex8(h.target)+" "+messageContext(h.addr)+"\n";
    out+="\nCODE: address kind value class instruction instruction2 literal context\n";
    for(const auto &h:d.code)out+=hex8(h.addr)+" "+messageCodeKind(h.kind)+" "+hex8(h.value)+
        (h.pointer?" PTR":" NUM")+std::to_string(h.cls)+" "+hex8(h.op)+" "+hex8(h.op2)+" "+hex8(h.literal)+" "+messageContext(h.addr)+"\n";
    out+="\nPAIRS: same character's two candidate values within 32 bytes (not verified assignment)\n";
    for(const auto &h:d.pairs)out+=crewHex(ship::pairIds[h.character])+" "+hex8(h.a)+","+hex8(h.b)+
        " width="+std::to_string(h.width)+" "+hex8(h.va)+","+hex8(h.vb)+" "+messageContext(h.a)+"\n";
    out+="\nNUMBER_SAMPLES: limited per region/value/width; isolated matches are weak evidence\n";
    for(const auto &h:d.numbers)out+=hex8(h.addr)+" "+hex8(h.value)+" width="+std::to_string(h.width)+" class="+std::to_string(h.cls)+"\n";
    return out;
}
void messageTableExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("共通文字列番号の調査",std::vector<std::string>{
        "固定データのみ","固定＋戦闘RAM（船バトル中・推奨）"});
    int mode=kb.Open();if(mode<0||mode>1)return;
    if(!MessageBox("文字列番号候補・参照元・間接ポインタを調査します。\n数十秒以上かかる場合があります。\nゲームデータは変更しません。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[32];std::snprintf(n,sizeof(n),"tactic_message_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::MsgReport report;
    ship::msgCollect(messageMemory,report,mode==1);
    if(!report.guard){MessageBox("固定テーブル開始候補が実機確認値と一致しません。診断中止。")();return;}
    if(tableSave(path,messageReportText(report,mode==1))) {
        MessageBox msg("TXT保存成功\n"+filename+"\n命令 "+std::to_string(report.codeTotal)+
            " / ポインタ "+std::to_string(report.ptrTotal)+"\n間接 "+std::to_string(report.chainTotal)+
            " / ペア "+std::to_string(report.pairTotal)+"\n未読 "+std::to_string(report.unread+report.chainUnread));msg();
    } else MessageBox("TXT保存失敗。途中のファイルが残る場合があります。")();
}

// v0.3.1: separate export, keeps previous diagnostic menu available.
static std::string descriptorReportText(const ship::DescReport &d,bool runtime) {
    std::string out="Slime MoriMori 3 JP v0.3.1 - message descriptor references\nTITLE=000400000005C300\nMODE=";
    out+=runtime?"STATIC_AND_RAM":"STATIC_ONLY";
    out+="\nGUARD_OK=1 BASE=004C07F8 COUNT=00000FDA END=004C4760 DESCRIPTOR=004C4778\n";
    out+="TABLE_READ="+std::to_string(d.tableRead)+" TABLE_UNREAD="+std::to_string(d.tableUnread)+
         " POOL_POINTERS="+std::to_string(d.tablePointers)+" ZERO="+std::to_string(d.tableZero)+"\n";
    out+="PAGES="+std::to_string(d.pages)+" UNREAD="+std::to_string(d.unread)+" CALL_UNREAD="+std::to_string(d.callUnread)+"\n";
    out+="RAW_TOTAL="+std::to_string(d.rawTotal)+" RAW_SAVED="+std::to_string(d.raw.size())+
         " REF_TOTAL="+std::to_string(d.refTotal)+" REF_SAVED="+std::to_string(d.refs.size())+
         " USE_TOTAL="+std::to_string(d.useTotal)+" USE_SAVED="+std::to_string(d.uses.size())+
         " INDEXED="+std::to_string(d.indexed)+" CALL_TOTAL="+std::to_string(d.callTotal)+
         " CALL_SAVED="+std::to_string(d.calls.size())+"\n";
    out+="ARM/Thumb decoding and nearest prologue/call matching are unverified candidates, not AI identification.\n";
    out+="\nLAYOUT: address word\n";
    for(const auto &h:d.layout)out+=hex8(h.addr)+" "+hex8(h.value)+"\n";
    out+="\nRAW: address value context\n";
    for(const auto &h:d.raw)out+=hex8(h.addr)+" "+hex8(h.value)+" "+messageContext(h.addr)+"\n";
    out+="\nREF: address target literal instruction kind entry_candidate context\n";
    const char *kinds[]={"ARM_LITERAL","ARM_ADR","ARM_BUILD","THUMB_LITERAL","THUMB_ADR"};
    for(const auto &h:d.refs)out+=hex8(h.addr)+" "+hex8(h.target)+" "+hex8(h.literal)+" "+hex8(h.op)+" "+
        kinds[h.kind]+" entry="+hex8(h.entry)+" "+messageContext(h.addr)+"\n";
    out+="\nUSE: origin address instruction base field value kind (1 descriptor field; 2 indexed lookup; 3 fixed table word)\n";
    for(const auto &h:d.uses)out+=hex8(h.origin)+" "+hex8(h.addr)+" "+hex8(h.op)+" "+hex8(h.base)+" "+
        hex8(h.field)+" "+hex8(h.value)+" kind="+std::to_string(h.kind)+" "+messageContext(h.addr)+"\n";
    out+="\nCALL: branch address entry_candidate instruction context\n";
    for(const auto &h:d.calls)out+=hex8(h.addr)+" "+hex8(h.target)+" "+hex8(h.op)+" "+messageContext(h.addr)+"\n";
    return out;
}
void descriptorExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("文字列管理テーブル調査",std::vector<std::string>{"固定データのみ","固定＋戦闘RAM（船バトル中・推奨）"});
    int mode=kb.Open();if(mode<0||mode>1)return;
    if(!MessageBox("管理テーブル参照と関数候補を読み取ります。\n数十秒以上かかる場合があります。\nゲームデータは変更しません。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[40];std::snprintf(n,sizeof(n),"tactic_descriptor_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::DescReport report;ship::descCollect(messageMemory,report,mode==1);
    if(!report.guard){MessageBox("管理テーブルが実機確認値と不一致。診断中止。")();return;}
    if(tableSave(path,descriptorReportText(report,mode==1))) {
        MessageBox msg("TXT保存成功\n"+filename+"\n参照 "+std::to_string(report.refTotal)+
            " / 索引 "+std::to_string(report.indexed)+"\n呼出 "+std::to_string(report.callTotal)+
            " / 未読 "+std::to_string(report.unread+report.callUnread+report.tableUnread));msg();
    } else MessageBox("TXT保存失敗。途中ファイルが残る場合があります。")();
}

static std::string lookupWideContext(U a) {
    std::string out;
    U base=a&~U(3);
    for(int i=-12;i<=8;++i) {
        U p=U(int64_t(base)+4*i),v;
        if(i!=-12)out+=" ";
        out+=hex8(p)+":"+(ship::nativeWord(messageMemory,p,v)?hex8(v):"????????");
    }
    return out;
}
static std::string lookupReportText(const ship::LookupReport &d,bool runtime) {
    std::string out="Slime MoriMori 3 JP v0.3.3 - leaf function callers (type fix)\nTITLE=000400000005C300\nMODE=";
    out+=runtime?"STATIC_AND_RAM":"STATIC_ONLY";
    out+="\nGUARD_OK=1 LOOKUP_ENTRY=002B21F0 DESCRIPTOR=004C4778\n";
    for(unsigned i=0;i<2;++i)out+="DEPTH="+std::to_string(i+1)+" PAGES="+std::to_string(d.pages[i])+
        " UNREAD="+std::to_string(d.unread[i])+" TOTAL="+std::to_string(d.total[i])+"\n";
    out+="SAVED="+std::to_string(d.hits.size())+" POINTER_TOTAL="+std::to_string(d.ptrTotal)+
        " POINTER_SAVED="+std::to_string(d.pointers.size())+" ENTRY_CANDIDATES="+std::to_string(d.entries.size())+
        " NEARBY_VALUES_TOTAL="+std::to_string(d.litTotal)+" NEARBY_VALUES_SAVED="+std::to_string(d.literals.size())+"\n";
    out+="Unverified ARM/Thumb interpretations; nearby values are NOT proven arguments. Entry candidates are heuristic.\n";
    out+="\nENTRY_CANDIDATES: address\n";
    for(U a:d.entries)out+=hex8(a)+"\n";
    out+="\nREFERENCES: depth address target instruction kind entry_candidate literal context\n";
    const char *kinds[]={"ARM_BL","ARM_B","THUMB_BLX","ARM_LDR_PC","ARM_LDR_REG"};
    for(const auto &h:d.hits)out+=std::to_string(h.depth+1)+" "+hex8(h.addr)+" "+hex8(h.target)+" "+hex8(h.op)+
        " "+kinds[h.kind]+" entry="+hex8(h.entry)+" literal="+hex8(h.literal)+" "+lookupWideContext(h.addr)+"\n";
    out+="\nPOINTERS: address value context\n";
    for(const auto &h:d.pointers)out+=hex8(h.addr)+" "+hex8(h.target)+" "+messageContext(h.addr)+"\n";
    out+="\nNEARBY_VALUES: call address value instruction kind (1 literal,2 immediate,3 ADR,4 build)\n";
    for(const auto &h:d.literals)out+=hex8(h.call)+" "+hex8(h.addr)+" "+hex8(h.value)+" "+hex8(h.op)+" "+std::to_string(h.kind)+"\n";
    return out;
}
void lookupExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    Keyboard kb("文字列関数の呼出元調査",std::vector<std::string>{"固定データのみ","固定＋戦闘RAM（船バトル中・推奨）"});
    int mode=kb.Open();if(mode<0||mode>1)return;
    if(!MessageBox("確認済み関数の呼出元と間接候補を調査します。\n数十秒以上かかる場合があります。\nゲームデータは変更しません。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[40];std::snprintf(n,sizeof(n),"tactic_lookup_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::LookupReport report;ship::lookupCollect(messageMemory,report,mode==1);
    if(!report.guard){MessageBox("関数または管理テーブルが実機確認値と不一致。診断中止。")();return;}
    if(tableSave(path,lookupReportText(report,mode==1))) {
        MessageBox msg("TXT保存成功\n"+filename+"\n直接 "+std::to_string(report.total[0])+
            " / 二段目 "+std::to_string(report.total[1])+"\nポインタ "+std::to_string(report.ptrTotal)+
            " / 未読 "+std::to_string(report.unread[0]+report.unread[1]));msg();
    } else MessageBox("TXT保存失敗。途中ファイルが残る場合があります。")();
}

static ship::LocalReport localBefore;
static TacticStamp localStamp{};
static std::string localReportText(const ship::LocalReport &d,bool compare) {
    std::string out="Slime MoriMori 3 JP v0.3.4 - local tactic message pair candidates\nTITLE=000400000005C300\nGUARD_OK=1 LOOKUP=0026AFDC BIAS=00000A54\n";
    out+=compare?"MODE=AFTER\n":"MODE=BEFORE\n";
    out+="FIELDS=base+18,base+1C (low16); candidates only, not AI verification\n";
    out+="PAGES="+std::to_string(d.pages)+" UNREAD="+std::to_string(d.unread)+" REF_PAGES="+std::to_string(d.refPages)+
         " REF_UNREAD="+std::to_string(d.refUnread)+" REF_TOTAL="+std::to_string(d.refTotal)+" REF_SAVED="+std::to_string(d.refs.size())+"\n";
    out+="CHANGES_TOTAL="+std::to_string(d.changesTotal)+" CHANGES_SAVED="+std::to_string(d.changes.size())+
         " COMPARE_UNREAD="+std::to_string(d.compareUnread)+"\n";
    for(unsigned j=0;j<3;++j)for(unsigned k=0;k<3;++k)out+="REGION="+std::to_string(j)+" ID="+crewHex(ship::pairIds[k])+
        " TOTAL="+std::to_string(d.total[j][k])+" EXACT="+std::to_string(d.exact[j][k])+"\n";
    out+="\nPAIRS: character base raw+18 raw+1C region score swapped exact valid mask and 24 words from base-10\n";
    for(const auto &h:d.hits) {
        out+=crewHex(ship::pairIds[h.character])+" "+hex8(h.base)+" "+hex8(h.a)+" "+hex8(h.b)+" "+
            std::to_string(h.region)+" score="+std::to_string(h.score)+" swapped="+std::to_string(h.swapped)+
            " exact="+std::to_string(h.exact)+" valid="+hex8(h.valid);
        for(unsigned i=0;i<24;++i)out+=" "+((h.valid&(1u<<i))?hex8(h.words[i]):"????????");
        out+="\n";
    }
    out+="\nREFS: location candidate base character context\n";
    for(const auto &h:d.refs)out+=hex8(h.address)+" "+hex8(h.base)+" "+crewHex(ship::pairIds[h.character])+" "+messageContext(h.address)+"\n";
    out+="\nCHANGES: character previous base address old new\n";
    for(const auto &h:d.changes)out+=crewHex(ship::pairIds[h.character])+" "+hex8(h.base)+" "+hex8(h.address)+" "+hex8(h.oldValue)+" "+hex8(h.newValue)+"\n";
    return out;
}
static void localExport(bool compare) {
    TacticStamp s{};
    if(!battleTacticStamp(s))return;
    for(unsigned k=0;k<3;++k)if(std::find(s.crew.id,s.crew.id+3,ship::pairIds[k])==s.crew.id+3) {
        MessageBox("スライバ・ガメゴン・ゴーストの編成で実行してください。")();return;
    }
    if(compare&&(!localBefore.guard||!tacticSameStamp(localStamp,s))) {
        MessageBox("同じ戦闘で先に変更前の記録を実行してください。")();return;
    }
    if(!MessageBox(compare?"変更後の作戦候補を比較します。\n読み取りのみ。":"変更前の作戦候補を記録します。\n読み取りのみ。",DialogType::DialogYesNo)())return;
    if(!battleTacticStamp(s))return;
    if(compare&&!tacticSameStamp(localStamp,s)){MessageBox("戦闘が変わりました。")();return;}
    std::string filename,path;
    for(unsigned i=0;i<100;++i) {
        char n[40];std::snprintf(n,sizeof(n),"tactic_local_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::LocalReport report;ship::localCollect(messageMemory,report);
    if(!report.guard){MessageBox("作戦番号処理が確認値と不一致。診断中止。")();return;}
    if(compare)ship::localCompare(messageMemory,localBefore,report);
    if(!tableSave(path,localReportText(report,compare))){MessageBox("TXT保存失敗。")();return;}
    if(!compare){localBefore=report;localStamp=s;}
    MessageBox msg("TXT保存成功\n"+filename+"\n候補 "+std::to_string(report.hits.size())+
        " / 参照 "+std::to_string(report.refTotal)+"\n変化 "+std::to_string(report.changesTotal)+
        " / 未読 "+std::to_string(report.unread+report.refUnread+report.compareUnread));msg();
}
void localCapture(MenuEntry*){localExport(false);}
void localAfter(MenuEntry*){localExport(true);}

static std::string shipSurveyReport(const ship::ShipSurvey &d) {
    std::string out="Slime MoriMori 3 JP v0.4.1 - enemy ship read-only survey\nTITLE=000400000005C300\n";
    out+="GUARD_OK="+std::to_string(d.guard)+" FAIL_MASK="+hex8(d.failMask)+
        " PLAYER_HP_OK="+std::to_string(d.validSide[0])+" ENEMY_HP_OK="+std::to_string(d.validSide[1])+
        " OWNER_OK="+std::to_string(d.ownerValid)+"\n";
    out+="FAIL_MASK bits:0..3 signature,4 player HP/mirror,5 enemy HP/mirror,6 player stats,7 enemy stats read,8 player crew,9 enemy crew,10 owner pointer.\n";
    out+="OWNER_PTR="+hex8(d.owner)+"\n";
    for(unsigned k=0;k<2;++k) {
        out+=k?"ENEMY ":"PLAYER ";
        out+="MAX="+std::to_string(d.max[k])+" CUR="+std::to_string(d.cur[k])+" MIRROR="+std::to_string(d.mirror[k])+" ATK_RAW="+hex8(d.atk[k])+" SPD_RAW="+hex8(d.spd[k])+" CREW=";
        for(unsigned j=0;j<(k?4u:3u);++j)out+=crewHex(d.crew[k][j])+" ";
        out+="\n";
    }
    out+="Enemy ATK/SPD raw offsets, models, equipment and facility IDs are not verified.\n";
    out+="PAGES="+std::to_string(d.pages)+" UNREAD="+std::to_string(d.unread)+" REF_PAGES="+std::to_string(d.refPages)+
        " REF_UNREAD="+std::to_string(d.refUnread)+" LINK_TOTAL="+std::to_string(d.linkTotal)+" LINK_SAVED="+std::to_string(d.links.size())+"\n";
    for(unsigned k=0;k<2;++k)for(unsigned j=0;j<3;++j)out+="SIDE="+std::to_string(k)+" MATCH_KIND="+std::to_string(j)+" TOTAL="+std::to_string(d.matchTotal[k][j])+"\n";
    out+="\nWINDOWS (kind 0 equipment neighborhood, 1 paired crew records, 2 battle stats, 3 owner, 4 player heap, 5 anchored match, 6 pointer preview)\n";
    for(const auto &w:d.windows) {
        out+="BASE="+hex8(w.base)+" KIND="+std::to_string(w.kind)+"\n";
        for(unsigned i=0;i<w.words.size();++i) {
            const auto &h=w.words[i];if(i%4==0)out+=hex8(h.addr)+":";
            out+=" "+(h.ok?hex8(h.value):"????????");
            if(i%4==3||i+1==w.words.size())out+="\n";
        }
    }
    out+="\nMATCHES: address side kind score (0 current,max; 1 max,attack,speed; 2 max,current)\n";
    for(const auto &h:d.matches)out+=hex8(h.addr)+" "+std::to_string(h.side)+" "+std::to_string(h.kind)+" score="+std::to_string(h.score)+"\n";
    out+="\nLINKS: address pointer side kind (0 fixed anchor, 1 stat match, 2 metadata pointer)\n";
    for(const auto &h:d.links)out+=hex8(h.addr)+" "+hex8(h.target)+" "+std::to_string(h.side)+" "+std::to_string(h.kind)+"\n";
    return out;
}
void shipSurveyExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    if(!MessageBox("敵船と味方船のデータを読み取ります。\n船バトル中に実行してください。\nゲームデータは変更しません。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    std::string path,filename;
    for(unsigned i=0;i<100;++i) {
        char n[40];std::snprintf(n,sizeof(n),"enemy_ship_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int exists=File::Exists(path);
        if(exists==0)break;
        if(exists!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    ship::ShipSurvey d;ship::shipSurveyCollect(messageMemory,d);

    if(!tableSave(path,shipSurveyReport(d))){MessageBox("TXT保存失敗。途中ファイルが残る場合があります。")();return;}
    MessageBox msg(std::string(d.guard?"TXT保存成功":"TXT保存成功（一部未確認）")+"\n"+filename+"\n味方最大HP "+std::to_string(d.max[0])+
        " / 敵最大HP "+std::to_string(d.max[1])+"\n候補 "+std::to_string(d.matches.size())+
        " / 参照 "+std::to_string(d.linkTotal)+"\n未読 "+std::to_string(d.unread+d.refUnread));msg();
}

// v0.4.2 -- ship switching and focused read-only special behaviour report.
static ship::ShipPartsJournal shipPartJournal;
static std::string shipPartString(U parts) {
    std::string s;
    for(unsigned i=0;i<4;++i){if(i)s+=" ";s+=crewHex((parts>>(8*i))&0xFF);}
    return s;
}
static bool shipPartReady(U &parts) {
    if(!nameDiagnosticReady(false))return false;
    if(shipPartJournal.fault){MessageBox("船体変更を停止しました。\nセーブせず再起動してください。")();return false;}
    if(!ship::shipPartsRead(memory,parts)){
        MessageBox("装備データ不一致／戦闘データ残存。\n港の装備画面で実行してください。\n再起動が必要な場合があります。変更なし。")();return false;
    }
    return true;
}
void shipPartStatus(MenuEntry*) {
    U now=0;
    if(!nameDiagnosticReady(false))return;
    if(!memory.read(ship::SHIP_PARTS,now)){MessageBox("装備IDを読み取れません。")();return;}
    std::string s="船体・マスト・船首・かざり\n"+shipPartString(now);
    s+=now==ship::SPECIAL_PARTS?"\n敵専用船ID":"\n通常／混合ID";
    s+=shipPartJournal.active?"\n今回の変更前："+shipPartString(shipPartJournal.original):"\n今回の復元記録なし";
    if(shipPartJournal.fault)s+="\n変更停止中";
    MessageBox box(s); box();
}
void shipPartApply(MenuEntry*) {
    U before=0;
    if(!shipPartReady(before))return;
    if(before==ship::SPECIAL_PARTS){MessageBox("すでに敵専用船です。")();return;}
    if(shipPartJournal.active){MessageBox("先に今回の変更を戻してください。")();return;}
    if(!MessageBox("港の装備画面にいますか？\n"+shipPartString(before)+" → 12 12 12 12\n外見・船内を変更します。能力は別の自動ON/OFFで有効になります。\nまだセーブしないでください。",DialogType::DialogYesNo)())return;
    U now=0;if(!shipPartReady(now)||now!=before)return;
    unsigned r=shipPartJournal.apply(memory,before);
    if(r==0)MessageBox("敵専用船IDに変更しました。\n装備画面を開き直してください。\nセーブせず動作確認してください。")();
    else if(r==1)MessageBox("変更中止。書き換えは確認されませんでした。")();
    else MessageBox("書き込み結果不明。\nセーブせずゲームを再起動してください。")();
}
void shipPartRestore(MenuEntry*) {
    U now=0;if(!shipPartReady(now))return;
    if(!shipPartJournal.active){MessageBox("今回の起動中の復元記録がありません。")();return;}
    if(now!=ship::SPECIAL_PARTS){MessageBox("現在のIDが変更後の値と違います。\n上書きしません。")();return;}
    if(!MessageBox("港の装備画面でのみ実行してください。\n"+shipPartString(now)+" → "+shipPartString(shipPartJournal.original)+"\n元に戻しますか？",DialogType::DialogYesNo)())return;
    if(!shipPartReady(now)||now!=ship::SPECIAL_PARTS)return;
    unsigned r=shipPartJournal.restore(memory);
    if(r==0)MessageBox("変更前の装備IDに戻しました。\n装備画面を開き直してください。")();
    else if(r==1)MessageBox("復元中止。")();
    else MessageBox("復元結果不明。\nセーブせず再起動してください。")();
}
static bool specialCodeGuard() {
    U v=0;
    return ship::nativeWord(codeMemory,0x00419C30,v)&&v==0x00150838&&
      ship::nativeWord(codeMemory,0x004239FC,v)&&v==0x0018B4B0&&
      ship::nativeWord(codeMemory,0x0018B4B0,v)&&v==0xE92D4010&&
      ship::nativeWord(codeMemory,0x0018B4B8,v)&&v==0xEBFF14DE&&
      ship::nativeWord(codeMemory,0x0018B4D4,v)&&v==0xE5840110;
}
static bool reflectQueueGuard() {
    const U check[][2]={
        {0x001B4760,0xE5960014},{0x001B4770,0xE5969018},
        {0x001B47A0,0xEB00FAF1},{0x001B47AC,0xE5860014},
        {0x001B47EC,0xEB02F2D8},{0x00271354,0xE92D4070},
        {0x0027DAE0,0xE5810014},{0x0027DAFC,0xE5810018}
    };
    for(const auto &c:check) {
        U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1])return false;
    }
    return true;
}
static void specialCodeWindow(std::string &out,U start,U size,unsigned &unread) {
    out+="\nCODE BASE="+hex8(start)+" SIZE="+hex8(size)+" (little endian ARM words)\n";
    for(U a=start;a<start+size;a+=4) {
        U v=0;bool ok=ship::nativeWord(codeMemory,a,v);
        if(!ok)++unread;
        if((a-start)%16==0)out+=hex8(a)+":";
        out+=" "+(ok?hex8(v):std::string("????????"));
        if((a-start)%16==12||a+4==start+size)out+="\n";
    }
}
static void specialRamWindow(std::string &out,U start,U size,unsigned &unread) {
    out+="\nRAM BASE="+hex8(start)+" SIZE="+hex8(size)+"\n";
    for(U a=start;a<start+size;a+=4) {
        U v=0;bool ok=memory.read(a,v);
        if(!ok)++unread;
        if((a-start)%16==0)out+=hex8(a)+":";
        out+=" "+(ok?hex8(v):std::string("????????"));
        if((a-start)%16==12||a+4==start+size)out+="\n";
    }
}
// The literal at 00150C3C selects this HP manager; 004D5BA8 is
// referenced by 0027DA30. Read only this fixed, small static range.
static bool specialGlobalWord(U a,U &v) {
    if(!Process::IsPaused()||(a&3)||a<0x004D5B90||a>0x004D5C24)return false;
    MemInfo info;PageInfo page;
    if(R_FAILED(svcQueryMemory(&info,&page,a)))return false;
    if(!(static_cast<U>(info.perm)&MEMPERM_READ)||a<info.base_addr||
       uint64_t(a)+4>uint64_t(info.base_addr)+info.size)return false;
    std::memcpy(&v,reinterpret_cast<const void*>(uintptr_t(a)),4);
    return true;
}
static void specialGlobals(std::string &out,unsigned &unread,bool paired) {
    out+="\nFIXED_GLOBALS\n";
    for(U a=0x004D5B90;a<=0x004D5C24;a+=4){
        U v=0;bool ok=specialGlobalWord(a,v);if(!ok)++unread;
        out+=hex8(a)+": "+(ok?hex8(v):std::string("????????"))+"\n";
    }
    if(!paired)return;
    U root=0;
    if(specialGlobalWord(0x004D5BCC,root)&&!(root&3)&&
       root>=0x08100000&&root<=0x085FFFE0){
        out+="HP_MANAGER_ROOT="+hex8(root)+"\n";
        specialRamWindow(out,root,0x20,unread);
        for(U off:{4u,8u}){
            U side=0;
            if(memory.read(root+off,side)&&!(side&3)&&
               side>=0x08100000&&side<=0x085FFEC0){
                out+="HP_MANAGER_SIDE="+hex8(off)+" -> "+hex8(side)+"\n";
                specialRamWindow(out,side,0x140,unread);
            }
        }
    }
    if(specialGlobalWord(0x004D5BBC,root)&&!(root&3)&&
       root>=0x08100000&&root<=0x085FFF80){
        out+="DAMAGE_QUEUE_ROOT="+hex8(root)+"\n";
        specialRamWindow(out,root,0x80,unread);
    }
    if(specialGlobalWord(0x004D5BA8,root)&&!(root&3)&&
       root>=0x08100000&&root<=0x085FFF80){
        out+="SPECIAL_HELPER_ROOT="+hex8(root)+"\n";
        specialRamWindow(out,root,0x80,unread);
    }
}
// v0.4.5: bounded read-only ARM cross references, including readable fallback.
// CTRPF on this device reports no execute permissions even for known ARM code.
// Match known destinations/literals and immediate stores; raw matches are
// candidates, not proof of execution or function boundaries.
static void specialCrossRefs(std::string &out,unsigned &unread) {
    const U begin=0x00100000,end=0x003F7000;
    const U calls[]={0x0018BBC8,0x0018B4B0,0x0018B398,0x0018B4DC,
        0x0027D770,0x001F336C,0x0027DA30,0x001B45FC,0x001B3DD4};
    const U literals[]={0x004239E8,0x00419C1C,0x004D5BBC,0x004D5BCC,0x003F9DFC};
    constexpr unsigned NC=sizeof(calls)/sizeof(calls[0]),NL=sizeof(literals)/sizeof(literals[0]);
    unsigned counts[NC+NL+2]={},kept[NC+NL+2]={},pages=0,nonexec=0,missing=0,crossMissing=0,self=0;
    std::vector<U> contexts;
    out+="\nCROSS_REF_SCAN ARM WORD CANDIDATES ONLY\nMODE=READABLE_RANGE_BELOW_003F7000\n";
    alignas(4) uint8_t raw[4096];
    for(U page=begin;page<end;page+=4096) {
        bool exec=false;
        if(!codeMemory.page(page,raw,exec)){++missing;continue;}
        if(!exec)++nonexec; // not a reason to skip on this device
        ++pages;
        for(U i=0;i<4096;i+=4){
            U a=page+i,w=0;std::memcpy(&w,raw+i,4);
            if((w>>28)==15)continue;
            unsigned kind=NC+NL+2;U target=0;
            // ARM B/BL, including tail calls.
            if((w&0x0E000000)==0x0A000000){
                int64_t off=w&0xFFFFFF;if(off&0x800000)off-=0x1000000;
                int64_t d=int64_t(a)+8+off*4;
                for(unsigned n=0;n<NC;++n)if(d==calls[n]){kind=n;target=calls[n];break;}
            } else if((w&0x0F7F0000)==0x051F0000){
                int64_t p=int64_t(a)+8+((w&0x00800000)?1:-1)*int64_t(w&0xFFF);
                U v=0;bool ok=false;
                if(p>=page&&p<=int64_t(page)+4092&&!(p&3)){
                    std::memcpy(&v,raw+(p-page),4);ok=true;
                }else if(p>=begin&&p<=end-4&&!(p&3)){
                    ok=ship::nativeWord(codeMemory,U(p),v);
                    if(!ok)++crossMissing;
                }
                if(ok)for(unsigned n=0;n<NL;++n)if(v==literals[n]){
                    kind=NC+n;target=v;break;
                }
            } else if((w&0x0FF00000)==0x05800000&&(w&0xF000)!=0xF000){
                if((w&0xFFF)==0xE0){kind=NC+NL;target=0xE0;}
                else if((w&0xFFF)==0x11C){kind=NC+NL+1;target=0x11C;}
            }
            if(kind>=NC+NL+2)continue;
            // Independent sanity anchors from the user's earlier fixed dumps.
            if((a==0x0018B4C0&&target==0x0018B398)||
               (a==0x0018B484&&target==0x0027DA30)||
               (a==0x001B47A0&&target==0x001F336C))++self;
            ++counts[kind];
            const unsigned cap=kind<NC+NL?64:160;
            if(kept[kind]>=cap)continue;
            ++kept[kind];
            out+="XREF K="+std::to_string(kind)+" AT="+hex8(a)+" WORD="+hex8(w)+" TARGET="+hex8(target)+"\n";
            // Align and de-duplicate small context blocks, all within image.
            U base=(a&~U(0x3F));
            if(base>=begin+0x40)base-=0x40;
            if(base>end-0xC0)base=end-0xC0;
            if(std::find(contexts.begin(),contexts.end(),base)==contexts.end())
                contexts.push_back(base);
        }
    }
    for(unsigned n=0;n<NC+NL+2;++n)
        out+="XREF_COUNT K="+std::to_string(n)+" TOTAL="+std::to_string(counts[n])+
             " KEPT="+std::to_string(kept[n])+"\n";
    out+="XREF_READABLE_PAGES="+std::to_string(pages)+" EXEC_PAGES="+std::to_string(pages-nonexec)+" NONEXEC="+std::to_string(nonexec)+
         " MISSING="+std::to_string(missing)+" CROSS_LITERAL_MISSING="+std::to_string(crossMissing)+"\n";
    out+="XREF_SELF_TEST="+std::to_string(self)+"/3\n";
    // Merge overlapping windows to reduce file size on the device.
    std::sort(contexts.begin(),contexts.end());
    U start=0,stop=0;
    for(U a:contexts){
        if(stop&&a>stop){
            specialCodeWindow(out,start,stop-start,unread);
            start=stop=0;
        }
        if(!stop)start=a;
        stop=std::max(stop,a+0xC0);
    }
    if(stop)specialCodeWindow(out,start,stop-start,unread);
}
static bool specialBattlePair() {
    U a=0,b=0;
    return memory.read(ship::SHIP_PLAYER,a)&&ship::shipClass(a)&&
      memory.read(ship::SHIP_ENEMY,b)&&ship::shipClass(b)&&
      ship::eq(memory,ship::SHIP_PLAYER+0x50,ship::SHIP_ENEMY)&&
      ship::eq(memory,ship::SHIP_ENEMY+0x50,ship::SHIP_PLAYER)&&
      ship::eq(memory,ship::SHIP_PLAYER+0x2C,0x08151190)&&
      ship::eq(memory,ship::SHIP_ENEMY+0x2C,0x08151190);
}
// Activation only while paused, current battle only, special parts only.
static ship::ReflectTrial reflectTrial;
// One-shot bridge: only a successfully committed first pulse signals playback.
static U eruptionAutoWaiting=0, eruptionAutoSignal=0, eruptionAutoTriggered=0;
static U eruptionAutoMode=0, eruptionAutoRoot=0, eruptionAutoQueue=0;
static void eruptionAutoPoll();
static void eruptionAutoAfterTick();
static U autoGate=0, autoDelayMs=3500, autoDamageTick=90, autoDelayActual=0;
static uint64_t autoWaitStart=0;
static bool specialAutoEnabled=false;
static bool specialAutoFault=false;
static bool specialAutoDispatch=false;
static MenuEntry *reflectRunner=nullptr;
static bool reflectReadGlobal(U a,U &root) {
    MemInfo info;PageInfo page;
    if(R_FAILED(svcQueryMemory(&info,&page,a))||
       !(static_cast<U>(info.perm)&MEMPERM_READ)||a<info.base_addr||
       uint64_t(a)+4>uint64_t(info.base_addr)+info.size)return false;
    return Process::Read32(a,root);
}
static bool reflectRoots(U &root,U &queue) {
    return reflectReadGlobal(0x004D5BCC,root)&&reflectReadGlobal(0x004D5BBC,queue);
}
void reflectToggle(MenuEntry*) {
    if(specialAutoEnabled||specialAutoFault){MessageBox("先に敵専用船の能力自動ON/OFFをOFFにしてください。異常停止時は再起動してください。")();return;}
    if(reflectTrial.active){
        reflectTrial.stop();
        if(reflectRunner)reflectRunner->Disable();
        MessageBox("反撃試作：OFF\n登録済みのダメージは処理される場合があります。")();return;
    }
    if(!nameDiagnosticReady(false))return;
    if(!specialCodeGuard()||!reflectQueueGuard()){MessageBox("反撃：確認済み命令と不一致。変更なし。")();return;}
    U root=0,q=0,pending=0,rate=0;ship::ReflectSnapshot s;
    if(!reflectRoots(root,q)||ship::reflectRead(memory,root,s)!=ship::ReflectReady||s.hits!=0||
       !ship::reflectQueueRead(memory,q,s,pending,rate)){
        MessageBox("敵専用船ID 12 12 12 12 の味方船で、最初の被弾前、双方のHPが表示された戦闘中に実行してください。")();return;
    }
    if(!MessageBox("今回の戦闘のみ有効。\nHP表示更新版：被弾12回でゲームのダメージ処理に50を5回登録。\n演出・自動装填は未実装。\nセーブせず試しますか？",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!reflectQueueGuard()||!reflectRoots(root,q)||
       !reflectTrial.start(memory,root,q)||!reflectRunner){
        reflectTrial.stop();MessageBox("反撃試作：開始できません。変更なし。")();return;
    }
    reflectRunner->Enable();MessageBox("反撃試作：ON\n被弾12回で発動します。")();
}
void reflectReport(MenuEntry*) {
    std::string text=reflectTrial.active?"反撃試作：ON":"反撃試作：OFF";
    if(reflectTrial.fault)text+="\n書込確認失敗のため停止。再起動推奨。";
    text+="\n被弾カウンター："+std::to_string(reflectTrial.lastHits)+
          "\n次の発動："+std::to_string(reflectTrial.next)+
          "\n発動："+std::to_string(reflectTrial.bursts)+
          "\n反撃登録回数："+std::to_string(reflectTrial.shots)+
          "\n最後の敵HP："+std::to_string(reflectTrial.lastEnemy);
    MessageBox box(text);box();
}
void reflectRun(MenuEntry *e) {
    if(specialAutoEnabled&&!specialAutoDispatch){e->Disable();return;}
    if(!reflectTrial.active){e->Disable();return;}
    if(engine.armed){reflectTrial.stop();if(!specialAutoDispatch)e->Disable();return;}
    if(Process::IsPaused()||!reflectTrial.pollDue())return;
    U root=0,q=0;
    if(!reflectRoots(root,q)){reflectTrial.stop();if(!specialAutoDispatch)e->Disable();return;}
    if(reflectTrial.observe(memory,root,q)){
        // Use the existing frame-synchronized plugin callback, like the
        // original stats editor. Never call Pause from a frame callback.
        // Re-check the live manager and queue before registering damage.
        if(!Process::IsPaused()){
            U now=0,nq=0;
            if(!reflectRoots(now,nq)||now!=root||nq!=q)reflectTrial.stop();
            else {
                U gate=__atomic_load_n(&autoGate,__ATOMIC_ACQUIRE);
                if(gate && (now!=eruptionAutoRoot||nq!=eruptionAutoQueue||gate==5))reflectTrial.stop();
                else if(gate==1){
                    if(reflectTrial.remaining==5){__atomic_store_n(&eruptionAutoSignal,1u,__ATOMIC_RELEASE);}
                }else if(gate==0||gate==4){
                    if(reflectTrial.apply(memory,now,nq)&&gate==4&&reflectTrial.shots>=5){
                        reflectTrial.stop();__atomic_store_n(&autoGate,5u,__ATOMIC_RELEASE);
                    }
                }
            }
        }
    }
    if(!reflectTrial.active&&!specialAutoDispatch)e->Disable();
}

void specialAbilityExport(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    if(!MessageBox("自動装填・反撃の関連命令を検索します。\n少し時間がかかる場合があります。\n通常の船バトル中（双方生存推奨）に実行。\nゲームデータへの書き込みなし。",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    if(!specialCodeGuard()){MessageBox("確認済み命令と不一致。診断中止。")();return;}
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_special6_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.4.8 - special ship cross-reference analysis, read only\nTITLE=000400000005C300\nGUARD_OK=1\n";
    out+="Known normal table=00419C1C special=004239E8; normal update=00150838; special update=0018B4B0; calls=0018B398,0018B4DC.\n";
    out+="WARNING: special +110 and +120 exceed ordinary player object stride FC. Do not swap vtables or execute enemy methods on player.\n";
    unsigned unread=0;
    specialCodeWindow(out,0x00419C00,0x80,unread);
    specialCodeWindow(out,0x004239C0,0x90,unread);
    specialCodeWindow(out,0x00150000,0x1000,unread);
    specialCodeWindow(out,0x0018B000,0x1000,unread);
    specialCodeWindow(out,0x0018C000,0x1000,unread);
    // v0.4.3: bounded code windows for the two ability paths,
    // normal HP synchronization, enemy setup, and candidate downstream calls.
    // Data only: never execute functions or patch vtables.
    const U extra[][2]={
        {0x0018A000,0x1000}, // earlier enemy initialization and callbacks
        {0x0014F000,0x1000}, // ordinary common ship callbacks
        {0x0016F800,0x800},  // callbacks shared by ordinary/special class
        {0x0027D000,0x1000}, // special helpers and the candidate receiving 50
        {0x001B4400,0x800},  // downstream call from 0027DA30
        {0x0033FD00,0x400},  // second downstream call from 0027DA30
        {0x001CE000,0x800},  // tail-call from 0029C1C4
        {0x0029BD00,0x600},  // countdown/random candidates
        {0x0029C100,0x400},
        {0x0029F900,0x400},
        {0x002A3F00,0x1100}, // shared effects, animation, and action helpers
        {0x002C0900,0x400},  // ordinary HP update helper
        {0x002C1600,0x400},  // special constructor helper
        {0x002C2000,0x400},
        {0x001F3000,0x1000}, // candidate HP change at 001F336C
        {0x001B3000,0x1400}, // queued damage update at 001B3DD4
        {0x00271000,0x800},  // display helpers called by the damage queue
        {0x003F9D60,0x100},  // special event thresholds at 003F9DFC
        {0x003E53A0,0x80},   // constructor resource identifiers
        {0x001C6800,0x1800}, // special ship allocation and side managers
        {0x00185C00,0x1400}, // 00186060 receives special construction flag
        {0x0026C800,0x1000}, // battle controller / ship ID lookup
        {0x00357A00,0x600},  // side object registration
        {0x0027FE00,0x400}   // confirmed hit counter increment
    };
    for(unsigned i=0;i<sizeof(extra)/sizeof(extra[0]);++i)
        specialCodeWindow(out,extra[i][0],extra[i][1],unread);
    // Enumerate calls in known routines, excluding the inline literal pool.
    const U paths[][2]={{0x0018B398,0x0018B48C},{0x0018B4B0,0x0018B920},
        {0x0018B95C,0x0018BBB8},{0x0018BBCC,0x0018BC20}};
    for(const auto &r:paths)for(U a=r[0];a<r[1];a+=4){
        U op=0;if(!ship::nativeWord(codeMemory,a,op))continue;
        if((op&0x0F000000)!=0x0B000000||(op>>28)==15)continue;
        int64_t off=op&0xFFFFFF;if(off&0x800000)off-=0x1000000;
        int64_t dest=int64_t(a)+8+off*4;
        if(dest<0x00100000||dest>0x003F6F00)continue;
        out+="BL_CANDIDATE "+hex8(a)+" -> "+hex8(U(dest))+"\n";
    }
    specialCrossRefs(out,unread);
    bool paired=specialBattlePair();
    out+="\nBATTLE_PAIR_OK="+std::to_string(paired)+"\n";
    specialGlobals(out,unread,paired);
    specialRamWindow(out,0x0817E330,0x50,unread);
    specialRamWindow(out,0x0817F258,0x98,unread);
    if(paired){
        specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
        specialRamWindow(out,ship::SHIP_ENEMY,0xFC,unread);
        // No arbitrary pointer chasing; only the four verified model object slots.
        for(U base:{ship::SHIP_PLAYER,ship::SHIP_ENEMY})for(unsigned slot=0;slot<4;++slot){
            U p=0;if(memory.read(base+4+slot*8,p)&&p>=0x08100000&&p<=0x085FFFBC&&
              !(p&3)&&ship::eq(memory,p,0x004205E8))specialRamWindow(out,p,0x44,unread);
        }
    }
    out+="\nUNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。途中ファイルが残る場合があります。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n戦闘ペア "+std::to_string(paired)+" / 未読 "+std::to_string(unread)+"\n読み取りのみ")();
}

// Optional repeated snapshots, no code scan and no game writes.
void specialStateExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()){
        MessageBox("船バトル中の確認済みデータが必要です。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_state_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.4.8 - battle state, read only\nBATTLE_PAIR_OK=1\n";
    specialGlobals(out,unread,true);
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    specialRamWindow(out,ship::SHIP_ENEMY,0xFC,unread);
    for(unsigned side=0;side<2;++side){
        const U base=side?ship::SHIP_ENEMY:ship::SHIP_PLAYER;
        U hp=0,hits=0,parts=0;
        bool ok=memory.read(base+0xC0,hp)&&memory.read(base+0xE0,hits);
        out+="SIDE="+std::to_string(side)+" READ_OK="+std::to_string(ok)+
             " HP="+std::to_string(hp)+" E0="+std::to_string(hits)+"\n";
        if(side==0&&memory.read(ship::SHIP_PARTS,parts))
            out+="PLAYER_PARTS="+hex8(parts)+"\n";
    }
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

void specialEffectExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       !ship::eq(memory,ship::SHIP_ENEMY,ship::SHIP_SPECIAL_TABLE)){
        MessageBox("敵専用船が敵側にいる船バトル中に実行してください。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_effect_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.6.6 - native special enemy effect state, read only\nBATTLE_PAIR_OK=1\n";
    specialGlobals(out,unread,true);
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    // Only the confirmed enemy-specific class has the extended state.
    // Never read the player as if it had this extended object, and never write.
    specialRamWindow(out,ship::SHIP_ENEMY,0x128,unread);
    for(unsigned side=0;side<2;++side){
        const U base=side?ship::SHIP_ENEMY:ship::SHIP_PLAYER;
        U hp=0,hits=0,parts=0;
        bool ok=memory.read(base+0xC0,hp)&&memory.read(base+0xE0,hits);
        out+="SIDE="+std::to_string(side)+" READ_OK="+std::to_string(ok)+
             " HP="+std::to_string(hp)+" E0="+std::to_string(hits)+"\n";
        if(side==0&&memory.read(ship::SHIP_PARTS,parts))
            out+="PLAYER_PARTS="+hex8(parts)+"\n";
    }
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

void specialEffectProbe(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       !ship::eq(memory,ship::SHIP_PLAYER,ship::SHIP_NORMAL_TABLE)||
       !ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS)){
        MessageBox("敵専用船を味方として使用している船バトル中に実行してください。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_effect_probe_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.6.7 - effect resource and model probe, read only\nBATTLE_PAIR_OK=1\n";
    specialGlobals(out,unread,true);
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    U enemyClass=0;
    memory.read(ship::SHIP_ENEMY,enemyClass);
    specialRamWindow(out,ship::SHIP_ENEMY,enemyClass==ship::SHIP_SPECIAL_TABLE?0x128:0xFC,unread);
    // Only specific effect-manager globals and existing model references.
    // No scanning, calls to native game functions, or RAM writes.
    std::vector<U> seen;
    auto window=[&](U p,U size){
        if(!ship::reflectRam(p,size)||std::find(seen.begin(),seen.end(),p)!=seen.end())return;
        seen.push_back(p);specialRamWindow(out,p,size,unread);
    };
    for(U address:{0x004D5BACu,0x004D5BA8u,0x004D5C10u,0x004D5C20u}){
        U p=0;if(!specialGlobalWord(address,p))continue;
        out+="EFFECT_GLOBAL="+hex8(address)+" -> "+hex8(p)+"\n";
        window(p,0x80);
        // Follow only a bounded prefix of potential pointers.
        if(!ship::reflectRam(p,0x40))continue;
        for(U offset=0;offset<0x40;offset+=4){
            U child=0;if(memory.read(p+offset,child)&&child!=p&&ship::reflectRam(child,0x40)){
                out+="EFFECT_CHILD="+hex8(p+offset)+" -> "+hex8(child)+"\n";
                window(child,0x40);
            }
        }
    }
    for(U base:{ship::SHIP_PLAYER,ship::SHIP_ENEMY}){
        U p=0;
        for(U off:{4u,8u,0x0Cu,0x10u,0x14u,0x18u,0x1Cu,0x20u,0x24u,0x44u,0x54u}){
            if(!memory.read(base+off,p)||!ship::reflectRam(p,0x60))continue;
            out+="MODEL_REF="+hex8(base+off)+" -> "+hex8(p)+"\n";
            window(p,0x60);
        }
    }
    for(unsigned side=0;side<2;++side){
        const U base=side?ship::SHIP_ENEMY:ship::SHIP_PLAYER;
        U hp=0,hits=0,parts=0;
        bool ok=memory.read(base+0xC0,hp)&&memory.read(base+0xE0,hits);
        out+="SIDE="+std::to_string(side)+" READ_OK="+std::to_string(ok)+
             " HP="+std::to_string(hp)+" E0="+std::to_string(hits)+"\n";
        if(side==0&&memory.read(ship::SHIP_PARTS,parts))
            out+="PLAYER_PARTS="+hex8(parts)+"\n";
    }
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

// v0.4.8: read-only ammunition investigation. Compare two paused snapshots
// in the same battle, before and after manually loading one cannon.
// Bounded, permission-checked roots and references, no writes to game memory.
static void ammoSnapshot(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       !ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS)){
        MessageBox("敵専用船での船バトル中に実行してください。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ammo_state_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.4.8 - ammunition snapshot, read only\nTITLE=000400000005C300\n";
    specialGlobals(out,unread,true);
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    specialRamWindow(out,ship::SHIP_ENEMY,0xFC,unread);
    const U roots[]={0x004D5BB8,0x004D5BBC,0x004D5BAC,0x004D5BFC,
        0x004D5BC0,0x004D5BE8,0x004D5C0C,0x004D5C20};
    struct Node {U addr,size,level;};
    std::vector<Node> nodes;
    auto add=[&](U ptr,U size,U level){
        if(!ship::reflectRam(ptr,size)||nodes.size()>=180)return;
        for(const auto &n:nodes)if(n.addr==ptr)return;
        U v=0;if(memory.read(ptr,v))nodes.push_back({ptr,size,level});
    };
    for(U a:roots){
        U p=0;if(specialGlobalWord(a,p)){
            out+="AMMO_ROOT "+hex8(a)+" -> "+hex8(p)+"\n";
            add(p,a==0x004D5BBC?0x90:0x100,0);
        }
    }
    // Read ship references registered by 00357B7C, not modify them.
    for(U a:{0x004C072Cu,0x004C0730u}){
        U p=0;if(ship::nativeWord(codeMemory,a,p)){
            out+="REGISTERED_SHIP "+hex8(a)+" -> "+hex8(p)+"\n";
            add(p,0xEC,0);
        }
    }
    // Controller data reachable from verified live roots. Limit depth, count,
    // extent, and every read to readable game RAM. No scanning of save files.
    std::vector<U> tables;
    for(unsigned k=0;k<nodes.size();++k){
        Node n=nodes[k];
        out+="AMMO_NODE LEVEL="+std::to_string(n.level)+" ADDRESS="+hex8(n.addr)+"\n";
        specialRamWindow(out,n.addr,n.size,unread);
        U table=0;
        if(memory.read(n.addr,table)&&!(table&3)&&table>=0x00400000&&table<=0x004B6FC0&&
           tables.size()<40&&std::find(tables.begin(),tables.end(),table)==tables.end()){
            tables.push_back(table);
        }
        if(n.level>=2)continue;
        U scan=n.level==0?n.size:0x60;
        if(scan>n.size)scan=n.size;
        for(U off=0;off<scan;off+=4){
            U p=0;
            if(memory.read(n.addr+off,p)&&ship::reflectRam(p,0x100)){
                out+="AMMO_EDGE "+hex8(n.addr+off)+" -> "+hex8(p)+"\n";
                add(p,0x100,n.level+1);
            }
        }
    }
    for(U p:tables)specialCodeWindow(out,p,0x40,unread);
    // Candidate battle object updates, side managers and their callees.
    const U code[][2]={{0x00387000,0x1A00},{0x00358000,0xA00},
        {0x0019DC00,0xC00},{0x00234000,0x900},{0x00290000,0x700},
        {0x001C9C00,0x500},{0x0026CE00,0x500},{0x002A0900,0x400},
        {0x0027F000,0xE00}};
    for(const auto &r:code)specialCodeWindow(out,r[0],r[1],unread);
    out+="AMMO_NODE_COUNT="+std::to_string(nodes.size())+"\nUNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

// v0.4.9: trace only new live objects in the two verified side slot arrays.
// The v0.4.8 dump revealed legitimate actor pointers above 08600000.
// Extend read-only range for this tracer only; no other writer is changed.
static bool ammoRead(U a,void *out,U size) {
    if(!out||!size||(a&3)||a<0x08100000||uint64_t(a)+size>0x08800000)return false;
    MemInfo info;PageInfo page;
    if(R_FAILED(svcQueryMemory(&info,&page,a))||!(static_cast<U>(info.perm)&MEMPERM_READ)||
       a<info.base_addr||uint64_t(a)+size>uint64_t(info.base_addr)+info.size)return false;
    std::memcpy(out,reinterpret_cast<const void*>(uintptr_t(a)),size);return true;
}
static constexpr U AMMO_SLOT_COUNT=34;
static_assert(AMMO_SLOT_COUNT*sizeof(U)==0x88,"ammo slots");
static U ammoBoostTraceStatus();
static U ammoBoostTraceCount();
struct AmmoTrack {
    U ptr,side,slot,born,table,seen,boostAtBirth;
};
struct AmmoSample {
    U tick,ptr,side,slot,boostStatus,boostCount,born;
    U words[128]; // 0x200: includes confirmed vertical velocity and gravity candidates
    U wordCount;
};
// Compact full-flight sample. Keep the initial raw snapshot separately.
struct AmmoFlight {
    U tick,born,ptr,side,slot,valid;
    U data[14];
};
struct AmmoTrace {
    bool active=false;
    U tick=0,root=0,q=0,first=0,skipped=0,stopReason=0,totalTracks=0,evicted=0;
    ship::ReflectSnapshot battle;
    U baseline[2][AMMO_SLOT_COUNT]={},sampleCount[2]={},previous[2][AMMO_SLOT_COUNT]={};
    std::vector<AmmoTrack> tracks;
    std::vector<AmmoSample> samples;
    std::vector<AmmoFlight> flights;
};
// Retain complete groups of at most 12 samples for the latest 40 launches.
static void ammoTraceMakeRoom(AmmoTrace &t){
    if(t.tracks.size()<40)return;
    const AmmoTrack old=t.tracks.front();
    t.samples.erase(std::remove_if(t.samples.begin(),t.samples.end(),[&](const AmmoSample &s){
        return s.ptr==old.ptr&&s.born==old.born&&s.side==old.side;
    }),t.samples.end());
    t.flights.erase(std::remove_if(t.flights.begin(),t.flights.end(),[&](const AmmoFlight &f){
        return f.ptr==old.ptr&&f.born==old.born&&f.side==old.side;
    }),t.flights.end());
    t.tracks.erase(t.tracks.begin());
    ++t.evicted;
}
static AmmoTrace ammoTrace;
static MenuEntry *ammoRunner=nullptr;
static void ammoTraceStop() {
    ammoTrace.active=false;if(ammoRunner)ammoRunner->Disable();
}
static bool ammoTracePair(ship::ReflectSnapshot &snap,U &root,U &q,bool allowZeroHP=false) {
    if(!reflectRoots(root,q)||ship::reflectRead(memory,root,snap,allowZeroHP)==ship::ReflectInvalid)return false;
    U pending=0,rate=0;
    return ship::reflectQueueRead(memory,q,snap,pending,rate);
}
void ammoTraceStart(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!ammoRunner)return;
    if(ammoTrace.active){MessageBox("記録中です。先に保存してください。")();return;}
    if(!MessageBox("弾が出る前に開始し、メニューを閉じて待ってください。\n味方の弾を直近40個分、1発につき最大60フレーム記録します。\n古い記録は自動更新されます。\nゲームデータ変更なし。開始しますか？",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false))return;
    AmmoTrace t;
    if(!ammoTracePair(t.battle,t.root,t.q)||
       !ammoRead(t.battle.side[0],t.baseline[0],sizeof(t.baseline[0]))||
       !ammoRead(t.battle.side[1],t.baseline[1],sizeof(t.baseline[1]))){
        MessageBox("船バトルの弾一覧を確認できません。")();return;
    }
    std::memcpy(t.previous,t.baseline,sizeof(t.previous));
    t.tracks.reserve(40);t.samples.reserve(480);t.flights.reserve(2400);
    ammoTrace=std::move(t);ammoTrace.active=true;ammoRunner->Enable();
    MessageBox("弾の記録：開始\nメニューを閉じて弾が供給されるまで待ってください。")();
}
void ammoTraceRun(MenuEntry *e) {
    auto &t=ammoTrace;
    if(!t.active){e->Disable();return;}
    if(Process::IsPaused())return;
    ship::ReflectSnapshot snap;U root=0,q=0;
    if(!ammoTracePair(snap,root,q,true)||root!=t.root||q!=t.q||!ship::reflectSameBattle(t.battle,snap)){
        t.stopReason=1;ammoTraceStop();return;
    }
    ++t.tick;
    for(U side=0;side<1;++side){
        U slots[AMMO_SLOT_COUNT]={};
        if(!ammoRead(snap.side[side],slots,sizeof(slots))){t.stopReason=2;ammoTraceStop();return;}
        for(U &old:t.baseline[side])if(old&&std::find(slots,slots+AMMO_SLOT_COUNT,old)==slots+AMMO_SLOT_COUNT)old=0;
        for(U slot=0;slot<AMMO_SLOT_COUNT;++slot){
            U p=slots[slot];if(!p)continue;
            bool old=false;for(U b:t.baseline[side])if(b==p){old=true;break;}
            if(old)continue;
            // A pointer may be reused after a slot becomes empty; treat a
            // new appearance as a new track. Unreadable pointers are logged too.
            auto found=std::find_if(t.tracks.begin(),t.tracks.end(),[&](const AmmoTrack &a){
                return a.ptr==p&&a.side==side&&a.seen+1>=t.tick;
            });
            if(found==t.tracks.end()){
                // An evicted but still-live object must not be counted again.
                if(std::find(t.previous[side],t.previous[side]+AMMO_SLOT_COUNT,p)!=t.previous[side]+AMMO_SLOT_COUNT)continue;
                ammoTraceMakeRoom(t);
                U table=0;ammoRead(p,&table,4);
                t.tracks.push_back({p,side,slot,t.tick,table,t.tick,ammoBoostTraceStatus()});
                found=t.tracks.end()-1;
                ++t.totalTracks;
                if(side==0&&!t.first)t.first=t.tick;
            }else{
                if(found->seen==t.tick)continue;
                found->seen=t.tick;
            }
            U elapsed=t.tick-found->born;
            if(elapsed>=60||t.flights.size()>=2400)continue;
            AmmoSample sample={};sample.tick=t.tick;sample.ptr=p;sample.side=side;sample.slot=slot;
            sample.born=found->born;sample.boostStatus=ammoBoostTraceStatus();sample.boostCount=ammoBoostTraceCount();
            U table=0;
            if(ammoRead(p,&table,4)&&table>=0x00400000&&table<=0x004B6FC0&&!(table&3)){
                if(!found->table)found->table=table;
                if(table==found->table&&ammoRead(p,sample.words,sizeof(sample.words))&&sample.words[0]==table)sample.wordCount=128;
            }
            // The first twelve frames retain full raw words. The complete
            // trajectory uses a bounded compact log and is read-only.
            AmmoFlight flight={};flight.tick=t.tick;flight.born=found->born;
            flight.ptr=p;flight.side=side;flight.slot=slot;flight.valid=sample.wordCount?1:0;
            const U offsets[]={0x0C,0x10,0x14,0x3C,0x60,0x1F0,0xF4,0xF8,0x24,0xA8,0x1B0,0x1F4,0x1F8,0xF0};
            if(flight.valid)for(U j=0;j<14;++j)flight.data[j]=sample.words[offsets[j]/4];
            t.flights.push_back(flight);
            if(elapsed<12&&t.samples.size()<480){
                if(!sample.wordCount)++t.skipped;
                t.samples.push_back(sample);++t.sampleCount[side];
            }
        }
        std::memcpy(t.previous[side],slots,sizeof(slots));
    }
    // No short time/quantity limit; existing battle/permission guards still stop the trace.
}
void ammoTraceSave(MenuEntry*) {
    if(!nameDiagnosticReady(false))return;
    ammoTraceStop();auto &t=ammoTrace;
    if(t.tracks.empty()){MessageBox("記録された弾候補がありません。もう一度開始してください。")();return;}
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ammo_trace_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.5.8 rolling full-flight trace (read only)\n";
    out+="TICKS="+std::to_string(t.tick)+" FIRST_PLAYER="+std::to_string(t.first)+
        " SAMPLES="+std::to_string(t.samples.size())+" SKIPPED="+std::to_string(t.skipped)+
        " TOTAL_TRACKS="+std::to_string(t.totalTracks)+" EVICTED="+std::to_string(t.evicted)+
        " FLIGHTS="+std::to_string(t.flights.size())+
        " STOP="+std::to_string(t.stopReason)+" BOOST_AT_SAVE="+std::to_string(ammoBoostTraceStatus())+
        " BOOST_COUNT="+std::to_string(ammoBoostTraceCount())+"\n";
    std::vector<U> tables,contexts;
    for(const auto &a:t.tracks){
        out+="TRACK PTR="+hex8(a.ptr)+" SIDE="+std::to_string(a.side)+" SLOT="+std::to_string(a.slot)+
             " BORN="+std::to_string(a.born)+" TABLE="+hex8(a.table)+
             " BOOST_AT_BIRTH="+std::to_string(a.boostAtBirth)+" LAST_SEEN="+std::to_string(a.seen)+"\n";
        if(a.table>=0x00400000&&a.table<=0x004B6FC0&&!(a.table&3)&&tables.size()<16&&
            std::find(tables.begin(),tables.end(),a.table)==tables.end())tables.push_back(a.table);
    }
    for(const auto &a:t.samples){
        out+="SAMPLE TICK="+std::to_string(a.tick)+" PTR="+hex8(a.ptr)+" SIDE="+std::to_string(a.side)+" SLOT="+std::to_string(a.slot)+
             " BORN="+std::to_string(a.born)+" BOOST="+std::to_string(a.boostStatus)+
             " COUNT="+std::to_string(a.boostCount)+" WORDS="+std::to_string(a.wordCount)+"\n";
        for(U n=0;n<a.wordCount;n+=4){
            out+=hex8(a.ptr+n*4)+":";
            for(U j=0;j<4;++j)out+=" "+hex8(a.words[n+j]);out+="\n";
        }
    }
    out+="\nFLIGHT_FIELDS=X Y Z VX DY VY STATE PREV_STATE DIR_X A8 FLAGS VY_OTHER GRAVITY STATE_TABLE\n";
    for(const auto &f:t.flights){
        out+="FLIGHT TICK="+std::to_string(f.tick)+" PTR="+hex8(f.ptr)+" BORN="+std::to_string(f.born)+
            " SLOT="+std::to_string(f.slot)+" VALID="+std::to_string(f.valid);
        if(f.valid)for(U v:f.data)out+=" "+hex8(v);
        out+="\n";
    }
    unsigned unread=0;
    for(U v:tables){
        specialCodeWindow(out,v,0x40,unread);
        for(U off=0;off<0x40;off+=4){
            U p=0;if(ship::nativeWord(codeMemory,v+off,p)&&!(p&3)&&p>=0x00100000&&p<=0x003F6E80&&contexts.size()<100&&
              std::find(contexts.begin(),contexts.end(),p)==contexts.end()){
                contexts.push_back(p);specialCodeWindow(out,p,0x180,unread);
            }
        }
    }
    // Find constructor references to the recorded class tables in the known
    // ARM text range. Bound retained contexts per class.
    unsigned hits[16]={};alignas(4) uint8_t raw[4096];
    for(U page=0x00100000;page<0x003F7000;page+=4096){
        bool exec=false;if(!codeMemory.page(page,raw,exec))continue;
        for(U k=0;k<4096;k+=4){
            U w=0;std::memcpy(&w,raw+k,4);
            if((w&0x0F7F0000)!=0x051F0000||(w>>28)==15)continue;
            U a=page+k;int64_t p=int64_t(a)+8+((w&0x00800000)?1:-1)*int64_t(w&0xFFF);
            U v=0;if(p>=page&&p<=int64_t(page)+4092&&!(p&3))std::memcpy(&v,raw+p-page,4);
            else if(p<0x00100000||p>0x003F6FFC||(p&3)||!ship::nativeWord(codeMemory,U(p),v))continue;
            auto it=std::find(tables.begin(),tables.end(),v);if(it==tables.end())continue;
            unsigned n=unsigned(it-tables.begin());if(n>=16||hits[n]++>=8)continue;
            out+="CLASS_XREF "+hex8(a)+" TABLE="+hex8(v)+"\n";
            U begin=(a&~U(0x3F));if(begin>=0x00100040)begin-=0x40;
            if(begin>0x003F6F00)begin=0x003F6F00;specialCodeWindow(out,begin,0x100,unread);
        }
    }
    out+="UNREAD_CODE_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。記録は保持しています。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n直近："+std::to_string(t.tracks.size())+" / 累計："+std::to_string(t.totalTracks))();
}

// v0.5.8: paused deck snapshot, independent of new-pointer detection.
// Scan only the verified/readable game heap range. Include all current side
// slots, even baseline objects, and matching actor headers outside those lists.
void ammoDeckSave(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!specialCodeGuard())return;
    ship::ReflectSnapshot snap;U root=0,q=0,slots[2][AMMO_SLOT_COUNT]={};
    if(!ammoTracePair(snap,root,q,true)||
       !ammoRead(snap.side[0],slots[0],sizeof(slots[0]))||!ammoRead(snap.side[1],slots[1],sizeof(slots[1]))){
        MessageBox("敵専用船での船バトル中に実行してください。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ammo_deck_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.5.8 paused deck snapshot, read only\n";
    out+="ROOT="+hex8(root)+" Q="+hex8(q)+" SIDE0="+hex8(snap.side[0])+
        " SIDE1="+hex8(snap.side[1])+" BOOST="+std::to_string(ammoBoostTraceStatus())+
        " COUNT="+std::to_string(ammoBoostTraceCount())+" TRACE_TICK="+std::to_string(ammoTrace.tick)+"\n";
    std::vector<U> dumped;
    dumped.reserve(320);
    auto dump=[&](U ptr,const char *origin){
        if(!ptr||std::find(dumped.begin(),dumped.end(),ptr)!=dumped.end())return;
        U w[128]={};
        if(!ammoRead(ptr,w,sizeof(w))){
            out+="UNREADABLE PTR="+hex8(ptr)+" ORIGIN="+origin+"\n";return;
        }
        dumped.push_back(ptr);
        out+="ACTOR PTR="+hex8(ptr)+" ORIGIN="+origin+" TABLE="+hex8(w[0])+
            " X="+hex8(w[3])+" Y="+hex8(w[4])+" Z="+hex8(w[5])+
            " VX="+hex8(w[0x3C/4])+" VY="+hex8(w[0x1F0/4])+
            " STATE="+hex8(w[0xF4/4])+" PREV="+hex8(w[0xF8/4])+
            " A8="+hex8(w[0xA8/4])+"\n";
        for(U side=0;side<2;++side)for(U i=0;i<AMMO_SLOT_COUNT;++i)if(slots[side][i]==ptr)
            out+=" MEMBER SIDE="+std::to_string(side)+" SLOT="+std::to_string(i)+"\n";
        if(root==ammoTrace.root&&q==ammoTrace.q){
            for(const auto &a:ammoTrace.tracks)if(a.ptr==ptr)
                out+=" TRACE_TRACK SIDE="+std::to_string(a.side)+" BORN="+std::to_string(a.born)+
                    " LAST="+std::to_string(a.seen)+"\n";
            for(U side=0;side<2;++side)for(U i=0;i<AMMO_SLOT_COUNT;++i)if(ammoTrace.baseline[side][i]==ptr)
                out+=" TRACE_BASELINE SIDE="+std::to_string(side)+" SLOT="+std::to_string(i)+"\n";
        }
        for(U off=0;off<128;off+=4){
            out+=hex8(ptr+off*4)+":";
            for(U j=0;j<4;++j)out+=" "+hex8(w[off+j]);
            out+="\n";
        }
    };
    for(U side=0;side<2;++side) {
        U raw[0x140/4]={};
        if(ammoRead(snap.side[side],raw,sizeof(raw))){
            out+="MANAGER SIDE="+std::to_string(side)+"\n";
            for(U off=0;off<0x140/4;off+=4){
                out+=hex8(snap.side[side]+off*4)+":";
                for(U j=0;j<4;++j)out+=" "+hex8(raw[off+j]);
                out+="\n";
            }
        }
        for(U p:slots[side])dump(p,"SLOT");
    }
    // Exact known header or shared actor header plus known state subobject.
    // No state, position, or initial-velocity restriction for the known class.
    U pages=0,hits=0,omitted=0;
    alignas(4) U raw[1024];
    for(U a=0x08100000;a<0x08800000;a+=0x1000){
        if(!ammoRead(a,raw,sizeof(raw)))continue;
        ++pages;
        for(U i=0;i<1024;++i){
            U v=raw[i];
            if(v!=0x00447FA0&&((v&3)||v<0x00400000||v>0x004B6FC0))continue;
            U ptr=a+i*4,w[3]={};
            if(i+2<1024){w[0]=raw[i];w[1]=raw[i+1];w[2]=raw[i+2];}
            else if(!ammoRead(ptr,w,sizeof(w)))continue;
            if(w[1]!=0x004B7394||w[2]!=0x00424B7C)continue;
            if(w[0]!=0x00447FA0){
                U stateTable=0;
                if(!ammoRead(ptr+0xF0,&stateTable,4)||stateTable!=0x0044CCCC)continue;
            }
            ++hits;
            if(std::find(dumped.begin(),dumped.end(),ptr)!=dumped.end())continue;
            if(dumped.size()>=320){++omitted;continue;}
            dump(ptr,"HEAP");
        }
    }
    out+="PAGES="+std::to_string(pages)+" HEADER_HITS="+std::to_string(hits)+
         " DUMPED="+std::to_string(dumped.size())+" OMITTED="+std::to_string(omitted)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("甲板の弾：TXT保存成功\n"+filename+
        "\n候補："+std::to_string(dumped.size())+"\n読み取りのみ")();
}

// v0.5.3: trial +0x1F0 vertical velocity candidate, not the recomputed +0x60 delta.
struct AmmoBoost {
    bool active=false,fault=false;
    U root=0,q=0,count=0,last=0,late=0,extra=0,postZeroEnemy=0,postZeroAlly=0;
    U base[AMMO_SLOT_COUNT]={};
    ship::ReflectSnapshot battle;
};
static AmmoBoost ammoBoost;
static U ammoBoostTraceStatus(){return ammoBoost.fault?2:ammoBoost.active?1:0;}
static U ammoBoostTraceCount(){return ammoBoost.count;}
static U ammoSpeed100=40; // horizontal 0.20 to 0.50
static U ammoVertical100=45; // user-confirmed near-original trajectory
static MenuEntry *ammoBoostRunner=nullptr;
static void ammoBoostStop(bool bad=false){
    ammoBoost.active=false;ammoBoost.fault=bad;
    if(ammoBoostRunner&&!specialAutoDispatch)ammoBoostRunner->Disable();
}
static bool ammoBoostGuard() {
    U v=0;
    return specialCodeGuard()&&
       ship::nativeWord(codeMemory,0x003A67EC,v)&&v==0xE59F1004&&
       ship::nativeWord(codeMemory,0x003A67F8,v)&&v==0x00447FA0&&
       ship::nativeWord(codeMemory,0x00447FA4,v)&&v==0x003A67FC&&
       ship::nativeWord(codeMemory,0x00447FB8,v)&&v==0x003A67BC;
}
void ammoBoostSpeed(MenuEntry*) {
    if(ammoBoost.active){MessageBox("先に弾の飛距離試作をOFFにしてください。")();return;}
    Keyboard kb("弾の横速度 ×100（20～50）\n通常15 / 試作40");
    kb.IsHexadecimal(false);U value=ammoSpeed100;
    if(kb.Open(value,ammoSpeed100)!=0)return;
    if(value<20||value>50){MessageBox("20～50を入力してください。")();return;}
    ammoSpeed100=value;
}
void ammoBoostVertical(MenuEntry*) {
    if(ammoBoost.active){MessageBox("先に弾の飛距離試作をOFFにしてください。")();return;}
    Keyboard kb("弾の縦初速 ×100（20～50）\n通常20 / 試作45");
    kb.IsHexadecimal(false);U value=ammoVertical100;
    if(kb.Open(value,ammoVertical100)!=0)return;
    if(value<20||value>50){MessageBox("20～50を入力してください。")();return;}
    ammoVertical100=value;
}
void ammoBoostToggle(MenuEntry*) {
    if(specialAutoEnabled||specialAutoFault){MessageBox("先に敵専用船の能力自動ON/OFFをOFFにしてください。異常停止時は再起動してください。")();return;}
    if(ammoBoost.active){ammoBoostStop();MessageBox("弾の飛距離試作：OFF\n飛行中の弾は変更された速度のままです。")();return;}
    if(!nameDiagnosticReady(false)||!ammoBoostRunner||!ammoBoostGuard()){
        MessageBox("確認済み命令または実行環境と不一致。")();return;
    }
    if(!MessageBox("今回の戦闘のみ。\n敵専用船の確認済み弾の速度を変更します。\n横速度："+ 
       std::to_string(ammoSpeed100)+" / 縦初速："+std::to_string(ammoVertical100)+
       "（×100）\nセーブせず試しますか？",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false)||!ammoBoostGuard())return;
    AmmoBoost t;
    if(!ammoTracePair(t.battle,t.root,t.q)||!ammoRead(t.battle.side[0],t.base,sizeof(t.base))){
        MessageBox("敵専用船での船バトル中に開始してください。")();return;
    }
    ammoBoost=t;ammoBoost.active=true;ammoBoostRunner->Enable();
    MessageBox("弾の飛距離試作：ON\n弾の供給まで待ってください。")();
}
void ammoBoostReport(MenuEntry*) {
    auto &t=ammoBoost;
    std::string msg=t.active?"弾の飛距離試作：ON":"弾の飛距離試作：OFF";
    if(t.fault)msg+="\n書込確認失敗で停止。再起動推奨。";
    msg+="\n横速度（×100）："+std::to_string(ammoSpeed100)+
        "\n縦初速（×100）："+std::to_string(ammoVertical100)+
        "\n2～3フレーム目で検出："+std::to_string(t.late)+
        "\n変更した弾の数："+std::to_string(t.count)+"\n33・34番目の枠で変更："+std::to_string(t.extra)+
        "\n敵HP0後の変更："+std::to_string(t.postZeroEnemy)+"\n自船HP0後の変更："+std::to_string(t.postZeroAlly)+"\n最後の弾："+hex8(t.last);
    MessageBox box(msg);box();
}
void ammoBoostRun(MenuEntry *e) {
    if(specialAutoEnabled&&!specialAutoDispatch){e->Disable();return;}
    auto &t=ammoBoost;
    if(!t.active){e->Disable();return;}
    if(Process::IsPaused())return;
    ship::ReflectSnapshot snap;U root=0,q=0;
    if(!ammoTracePair(snap,root,q,true)||root!=t.root||q!=t.q||!ship::reflectSameBattle(t.battle,snap)){
        ammoBoostStop();return;
    }
    U slots[AMMO_SLOT_COUNT]={};
    if(!ammoRead(snap.side[0],slots,sizeof(slots))){ammoBoostStop();return;}
    for(U &old:t.base)if(old&&std::find(slots,slots+AMMO_SLOT_COUNT,old)==slots+AMMO_SLOT_COUNT)old=0;
    for(U i=0;i<AMMO_SLOT_COUNT;++i){
        U p=slots[i];if(!p)continue;
        bool old=false;for(U orig:t.base)if(orig==p){old=true;break;}if(old)continue;
        U w[128]={};
        if(!ammoRead(p,w,sizeof(w))||!ship::ammoLaunchFrame(w))continue;
        // Live pointer, first-step pattern and permission are checked again.
        U current=0,now=0,nq=0;
        ship::ReflectSnapshot fresh;
        if(Process::IsPaused()||!ammoTracePair(fresh,now,nq,true)||now!=root||nq!=q||
           !ship::reflectSameBattle(snap,fresh)){
            ammoBoostStop();return;
        }
        if(!ammoRead(snap.side[0]+4*i,&current,4)||current!=p||
           !ammoRead(p,w,sizeof(w)))continue;
        const U frame=ship::ammoLaunchFrame(w);if(!frame)continue;
        const U a=p+0x3C,b=p+0x1F0;
        const U vx=ship::bits(float(ammoSpeed100)/100.0f);
        // Account for elapsed natural deceleration on a late match.
        const U vy=ship::bits(float(ammoVertical100-5*(frame-1))/100.0f);
        auto writable=[](U addr){
            MemInfo info;PageInfo page;
            return !(addr&3)&&R_SUCCEEDED(svcQueryMemory(&info,&page,addr))&&
                (static_cast<U>(info.perm)&(MEMPERM_READ|MEMPERM_WRITE))==(MEMPERM_READ|MEMPERM_WRITE)&&
                addr>=info.base_addr&&uint64_t(addr)+4<=uint64_t(info.base_addr)+info.size;
        };
        U oldY=0;
        if(!writable(a)||!writable(b)||!ammoRead(a,&current,4)||
           !ammoRead(b,&oldY,4)){ammoBoostStop();return;}
        if(current!=w[0x3C/4]||oldY!=w[0x1F0/4])continue;
        // No write if the live manager or slot changed during the checks.
        if(Process::IsPaused()||!reflectRoots(now,nq)||now!=root||nq!=q||
           !ammoRead(snap.side[0]+4*i,&current,4)||current!=p)continue;
        if(!Process::Write32(a,vx)||
           (ammoVertical100!=20&&!Process::Write32(b,vy))||
           !ammoRead(a,&current,4)||current!=vx||
           (ammoVertical100!=20&&(!ammoRead(b,&current,4)||current!=vy))){
            ammoBoostStop(true);return;
        }
        if(frame>1)++t.late;
        ++t.count;if(i>=32)++t.extra;if(snap.hp[1]==0)++t.postZeroEnemy;if(snap.hp[0]==0)++t.postZeroAlly;t.last=p;
    }
}


// v0.5.9: one opt-in supervisor owns the two verified battle handlers.
// The manual diagnostic runners are never enabled simultaneously with it.
static MenuEntry *specialAutoRunner=nullptr;
struct SpecialAutoSession {
    bool attached=false,seenEnd=false;
    U root=0,q=0,starts=0;
    ship::ReflectSnapshot last;
};
static SpecialAutoSession specialAuto;
static bool specialIdentitySame(const ship::ReflectSnapshot &a,const ship::ReflectSnapshot &b){
    // Max HP changes are not evidence of a new battle.
    return a.root==b.root&&a.side[0]==b.side[0]&&a.side[1]==b.side[1]&&
        a.type[0]==b.type[0]&&a.type[1]==b.type[1]&&
        a.model[0]==b.model[0]&&a.model[1]==b.model[1]&&
        a.instance[0]==b.instance[0]&&a.instance[1]==b.instance[1];
}
// Fixed signature reads only; the general code scanner remains pause-only.
static bool specialAutoLiveGuard(){
    const U check[][2]={
        {0x00419C30,0x00150838},{0x004239FC,0x0018B4B0},
        {0x0018B4B0,0xE92D4010},{0x0018B4B8,0xEBFF14DE},{0x0018B4D4,0xE5840110},
        {0x003A67EC,0xE59F1004},{0x003A67F8,0x00447FA0},
        {0x00447FA4,0x003A67FC},{0x00447FB8,0x003A67BC},
        {0x001B4760,0xE5960014},{0x001B4770,0xE5969018},
        {0x001B47A0,0xEB00FAF1},{0x001B47AC,0xE5860014},
        {0x001B47EC,0xEB02F2D8},{0x00271354,0xE92D4070},
        {0x0027DAE0,0xE5810014},{0x0027DAFC,0xE5810018}
    };
    for(const auto &c:check){U v=0;if(!reflectReadGlobal(c[0],v)||v!=c[1])return false;}
    return true;
}
static void specialAutoStop(bool bad=false){
    specialAutoEnabled=false;specialAutoFault=specialAutoFault||bad;
    reflectTrial.stop(bad);ammoBoostStop(bad);
    if(reflectRunner)reflectRunner->Disable();
    if(specialAutoRunner)specialAutoRunner->Disable();
}
void specialAutoToggle(MenuEntry*){
    if(specialAutoEnabled){
        specialAutoStop();MessageBox("敵専用船の能力自動：OFF\n発射済みの弾・登録済み反撃はそのままです。")();return;
    }
    if(specialAutoFault||ammoBoost.fault||reflectTrial.fault){
        MessageBox("書込異常のため停止中です。セーブせず再起動してください。")();return;
    }
    if(!nameDiagnosticReady(false)||!specialAutoRunner||!reflectRunner||!ammoBoostRunner||
       !ammoBoostGuard()||!reflectQueueGuard()){
        MessageBox("確認済み実行環境と不一致。変更なし。")();return;
    }
    if(reflectTrial.active||ammoBoost.active){
        MessageBox("先に個別の能力をOFFにしてください。")();return;
    }
    if(!MessageBox("今回のゲーム起動中だけ有効。\n敵専用船での戦闘開始時に自動装填・反撃を開始します。\n通常船では動作しません。\nステータス自動反映との同時使用不可。\nセーブせず試しますか？",DialogType::DialogYesNo)())return;
    if(!nameDiagnosticReady(false)||!ammoBoostGuard()||!reflectQueueGuard())return;
    specialAuto=SpecialAutoSession();specialAutoEnabled=true;
    specialAutoRunner->Enable();
    MessageBox("能力自動：ON\n敵専用船で戦闘を開始してください。")();
}
void specialAutoReport(MenuEntry*){
    std::string msg=specialAutoFault?"異常停止：再起動推奨":!specialAutoEnabled?"能力自動：OFF":
        reflectTrial.active&&ammoBoost.active?"能力自動：戦闘中":
        ammoBoost.active?"能力自動：戦闘中（装填のみ）":"能力自動：戦闘待ち";
    msg+="\n開始した戦闘数："+std::to_string(specialAuto.starts)+
        "\n変更した弾（直近戦闘）："+std::to_string(ammoBoost.count)+
        "\n敵HP0後の弾変更："+std::to_string(ammoBoost.postZeroEnemy)+
        "\n自船HP0後の弾変更："+std::to_string(ammoBoost.postZeroAlly)+
        "\n反撃発動（直近戦闘）："+std::to_string(reflectTrial.bursts)+
        "\n反撃登録回数："+std::to_string(reflectTrial.shots)+
        "\n次の被弾回数："+std::to_string(reflectTrial.next);
    MessageBox box(msg);box();
}
void specialAutoRun(MenuEntry *e){
    if(!specialAutoEnabled){e->Disable();return;}
    if(Process::IsPaused())return;
    if(engine.armed){specialAutoStop();return;}
    if(reflectTrial.fault||ammoBoost.fault){specialAutoStop(true);return;}
    // Active battles: the ammo handler already validates the complete
    // live pair, including zero HP. Do not duplicate its full snapshot
    // in the supervisor. Retaliation has its own guarded, slower poll.
    if(specialAuto.attached&&ammoBoost.active&&!specialAuto.seenEnd){
        specialAutoDispatch=true;
        ammoBoostRun(ammoBoostRunner);
        if(ammoBoost.active&&!ammoBoost.fault&&reflectTrial.active)
            reflectRun(reflectRunner);
        specialAutoDispatch=false;
        if(reflectTrial.fault||ammoBoost.fault){specialAutoStop(true);return;}
        if(ammoBoost.active)return;
        reflectTrial.stop();
        // Inspect teardown/new identity immediately after a guard stop.
    }
    U root=0,q=0,pending=0,rate=0;
    ship::ReflectSnapshot snap;
    const bool roots=reflectRoots(root,q);
    const auto ready=roots?ship::reflectRead(memory,root,snap):ship::ReflectInvalid;
    const bool valid=ready!=ship::ReflectInvalid&&ship::reflectQueueRead(memory,q,snap,pending,rate);
    if(!valid){
        // HP zero is not a battle boundary. Only teardown or changed
        // managers are evidence for a new session.
        if(!ship::shipRuntimePresent(memory)||
           (specialAuto.attached&&roots&&(root!=specialAuto.root||q!=specialAuto.q)))
            specialAuto.seenEnd=true;
        if(reflectTrial.active)reflectTrial.stop();
        if(ammoBoost.active)ammoBoostStop();
        return;
    }
    const bool same=specialAuto.attached&&root==specialAuto.root&&q==specialAuto.q&&
        specialIdentitySame(specialAuto.last,snap);
    if(reflectTrial.active)reflectTrial.stop();
    if(ammoBoost.active)ammoBoostStop();
    // Never re-arm inside the same live battle after a guard stop.
    if((same&&!specialAuto.seenEnd)||ready!=ship::ReflectReady||snap.hits!=0)return;
    if(!specialAutoLiveGuard()){specialAutoStop(true);return;}
    AmmoBoost boost;
    if(!ammoTracePair(boost.battle,boost.root,boost.q)||boost.root!=root||boost.q!=q||
       !ship::reflectSameBattle(snap,boost.battle)||
       !ammoRead(snap.side[0],boost.base,sizeof(boost.base))||
       !reflectTrial.start(memory,root,q))return;
    // A first-frame launch may already exist at auto-start. Only release
    // such baseline pointers if they match the same strict launch signature.
    for(U &p:boost.base){
        U w[128]={};
        if(p&&ammoRead(p,w,sizeof(w))&&ship::ammoLaunchFrame(w))p=0;
    }
    ammoBoost=boost;ammoBoost.active=true;
    specialAuto.attached=true;specialAuto.seenEnd=false;specialAuto.root=root;specialAuto.q=q;
    specialAuto.last=snap;++specialAuto.starts;
    specialAutoDispatch=true;ammoBoostRun(ammoBoostRunner);specialAutoDispatch=false;
    if(ammoBoost.fault)specialAutoStop(true);
}

// v0.6.8: manually armed, one-shot native smoke experiment.
// No enemy class substitution and no writes beyond the player object.
// A temporary normal-update vtable entry invokes the existing game
// function on the game update thread. Keep abilities OFF during this test.
struct SmokeProbe {
    bool patched=false, fault=false;
    bool colourOnly=false,combined=false,colourActive=false,viewOnly=false,motionOnly=false;
    U motionCalls=0,motionBefore=0,motionAfter=0,motionFinal=0;
    bool nativeLock=false,lockOwned=false;
    U lockBefore=0xFFFFFFFF,lockDuring=0xFFFFFFFF,lockFinal=0xFFFFFFFF;
    U viewScene=0,viewObject=0,viewOwner=0,viewTarget=0,viewCalls=0,viewTimer=0,viewEndTimer=0;
    U viewCheck=0;
    U eruption=0;
    U colourModels[8]={},colourCalls=0,colourCheck=0;
    U root=0,q=0,manager=0,ticks=0;
    volatile U state=0; // 1 armed, 2 running, 3 cleaned, 4 refused, 5 uncertain
    U effects[4][2]={};
    U created=0,released=0,stage=0,done=0,failedSlot=0xFFFFFFFF;
    U serial[4]={},instance[4]={},check[4]={};
    bool releaseAttempted[4]={};
    ship::ReflectSnapshot battle;
};
static SmokeProbe smoke;
constexpr U SMOKE_SLOT=0x00419C30, SMOKE_ORIGINAL=0x00150838;
static bool smokeLive(){
    U root=0,q=0,manager=0,pending=0,rate=0;
    ship::ReflectSnapshot now;
    return reflectRoots(root,q)&&root==smoke.root&&q==smoke.q&&
        reflectReadGlobal(0x004D5BAC,manager)&&manager==smoke.manager&&
        ship::eq(memory,manager,0x00423634)&&
        ship::reflectRead(memory,root,now,true)==ship::ReflectReady&&
        ship::reflectSameBattle(smoke.battle,now)&&
        ship::reflectQueueRead(memory,q,now,pending,rate);
}
// ARM ldr [r5,#0x148] uses the low 12-bit immediate.
// v0.6.8 misread the register field as an extra address digit.
// Native effects can use heap allocations beyond the narrow battle-
// object range. Only two words are read, via returned pointers, with an
// independent readable-mapping check. No new write range is introduced.
static bool smokeRead(U a,U &v){
    uint64_t e=uint64_t(a)+4;
    if((a&3)||!((a>=0x08000000&&e<=0x10000000)||
                    (a>=0x14000000&&e<=0x1C000000)))return false;
    MemInfo info;PageInfo page;
    if(R_FAILED(svcQueryMemory(&info,&page,a))||
       !(static_cast<U>(info.perm)&MEMPERM_READ)||a<info.base_addr||
       e>uint64_t(info.base_addr)+info.size)return false;
    std::memcpy(&v,reinterpret_cast<const void*>(uintptr_t(a)),4);
    return true;
}
static bool smokeHandleLive(const U *h,U index){
    U instance=0,serial=0xFFFFFFFF;
    smoke.check[index]=1;smoke.instance[index]=0;smoke.serial[index]=0xFFFFFFFF;
    if(!h[0]||h[1]==0xFFFFFFFF||uint64_t(h[0])+0x10>0xFFFFFFFFULL||
       !smokeRead(h[0]+0xC,instance))return false;
    smoke.instance[index]=instance;smoke.check[index]=2;
    if(!instance||uint64_t(instance)+0x14C>0xFFFFFFFFULL||
       !smokeRead(instance+0x148,serial))return false;
    smoke.serial[index]=serial;smoke.check[index]=3;
    return serial==h[1];
}
// One smoke slot and three independent marker slots. The verified game
// release routine owns the handle reset; never force-clear a live handle.
static bool smokeRelease(void *self,U i){
    U *h=smoke.effects[i];
    if(!h[0]&&h[1]==0xFFFFFFFF)return true;
    if(!smokeLive()||smoke.releaseAttempted[i]||!smokeHandleLive(h,i))return false;
    smoke.releaseAttempted[i]=true;
    using Release=void(*)(void*,U,U*);
    reinterpret_cast<Release>(uintptr_t(0x002A4984))(self,2,h);
    ++smoke.released;
    return !h[0]&&h[1]==0xFFFFFFFF;
}
static bool colourApply(void *self,U stage);
static void smokeEnd(void *self,bool ok){
    smoke.state=5;
    if(!smokeLive())return;
    bool clean=true;
    for(int i=3;i>=0;--i){
        if(!smokeRelease(self,U(i))){
            clean=false;
            if(smoke.failedSlot==0xFFFFFFFF)smoke.failedSlot=U(i);
        }
    }
    if(smoke.combined&&smoke.colourActive&&!colourApply(self,0))clean=false;
    U expected=smoke.combined?7:6;
    if(ok&&clean&&smoke.done==3&&smoke.created==expected&&smoke.released==expected&&
       (!smoke.combined||(smoke.eruption==2&&smoke.colourCalls==4&&!smoke.colourActive)))smoke.state=3;
}
static void smokeCreateStage(void *self){
    using Create=void(*)(U*,void*,U,U,const void*);
    smoke.state=5;
    if(!smokeLive()||smoke.stage>=3||smoke.effects[0][0]||
       smoke.effects[0][1]!=0xFFFFFFFF)return;
    smoke.releaseAttempted[0]=false;
    reinterpret_cast<Create>(uintptr_t(0x002A4B24))(
        smoke.effects[0],self,0x89+smoke.stage,2,
        reinterpret_cast<const void*>(uintptr_t(0x003F9E18)));
    smoke.ticks=0;smoke.state=6;
}
// Check the live player model references and the native material traversal
// before calling the stage helper. No arbitrary colour values are written.
static bool colourWritable(U a,U size){
    uint64_t e=uint64_t(a)+size;
    if((a&3)||!((a>=0x08000000&&e<=0x10000000)||
                 (a>=0x14000000&&e<=0x1C000000)))return false;
    MemInfo info;PageInfo page;
    return R_SUCCEEDED(svcQueryMemory(&info,&page,a))&&
        (static_cast<U>(info.perm)&3)==3&&a>=info.base_addr&&
        e<=uint64_t(info.base_addr)+info.size;
}
static bool colourModelRefs(bool capture){
    smoke.colourCheck=1;
    for(U i=0;i<8;++i){
        U p=0;
        if(!smokeRead(ship::SHIP_PLAYER+4+i*4,p)||!p)return false;
        if(capture)smoke.colourModels[i]=p;
        else if(smoke.colourModels[i]!=p)return false;
    }
    smoke.colourCheck=2;
    for(U i=0;i<4;++i){
        U resource=smoke.colourModels[i*2],obj=smoke.colourModels[i*2+1];
        U cls=0,ref=0,begin=0,end=0;
        if(!smokeRead(resource,cls)||cls!=0x004205E8||
           !smokeRead(obj+4,ref)||ref!=resource||
           !smokeRead(obj+0xC,begin)||!smokeRead(obj+0x10,end)||
           end<=begin||(end-begin)%4||(end-begin)/4>64)return false;
        // The native count helper returns no more than three entries.
        // Check the actual list entries that could be traversed.
        U count=std::min<U>((end-begin)/4,3);
        for(U j=0;j<count;++j){
            smoke.colourCheck=3;
            U entry=0,model=0,mb=0,me=0;
            if(!smokeRead(begin+j*4,entry)||!entry||
               !smokeRead(entry+0xC,model)||!model||
               !smokeRead(model+0x164,mb)||!smokeRead(model+0x168,me)||
               me<mb||(me-mb)%4||(me-mb)/4>256)return false;
            for(U k=0;k<(me-mb)/4;++k){
                U material=0,data=0;
                smoke.colourCheck=4;
                if(!smokeRead(mb+4*k,material)||!material||
                   !smokeRead(material+0x30,data)||!data||
                   !colourWritable(data+0x74,16)||!colourWritable(data+0xE8,4))return false;
            }
        }
    }
    smoke.colourCheck=5;
    return true;
}
static bool colourApply(void *self,U stage){
    if(stage>3||!smokeLive()||!colourModelRefs(false))return false;
    using Apply=void(*)(void*,U);
    reinterpret_cast<Apply>(uintptr_t(0x0027D964))(self,stage);
    ++smoke.colourCalls;smoke.colourActive=stage!=0;
    return true;
}
static void colourUpdate(void *self){
    if(smoke.state==1){
        smoke.state=4;
        if(!smokeLive())return;
        smoke.state=5;
        if(!colourApply(self,1))return;
        smoke.stage=1;smoke.done=1;smoke.ticks=0;smoke.state=2;
    }else if(smoke.state==2){
        if(++smoke.ticks<120)return;
        if(!smokeLive()){if(smoke.ticks>=150)smoke.state=5;return;}
        smoke.state=5;
        U next=smoke.stage<3?smoke.stage+1:0;
        if(!colourApply(self,next))return;
        smoke.stage=next;smoke.ticks=0;
        if(next){smoke.done=next;smoke.state=2;}
        else if(smoke.colourCalls==4&&smoke.done==3)smoke.state=3;
    }
}
// Only the already observed view controller, its existing owner and
// its child effect state. Never replace the owner or camera pointer.
static bool viewRefs(bool capture){
    smoke.viewCheck=1;
    U root=0,scene=0,view=0,owner=0,target=0,v=0;
    if(!reflectReadGlobal(0x004D5BFC,root)||!smokeRead(root,v)||v!=0x0042D048||
       !smokeRead(root+0x2C,scene)||!smokeRead(scene,v)||v!=root||
       !smokeRead(scene+0x3C,view)||!smokeRead(view,v)||v!=0x004308E8)return false;
    smoke.viewCheck=2;
    if(!smokeRead(view+4,owner)||!smokeRead(view+0x10,target)||
       !smokeRead(target,v)||v!=0x0042AC84||
       !colourWritable(target+4,0x14))return false;
    if(owner&&(!smokeRead(owner,v)||v!=0x00435CF4))return false;
    if(!capture&&(scene!=smoke.viewScene||view!=smoke.viewObject||
        owner!=smoke.viewOwner||target!=smoke.viewTarget))return false;
    smoke.viewCheck=3;
    if(capture){
        for(U off:{4u,8u,12u,16u,20u}){
            if(!smokeRead(target+off,v))return false;
            if(off==16){if(int32_t(v)>0)return false;}
            else if(v!=0&&v!=0x80000000)return false;
        }
        smoke.viewScene=scene;smoke.viewObject=view;smoke.viewOwner=owner;smoke.viewTarget=target;
    }
    smoke.viewCheck=4;
    return true;
}
static void viewUpdate(){
    if(smoke.state==1){
        smoke.state=4;
        if(!smokeLive()||!viewRefs(false))return;
        // Native wrapper checks this argument against the current owner.
        // Use its live value; do not alter game ownership state.
        for(U off:{4u,8u,12u,16u,20u}){
            U v=0;if(!smokeRead(smoke.viewTarget+off,v))return;
            if(off==16){if(int32_t(v)>0)return;}
            else if(v!=0&&v!=0x80000000)return;
        }
        U owner=smoke.viewOwner;
        smoke.state=5;
        using View=void(*)(void*,U,U,const void*,const U*);
        // A single native default visual pulse. No looped calls and
        // no arbitrary changes to the view/controller data.
        reinterpret_cast<View>(uintptr_t(0x0029C1C4))(
            reinterpret_cast<void*>(uintptr_t(smoke.viewObject)),45,0,nullptr,&owner);
        ++smoke.viewCalls;
        if(!smokeRead(smoke.viewTarget+16,smoke.viewTimer)||smoke.viewTimer!=45)return;
        smoke.ticks=0;smoke.state=2;
    }else if(smoke.state==2){
        if(++smoke.ticks<120)return;
        if(!smokeLive()){if(smoke.ticks>=150)smoke.state=5;return;}
        smoke.state=5;
        if(!viewRefs(false)||!smokeRead(smoke.viewTarget+16,smoke.viewEndTimer))return;
        // Do not clear a potentially newer pulse. Only clear if the old
        // duration has expired, and the original object/owner still match.
        if(int32_t(smoke.viewEndTimer)>0)return;
        using Clear=void(*)(void*);
        reinterpret_cast<Clear>(uintptr_t(0x001CE04C))(
            reinterpret_cast<void*>(uintptr_t(smoke.viewTarget)));
        ++smoke.viewCalls;
        for(U off:{4u,8u,12u,16u,20u}){
            U v=0;if(!smokeRead(smoke.viewTarget+off,v)||
                (v!=0&&v!=0x80000000))return;
        }
        smoke.state=3;
    }
}
// Native counter begins ship model motion 9 and returns to motion 0
// while it is alive. This is separate from the lower-screen view pulse.
static bool motionReady(U &mode){
    U extra=0,hp=0;
    if(!smokeLive()||!colourModelRefs(false)||
       !smokeRead(ship::SHIP_PLAYER+0x24,extra)||extra!=0||
       !smokeRead(ship::SHIP_PLAYER+0xC0,hp)||!hp||
       !smokeRead(ship::SHIP_PLAYER+0x3C,mode))return false;
    mode&=0xFF;return true;
}
static void motionUpdate(void *self){
    using Motion=void(*)(void*,U,U);
    auto apply=reinterpret_cast<Motion>(uintptr_t(0x0027D894));
    if(smoke.state==1){
        smoke.state=4;
        U before=0;
        if(!motionReady(before)||before!=0)return;
        smoke.motionBefore=before;
        smoke.state=5;
        apply(self,9,0);++smoke.motionCalls;
        U v=0;if(!smokeRead(ship::SHIP_PLAYER+0x3C,v))return;
        smoke.motionAfter=v&0xFF;
        if(smoke.motionAfter!=9)return;
        smoke.ticks=0;smoke.state=2;
    }else if(smoke.state==2){
        if(++smoke.ticks<160)return;
        if(!smokeLive()){if(smoke.ticks>=190)smoke.state=5;return;}
        smoke.state=5;
        U current=0;if(!motionReady(current))return;
        smoke.motionFinal=current;
        if(current==0){smoke.state=3;return;} // native update already reset it
        if(current!=9)return; // another game motion took over; do not replace it
        apply(self,0,0);++smoke.motionCalls;
        U v=0;if(!smokeRead(ship::SHIP_PLAYER+0x3C,v))return;
        smoke.motionFinal=v&0xFF;
        if(smoke.motionFinal==0)smoke.state=3;
    }
}
// v0.8.0: original special ship sets the shared motion inhibit byte
// after selecting motion 9. The trace showed it returns to zero on exit.
// Only the ordinary player's common byte E4 is temporarily changed.
// Never call the enemy cleanup routine (it accesses +120).
static bool motionLockRead(U &v){
    U word=0;
    if(!smokeRead(ship::SHIP_PLAYER+0xE4,word))return false;
    v=word&0xFF;return true;
}
static bool motionLockWrite(U expected,U value){
    U v=0;
    return smokeLive()&&colourWritable(ship::SHIP_PLAYER+0xE4,1)&&
        motionLockRead(v)&&v==expected&&
        Process::Write8(ship::SHIP_PLAYER+0xE4,uint8_t(value))&&
        motionLockRead(v)&&v==value;
}
static void lockedMotionEnd(void *self,bool success){
    smoke.state=5;
    if(!smokeLive())return;
    U state=0,mode=0,hp=0;
    if(!motionLockRead(state))return;
    // Do not overwrite any value other than our own recorded 1.
    if(smoke.lockOwned&&state==1){
        if(!motionLockWrite(1,0))return;
        smoke.lockOwned=false;
    }else if(state==0)smoke.lockOwned=false;
    else return;
    if(!motionLockRead(smoke.lockFinal)||smoke.lockFinal!=0||
       !smokeRead(ship::SHIP_PLAYER+0x3C,mode)||
       !smokeRead(ship::SHIP_PLAYER+0xC0,hp))return;
    mode&=0xFF;
    if(mode==9&&hp&&colourModelRefs(false)){
        using Motion=void(*)(void*,U,U);
        reinterpret_cast<Motion>(uintptr_t(0x0027D894))(self,0,0);
        ++smoke.motionCalls;
    }
    if(!smokeRead(ship::SHIP_PLAYER+0x3C,mode))return;
    smoke.motionFinal=mode&0xFF;
    if(success&&smoke.motionFinal==0&&smoke.lockFinal==0)smoke.state=3;
}
static void lockedMotionUpdate(void *self){
    if(smoke.state==1){
        smoke.state=4;
        U before=0;
        if(!motionReady(before)||before!=0||!motionLockRead(smoke.lockBefore)||
           smoke.lockBefore!=0||!colourWritable(ship::SHIP_PLAYER+0xE4,1))return;
        smoke.motionBefore=before;
        smoke.state=5;
        using Motion=void(*)(void*,U,U);
        reinterpret_cast<Motion>(uintptr_t(0x0027D894))(self,9,0);
        ++smoke.motionCalls;
        U v=0;if(!smokeRead(ship::SHIP_PLAYER+0x3C,v))return;
        smoke.motionAfter=v&0xFF;
        if(smoke.motionAfter!=9){lockedMotionEnd(self,false);return;}
        // Mark possible ownership before write; failed verification is
        // handled conservatively by the same-battle cleanup path.
        smoke.lockOwned=true;
        if(!motionLockWrite(0,1)||!motionLockRead(smoke.lockDuring)){
            lockedMotionEnd(self,false);return;
        }
        smoke.ticks=0;smoke.state=2;
    }else if(smoke.state==2){
        ++smoke.ticks;
        // Only poll every 12 updates. Do not add a continuous RAM scan.
        if(smoke.ticks<249&&smoke.ticks%12)return;
        if(!smokeLive()){smoke.state=5;return;}
        U mode=0,hp=0,flag=0;
        if(!smokeRead(ship::SHIP_PLAYER+0x3C,mode)||
           !smokeRead(ship::SHIP_PLAYER+0xC0,hp)||!motionLockRead(flag)){
            lockedMotionEnd(self,false);return;
        }
        if(!hp||(mode&0xFF)!=9||flag!=1){lockedMotionEnd(self,false);return;}
        if(smoke.ticks>=249)lockedMotionEnd(self,true);
    }
}

static bool eruptionTrialActive=false;
static void eruptionTick();
static void smokeUpdate(void *self){
    using Update=void(*)(void*);
    reinterpret_cast<Update>(uintptr_t(SMOKE_ORIGINAL))(self);
    if(uintptr_t(self)!=ship::SHIP_PLAYER)return;
    if(__atomic_load_n(&eruptionAutoWaiting,__ATOMIC_ACQUIRE)){eruptionAutoPoll();return;}
    if(eruptionTrialActive){
        eruptionTick();
        eruptionAutoAfterTick();
        return;
    }
    if(smoke.nativeLock){lockedMotionUpdate(self);return;}
    if(smoke.motionOnly){motionUpdate(self);return;}
    if(smoke.viewOnly){viewUpdate();return;}
    if(smoke.colourOnly){colourUpdate(self);return;}
    using Create=void(*)(U*,void*,U,U,const void*);
    if(smoke.state==1){
        smoke.state=4;
        if(!smokeLive())return;
        smokeCreateStage(self);
    }else if(smoke.state==6||smoke.state==7){
        if(!smokeLive()){smoke.state=5;return;}
        U i=smoke.state==6?0:smoke.stage+1;
        if(!smokeHandleLive(smoke.effects[i],i)){
            if(++smoke.ticks>=8){smoke.failedSlot=i;smokeEnd(self,false);}
            return;
        }
        ++smoke.created;
        if(smoke.state==6){
            const U attachments[]={0x0045937A,0x00459383,0x0045938C};
            U j=smoke.stage+1;
            smoke.state=5;
            if(smoke.stage>=3||smoke.effects[j][0]||smoke.effects[j][1]!=0xFFFFFFFF)return;
            reinterpret_cast<Create>(uintptr_t(0x002A4B24))(
                smoke.effects[j],self,0x8D,2,
                reinterpret_cast<const void*>(uintptr_t(attachments[smoke.stage])));
            smoke.ticks=0;smoke.state=7;
        }else{
            if(smoke.combined&&smoke.stage&& !colourApply(self,smoke.stage)){
                smokeEnd(self,false);return;
            }
            smoke.done=smoke.stage+1;smoke.ticks=0;smoke.state=2;
        }
    }else if(smoke.state==2){
        if(++smoke.ticks<120)return;
        if(!smokeLive()){if(smoke.ticks>=150)smoke.state=5;return;}
        // Do not proceed if any previously created handle has disappeared.
        for(U i=0;i<=smoke.stage+1;++i){
            if(!smokeHandleLive(smoke.effects[i],i)){
                smoke.failedSlot=i;smokeEnd(self,false);return;
            }
        }
        if(smoke.stage==2){
            if(!smoke.combined){smokeEnd(self,true);return;}
            smoke.state=5;
            if(!colourApply(self,3)){smokeEnd(self,false);return;}
            smoke.ticks=0;smoke.state=8;return;
        }
        smoke.state=5;
        if(!smokeRelease(self,0)){
            smoke.failedSlot=0;smokeEnd(self,false);return;
        }
        ++smoke.stage;smokeCreateStage(self);
    }else if(smoke.state==8){
        // Original counter phase changes the smoke after its timer reaches
        // 89. Test only the associated visual effect; no attack or camera.
        if(++smoke.ticks<89)return;
        if(!smokeLive()){if(smoke.ticks>=120)smoke.state=5;return;}
        smoke.state=5;
        if(!smokeRelease(self,0)){smoke.failedSlot=0;smokeEnd(self,false);return;}
        smoke.releaseAttempted[0]=false;
        reinterpret_cast<Create>(uintptr_t(0x002A4B24))(
            smoke.effects[0],self,0x8C,2,
            reinterpret_cast<const void*>(uintptr_t(0x0018B94C)));
        smoke.eruption=1;smoke.ticks=0;smoke.state=9;
    }else if(smoke.state==9){
        if(!smokeLive()){smoke.state=5;return;}
        if(!smokeHandleLive(smoke.effects[0],0)){
            if(++smoke.ticks>=8){smoke.failedSlot=0;smokeEnd(self,false);}
            return;
        }
        ++smoke.created;smoke.eruption=2;smoke.ticks=0;smoke.state=10;
    }else if(smoke.state==10){
        if(++smoke.ticks<70)return;
        if(!smokeLive()){if(smoke.ticks>=100)smoke.state=5;return;}
        smokeEnd(self,true);
    }
}
static U smokeCallback(){return U(uintptr_t(&smokeUpdate));}
static bool smokeRestore(){
    if(!smoke.patched)return true;
    U current=0;
    if(!reflectReadGlobal(SMOKE_SLOT,current)){smoke.fault=true;return false;}
    if(current==SMOKE_ORIGINAL){smoke.patched=false;return true;}
    if(current!=smokeCallback()||!Process::Patch(SMOKE_SLOT,SMOKE_ORIGINAL)||
       !reflectReadGlobal(SMOKE_SLOT,current)||current!=SMOKE_ORIGINAL){
        smoke.fault=true;return false;
    }
    smoke.patched=false;return true;
}
static bool smokeCodeGuard(){
    const U checks[][2]={
        {SMOKE_SLOT,SMOKE_ORIGINAL},{SMOKE_ORIGINAL,0xE92D4010},
        {0x002A4B24,0xE92D40F0},{0x002A4B28,0xE24DD00C},
        {0x002A4B58,0xEB000037},{0x002A4B88,0x00000000},
        {0x002A4984,0xE92D4070},{0x002A4988,0xE1A03001},
        {0x003F9E18,0x5F666645},{0x003F9E1C,0x31305053},
        {0x0018B978,0xE3A02089},{0x0018B98C,0xEB046464},
        {0x0018B9C0,0xE3A0208D},{0x0018B9CC,0xEB046454},
        {0x003F9E0C,0x0045937A},{0x002A49A8,0x15951148},
        {0x003F9E10,0x00459383},{0x003F9E14,0x0045938C},
        {0x0018B810,0xE3A0208A},{0x0018B824,0xEB0464BE},
        {0x0018B850,0xE3A0208D},{0x0018B868,0xEB0464AD},
        {0x0018B6DC,0xE3A0208B},{0x0018B6F0,0xEB04650B},
        {0x0018B71C,0xE3A0208D},{0x0018B734,0xEB0464FA},
        {0x0018B944,0x003F9E18},{0x0018B948,0x003F9E0C}
    };
    for(const auto &p:checks){U v=0;if(!ship::nativeWord(codeMemory,p[0],v)||v!=p[1])return false;}
    return true;
}
static bool colourCodeGuard(){
    const U check[][2]={
        {0x0027D964,0xE92D4070},{0x0027D988,0xEB010779},
        {0x0027DA08,0xEAFB849C},{0x0027DA0C,0x004C0728},
        {0x0027DA10,0x004E18FC},{0x002BF774,0xE5901000},
        {0x0015EC80,0xE92D4FF0},{0x0015EC94,0xE08B018A},
        {0x0015ECB0,0xEB04D6B2},{0x00294780,0xE92D4070},
        {0x0015ECC8,0xEB04D745},{0x002949E4,0xE280000C},
        {0x0015ECF8,0xE5900164},{0x0015ED10,0xE88E100E},
        {0x0015ED14,0xEB04D220},{0x0015ED20,0xE58500C4},
        {0x0015ED48,0x3AFFFFD1},{0x0029359C,0xED9F0A3C}
    };
    for(const auto &c:check){
        U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1])return false;
    }
    return true;
}
static void smokeBegin(bool colour,bool combined=false,bool view=false,bool motion=false,bool nativeLock=false){
    if(smoke.patched||smoke.fault){MessageBox("先に演出の終了操作を行ってください。異常時は再起動。")();return;}
    if(specialAutoEnabled||specialAutoFault||ammoBoost.active||reflectTrial.active||ammoTrace.active||
       !nameDiagnosticReady(false)){MessageBox("能力自動・個別能力・記録をすべてOFFにしてください。")();return;}
    if(!smokeCodeGuard()||!specialCodeGuard()||((colour||combined)&&!colourCodeGuard())){
        MessageBox("演出の確認済み命令と不一致。変更なし。")();return;
    }
    if(combined){
        const U checks[][2]={{0x0018BACC,0xE24F0F62},{0x0018BADC,0xE3A0208C},
            {0x0018BAE8,0xEB046428},{0x0018B94C,0x5F666645},{0x0018B950,0x31305053}};
        for(const auto &c:checks){
            U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
                MessageBox("反撃煙の命令不一致。変更なし。")();return;
            }
        }
    }
    if(view){
        const U checks[][2]={
            {0x0018B500,0xE590002C},{0x0018B504,0xE590703C},{0x0018B920,0x004D5BFC},
            {0x0029C1C4,0xE92D0030},{0x0029C1D0,0xE59CC000},
            {0x0029C1E8,0xEAFCC7A0},{0x001CE070,0xE5801010},
            {0x001CE078,0xE5C02014},{0x001CE04C,0xE3A01000},
            {0x001CE054,0xE5801010},{0x001CE064,0xED800A03}
        };
        for(const auto &c:checks){
            U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
                MessageBox("視点処理の命令が一致しません。変更なし。")();return;
            }
        }
    }
    if(motion){
        const U checks[][2]={
            {0x0018B5C0,0xE3A01009},{0x0018B5C8,0xEB03C8B1},
            {0x0018BB80,0xE3A01000},{0x0018BB88,0xEB03C741},
            {0x0027D894,0xE3510005},{0x0027D8B0,0xEA009D23},
            {0x002A4D44,0xE92D5FF0},{0x002A4D54,0xE5C0103C},
            {0x002A4D58,0xE5900024},{0x002A4DE4,0xE0860187},
            {0x002A4F40,0x3AFFFFA7}
        };
        for(const auto &c:checks){
            U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
                MessageBox("船の動作処理の命令不一致。変更なし。")();return;
            }
        }
    }
    if(nativeLock){
        const U checks[][2]={
            {0x0018B5CC,0xE5C4A0E4},{0x0027D930,0xE5C450E4},
            {0x00150894,0xE5D020E4},{0x0014FEE4,0xE5D030E4},
            {0x0027D898,0x15D030E4}
        };
        for(const auto &c:checks){
            U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
                MessageBox("共通動作フラグの命令不一致。変更なし。")();return;
            }
        }
    }
    std::string prompt=nativeLock?
        "実験：反撃動作9＋本来の動作制御フラグを一時使用します。下画面の揺れ・色・煙・ダメージは追加しません。":motion?
        "実験：船の反撃動作9を1回試して通常動作0に戻します。煙・色・ダメージ・下画面の揺れなし。":view?
        "実験：視点効果の候補を1回だけ短時間呼び出します。煙・色・ダメージなし。":combined?
        "実験：白煙→黒煙→橙色の煙・怒りマーク・船体赤色化を連動し、反撃時の煙を1回だけ試して解除します。反撃ダメージ・カメラなし。":colour?
        "実験：船体の色のみ 段階1→2→3→0。約120更新ごとに切り替えます。":
        "実験：味方船に白煙→黒煙→橙色の煙と怒りマーク1→2→3個を表示し、約120更新ごとに切替・最後に解除します。";
    prompt+="\nゲームの内部処理を使用するため停止・クラッシュの可能性があります。\nセーブせず、通常の敵との戦闘で試しますか？";
    if(!MessageBox(prompt,DialogType::DialogYesNo)())return;
    U root=0,q=0,manager=0,pending=0,rate=0;
    ship::ReflectSnapshot s;
    if(!nameDiagnosticReady(false)||!smokeCodeGuard()||!reflectRoots(root,q)||
       ship::reflectRead(memory,root,s)!=ship::ReflectReady||
       s.type[1]!=ship::SHIP_NORMAL_TABLE||
       !ship::reflectQueueRead(memory,q,s,pending,rate)||
       !reflectReadGlobal(0x004D5BAC,manager)||!ship::reflectRam(manager,0x40)||
       !ship::eq(memory,manager,0x00423634)){
        MessageBox("敵専用船を味方にした通常戦闘中に実行。変更なし。")();return;
    }
    smoke.colourOnly=colour;smoke.combined=combined;smoke.colourActive=false;smoke.viewOnly=view;smoke.motionOnly=motion;
    smoke.motionCalls=smoke.motionBefore=smoke.motionAfter=smoke.motionFinal=0;
    smoke.nativeLock=nativeLock;smoke.lockOwned=false;
    smoke.lockBefore=smoke.lockDuring=smoke.lockFinal=0xFFFFFFFF;
    if(nativeLock){
        U flag=0;
        if(!motionLockRead(flag)||flag!=0||!colourWritable(ship::SHIP_PLAYER+0xE4,1)){
            MessageBox("共通動作フラグが待機状態ではありません。変更なし。")();return;
        }
    }
    smoke.viewCalls=smoke.viewTimer=smoke.viewEndTimer=smoke.viewCheck=0;
    if(view&&!viewRefs(true)){
        MessageBox("視点試験：参照・待機状態を確認できません。変更なし。\n確認段階："+std::to_string(smoke.viewCheck))();return;
    }
    smoke.colourCalls=smoke.colourCheck=smoke.eruption=0;
    if((colour||combined||motion)&&!colourModelRefs(true)){
        MessageBox("色試験：モデル確認不可。変更なし。\n確認段階："+std::to_string(smoke.colourCheck))();return;
    }
    if(motion){
        U mode=0,extra=0;
        if(!smokeRead(ship::SHIP_PLAYER+0x3C,mode)||(mode&0xFF)!=0||
           !smokeRead(ship::SHIP_PLAYER+0x24,extra)||extra){
            MessageBox("船の動作試験：通常待機状態ではありません。変更なし。")();return;
        }
    }
    smoke.root=root;smoke.q=q;smoke.manager=manager;smoke.battle=s;smoke.ticks=0;
    smoke.created=smoke.released=smoke.stage=smoke.done=0;smoke.failedSlot=0xFFFFFFFF;
    for(U i=0;i<4;++i){
        smoke.effects[i][0]=0;smoke.effects[i][1]=0xFFFFFFFF;
        smoke.serial[i]=0xFFFFFFFF;smoke.check[i]=smoke.instance[i]=0;
        smoke.releaseAttempted[i]=false;
    }
    smoke.state=1;smoke.patched=true;
    U current=0;
    if(!Process::Patch(SMOKE_SLOT,smokeCallback())||
       !reflectReadGlobal(SMOKE_SLOT,current)||current!=smokeCallback()){
        smoke.state=4;smokeRestore();smoke.fault=true;
        MessageBox("試験の準備に失敗。セーブせず再起動してください。")();return;
    }
    MessageBox(std::string(motion?"船の動作：試験待ち。":view?"視点：試験待ち。":combined?"反撃演出連動：試験待ち。":colour?"船体の色：試験待ち。":"煙・怒り3段階：試験待ち。")+
        (nativeLock?"\nメニューを閉じ、攻撃せず15秒程度待ってから状態確認・終了を開いてください。":(view||motion)?"\nメニューを閉じ、攻撃せず10秒程度待ってから状態確認・終了を開いてください。":"\nメニューを閉じ、攻撃せず40秒程度待ってから状態確認・終了を開いてください。"))();
}
void smokeStart(MenuEntry*){smokeBegin(false);}
void colourStart(MenuEntry*){smokeBegin(true);}
void combinedStart(MenuEntry*){smokeBegin(false,true);}
void viewStart(MenuEntry*){smokeBegin(false,false,true);}
void motionStart(MenuEntry*){smokeBegin(false,false,false,true);}
void lockedMotionStart(MenuEntry*){smokeBegin(false,false,false,true,true);}
void smokeReport(MenuEntry*){
    U n=smoke.state;
    bool running=n==2||n==6||n==7||n==8||n==9||n==10;
    if(running&&smokeLive()){
        MessageBox("演出確認・解除待ち。\n完了段階："+std::to_string(smoke.done)+" / 3\nメニューを閉じて数秒待ってください。")();return;
    }
    if(running){smoke.state=5;n=5;}
    if(n==1){smoke.state=4;n=4;}
    bool restored=smokeRestore();
    if(n==5||!restored)smoke.fault=true;
    if(smoke.nativeLock){
        std::string msg="反撃動作フラグ試験：状態 "+std::to_string(n)+
            "\n動作番号："+std::to_string(smoke.motionBefore)+" → "+std::to_string(smoke.motionAfter)+" → "+std::to_string(smoke.motionFinal)+
            "\n制御フラグ："+std::to_string(int32_t(smoke.lockBefore))+" → "+std::to_string(int32_t(smoke.lockDuring))+" → "+std::to_string(int32_t(smoke.lockFinal))+
            "\n経過更新："+std::to_string(smoke.ticks)+
            "\n処理呼出："+std::to_string(smoke.motionCalls)+
            "\n試験終了："+((restored&&!smoke.lockOwned)?std::string("復元済み"):std::string("要確認"))+
            "\n状態3=正常復元（上画面は目視）\nセーブせず再起動してください。";
        MessageBox box(msg);box();return;
    }
    if(smoke.motionOnly){
        std::string msg="船の動作試験：状態 "+std::to_string(n)+
            "\n動作番号："+std::to_string(smoke.motionBefore)+" → "+std::to_string(smoke.motionAfter)+" → "+std::to_string(smoke.motionFinal)+
            "\n処理呼出："+std::to_string(smoke.motionCalls)+
            "\nモデル確認："+std::to_string(smoke.colourCheck)+" / 5"+
            "\n試験終了："+(restored?std::string("復元済み"):std::string("復元失敗"))+
            "\n状態3=通常動作確認（演出は目視）\nセーブせず再起動してください。";
        MessageBox box(msg);box();return;
    }
    if(smoke.viewOnly){
        std::string msg="視点試験の状態："+std::to_string(n)+
            "\n参照確認："+std::to_string(smoke.viewCheck)+" / 4"+
            "\n開始時間："+std::to_string(smoke.viewTimer)+
            "\n終了時間："+std::to_string(int32_t(smoke.viewEndTimer))+
            "\n処理呼出："+std::to_string(smoke.viewCalls)+" / 2"+
            "\n試験終了："+(restored?std::string("復元済み"):std::string("復元失敗"))+
            "\n状態3=解除確認 / 5=要確認\nセーブせずゲームを再起動してください。";
        MessageBox box(msg);box();return;
    }
    if(smoke.colourOnly){
        std::string msg="色試験の状態："+std::to_string(n)+
            "\n完了段階："+std::to_string(smoke.done)+" / 3"+
            "\n現在段階："+std::to_string(smoke.stage)+
            "\n色処理呼出："+std::to_string(smoke.colourCalls)+" / 4"+
            "\nモデル確認："+std::to_string(smoke.colourCheck)+" / 5"+
            "\n試験終了："+(restored?std::string("復元済み"):std::string("復元失敗"))+
            "\n状態3＝段階0呼出済み（色は目視確認）\nセーブせず再起動してください。";
        MessageBox box(msg);box();return;
    }
    std::string msg="演出試験の状態："+std::to_string(n)+
        "\n完了段階："+std::to_string(smoke.done)+" / 3"+
        "\n生成確認："+std::to_string(smoke.created)+" / 解除呼出："+std::to_string(smoke.released)+
        "\n異常スロット："+hex8(smoke.failedSlot);
    for(U i=0;i<4;++i){
        msg+="\n"+(i==0?std::string("煙"):std::string("怒り")+std::to_string(i))+
            "："+hex8(smoke.effects[i][0])+" / "+hex8(smoke.effects[i][1]);
    }
    if(smoke.combined)msg+="\n色処理呼出："+std::to_string(smoke.colourCalls)+" / 4"+
        "\n反撃煙："+std::to_string(smoke.eruption)+" / 2"+
        "\n通常色呼出："+(smoke.colourActive?std::string("未確認"):std::string("色処理終了"));
    msg+="\n試験終了："+(restored?std::string("復元済み"):std::string("復元失敗"));
    msg+="\n状態3=全解除確認 / 5=要確認\nセーブせずゲームを再起動してください。";
    MessageBox box(msg);box();
}

// v0.7.2: inspect the two destinations of the native stage-colour
// helper without calling it. It writes a shared 16-word colour block;
// its final dispatch must be understood before enabling it on the player.
static void stageColourExport(MenuEntry*){
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       smoke.patched||smoke.fault||
       !ship::eq(memory,ship::SHIP_PLAYER,ship::SHIP_NORMAL_TABLE)||
       !ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS)){
        MessageBox("敵専用船を味方にした通常戦闘中に実行してください。演出試験は終了しておいてください。")();return;
    }
    const U check[][2]={
        {0x0027D964,0xE92D4070},{0x0027D988,0xEB010779},
        {0x0027DA08,0xEAFB849C},{0x0027DA0C,0x004C0728},
        {0x0027DA10,0x004E18FC}
    };
    for(const auto &c:check){
        U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
            MessageBox("色処理の確認済み命令と不一致。診断中止。")();return;
        }
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_colour_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.7.2 - stage colour diagnostic, read only\nGUARDS_OK=1\n";
    // Known direct targets plus their bounded local surroundings.
    specialCodeWindow(out,0x0027D964,0xCC,unread);
    specialCodeWindow(out,0x0015EC40,0x300,unread);
    specialCodeWindow(out,0x002BF740,0x140,unread);
    // Collect only direct branch candidates inside the two function prefixes.
    std::vector<U> targets;
    for(U start:{0x0015EC80u,0x002BF774u}){
        for(U a=start;a<start+0x100;a+=4){
            U w=0;if(!ship::nativeWord(codeMemory,a,w))continue;
            if((w>>28)==15||(w&0x0E000000)!=0x0A000000)continue;
            int64_t d=w&0xFFFFFF;if(d&0x800000)d-=0x1000000;
            d=int64_t(a)+8+d*4;
            if(d<0x00100000||d>0x003F6F80||targets.size()>=24)continue;
            U t=U(d);
            if(std::find(targets.begin(),targets.end(),t)!=targets.end())continue;
            targets.push_back(t);
            out+="BRANCH "+hex8(a)+" -> "+hex8(t)+"\n";
            specialCodeWindow(out,t,0x80,unread);
        }
    }
    // Fixed static blocks are read via mapping permissions, not written.
    for(U start:{0x004C0728u,0x004E18FCu}){
        U size=start==0x004C0728?4:0x40;
        out+="\nSTATIC BASE="+hex8(start)+"\n";
        for(U a=start;a<start+size;a+=4){
            U v=0;bool ok=reflectReadGlobal(a,v);if(!ok)++unread;
            out+=hex8(a)+": "+(ok?hex8(v):std::string("????????"))+"\n";
        }
    }
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    specialRamWindow(out,ship::SHIP_ENEMY,0xFC,unread);
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

// v0.7.5: bounded, read-only diagnostic for the native counter's
// view-control dispatch. Its target/gate must be identified first.
static void counterViewExport(MenuEntry*){
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       smoke.patched||smoke.fault||
       !ship::eq(memory,ship::SHIP_PLAYER,ship::SHIP_NORMAL_TABLE)||
       !ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS)){
        MessageBox("敵専用船を味方にした通常戦闘中に実行してください。演出試験は終了しておいてください。")();return;
    }
    const U checks[][2]={
        {0x0018B500,0xE590002C},{0x0018B504,0xE590703C},
        {0x0018B920,0x004D5BFC},{0x0018BAA8,0xEB0441C5},
        {0x0029C1C4,0xE92D0030},{0x0029C1E8,0xEAFCC7A0},
        {0x001CE070,0xE5801010},{0x001CE078,0xE5C02014}
    };
    for(const auto &c:checks){
        U v=0;if(!ship::nativeWord(codeMemory,c[0],v)||v!=c[1]){
            MessageBox("視点関連の確認済み命令と不一致。診断中止。")();return;
        }
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_view_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.7.5 - counter view diagnostic, read only\nGUARDS_OK=1\n";
    U root=0,scene=0,view=0,target=0,gate=0;
    bool chain=reflectReadGlobal(0x004D5BFC,root)&&root&&smokeRead(root+0x2C,scene)&&scene&&
               smokeRead(scene+0x3C,view)&&view&&smokeRead(view+4,gate)&&
               smokeRead(view+0x10,target)&&target;
    out+="ROOT="+hex8(root)+" SCENE="+hex8(scene)+" VIEW="+hex8(view)+
        " GATE="+hex8(gate)+" TARGET="+hex8(target)+" CHAIN_OK="+std::to_string(chain)+"\n";
    std::vector<U> seen,vtables;
    auto dump=[&](U p,U size){
        U first=0;
        if(!p||!smokeRead(p,first)||std::find(seen.begin(),seen.end(),p)!=seen.end())return;
        seen.push_back(p);
        out+="\nRAM BASE="+hex8(p)+" SIZE="+hex8(size)+"\n";
        for(U off=0;off<size;off+=4){
            U v=0;bool ok=smokeRead(p+off,v);if(!ok)++unread;
            if((off%16)==0)out+=hex8(p+off)+":";
            out+=" "+(ok?hex8(v):std::string("????????"));
            if(off%16==12||off+4==size)out+="\n";
        }
        if(first>=0x00410000&&first<0x004B7300&&!(first&3)&&
           std::find(vtables.begin(),vtables.end(),first)==vtables.end())vtables.push_back(first);
    };
    dump(root,0xC4);dump(scene,0x50);dump(view,0x100);dump(target,0x80);
    // Only a handful of direct references from the actual view wrapper.
    for(U off:{0u,4u,8u,0xCu,0x14u,0x18u,0x1Cu,0x20u}){
        U p=0;if(view&&smokeRead(view+off,p))dump(p,0x60);
    }
    // Other two native counter dispatch owners (effect/sound candidates).
    for(U a:{0x004D5BE8u,0x004D5C20u,0x004D5C10u}){
        U p=0;if(reflectReadGlobal(a,p)){
            out+="GLOBAL "+hex8(a)+" -> "+hex8(p)+"\n";dump(p,0x80);
        }
    }
    std::vector<U> methods;
    for(U v:vtables){
        specialCodeWindow(out,v,0x50,unread);
        for(U off=0;off<0x50;off+=4){
            U p=0;
            if(!ship::nativeWord(codeMemory,v+off,p)||p<0x00100000||p>0x003F6F00||
                (p&3)||methods.size()>=48||
                std::find(methods.begin(),methods.end(),p)!=methods.end())continue;
            methods.push_back(p);out+="METHOD "+hex8(v+off)+" -> "+hex8(p)+"\n";
            specialCodeWindow(out,p,0x100,unread);
        }
    }
    // Capture the wrapper and the adjacent update/reset code.
    specialCodeWindow(out,0x0029C000,0x280,unread);
    specialCodeWindow(out,0x001CE000,0x180,unread);
    specialRamWindow(out,ship::SHIP_PLAYER,0xFC,unread);
    specialRamWindow(out,ship::SHIP_ENEMY,0xFC,unread);
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

// v0.7.8: upper-screen candidate diagnostic. No native call or patch.
static void upperCameraExport(MenuEntry*){
    if(!nameDiagnosticReady(false)||!specialCodeGuard()||!specialBattlePair()||
       smoke.patched||smoke.fault||
       !ship::eq(memory,ship::SHIP_PLAYER,ship::SHIP_NORMAL_TABLE)||
       !ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS)){
        MessageBox("敵専用船を味方にした通常戦闘中に実行してください。演出試験は終了しておいてください。")();return;
    }
    const U checks[][2]={
        {0x0018B6AC,0xEB03C860},{0x0018BB18,0xEB0461B4},
        {0x0018BB24,0xEB0461CB},{0x0018BB50,0xEB04409B},
        {0x0018B920,0x004D5BFC},{0x0027D834,0xE92D41F0},
        {0x0027D88C,0xEAFF5BFF},{0x002A4258,0xE92D41F0}
    };
    for(const auto &c:checks){
        U w=0;if(!ship::nativeWord(codeMemory,c[0],w)||w!=c[1]){
            MessageBox("関連命令が確認済みの値と違います。診断中止。")();return;
        }
    }
    U root=0,v=0,scene=0,lower=0;
    if(!reflectReadGlobal(0x004D5BFC,root)||!smokeRead(root,v)||v!=0x0042D048||
       !smokeRead(root+0x2C,scene)||!smokeRead(scene+0x3C,lower)||
       !smokeRead(lower,v)||v!=0x004308E8){
        MessageBox("戦闘画面の参照を確認できません。診断中止。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[40];std::snprintf(n,sizeof(n),"ship_camera_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    unsigned unread=0;
    std::string out="Slime MoriMori 3 JP v0.7.8 - upper screen candidates, read only\nGUARDS_OK=1\n";
    out+="ROOT="+hex8(root)+" LOWER_SCENE="+hex8(scene)+" LOWER_VIEW="+hex8(lower)+"\n";
    std::vector<U> seen,vtables,methods,parents;
    auto dump=[&](U p,U size){
        U first=0;
        if(seen.size()>=30||!smokeRead(p,first)||
           std::find(seen.begin(),seen.end(),p)!=seen.end())return false;
        seen.push_back(p);
        out+="\nRAM BASE="+hex8(p)+" SIZE="+hex8(size)+"\n";
        for(U off=0;off<size;off+=4){
            U w=0;bool ok=smokeRead(p+off,w);if(!ok)++unread;
            if(off%16==0)out+=hex8(p+off)+":";
            out+=" "+(ok?hex8(w):std::string("????????"));
            if(off%16==12||off+4==size)out+="\n";
        }
        if(first>=0x00410000&&first<0x004B7300&&!(first&3)&&
           std::find(vtables.begin(),vtables.end(),first)==vtables.end())vtables.push_back(first);
        return true;
    };
    dump(root,0xC4);
    // Siblings of the known lower-screen view, including scene/control references.
    for(U off:{0x18u,0x1Cu,0x24u,0x34u,0x3Cu,0x4Cu,0x50u,0x54u,0x58u,0x5Cu,0x60u,0x64u}){
        U p=0;
        if(smokeRead(root+off,p)){
            out+="ROOT_SLOT "+hex8(off)+" -> "+hex8(p)+"\n";
            if(dump(p,0x100))parents.push_back(p);
        }
    }
    // At most one further level, only objects with plausible static vtables.
    for(U p:parents){
        for(U off=4;off<0x60&&seen.size()<24;off+=4){
            U q=0,w=0;
            if(!smokeRead(p+off,q)||!smokeRead(q,w)||w<0x00410000||
               w>=0x004B7300||(w&3))continue;
            out+="CHILD "+hex8(p+off)+" -> "+hex8(q)+"\n";
            dump(q,0x80);
        }
    }
    // Remaining counter dispatch targets: inspect only, never invoke.
    for(U a:{0x004D5BE8u,0x004D5C20u,0x004D5C10u}){
        U p=0;if(reflectReadGlobal(a,p)){
            out+="GLOBAL "+hex8(a)+" -> "+hex8(p)+"\n";
            dump(p,0x100);
        }
    }
    for(U a:{0x00254890u,0x002BA5C4u,0x002A52F0u,0x00287968u,
             0x0028055Cu,0x002BE854u,0x001F1D10u,0x001F2CD0u}){
        specialCodeWindow(out,a,0x240,unread);
    }
    for(U t:vtables){
        specialCodeWindow(out,t,0x40,unread);
        if(t==0x0042D048)continue;
        for(U off=0;off<0x30&&methods.size()<36;off+=4){
            U p=0;
            if(!ship::nativeWord(codeMemory,t+off,p)||p<0x00100000||
               p>0x003F6E00||(p&3)||std::find(methods.begin(),methods.end(),p)!=methods.end())continue;
            methods.push_back(p);
            out+="METHOD "+hex8(t+off)+" -> "+hex8(p)+"\n";
            specialCodeWindow(out,p,0x180,unread);
        }
    }
    out+="OBJECTS="+std::to_string(seen.size())+" METHODS="+std::to_string(methods.size())+
         "\nUNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ")();
}

// v0.7.9: bounded read-only recording of the original enemy counter.
// No native calls, code patch, object writes, or per-frame heap scans.
struct CameraTraceNode {U origin,ptr,size;};
struct CameraTraceFrame {
    uint64_t tick;
    U valid;
    U data[20][0x128/4];
};
struct CameraTraceData {
    bool active=false,triggered=false,baseline=false;
    U playerClass=0,enemyClass=0;
    U root=0,playerModel=0,enemyModel=0,playerInstance=0,enemyInstance=0;
    U after=0,stop=0,pre=0,ringNext=0,damage=0,lastHP=0,enemyDamage=0,lastEnemyHP=0;
    uint64_t start=0,last=0,firstSample=0;
    std::vector<CameraTraceNode> nodes;
    std::vector<CameraTraceFrame> frames;
};
static CameraTraceData cameraTrace;
static MenuEntry *cameraTraceRunner=nullptr;
static void cameraTraceStop(U reason){
    cameraTrace.active=false;cameraTrace.stop=reason;
    if(cameraTraceRunner)cameraTraceRunner->Disable();
}
static bool cameraTraceIdle(){
    return !engine.armed&&!specialAutoEnabled&&!specialAutoFault&&!reflectTrial.active&&
       !ammoBoost.active&&!ammoTrace.active&&!smoke.patched&&!smoke.fault;
}
static void cameraTraceBegin(bool baseline){
    if(!cameraTraceRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||
       !specialCodeGuard()||!specialBattlePair()||
       !ship::eq(memory,ship::SHIP_ENEMY,baseline?ship::SHIP_NORMAL_TABLE:ship::SHIP_SPECIAL_TABLE)){
        MessageBox(baseline?"通常の敵船との戦闘中に、他の試験・自動機能を全てOFFにしてください。":"敵専用船が敵側にいる戦闘で、他の試験・自動機能を全てOFFにしてください。")();return;
    }
    if(cameraTrace.active){MessageBox("記録中です。先に保存してください。")();return;}
    CameraTraceData t;
    t.baseline=baseline;
    const U enemySize=baseline?0xFC:0x128;
    U player[0xFC/4]={},enemy[0x128/4]={},root[0xC4/4]={};
    if(!ammoRead(ship::SHIP_PLAYER,player,sizeof(player))||
       !ammoRead(ship::SHIP_ENEMY,enemy,enemySize)||
       !ship::shipClass(player[0])||(!baseline&&player[0]!=ship::SHIP_NORMAL_TABLE)||
       enemy[0]!=(baseline?ship::SHIP_NORMAL_TABLE:ship::SHIP_SPECIAL_TABLE)||
       !player[0xC0/4]||!enemy[0xC0/4]||(!baseline&&enemy[0x124/4]>=4)||
       !reflectReadGlobal(0x004D5BFC,t.root)||
       !ammoRead(t.root,root,sizeof(root))||root[0]!=0x0042D048){
        MessageBox("反撃発動前の戦闘と3D画面の参照を確認できません。")();return;
    }
    t.playerClass=player[0];t.enemyClass=enemy[0];t.lastHP=player[0xC0/4];
    t.lastEnemyHP=enemy[0xC0/4];
    t.playerModel=player[1];t.enemyModel=enemy[1];
    t.playerInstance=player[0x58/4];t.enemyInstance=enemy[0x58/4];
    auto add=[&](U origin,U p,U size){
        U tmp[0x128/4]={};
        if(t.nodes.size()>=20||size>sizeof(tmp)||!ammoRead(p,tmp,size))return;
        for(const auto &n:t.nodes)if(n.ptr==p)return;
        t.nodes.push_back({origin,p,size});
    };
    add(0,ship::SHIP_PLAYER,0xFC);add(0,ship::SHIP_ENEMY,enemySize);
    add(0x004D5BFC,t.root,0xC4);
    if(baseline){
        add(t.root+0x60,root[0x60/4],0x100);
        U hpRoot=0,q=0,side0=0,side1=0,qt=0;
        if(reflectRoots(hpRoot,q)&&ammoRead(q,&qt,4)&&qt==0x004284E4&&
           ammoRead(hpRoot+4,&side0,4)&&ammoRead(hpRoot+8,&side1,4)){
            add(0x004D5BCC,hpRoot,0x10);
            add(0x004D5BBC,q,0x4C);
            add(hpRoot+4,side0,0x128);
            add(hpRoot+8,side1,0x128);
        }
        for(U off:{0x24u,0x2Cu,0x3Cu,0x4Cu,0x50u,0x54u,0x58u,0x68u,0x7Cu,0x80u,0x90u})
            add(t.root+off,root[off/4],0x100);
    }else{
        for(U off:{0x60u,0x18u,0x1Cu,0x2Cu,0x34u,0x4Cu,0x54u,0x58u,
                   0x84u,0x88u,0x8Cu,0x90u,0x94u})
            add(t.root+off,root[off/4],0x100);
    }
    U scene=root[0x2C/4],view=0,target=0;
    if(ammoRead(scene+0x3C,&view,4)){
        add(scene+0x3C,view,0x100);
        if(ammoRead(view+0x10,&target,4))add(view+0x10,target,0x40);
    }
    for(U a:{0x004D5BC0u,0x004D5BE8u}){
        U p=0;if(reflectReadGlobal(a,p))add(a,p,0x100);
    }
    if(t.nodes.size()<4||t.nodes[0].ptr!=ship::SHIP_PLAYER||
       t.nodes[1].ptr!=ship::SHIP_ENEMY||t.nodes[2].ptr!=t.root||
       t.nodes[3].ptr!=root[0x60/4]){
        MessageBox("3D座標の記録候補を確認できません。")();return;
    }
    t.frames.reserve(96);
    t.start=svcGetSystemTick();t.active=true;
    cameraTrace=std::move(t);cameraTraceRunner->Enable();
    MessageBox(baseline?"通常弾の命中記録開始（最大90秒）\n敵船に普通の弾を1発当て、数字が出たらすぐSELECTで記録終了・TXT保存してください。":"記録開始\nメニューを閉じ、敵専用船の反撃を1回発生させてください。\n反撃後10秒ほど待ってから記録を保存してください。")();
}
static void cameraTraceStart(MenuEntry*){cameraTraceBegin(false);}
static void cameraBaselineStart(MenuEntry*){cameraTraceBegin(true);}
static void cameraTraceRun(MenuEntry *e){
    auto &t=cameraTrace;
    if(!t.active){e->Disable();return;}
    if(Process::IsPaused())return;
    uint64_t now=svcGetSystemTick();
    // ~100 ms interval; no repeated allocation or SD writes during battle.
    if(t.last&&now-t.last<(t.baseline?5360000ULL:26800000ULL))return;
    t.last=now;
    if(!cameraTraceIdle()||!specialBattlePair()){cameraTraceStop(1);return;}
    U root=0;
    if(!reflectReadGlobal(0x004D5BFC,root)||root!=t.root){cameraTraceStop(1);return;}
    CameraTraceFrame f={};f.tick=now-t.start;
    if(!ammoRead(ship::SHIP_PLAYER,f.data[0],0xFC)||
       !ammoRead(ship::SHIP_ENEMY,f.data[1],t.baseline?0xFC:0x128)||
       !ammoRead(root,f.data[2],0xC4)||
       f.data[0][0]!=t.playerClass||f.data[1][0]!=t.enemyClass||
       f.data[2][0]!=0x0042D048||
       f.data[0][1]!=t.playerModel||f.data[1][1]!=t.enemyModel||
       f.data[0][0x58/4]!=t.playerInstance||f.data[1][0x58/4]!=t.enemyInstance){
        cameraTraceStop(1);return;
    }
    f.valid=7;
    // Stop following a captured reference the instant its owner changes.
    for(U i=3;i<t.nodes.size();++i){
        const auto &n=t.nodes[i];U p=0;
        // Nested view references require a valid captured parent as well.
        bool ownerOK=n.origin>=0x00400000&&n.origin<0x00500000;
        for(U j=2;j<i&&!ownerOK;++j){
            const auto &parent=t.nodes[j];
            if((f.valid&(1u<<j))&&n.origin>=parent.ptr&&
               uint64_t(n.origin)+4<=uint64_t(parent.ptr)+parent.size)ownerOK=true;
        }
        if(!ownerOK||!reflectReadGlobal(n.origin,p)||p!=n.ptr)continue;
        if(ammoRead(n.ptr,f.data[i],n.size))f.valid|=1u<<i;
    }
    if(t.baseline){
        if(!t.firstSample)t.firstSample=now;
        U hp=f.data[0][0xC0/4];
        if(hp<t.lastHP)++t.damage;
        t.lastHP=hp;
        U ehp=f.data[1][0xC0/4];
        if(ehp<t.lastEnemyHP)++t.enemyDamage;
        t.lastEnemyHP=ehp;
        // Keep the most recent 96 samples. No allocation or full-buffer
        // shifting while recording; rearrange only when saving.
        if(t.frames.size()<96)t.frames.push_back(f);
        else {t.frames[t.ringNext]=f;t.ringNext=(t.ringNext+1)%96;}
        if(!hp||!f.data[1][0xC0/4])cameraTraceStop(2);
        else if(now-t.firstSample>=268123480ULL*90)cameraTraceStop(3);
        return;
    }
    U stage=f.data[1][0x124/4],motion=f.data[1][0x3C/4]&0xFF;
    if(!t.triggered&&(stage==4||motion==9)){
        t.triggered=true;t.pre=U(t.frames.size());
    }
    if(!t.triggered&&t.frames.size()>=16)t.frames.erase(t.frames.begin());
    t.frames.push_back(f);
    if(t.triggered&&++t.after>=80){cameraTraceStop(3);return;}
    if(!f.data[0][0xC0/4]||!f.data[1][0xC0/4]){cameraTraceStop(2);return;}
}
static void cameraTraceSave(MenuEntry*){
    if(!nameDiagnosticReady(false))return;
    if(cameraTrace.active)cameraTraceStop(4);
    auto &t=cameraTrace;
    if(t.frames.empty()){MessageBox("記録がありません。")();return;}
    if(t.baseline&&t.ringNext){
        std::rotate(t.frames.begin(),t.frames.begin()+t.ringNext,t.frames.end());
        t.ringNext=0;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),t.baseline?"ship_normal_hit_%02u.txt":"ship_camera_trace_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out=t.baseline?"Slime MoriMori 3 JP v0.9.51 - normal hit rolling record, read only\n":"Slime MoriMori 3 JP v0.8.2 - native enemy counter, read only\n";
    out+="BASELINE="+std::to_string(t.baseline)+" PLAYER_CLASS="+hex8(t.playerClass)+" ENEMY_CLASS="+hex8(t.enemyClass)+"\n";
    out+="TRIGGER="+std::to_string(t.triggered)+" PRE="+std::to_string(t.pre)+
         " POST="+std::to_string(t.after)+" STOP="+std::to_string(t.stop)+
         " FRAMES="+std::to_string(t.frames.size())+"\n";
    out+="STOP 1=battle changed 2=HP zero 3=complete 4=manual\n";
    if(t.baseline)out+="PLAYER_DAMAGE_EVENTS="+std::to_string(t.damage)+"\nENEMY_DAMAGE_EVENTS="+std::to_string(t.enemyDamage)+"\n";
    for(U j=0;j<t.nodes.size();++j){
        const auto &n=t.nodes[j];
        out+="NODE "+std::to_string(j)+" ORIGIN="+hex8(n.origin)+" PTR="+hex8(n.ptr)+" SIZE="+hex8(n.size)+"\n";
    }
    // Record full first valid block, then changed words only. Invalid blocks
    // never provide a baseline; reacquisition generates a full block.
    for(U i=0;i<t.frames.size();++i){
        const auto &f=t.frames[i];
        out+="FRAME "+std::to_string(i)+" TICK="+std::to_string(f.tick)+
            " STAGE="+std::to_string(f.data[1][0x124/4])+
            " TIMER="+hex8(f.data[1][0x11C/4])+
            " MOTION="+std::to_string(f.data[1][0x3C/4]&0xFF)+
            " HITS="+std::to_string(f.data[1][0xE0/4])+
            " VALID="+hex8(f.valid)+"\n";
        for(U j=0;j<t.nodes.size();++j){
            if(!(f.valid&(1u<<j)))continue;
            bool full=!i||!(t.frames[i-1].valid&(1u<<j));
            for(U w=0;w<t.nodes[j].size/4;++w){
                U v=f.data[j][w];
                if(full||v!=t.frames[i-1].data[j][w])
                    out+=hex8(t.nodes[j].ptr+4*w)+": "+hex8(v)+"\n";
            }
        }
    }
    // The matrix-like object from root+60 had this table in the previous
    // read-only snapshot. Include its bounded methods for interpretation.
    U word=0;unsigned unread=0;
    if(t.frames.front().data[3][0]==0x0042FD14&&
       ship::nativeWord(codeMemory,0x0042FD14,word)&&word==0x0021EB24){
        specialCodeWindow(out,0x0042FD14,0x40,unread);
        for(U a:{0x0021EB24u,0x0021ED84u,0x0021E8C4u,0x0021ED94u,0x0021F248u})
            specialCodeWindow(out,a,0x200,unread);
    }
    if(t.baseline){
        // Read-only code context for the scene owner. Never call methods.
        specialCodeWindow(out,0x0042D048,0x40,unread);
        for(U a:{0x001B4760u,0x00271354u,0x0027DAE0u,0x001F31D8u,0x00261B18u,0x001F2C84u,0x001F2A04u,
                 0x001F29E0u,0x001F1EC8u,0x001F29ACu,0x001F2BD0u,0x001F2C54u})
            specialCodeWindow(out,a,0x300,unread);
    }
    out+="CODE_UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。記録保持中。")();return;}
    MessageBox("TXT保存成功\n"+filename+(t.baseline?"\n自船HP減少回数："+std::to_string(t.damage):"\n反撃検出："+std::to_string(t.triggered))+
       "\n記録数："+std::to_string(t.frames.size()))();
}

// v0.9.0: follow the observed battle-scene camera wrappers.
// Only one paused snapshot and bounded native-method reference export.
// No writes or native calls.
static void cameraCodeExport(MenuEntry*){
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       !specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・記録を停止して実行してください。")();return;
    }
    U root=0,rb[0xC4/4]={},view[13]={},scene[0x40/4]={};
    if(!reflectReadGlobal(0x004D5BFC,root)||!ammoRead(root,rb,sizeof(rb))||
       rb[0]!=0x0042D048||!ammoRead(rb[0x60/4],view,sizeof(view))||
       view[0]!=0x0042FD14||!ammoRead(rb[0x2C/4],scene,sizeof(scene))||scene[0]!=root){
        MessageBox("戦闘シーンを確認できません。")();return;
    }
    const U checks[][2]={{0x00450030,0x0034031C},{0x00450044,0x003404D0},
        {0x0042D93C,0x001FDF5C},{0x0042D94C,0x001FE390}};
    for(const auto &c:checks){U w=0;if(!ship::nativeWord(codeMemory,c[0],w)||w!=c[1]){
        MessageBox("確認済み命令と不一致。診断中止。")();return;
    }}
    float m[12]={},eye[3]={};
    std::memcpy(m,view+1,sizeof(m));
    for(unsigned j=0;j<3;++j)for(unsigned i=0;i<3;++i)
        eye[j]-=m[i*4+j]*m[i*4+3];
    U wrapper[2]={scene[0x2C/4],scene[0x34/4]},cam[2]={};
    U cb[2][0x70/4]={};
    bool matched[2]={};
    for(unsigned i=0;i<2;++i){
        U w[2]={};
        if(!ammoRead(wrapper[i],w,sizeof(w))||w[0]!=0x0042D938||
           !ammoRead(w[1],cb[i],sizeof(cb[i]))||cb[i][0]!=0x00450030){
            MessageBox("視点の参照経路を確認できません。")();return;
        }
        cam[i]=w[1];matched[i]=true;
        for(unsigned j=0;j<3;++j){
            float f=0;std::memcpy(&f,&cb[i][0x2C/4+j],4);
            if(!std::isfinite(f)||!std::isfinite(eye[j])||std::fabs(f-eye[j])>0.003f)
                matched[i]=false;
        }
    }
    if(!matched[0]&&!matched[1]){
        MessageBox("参照先の座標が一致しません。")();return;
    }
    std::string filename,path;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_native_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.0 - battle camera owner, read only\n";
    out+="ROOT="+hex8(root)+" SCENE="+hex8(rb[0x2C/4])+" VIEW="+hex8(rb[0x60/4])+"\n";
    out+="EYE";
    for(float f:eye){U w=0;std::memcpy(&w,&f,4);out+=" "+hex8(w);}
    out+="\n";
    unsigned unread=0;
    std::vector<U> tables,methods,ram;
    auto addRam=[&](U a,U len){
        if(!a||std::find(ram.begin(),ram.end(),a)!=ram.end()||len>0x180)return;
        U tmp[0x180/4]={};
        if(!ammoRead(a,tmp,len)){++unread;return;}
        ram.push_back(a);
        out+="RAM BASE="+hex8(a)+" SIZE="+hex8(len)+"\n";
        for(U j=0;j<len/4;++j){
            if(j%4==0)out+=hex8(a+j*4)+":";
            out+=" "+hex8(tmp[j]);
            if(j%4==3||j+1==len/4)out+="\n";
        }
        out+="\n";
        U cls=tmp[0];
        if(cls>=0x00410000&&cls<0x004B7300&&!(cls&3)&&
           std::find(tables.begin(),tables.end(),cls)==tables.end())tables.push_back(cls);
    };
    addRam(root,0xC4);addRam(rb[0x2C/4],0x80);addRam(rb[0x60/4],0xFC);
    for(unsigned i=0;i<2;++i){
        out+="CAMERA "+std::to_string(i)+" WRAPPER="+hex8(wrapper[i])+
             " OBJECT="+hex8(cam[i])+" EYE_MATCH="+std::to_string(matched[i])+"\n";
        addRam(wrapper[i],8);addRam(cam[i],0x70);
        for(U off:{0xCu,0x10u})addRam(cb[i][off/4],0x150);
    }
    // Explicit tables, including null first entries, not recursive expansion.
    for(U t:{0x0042D938u,0x00450030u,0x0044E79Cu})
        if(std::find(tables.begin(),tables.end(),t)==tables.end())tables.push_back(t);
    const U windows[][2]={{0x00340000,0x680},{0x001FDE80,0x680}};
    for(const auto &w:windows)specialCodeWindow(out,w[0],w[1],unread);
    for(U t:tables){
        specialCodeWindow(out,t,0x80,unread);
        for(U off=0;off<0x50&&methods.size()<48;off+=4){
            U p=0;
            if(!ship::nativeWord(codeMemory,t+off,p)||p<0x00100000||
               p>0x003F6E00||(p&3)||std::find(methods.begin(),methods.end(),p)!=methods.end())continue;
            methods.push_back(p);
            out+="METHOD "+hex8(t+off)+" -> "+hex8(p)+"\n";
            specialCodeWindow(out,p,0x180,unread);
        }
    }
    // Locate direct callers of the camera/wrapper's observed methods, plus
    // PC-relative references to their class tables. Scan only once, paused.
    const U call[]={0x0034031C,0x003404D0,0x003404B8,0x00340420,
        0x0034054C,0x001FDF5C,0x001FE390,0x001FE128,0x001FE1E0};
    const U lit[]={0x00450030,0x0042D938,0x0044E79C};
    unsigned refs=0,kept=0,missing=0;
    std::vector<U> spots;
    alignas(4) uint8_t pageData[4096];
    for(U page=0x00100000;page<0x003F7000;page+=4096){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        bool exec=false;
        if(!codeMemory.page(page,pageData,exec)){++missing;continue;}
        for(U i=0;i<4096;i+=4){
            U a=page+i,w=0,target=0;std::memcpy(&w,pageData+i,4);
            if((w>>28)==15)continue;
            if((w&0x0E000000)==0x0A000000){
                int64_t off=w&0xFFFFFF;if(off&0x800000)off-=0x1000000;
                int64_t dest=int64_t(a)+8+off*4;
                for(U c:call)if(dest==c){target=c;break;}
            }else if((w&0x0F7F0000)==0x051F0000){
                int64_t p=int64_t(a)+8+((w&0x00800000)?1:-1)*int64_t(w&0xFFF);
                if(p>=page&&p<=int64_t(page)+4092&&!(p&3)){
                    U v=0;std::memcpy(&v,pageData+(p-page),4);
                    for(U t:lit)if(v==t){target=t;break;}
                }
            }
            if(!target)continue;
            ++refs;if(kept>=128)continue;++kept;
            out+="XREF "+hex8(a)+" -> "+hex8(target)+"\n";
            U base=(a&~U(0x3F));if(base>=0x00100080)base-=0x80;
            if(base>0x003F6E80)base=0x003F6E80;
            if(std::find(spots.begin(),spots.end(),base)==spots.end())spots.push_back(base);
        }
    }
    for(U a:spots)specialCodeWindow(out,a,0x180,unread);
    out+="MATCHED="+std::to_string(matched[0])+","+std::to_string(matched[1])+
         " REFS="+std::to_string(refs)+" KEPT="+std::to_string(kept)+
         " PAGE_MISSING="+std::to_string(missing)+" UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n座標一致："+std::to_string(matched[0])+","+
               std::to_string(matched[1])+"\n読み取りのみ")();
}

// v0.9.1: one single-word, paused test of the observed upper-camera
// eye Y. No native function calls, hooks, continuous writes or matrix edits.
// The native game may immediately overwrite this input; that is a result.
struct UpperEyeSample {
    U y,matY,sourceY,derived1,derived2;
    U targetX, targetZ, rotation2;
};
struct UpperEyeTrial {
    bool pending=false,reading=false,childMode=false,managerMode=false,seaMode=false,seaSourceMode=false;
    U seaOwner=0,seaCam=0,seaChild=0,seaOther=0,seaParent=0,seaResource=0;
    U manager=0,managerTarget=0,initialTarget=0,initialRot=0,initialRot2=0,targetMoved=0;
    U root=0,scene=0,wrapper=0,cam=0,view=0,child=0;
    U playerModel=0,enemyModel=0,playerInstance=0,enemyInstance=0;
    U before=0,changed=0,initialMatrix=0,final=0,result=0;
    U samples=0,overwritten=0,viewMoved=0;
    uint64_t last=0;
    UpperEyeSample data[72]={};
    U initialEye=0,finalEye=0,finalMatrix=0,finalDerived1=0,finalDerived2=0;
};
static UpperEyeTrial eyeTrial;
static MenuEntry *eyeRunner=nullptr;
static float eyeFloat(U w){float f=0;std::memcpy(&f,&w,4);return f;}
static U eyeBits(float f){U w=0;std::memcpy(&w,&f,4);return w;}
static bool upperEyeRead(UpperEyeTrial &a,bool setup,U &y,U &my){
    U root=0,rb[0x64/4]={},scene[0x38/4]={},w[2]={},cam[0x44/4]={},mat[13]={};
    U pl[0x5C/4]={},en[0x5C/4]={};
    if(!specialBattlePair()||!reflectReadGlobal(0x004D5BFC,root)||
       !ammoRead(root,rb,sizeof(rb))||rb[0]!=0x0042D048||
       !ammoRead(rb[0x2C/4],scene,sizeof(scene))||scene[0]!=root||
       !ammoRead(scene[0x2C/4],w,sizeof(w))||w[0]!=0x0042D938||
       !ammoRead(w[1],cam,sizeof(cam))||cam[0]!=0x00450030||
       !ammoRead(rb[0x60/4],mat,sizeof(mat))||mat[0]!=0x0042FD14||
       !ammoRead(ship::SHIP_PLAYER,pl,sizeof(pl))||!ammoRead(ship::SHIP_ENEMY,en,sizeof(en))||
       pl[0]!=ship::SHIP_NORMAL_TABLE||en[0]!=ship::SHIP_NORMAL_TABLE)return false;
    if(setup){
        a.root=root;a.scene=rb[0x2C/4];a.wrapper=scene[0x2C/4];a.cam=w[1];a.view=rb[0x60/4];
        a.child=cam[0x10/4];a.playerModel=pl[1];a.enemyModel=en[1];
        a.playerInstance=pl[0x58/4];a.enemyInstance=en[0x58/4];
    }else if(a.root!=root||a.scene!=rb[0x2C/4]||a.wrapper!=scene[0x2C/4]||
       a.cam!=w[1]||a.view!=rb[0x60/4]||a.child!=cam[0x10/4]||
       a.playerModel!=pl[1]||a.enemyModel!=en[1]||
       a.playerInstance!=pl[0x58/4]||a.enemyInstance!=en[0x58/4])return false;
    float coords[3]={};
    for(unsigned j=0;j<3;++j)for(unsigned i=0;i<3;++i)
        coords[j]-=eyeFloat(mat[1+i*4+j])*eyeFloat(mat[1+i*4+3]);
    for(unsigned i=0;i<3;++i)
        if(!std::isfinite(coords[i])||!std::isfinite(eyeFloat(cam[0x2C/4+i]))||
           (setup&&std::fabs(coords[i]-eyeFloat(cam[0x2C/4+i]))>0.003f))return false;
    y=cam[0x30/4];my=eyeBits(coords[1]);return true;
}
// The camera initialization routine 0033FFF0..00340014 copies its
// XYZ into the camera child transform at +58,+68,+78. The snapshot
// showed the same translation in two derived transforms as well.
static bool upperChildRead(UpperEyeTrial &a,bool setup,UpperEyeSample &s){
    if(!upperEyeRead(a,setup,s.y,s.matY))return false;
    U child[0xDC/4]={};
    if(!ammoRead(a.child,child,sizeof(child))||child[0]!=0x0044ED64||
       child[0x10/4]!=a.child)return false;
    s.sourceY=child[0x68/4];s.derived1=child[0xA8/4];s.derived2=child[0xD8/4];
    if(!std::isfinite(eyeFloat(s.sourceY))||!std::isfinite(eyeFloat(s.derived1))||
       !std::isfinite(eyeFloat(s.derived2)))return false;
    if(setup){
        for(U v:{s.sourceY,s.derived1,s.derived2})
            if(std::fabs(eyeFloat(v)-eyeFloat(s.y))>0.003f)return false;
        for(U off:{0x4Cu,0x60u,0x74u})
            if(child[off/4]!=0x3F800000)return false;
    }
    return true;
}
// v0.9.8: the actual scene+3C controller refers to upper wrapper at +20.
// Its mode 0 update adds the floats at +60/+64/+68 to the target XYZ.
static bool upperManagerRead(UpperEyeTrial &a,bool setup,UpperEyeSample &s){
    if(!upperEyeRead(a,setup,s.y,s.matY))return false;
    U mgr=0,w[0x74/4]={},target[4]={},mat[13]={},cam[0x44/4]={};
    if(!ammoRead(a.scene+0x3C,&mgr,4)||!ammoRead(mgr,w,sizeof(w))||
       w[0]!=0x004308E8||w[0x20/4]!=a.wrapper||
       (w[0x2C/4]&0xFF)!=0||!ammoRead(w[0x70/4],target,sizeof(target))||
       target[0]!=0x00433080||
       !ammoRead(a.view,mat,sizeof(mat))||!ammoRead(a.cam,cam,sizeof(cam)))return false;
    if(setup){a.manager=mgr;a.managerTarget=w[0x70/4];}
    else if(a.manager!=mgr||a.managerTarget!=w[0x70/4])return false;
    s.sourceY=w[0x64/4];s.derived1=cam[0x3C/4];s.derived2=mat[6];
    s.targetX=cam[0x38/4];s.targetZ=cam[0x40/4];
    s.rotation2=mat[7];
    for(U v:{s.sourceY,s.derived1,s.derived2,s.targetX,s.targetZ,s.rotation2})
        if(!std::isfinite(eyeFloat(v)))return false;
    return true;
}

// v0.9.10: candidate sea-view camera from global 004D5BA8+1C.
static bool seaEyeRead(UpperEyeTrial &a,bool setup,UpperEyeSample &sample){
    U owner=0,o[10]={},c[0x70/4]={},other[0x44/4]={},child[0x70/4]={};
    U lowerY=0,lowerMatrix=0;
    if(!upperEyeRead(a,setup,lowerY,lowerMatrix)||
       !reflectReadGlobal(0x004D5BA8,owner)||!ammoRead(owner,o,sizeof(o))||
       o[0]!=0x00423624||o[1]!=0x0044FE9C||o[2]!=0x004B7394||o[6]!=0x08151190||
       o[7]==a.cam||o[7]==o[8]||!ammoRead(o[7],c,sizeof(c))||
       c[0]!=0x00450030||c[1]!=0x004B7394||
       !ammoRead(o[8],other,sizeof(other))||other[0]!=0x00450030||
       !ammoRead(c[4],child,sizeof(child)))return false;
    if(setup){
        if(eyeFloat(c[12])<5.f||eyeFloat(c[12])>40.f||
           eyeFloat(c[13])<35.f||eyeFloat(c[13])>150.f||
           std::fabs(eyeFloat(c[16]))>20.f||
           eyeFloat(other[13])!=10.f)return false;
        a.seaOwner=owner;a.seaCam=o[7];a.seaOther=o[8];a.seaChild=c[4];
    }else if(a.seaOwner!=owner||a.seaCam!=o[7]||a.seaOther!=o[8]||a.seaChild!=c[4])return false;
    for(unsigned i=11;i<=16;i++)if(!std::isfinite(eyeFloat(c[i])))return false;
    sample.y=c[12];sample.matY=lowerMatrix;
    sample.sourceY=child[0x68/4];sample.derived1=c[15];sample.derived2=c[13];
    sample.targetX=c[14];sample.targetZ=c[16];sample.rotation2=c[11];
    return true;
}

// v0.9.12: the live camera child has a source transform and a separate
// view matrix (+148). Confirm their numeric agreement before one RAM write.
static bool seaSourceRead(UpperEyeTrial &a,bool setup,UpperEyeSample &v){
    if(!seaEyeRead(a,setup,v))return false;
    U child[0x1A8/4]={};
    if(!ammoRead(a.seaChild,child,sizeof(child))||child[0]!=0x0044ED64||
       child[1]!=0x004B7394||child[4]!=a.seaChild||a.seaChild==a.child)return false;
    if(setup){a.seaResource=child[2];a.seaParent=child[3];}
    else if(a.seaResource!=child[2]||a.seaParent!=child[3])return false;
    float pos[3]={};
    const unsigned mat=0x148/4;
    for(unsigned j=0;j<3;++j)for(unsigned i=0;i<3;++i)
        pos[j]-=eyeFloat(child[mat+i*4+j])*eyeFloat(child[mat+i*4+3]);
    v.sourceY=child[0x68/4];v.matY=eyeBits(pos[1]);
    v.derived1=child[0x194/4];v.derived2=child[0xA8/4];
    v.targetX=child[0x58/4];v.targetZ=child[0x78/4];v.rotation2=child[0xD8/4];
    for(U w:{v.sourceY,v.matY,v.derived1,v.derived2,v.targetX,v.targetZ,v.rotation2})
        if(!std::isfinite(eyeFloat(w)))return false;
    if(setup){
        if(eyeFloat(v.sourceY)<0.f||eyeFloat(v.sourceY)>80.f||
           eyeFloat(v.targetZ)<20.f||eyeFloat(v.targetZ)>150.f)return false;
        for(U w:{v.derived1,v.derived2,v.rotation2,v.matY})
            if(std::fabs(eyeFloat(w)-eyeFloat(v.sourceY))>0.02f)return false;
        if(std::fabs(pos[0]-eyeFloat(v.targetX))>0.02f||
           std::fabs(pos[2]-eyeFloat(v.targetZ))>0.02f)return false;
    }
    return true;
}

static void upperEyeRun(MenuEntry *e){
    auto &a=eyeTrial;
    if(!a.pending||!a.reading){e->Disable();return;}
    if(Process::IsPaused())return;
    uint64_t now=svcGetSystemTick();
    if(a.last&&now-a.last<((a.childMode||a.managerMode||a.seaMode)?9000000ULL:26800000ULL))return;
    a.last=now;
    UpperEyeSample sample{};
    const unsigned limit=(a.childMode||a.managerMode||a.seaMode)?72:24;
    if(a.samples>=limit){a.reading=false;e->Disable();return;}
    bool ok=a.seaSourceMode?seaSourceRead(a,false,sample):a.seaMode?seaEyeRead(a,false,sample):(a.managerMode?upperManagerRead(a,false,sample):
        (a.childMode?upperChildRead(a,false,sample):upperEyeRead(a,false,sample.y,sample.matY)));
    if(!ok){a.reading=false;e->Disable();return;}
    a.data[a.samples++]=sample;
    if(((a.childMode||a.managerMode||a.seaSourceMode)?sample.sourceY:sample.y)!=a.changed)++a.overwritten;
    if((a.managerMode||a.seaMode)&&std::fabs(eyeFloat(sample.derived1)-eyeFloat(a.initialTarget))>0.5f)++a.targetMoved;
    if((a.seaMode&&!a.seaSourceMode&&std::fabs(eyeFloat(sample.y)-eyeFloat(a.before))>1.0f)||
       (a.seaSourceMode&&std::fabs(eyeFloat(sample.matY)-eyeFloat(a.initialMatrix))>1.0f)||
       (!a.seaMode&&std::fabs(eyeFloat(sample.matY)-eyeFloat(a.initialMatrix))>1.0f)||
       (a.managerMode&&(std::fabs(eyeFloat(sample.derived2)-eyeFloat(a.initialRot))>0.01f||
        std::fabs(eyeFloat(sample.rotation2)-eyeFloat(a.initialRot2))>0.01f)))++a.viewMoved;
    if(a.samples>=limit){a.reading=false;e->Disable();}
}
static void upperEyeStart(MenuEntry*){
    if(eyeTrial.pending){MessageBox("先に上画面視点試験の状態確認・終了を実行してください。")();return;}
    if(!eyeRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       !specialCodeGuard()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能と記録を停止してください。")();return;
    }
    const U guard[][2]={{0x00450030,0x0034031C},{0x0042D93C,0x001FDF5C},
       {0x0042FD14,0x0021EB24},{0x0023C320,0xE5801000}};
    for(const auto &g:guard){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("命令が一致しません。変更なし。")();return;
    }}
    UpperEyeTrial a;U y=0,my=0;
    if(!upperEyeRead(a,true,y,my)||eyeFloat(y)<20.0f||eyeFloat(y)>40.0f||
       !memory.writable(a.cam+0x30)){
        MessageBox("上画面視点を確認できません。変更なし。")();return;
    }
    if(!MessageBox("上画面カメラの高さだけを一時的に+4にします。\n終了時に変更が残っている場合だけ元に戻します。\nセーブせず、メニューを閉じて3秒後に状態確認・終了を開いてください。\n試しますか？",DialogType::DialogYesNo)())return;
    U ly=0,lm=0;
    if(!Process::IsPaused()||!cameraTraceIdle()||!upperEyeRead(a,false,ly,lm)||ly!=y||lm!=my){
        MessageBox("試験前の状態が変化しました。変更なし。")();return;
    }
    a.before=y;a.initialMatrix=my;a.changed=eyeBits(eyeFloat(y)+4.0f);
    a.pending=true;eyeTrial=a;
    U check=0;
    if(!memory.write(a.cam+0x30,a.changed)||!memory.read(a.cam+0x30,check)||check!=a.changed){
        MessageBox("書き込み確認失敗。状態確認・終了を開いてから、セーブせず再起動してください。")();return;
    }
    eyeTrial.reading=true;eyeRunner->Enable();
    MessageBox("視点試験開始。\nメニューを閉じ、攻撃せず3秒ほど待ち、状態確認・終了を開いてください。")();
}
// v0.9.5: one guarded write to the source transform Y, not to the
// camera cache or either derived transform. No dirty flag or code edit.
static void upperChildStart(MenuEntry*){
    if(eyeTrial.pending){MessageBox("先に上画面視点試験の状態確認・終了を実行してください。")();return;}
    if(!eyeRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       !specialCodeGuard()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能と記録を停止してください。")();return;
    }
    const U guard[][2]={{0x00450030,0x0034031C},{0x0042D93C,0x001FDF5C},
        {0x0042FD14,0x0021EB24},{0x0033FFF0,0xE5B40010},
        {0x00340000,0xE5801058},{0x00340004,0xE5802078},{0x00340008,0xE5803068}};
    for(const auto &g:guard){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("元座標の命令が一致しません。変更なし。")();return;
    }}
    UpperEyeTrial a;UpperEyeSample first{};
    if(!upperChildRead(a,true,first)||eyeFloat(first.sourceY)<20.0f||
       eyeFloat(first.sourceY)>40.0f||!memory.writable(a.child+0x68)){
        MessageBox("元座標と上画面の一致を確認できません。変更なし。")();return;
    }
    if(!MessageBox("カメラ元座標の高さを一度だけ+4にします。\n終了後に同じ変更値が残っている場合は元へ戻します。\nセーブせず、3秒後に状態確認・終了を開いてください。\n試しますか？",DialogType::DialogYesNo)())return;
    UpperEyeSample live{};
    if(!Process::IsPaused()||!cameraTraceIdle()||!upperChildRead(a,false,live)||
       live.sourceY!=first.sourceY||live.y!=first.y||live.matY!=first.matY||
       live.derived1!=first.derived1||live.derived2!=first.derived2){
        MessageBox("試験前の状態が変化しました。変更なし。")();return;
    }
    a.childMode=true;a.before=live.sourceY;a.initialEye=live.y;a.initialMatrix=live.matY;
    a.changed=eyeBits(eyeFloat(a.before)+4.0f);a.pending=true;eyeTrial=a;
    U check=0;
    if(!memory.write(a.child+0x68,a.changed)||!memory.read(a.child+0x68,check)||check!=a.changed){
        MessageBox("書き込み確認失敗。状態確認・終了を開き、セーブせず再起動してください。")();return;
    }
    eyeTrial.reading=true;eyeRunner->Enable();
    MessageBox("元座標の試験開始。\nメニューを閉じ、攻撃せず3秒待ち、状態確認・終了を開いてください。")();
}
static void upperManagerStart(MenuEntry*){
    if(eyeTrial.pending){MessageBox("先に上画面視点試験の状態確認・終了を実行してください。")();return;}
    if(!eyeRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       !specialCodeGuard()||!Process::IsPaused()){
        MessageBox("通常の敵船との船バトル中に、自動機能と記録を停止してください。")();return;
    }
    const U guards[][2]={{0x004308E8+0x18,0x003BCA14},
        {0x004308E8+0x0C,0x00169030},{0x00169160,0xE5940020},
        {0x001691B4,0xED940A19},{0x001691B8,0xEE300A80},
        {0x001691BC,0xED8D0A02},{0x001691CC,0xEB048D06}};
    for(const auto &g:guards){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("注視点の固定命令が一致しません。変更なし。")();return;
    }}
    UpperEyeTrial a;UpperEyeSample s{};
    if(!upperManagerRead(a,true,s)||s.sourceY!=0||!memory.writable(a.manager+0x64)){
        MessageBox("通常視点の制御参照を確認できません。変更なし。")();return;
    }
    if(!MessageBox("上画面カメラの注視点の高さ補正を一度だけ+4にします。\nセーブせず、メニューを閉じて3秒待ち、状態確認・終了を開いてください。\n試しますか？",DialogType::DialogYesNo)())return;
    UpperEyeSample live{};
    if(!Process::IsPaused()||!cameraTraceIdle()||!upperManagerRead(a,false,live)||
       live.sourceY!=s.sourceY||live.derived1!=s.derived1||live.derived2!=s.derived2){
        MessageBox("試験前の状態が変化しました。変更なし。")();return;
    }
    a.managerMode=true;a.before=live.sourceY;a.changed=eyeBits(4.0f);
    a.initialEye=live.y;a.initialMatrix=live.matY;a.initialTarget=live.derived1;
    a.initialRot=live.derived2;a.initialRot2=live.rotation2;
    a.pending=true;eyeTrial=a;
    U check=0;
    if(!memory.write(a.manager+0x64,a.changed)||!memory.read(a.manager+0x64,check)||check!=a.changed){
        MessageBox("書き込み確認失敗。状態確認・終了を開き、セーブせず再起動してください。")();return;
    }
    eyeTrial.reading=true;eyeRunner->Enable();
    MessageBox("注視点補正の試験開始。\nメニューを閉じ、攻撃せず3秒待って状態確認・終了を開いてください。")();
}

// One paused write, no continuous forcing, no native calls, no code patch.
static void seaEyeStart(MenuEntry*){
    if(eyeTrial.pending||!eyeRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||
       cameraTrace.active||!specialCodeGuard()||!Process::IsPaused()){
        MessageBox("他の自動機能・試験・記録を停止してください。")();return;
    }
    const U guards[][2]={{0x00450030,0x0034031C},{0x00423628,0x00186228}};
    for(const auto &g:guards){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("固定命令が一致しません。変更なし。")();return;
    }}
    UpperEyeTrial a;UpperEyeSample first{};
    if(!seaEyeRead(a,true,first)||!memory.writable(a.seaCam+0x30)){
        MessageBox("海上視点候補を確認できません。変更なし。")();return;
    }
    if(!MessageBox("新しい海上視点候補の高さだけを+6にします。\nセーブせず、メニューを閉じ3秒後に状態確認・終了を開いてください。\n試しますか？",DialogType::DialogYesNo)())return;
    UpperEyeSample live{};
    if(!Process::IsPaused()||!cameraTraceIdle()||!seaEyeRead(a,false,live)||
       live.y!=first.y||live.derived1!=first.derived1||live.derived2!=first.derived2){
        MessageBox("試験前に状態が変化しました。変更なし。")();return;
    }
    a.seaMode=true;a.before=live.y;a.changed=eyeBits(eyeFloat(live.y)+6.f);
    a.initialEye=live.y;a.initialMatrix=live.matY;a.initialTarget=live.derived1;
    a.pending=true;eyeTrial=a;
    U check=0;
    if(!memory.write(a.seaCam+0x30,a.changed)||!memory.read(a.seaCam+0x30,check)||check!=a.changed){
        MessageBox("書き込み確認失敗。状態確認・終了を開き、セーブせず再起動してください。")();return;
    }
    eyeTrial.reading=true;eyeRunner->Enable();
    MessageBox("海上視点候補の試験開始。\n上画面と下画面を確認してください。3秒後に状態確認・終了を開いてください。")();
}

static void seaSourceStart(MenuEntry*){
    if(eyeTrial.pending||!eyeRunner||!nameDiagnosticReady(false)||!cameraTraceIdle()||
       cameraTrace.active||!specialCodeGuard()||!Process::IsPaused()){
        MessageBox("他の自動機能・試験・記録を停止してください。")();return;
    }
    const U guards[][2]={{0x00450030,0x0034031C},{0x0044ED64,0x00314B00},
        {0x00340008,0xE5803068}};
    for(const auto &g:guards){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("固定命令が一致しません。変更なし。")();return;
    }}
    UpperEyeTrial a;UpperEyeSample first{};
    if(!seaSourceRead(a,true,first)||!memory.writable(a.seaChild+0x68)){
        MessageBox("内部座標と描画行列の一致を確認できません。変更なし。")();return;
    }
    if(!MessageBox("海上カメラ候補の内部座標の高さを一度だけ+8にします。\nセーブせず、3秒後に状態確認・終了を開いてください。\n試しますか？",DialogType::DialogYesNo)())return;
    UpperEyeSample live{};
    if(!Process::IsPaused()||!cameraTraceIdle()||!seaSourceRead(a,false,live)||
       live.sourceY!=first.sourceY||live.matY!=first.matY||live.derived1!=first.derived1){
        MessageBox("試験前の状態が変化しました。変更なし。")();return;
    }
    a.seaMode=true;a.seaSourceMode=true;a.before=live.sourceY;
    a.changed=eyeBits(eyeFloat(a.before)+8.f);a.initialEye=live.y;
    a.initialMatrix=live.matY;a.initialTarget=live.derived1;a.pending=true;eyeTrial=a;
    U check=0;
    if(!memory.write(a.seaChild+0x68,a.changed)||!memory.read(a.seaChild+0x68,check)||check!=a.changed){
        MessageBox("書き込み確認失敗。状態確認・終了を開き、セーブせず再起動してください。")();return;
    }
    eyeTrial.reading=true;eyeRunner->Enable();
    MessageBox("内部座標の試験開始。\n上画面と下画面を確認し、3秒後に状態確認・終了を開いてください。")();
}

static void upperEyeReport(MenuEntry*){
    auto &a=eyeTrial;
    if(!a.pending){MessageBox("上画面視点試験は未開始です。")();return;}
    if(!Process::IsPaused()){MessageBox("メニューを開いた停止中に実行してください。")();return;}
    a.reading=false;if(eyeRunner)eyeRunner->Disable();
    UpperEyeSample sample{};
    bool ok=a.seaSourceMode?seaSourceRead(a,false,sample):a.seaMode?seaEyeRead(a,false,sample):(a.managerMode?upperManagerRead(a,false,sample):
        (a.childMode?upperChildRead(a,false,sample):upperEyeRead(a,false,sample.y,sample.matY)));
    if(ok){
        a.final=(a.childMode||a.managerMode||a.seaSourceMode)?sample.sourceY:sample.y;
        a.finalEye=sample.y;a.finalMatrix=sample.matY;
        a.finalDerived1=sample.derived1;a.finalDerived2=sample.derived2;
        if(a.final==a.changed){
            U check=0,address=a.seaSourceMode?a.seaChild+0x68:a.seaMode?a.seaCam+0x30:(a.managerMode?a.manager+0x64:(a.childMode?a.child+0x68:a.cam+0x30));
            a.result=(memory.write(address,a.before)&&memory.read(address,check)&&
                check==a.before)?3:5;
        }else a.result=4; // the native game already replaced the test value
    }else a.result=5; // owner changed: never write to a stale address
    a.pending=false;
    std::string filename,path;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),a.seaSourceMode?"ship_camera_live_%02u.txt":a.seaMode?"ship_camera_sea_%02u.txt":(a.managerMode?"ship_camera_offset_%02u.txt":(a.childMode?"ship_camera_source_%02u.txt":"ship_camera_height_%02u.txt")),i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){path.clear();break;}path.clear();
    }
    std::string out=a.seaSourceMode?"Slime MoriMori 3 JP v0.9.12 - live child translation test\n":a.seaMode?"Slime MoriMori 3 JP v0.9.10 - sea camera candidate Y test\n":a.managerMode?"Slime MoriMori 3 JP v0.9.8 - target offset Y test\n":
       (a.childMode?"Slime MoriMori 3 JP v0.9.5 - single-word source transform Y test\n":"Slime MoriMori 3 JP v0.9.1 - single-word eye Y test\n");
    out+="CAM="+hex8(a.cam)+" BEFORE="+hex8(a.before)+" APPLIED="+hex8(a.changed)+
        " MATRIX_INITIAL="+hex8(a.initialMatrix)+" FINAL="+hex8(a.final)+" RESULT="+std::to_string(a.result)+
        " SAMPLES="+std::to_string(a.samples)+" OVERWRITTEN="+std::to_string(a.overwritten)+
        " VIEW_MOVED="+std::to_string(a.viewMoved)+"\n";
    if(a.seaSourceMode)out+="SEA_PARENT="+hex8(a.seaParent)+" RESOURCE="+hex8(a.seaResource)+" FINAL_MATRIX_Y="+hex8(a.finalMatrix)+"\n";
    if(a.seaMode)out+="SEA_OWNER="+hex8(a.seaOwner)+" SEA_CAM="+hex8(a.seaCam)+" SEA_CHILD="+hex8(a.seaChild)+" OTHER="+hex8(a.seaOther)+" INITIAL_TARGET_Y="+hex8(a.initialTarget)+" FINAL_TARGET_Y="+hex8(a.finalDerived1)+"\n";
    if(a.managerMode)out+="MANAGER="+hex8(a.manager)+" OWNER_TARGET="+hex8(a.managerTarget)+
        " INITIAL_TARGET_Y="+hex8(a.initialTarget)+" FINAL_TARGET_Y="+hex8(a.finalDerived1)+
        " INITIAL_ROT="+hex8(a.initialRot)+","+hex8(a.initialRot2)+
        " TARGET_MOVED="+std::to_string(a.targetMoved)+"\n";
    if(a.childMode)out+="CHILD="+hex8(a.child)+" INITIAL_EYE="+hex8(a.initialEye)+
        " FINAL_EYE="+hex8(a.finalEye)+" FINAL_MATRIX="+hex8(a.finalMatrix)+
        " FINAL_DERIVED1="+hex8(a.finalDerived1)+" FINAL_DERIVED2="+hex8(a.finalDerived2)+"\n";
    for(unsigned i=0;i<a.samples;++i){
        const auto &v=a.data[i];
        out+="SAMPLE "+std::to_string(i)+" Y="+hex8(v.y)+" MATRIX_Y="+hex8(v.matY);
        if(a.managerMode)out+=" OFFSET="+hex8(v.sourceY)+" TARGET="+hex8(v.targetX)+","+hex8(v.derived1)+","+hex8(v.targetZ)+
            " ROT="+hex8(v.derived2)+","+hex8(v.rotation2);
        if(a.seaSourceMode)out+=" SOURCE_Y="+hex8(v.sourceY)+" INVERSE_Y="+hex8(v.derived1)+" DERIVED_Y="+hex8(v.derived2)+" SOURCE_XZ="+hex8(v.targetX)+","+hex8(v.targetZ)+" DERIVED2_Y="+hex8(v.rotation2);
        else if(a.seaMode)out+=" CHILD_Y="+hex8(v.sourceY)+" EYE_XZ="+hex8(v.rotation2)+","+hex8(v.derived2)+" TARGET="+hex8(v.targetX)+","+hex8(v.derived1)+","+hex8(v.targetZ);
        if(a.childMode)out+=" SOURCE="+hex8(v.sourceY)+" DERIVED1="+hex8(v.derived1)+" DERIVED2="+hex8(v.derived2);
        out+="\n";
    }
    // Capture the known scene constructor and nearby routines once, for
    // further native setter identification if the test value is overwritten.
    unsigned unread=0;
    if(a.seaSourceMode){
        specialCodeWindow(out,0x00185C00,0x680,unread);
        specialCodeWindow(out,0x00186060,0x200,unread);
        specialCodeWindow(out,0x0033FEC0,0x600,unread);
    }else if(a.seaMode){
        specialCodeWindow(out,0x0033FEC0,0x600,unread);
    }else if(a.managerMode){
        specialCodeWindow(out,0x001690FC,0x300,unread);
        specialCodeWindow(out,0x0028C500,0x300,unread);
    }else specialCodeWindow(out,0x00169B00,0xC00,unread);
    out+="UNREAD="+std::to_string(unread)+"\n";
    bool saved=!path.empty()&&tableSave(path,out);
    MessageBox(std::string(a.seaMode?"海上視点候補の試験：状態 ":"視点の試験：状態 ")+std::to_string(a.result)+
       "\n記録数："+std::to_string(a.samples)+
       "\nゲーム側の再設定："+std::to_string(a.overwritten)+
       (a.seaSourceMode?"\n行列の初期値との差：":a.seaMode?"\n候補の高さ変化：":"\n行列の変化：")+std::to_string(a.viewMoved)+
       (a.managerMode?"\n注視点の変化："+std::to_string(a.targetMoved):"")+
       "\n状態3=復元済 / 4=再設定済 / 5=要再起動"+
       (saved?"\nTXT保存："+filename:"\nTXT保存失敗")+
       "\nセーブせず再起動してください。")();
}


// v0.9.3: one paused, read-only code-pattern export. Does not execute,
// modify, or hook any game instructions, and has no recurring scan.
static void cameraWriterWindow(std::string &out,U start,U size,unsigned &unread){
    out+="\nCODE BASE="+hex8(start)+" SIZE="+hex8(size)+" (little endian ARM words)\n";
    U buf[64];
    for(U a=start;a<start+size;){
        U n=std::min(U(sizeof(buf)),std::min(start+size-a,U(0x1000)-(a&0xFFF)));
        bool ok=codeMemory.read(a,buf,n);
        if(!ok)unread+=n/4;
        for(U i=0;i<n;i+=4){
            U off=a+i-start;
            if(!(off&15))out+=hex8(a+i)+":";
            out+=" "+(ok?hex8(buf[i/4]):std::string("????????"));
            if((off&15)==12||off+4==size)out+="\n";
        }
        a+=n;
    }
}
static void cameraWriterExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止して実行してください。")();return;
    }
    U guard=0;
    if(!ship::nativeWord(codeMemory,0x00450030,guard)||guard!=0x0034031C){
        MessageBox("カメラの固定参照が一致しません。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_writer_fixed_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    if(!MessageBox("カメラ座標の設定処理候補を一度だけ読み取ります。\nゲームの値は変更しません。実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!specialBattlePair())return;
    std::string out="Slime MoriMori 3 JP v0.9.3 - camera writer candidates, read only\n";
    out+="K0=eye stores K1=eye and target stores K2=eye ADD and call/store K3=paired ADD K4=wrapper load/call K5=constructor/camera refs\n";
    unsigned total[6]={},kept[6]={},pages=0,scanned=0,missing=0,nonexec=0,unread=0;
    unsigned indexed[6]={};U lastIndex[6]={};bool knownCode=false;
    const unsigned cap[6]={72,48,96,48,64,64};
    U last[6]={};
    std::vector<U> windows;
    const U targets[]={0x0023C308,0x0028BF98,0x0034031C,0x003404D0,0x00169D60};
    alignas(4) U words[1024]={};
    for(U page=0x00100000;page<0x003F7000;page+=4096){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        bool exec=false;
        if(!codeMemory.page(page,reinterpret_cast<uint8_t*>(words),exec)){++missing;continue;}
        ++pages;if(!exec)++nonexec;
        // The on-device mapping reports all game code pages as non-executable.
        // Scan the already range-limited readable image regardless of this bit.
        ++scanned;
        if(page==0x0023C000&&words[0x308/4]==0xE2803004)knownCode=true;
        for(unsigned i=0;i<1024;++i){
            U a=page+4*i,w=words[i],flags=ship::cameraWriterPattern(words,1024,i),ref=0;
            if(ship::cameraBranchLink(w)){
                int64_t off=w&0xFFFFFF;if(off&0x800000)off-=0x1000000;
                int64_t dest=int64_t(a)+8+off*4;
                for(U t:targets)if(dest==t){ref=t;flags|=32;break;}
            }
            for(unsigned k=0;k<6;++k){
                if(!(flags&(1u<<k)))continue;
                ++total[k];
                // Keep a compact address index even after the code-window cap.
                if(indexed[k]<2048&&(!lastIndex[k]||a-lastIndex[k]>=0x40)){
                    lastIndex[k]=a;++indexed[k];
                    if(kept[k]>=cap[k])out+="INDEX K="+std::to_string(k)+" A="+hex8(a)+" OP="+hex8(w)+"\n";
                }
                if(kept[k]>=cap[k]||(last[k]&&a-last[k]<0x40))continue;
                last[k]=a;++kept[k];
                out+="HIT K="+std::to_string(k)+" A="+hex8(a)+" OP="+hex8(w)+" REF="+hex8(ref)+"\n";
                U ctx=a&~U(0x3F);
                if(ctx>=0x00100080)ctx-=0x80;
                if(ctx>0x003F6E80)ctx=0x003F6E80;
                windows.push_back(ctx);
            }
        }
    }
    for(unsigned k=0;k<6;++k)
        out+="COUNT K="+std::to_string(k)+" TOTAL="+std::to_string(total[k])+" KEPT="+std::to_string(kept[k])+" INDEXED="+std::to_string(indexed[k])+"\n";
    std::sort(windows.begin(),windows.end());
    U start=0,stop=0;
    for(U a:windows){
        if(stop&&a>stop){
            cameraWriterWindow(out,start,stop-start,unread);start=stop=0;
        }
        if(!stop)start=a;
        stop=std::max(stop,a+0x180);
    }
    if(stop)cameraWriterWindow(out,start,stop-start,unread);
    for(U a:{0x0023C000u,0x0023C300u,0x0028BE00u,0x001F2A00u})
        cameraWriterWindow(out,a,0x300,unread);
    out+="PAGES="+std::to_string(pages)+" SCANNED="+std::to_string(scanned)+" KNOWN_CODE="+std::to_string(knownCode)+" NONEXEC="+std::to_string(nonexec)+
         " MISSING="+std::to_string(missing)+" UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n座標組の候補："+std::to_string(kept[0])+
               "\n座標・注視点両方："+std::to_string(kept[1])+
               "\n検索済ページ："+std::to_string(scanned)+
               "\n既知命令："+std::to_string(knownCode)+
               "\n書き込みなし")();
}


// v0.9.4: follow the XYZ writer observed in the v0.9.3 report.
// One paused read-only export. No patch, native invocation, or frame hook.
static void cameraCallerExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止して実行してください。")();return;
    }
    const U guards[][2]={{0x00450030,0x0034031C},{0x0023B3E4,0xE8950007},
        {0x0023B3E8,0xE284302C},{0x0023B3F0,0xE8830007},{0x0023B42C,0xED840A14},
        {0x0023B488,0xE5940010}};
    for(const auto &g:guards){
        U w=0;if(!ship::nativeWord(codeMemory,g[0],w)||w!=g[1]){
            MessageBox("座標処理の固定命令が一致しません。")();return;
        }
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_caller_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    if(!MessageBox("座標を書き込む処理の呼出元を検索します。\n読み取りのみ実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!specialBattlePair())return;
    U entry=0;
    for(U a=0x0023B3E4;a>=0x0023B000;a-=4){
        U w=0;if(!ship::nativeWord(codeMemory,a,w))break;
        if((w&0xFFFF4000)==0xE92D4000){entry=a;break;}
    }
    std::string out="Slime MoriMori 3 JP v0.9.4 - XYZ writer and caller candidates, read only\n";
    out+="STORE=0023B3F0 POSSIBLE_ENTRY="+hex8(entry)+"\n";
    unsigned unread=0,pages=0,missing=0;
    // Complete adjacent camera routines and the known scene wrapper.
    cameraWriterWindow(out,0x0023A800,0x1C00,unread);
    cameraWriterWindow(out,0x001F1E80,0x680,unread);
    cameraWriterWindow(out,0x0028BE00,0x500,unread);
    cameraWriterWindow(out,0x00169C40,0x300,unread);
    cameraWriterWindow(out,0x00450030,0x40,unread);
    struct Ref {U addr,dest,op,kind,group;};
    std::vector<Ref> refs;
    unsigned total[4]={},kept[4]={};
    const unsigned cap[4]={96,128,96,64};
    alignas(4) U words[1024]={};
    for(U page=0x00100000;page<0x004D0000;page+=4096){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        bool exec=false;
        if(!codeMemory.page(page,reinterpret_cast<uint8_t*>(words),exec)){++missing;continue;}
        ++pages;
        for(unsigned i=0;i<1024;++i){
            U a=page+4*i,w=words[i],dst=0,kind=0;
            if(page<0x003F7000&&(w>>28)!=15&&(w&0x0E000000)==0x0A000000){
                int64_t off=w&0xFFFFFF;if(off&0x800000)off-=0x1000000;
                int64_t dest=int64_t(a)+8+off*4;
                if(dest>=0x00100000&&dest<0x003F7000){
                    dst=U(dest);kind=(w&0x01000000)?1:2;
                }
            }else if(w>=0x0023A800&&w<0x0023C308&&!(w&3)){
                dst=w;kind=3; // possible absolute method pointer
            }
            if(!dst)continue;
            U group=0;
            if(entry&&dst==entry)group=0;
            else if(dst>=0x0023B000&&dst<=0x0023B3E4)group=1;
            else if(dst>=0x0023A800&&dst<0x0023C308)group=2;
            else if(dst==0x001F1EC8||dst==0x002CD650||dst==0x00169D60||dst==0x0028BF98)group=3;
            else continue;
            // Ignore internal branches except direct subroutine calls.
            if(kind==2&&a>=0x0023A800&&a<0x0023C308)continue;
            ++total[group];
            if(kept[group]>=cap[group])continue;
            ++kept[group];refs.push_back({a,dst,w,kind,group});
        }
    }
    std::vector<U> windows;
    for(const auto &r:refs){
        out+="REF G="+std::to_string(r.group)+" KIND="+std::to_string(r.kind)+" A="+hex8(r.addr)+
             " DEST="+hex8(r.dest)+" OP="+hex8(r.op)+"\n";
        U ctx=r.addr&~U(0x3F);
        if(ctx>=0x00100080)ctx-=0x80;
        if(ctx>0x004CFE80)ctx=0x004CFE80;
        windows.push_back(ctx);
    }
    for(unsigned k=0;k<4;++k)
        out+="COUNT G="+std::to_string(k)+" TOTAL="+std::to_string(total[k])+" KEPT="+std::to_string(kept[k])+"\n";
    std::sort(windows.begin(),windows.end());
    U start=0,stop=0;
    for(U a:windows){
        if(stop&&a>stop){cameraWriterWindow(out,start,stop-start,unread);start=stop=0;}
        if(!stop)start=a;
        stop=std::max(stop,a+0x180);
    }
    if(stop)cameraWriterWindow(out,start,stop-start,unread);
    out+="PAGES="+std::to_string(pages)+" MISSING="+std::to_string(missing)+" UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n処理入口候補："+hex8(entry)+
               "\n直接参照候補："+std::to_string(kept[0])+
               "\n検索済ページ："+std::to_string(pages)+"\n書き込みなし")();
}

// v0.9.6: paused read-only battle camera controller inspection.
// No per-frame scan, native invocation, code patch, or RAM write.
static void cameraControlExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止して実行してください。")();return;
    }
    const U guards[][2]={{0x001CD280,0xE594002C},{0x001CD2C0,0xE594007C},
        {0x001CD2C4,0xE5905004},{0x001CD310,0xEB0402D9},
        {0x001CD34C,0xEBFF8C5B},{0x00450030,0x0034031C}};
    for(const auto &g:guards){U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
        MessageBox("制御処理の固定命令が一致しません。")();return;
    }}
    if(!MessageBox("戦闘カメラの制御候補を読み取ります。\nゲームの値は変更しません。実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!specialBattlePair())return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_control_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    U root=0,rb[0xC4/4]={},scene[0x84/4]={},wrap[2]={},cameraVT=0;
    if(!reflectReadGlobal(0x004D5BFC,root)||!ammoRead(root,rb,sizeof(rb))||
       rb[0]!=0x0042D048||!ammoRead(rb[0x2C/4],scene,sizeof(scene))||
       scene[0]!=root||!ammoRead(scene[0x2C/4],wrap,sizeof(wrap))||
       wrap[0]!=0x0042D938||!ammoRead(wrap[1],&cameraVT,4)||cameraVT!=0x00450030){
        MessageBox("戦闘画面と上画面カメラの参照を確認できません。")();return;
    }
    std::string out="Slime MoriMori 3 JP v0.9.6 - battle camera controller candidates, read only\n";
    out+="ROOT="+hex8(root)+" SCENE="+hex8(rb[0x2C/4])+" CAMERA="+hex8(wrap[1])+"\n";
    struct Node {U ptr,vt;};
    std::vector<Node> nodes;
    unsigned unread=0;
    auto dump=[&](const std::string &label,U p,U size){
        U data[0x180/4]={};
        out+="\nRAM "+label+" BASE="+hex8(p)+" SIZE="+hex8(size)+"\n";
        if(size>sizeof(data)||!ammoRead(p,data,size)){out+="UNREAD\n";return false;}
        for(U i=0;i<size;i+=4){
            if(!(i&15))out+=hex8(p+i)+":";
            out+=" "+hex8(data[i/4]);
            if((i&15)==12||i+4==size)out+="\n";
        }
        for(const auto &n:nodes)if(n.ptr==p)return true;
        nodes.push_back({p,data[0]});return true;
    };
    dump("ROOT",root,0xC4);
    dump("SCENE",rb[0x2C/4],0x84);
    dump("CAMERA_WRAPPER",scene[0x2C/4],0x40);
    dump("CAMERA",wrap[1],0x80);
    dump("UPPER_MATRIX",rb[0x60/4],0x80);
    for(U off:{0x7Cu,0x80u,0x90u,0x9Cu,0x54u,0x88u}){
        U p=rb[off/4];
        if(!dump("ROOT+"+hex8(off),p,0x100))continue;
        // Only follow selected word-aligned, mapped pointers; no recursive search.
        if(off==0x7C){
            U control=0;
            if(ammoRead(p+4,&control,4)&&dump("CONTROL(wrapper+4)",control,0x180)){
                for(U sub:{4u,0xCu,0x10u,0x14u,0x18u,0x1Cu,0x20u}){
                    U q=0;if(ammoRead(control+sub,&q,4))
                        dump("CONTROL+"+hex8(sub),q,0x100);
                }
            }
        }
    }
    U camChild=0;
    if(ammoRead(wrap[1]+0x10,&camChild,4))dump("CAMERA_CHILD",camChild,0x180);
    // Scene routine's extended fields are candidates only; not assumed to be
    // owned by this instance. Read the small fixed range when mapped.
    dump("ROOT_EXTENDED_CANDIDATE",root+0x22E8,0x20);
    const U windows[][2]={{0x001CD000,0x600},{0x001B0300,0xA00},
        {0x002CDD00,0x600},{0x002C3200,0x400},{0x0029A300,0x400},
        {0x00277104,0x480},{0x0033FF78,0x600},{0x0042D048,0x60}};
    for(const auto &w:windows)cameraWriterWindow(out,w[0],w[1],unread);
    // Export bounded virtual method windows for the discovered objects.
    std::vector<U> seenTables,seenMethods;
    for(const auto &n:nodes){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        U vt=n.vt;
        if(vt<0x003F7000||vt>0x004CFFC0||(vt&3)||
           std::find(seenTables.begin(),seenTables.end(),vt)!=seenTables.end())continue;
        U methods[16]={};if(!codeMemory.read(vt,methods,sizeof(methods)))continue;
        seenTables.push_back(vt);
        out+="VTABLE OBJECT="+hex8(n.ptr)+" TABLE="+hex8(vt)+"\n";
        cameraWriterWindow(out,vt,sizeof(methods),unread);
        for(unsigned j=0;j<8;++j){
            U m=methods[j];
            if(m<0x00100000||m>0x003F6D00||(m&3)||
               std::find(seenMethods.begin(),seenMethods.end(),m)!=seenMethods.end())continue;
            if(seenMethods.size()>=48)break;
            seenMethods.push_back(m);
            out+="METHOD SLOT="+hex8(j*4)+" TABLE="+hex8(vt)+" ENTRY="+hex8(m)+"\n";
            cameraWriterWindow(out,m,0x300,unread);
        }
    }
    out+="NODES="+std::to_string(nodes.size())+" TABLES="+std::to_string(seenTables.size())+
         " METHODS="+std::to_string(seenMethods.size())+" UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n確認した参照："+std::to_string(nodes.size())+
               "\n書き込みなし")();
}

// v0.9.7: locate direct references to the live upper camera and its wrapper.
// Single paused, bounded scan; no hooks, native calls, or writes to game RAM.
static void cameraOwnerExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止してください。")();return;
    }
    UpperEyeTrial a;U y=0,my=0;
    // upperEyeRead validates ordinary-side ship classes; use a normal enemy.
    if(!upperEyeRead(a,true,y,my)){
        MessageBox("通常の敵船との戦闘で、上画面視点を確認できません。")();return;
    }
    U rb[0xC4/4]={},cb[0x70/4]={};
    if(!ammoRead(a.root,rb,sizeof(rb))||!ammoRead(a.cam,cb,sizeof(cb)))return;
    if(!MessageBox("上画面カメラを参照する戦闘オブジェクトを検索します。\n一時停止中に1回だけ読み取ります。実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!upperEyeRead(a,false,y,my)||
       !ammoRead(a.root,rb,sizeof(rb))||!ammoRead(a.cam,cb,sizeof(cb)))return;
    std::string filename,path;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_owner_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.7 - direct upper camera references, read only\n";
    out+="ROOT="+hex8(a.root)+" SCENE="+hex8(a.scene)+" WRAPPER="+hex8(a.wrapper)+
        " CAM="+hex8(a.cam)+" CHILD="+hex8(a.child)+" VIEW="+hex8(a.view)+"\n";
    out+="EYE="+hex8(cb[11])+","+hex8(cb[12])+","+hex8(cb[13])+
        " TARGET="+hex8(cb[14])+","+hex8(cb[15])+","+hex8(cb[16])+"\n";
    std::vector<U> dumped,classes,methods;
    unsigned unread=0;
    auto window=[&](const std::string &label,U p,U size){
        U w[0x200/4]={};
        if(!p||size>sizeof(w)||std::find(dumped.begin(),dumped.end(),p)!=dumped.end())return;
        if(!ammoRead(p,w,size))return;
        dumped.push_back(p);
        out+="\nRAM "+label+" BASE="+hex8(p)+" SIZE="+hex8(size)+"\n";
        for(U i=0;i<size;i+=4){
            if(!(i&15))out+=hex8(p+i)+":";
            out+=" "+hex8(w[i/4]);
            if((i&15)==12||i+4==size)out+="\n";
        }
        U t=w[0];
        if(t>=0x00410000&&t<=0x004B72C0&&!(t&3)&&
            std::find(classes.begin(),classes.end(),t)==classes.end())classes.push_back(t);
    };
    window("ROOT",a.root,0xC4);
    window("CAMERA",a.cam,0x70);
    window("SCENE",a.scene,0x40);
    window("MATRIX",a.view,0x80);
    window("CHILD",a.child,0xDC);
    for(U off:{0x94u,0x98u,0x9Cu}){
        U p=rb[off/4];
        window("ROOT+"+hex8(off),p,0x200);
        // The v0.9.6 snapshot has an allocation with its camera reference
        // immediately after the root+9C object, rather than in the root+7C table.
        if(off==0x9C)window("ROOT+9C ADJACENT",p+0x2C,0x100);
    }
    const U refs[]={a.wrapper,a.cam,a.child,a.view,rb[0x98/4],rb[0x9C/4]};
    unsigned counts[8]={},kept[8]={},pages=0,missing=0;
    const unsigned limits[]={40,40,24,24,20,20,16,16};
    alignas(4) U words[1024]={};
    for(U page=0x08100000;page<0x08800000;page+=0x1000){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        if(!ammoRead(page,words,sizeof(words))){++missing;continue;}
        ++pages;
        for(unsigned i=0;i<1024;++i){
            U w=words[i],addr=page+i*4;
            unsigned kind=8;
            for(unsigned k=0;k<6;++k)if(refs[k]&&w==refs[k]){kind=k;break;}
            if(kind==8&&i+2<1024){
                if(w==cb[11]&&words[i+1]==cb[12]&&words[i+2]==cb[13])kind=6;
                else if(w==cb[14]&&words[i+1]==cb[15]&&words[i+2]==cb[16])kind=7;
            }
            if(kind==8)continue;
            ++counts[kind];if(kept[kind]>=limits[kind])continue;++kept[kind];
            U owner=0,sz=0;
            // Candidate allocation header: 5544, payload size, prev, next.
            // Search only within the already read page; report as a hint.
            for(int j=int(i)-4;j>=0&&j>=int(i)-1024;--j){
                if(words[j]!=0x5544)continue;
                U n=words[j+1],base=page+U(j+4)*4;
                if(n<4||n>0x20000||(n&3)||uint64_t(base)+n<=addr)continue;
                owner=base;sz=n;break;
            }
            out+="HIT K="+std::to_string(kind)+" A="+hex8(addr)+" VALUE="+hex8(w)+
                " OWNER_CAND="+hex8(owner)+" SIZE="+hex8(sz)+"\n";
            if(owner)window("OWNER_CAND",owner,std::min(sz,U(0x200)));
            // Include the reference neighborhood even for large allocations.
            U start=addr>=0x08100040?addr-0x40:addr;
            window("REF_CONTEXT",start,0x80);
        }
    }
    // The real scene's +9C methods and neighboring camera-connected object.
    for(U start:{0x002D7B00u,0x002D838Cu,0x002D8900u,0x002CDE7Cu})
        cameraWriterWindow(out,start,0x600,unread);
    if(std::find(classes.begin(),classes.end(),0x0042BA84)==classes.end())classes.push_back(0x0042BA84);
    unsigned tableCount=0;
    for(U t:classes){
        if(!Process::IsPaused())return;
        if(tableCount>=40)break;
        U fn[16]={};if(!codeMemory.read(t,fn,sizeof(fn)))continue;
        ++tableCount;
        out+="VTABLE="+hex8(t)+"\n";cameraWriterWindow(out,t,sizeof(fn),unread);
        for(unsigned j=0;j<12&&methods.size()<80;++j){
            U m=fn[j];if(m<0x00100000||m>0x003F6D00||(m&3)||
               std::find(methods.begin(),methods.end(),m)!=methods.end())continue;
            methods.push_back(m);
            out+="METHOD TABLE="+hex8(t)+" SLOT="+hex8(j*4)+" ENTRY="+hex8(m)+"\n";
            cameraWriterWindow(out,m,0x300,unread);
        }
    }
    for(unsigned i=0;i<8;++i)out+="COUNT K="+std::to_string(i)+" TOTAL="+
        std::to_string(counts[i])+" KEPT="+std::to_string(kept[i])+"\n";
    out+="PAGES="+std::to_string(pages)+" MISSING="+std::to_string(missing)+
         " TABLES="+std::to_string(tableCount)+" METHODS="+std::to_string(methods.size())+
         " UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\nカメラ参照："+std::to_string(counts[1])+
               "\nラッパー参照："+std::to_string(counts[0])+"\n書き込みなし")();
}

// v0.9.9: enumerate both screen cameras and other instances of the verified
// native camera classes, then collect bounded direct references. Read only.
static void cameraAllExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止してください。")();return;
    }
    UpperEyeTrial a;U y=0,my=0;
    if(!upperEyeRead(a,true,y,my)){
        MessageBox("通常の敵船との戦闘で実行してください。")();return;
    }
    if(!MessageBox("戦闘中のカメラ本体・参照元を一度ずつ検索します。\nゲームの値は変更しません。実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!upperEyeRead(a,false,y,my))return;
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_all_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.9 - all camera instances, read only\n";
    out+="ROOT="+hex8(a.root)+" SCENE="+hex8(a.scene)+" LOWER_WRAPPER="+hex8(a.wrapper)+
         " LOWER_CAM="+hex8(a.cam)+" LOWER_VIEW="+hex8(a.view)+"\n";
    U secondary=0;ammoRead(a.scene+0x34,&secondary,4);
    out+="SECOND_WRAPPER="+hex8(secondary)+"\n";
    struct Item {U p,vt,size;};
    std::vector<Item> items;
    unsigned count[4]={},pages=0,missing=0;
    alignas(4) U buf[1024]={};
    const U tables[]={0x00450030,0x0042D938,0x004308E8,0x0042FD14};
    const U sizes[]={0x70,8,0x74,0x100};
    for(U page=0x08100000;page<0x08800000;page+=0x1000){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        if(!ammoRead(page,buf,sizeof(buf))){++missing;continue;}++pages;
        for(unsigned i=0;i<1024;++i){
            for(unsigned k=0;k<4;++k){
                if(buf[i]!=tables[k])continue;
                ++count[k];
                U p=page+i*4,w[0x100/4]={};
                if(items.size()>=128||!ammoRead(p,w,sizes[k]))continue;
                if(k==0&&(w[1]!=0x004B7394||!w[0x10/4]))continue;
                if(k==1){U vt=0;if(!ammoRead(w[1],&vt,4)||vt!=tables[0])continue;}
                if(k==2){U vt=0;if(!ammoRead(w[0x20/4],&vt,4)||vt!=tables[1])continue;}
                items.push_back({p,tables[k],sizes[k]});
            }
        }
    }
    std::vector<U> dump,vtables,refs;
    unsigned unread=0;
    auto window=[&](const std::string &label,U p,U n){
        U b[0x180/4]={};
        if(!p||n>sizeof(b)||std::find(dump.begin(),dump.end(),p)!=dump.end()||
           !ammoRead(p,b,n))return;
        dump.push_back(p);
        out+="\nRAM "+label+" BASE="+hex8(p)+" SIZE="+hex8(n)+"\n";
        for(U i=0;i<n;i+=4){
            if(!(i&15))out+=hex8(p+i)+":";
            out+=" "+hex8(b[i/4]);
            if((i&15)==12||i+4==n)out+="\n";
        }
        U vt=b[0];
        if(vt>=0x00410000&&vt<=0x004B72C0&&!(vt&3)&&
           std::find(vtables.begin(),vtables.end(),vt)==vtables.end())vtables.push_back(vt);
    };
    for(const auto &n:items){
        out+="INSTANCE VT="+hex8(n.vt)+" PTR="+hex8(n.p)+"\n";
        window("INSTANCE",n.p,n.size);
        refs.push_back(n.p);
    }
    // Inspect the scene globals; the sea view may be owned by a different
    // battle subsystem, not the deck-view scene.
    for(U g=0x004D5B90;g<=0x004D5C24;g+=4){
        U v=0;if(!reflectReadGlobal(g,v))continue;
        out+="GLOBAL "+hex8(g)+"="+hex8(v)+"\n";
        if(v>=0x08100000&&v<0x08800000)window("GLOBAL_OBJECT",v,0x100);
    }
    std::sort(refs.begin(),refs.end());
    refs.erase(std::unique(refs.begin(),refs.end()),refs.end());
    std::vector<unsigned> hits(refs.size(),0);
    unsigned total=0,kept=0,secondPages=0;
    for(U page=0x08100000;page<0x08800000;page+=0x1000){
        if(!Process::IsPaused()){MessageBox("一時停止解除。診断中止。")();return;}
        if(!ammoRead(page,buf,sizeof(buf)))continue;++secondPages;
        for(unsigned i=0;i<1024;++i){
            U v=buf[i];
            if(v<0x08100000||v>=0x08800000)continue;
            auto it=std::lower_bound(refs.begin(),refs.end(),v);
            if(it==refs.end()||*it!=v)continue;
            unsigned j=unsigned(it-refs.begin());++hits[j];++total;
            if(hits[j]>24||kept>=240)continue;++kept;
            U addr=page+i*4,owner=0,sz=0;
            for(int h=int(i)-4;h>=0;--h){
                if(buf[h]!=0x5544)continue;
                U n=buf[h+1],p=page+U(h+4)*4;
                if(n<4||n>0x20000||(n&3)||uint64_t(p)+n<=addr)continue;
                owner=p;sz=n;break;
            }
            out+="REF TARGET="+hex8(v)+" A="+hex8(addr)+" OWNER_CAND="+hex8(owner)+
                " SIZE="+hex8(sz)+"\n";
            if(owner)window("OWNER",owner,std::min(sz,U(0x180)));
            if(!owner||addr-owner>=0x180)window("CONTEXT",addr-0x20,0x60);
        }
    }
    for(unsigned j=0;j<refs.size();++j)out+="REF_COUNT TARGET="+hex8(refs[j])+
        " COUNT="+std::to_string(hits[j])+"\n";
    // Export class tables first, then bounded method windows.
    for(U t:vtables){if(!Process::IsPaused())return;cameraWriterWindow(out,t,0x60,unread);}
    std::vector<U> methods;
    for(U t:vtables){
        if(!Process::IsPaused())return;
        U fn[16]={};if(!codeMemory.read(t,fn,sizeof(fn)))continue;
        for(unsigned j=0;j<12&&methods.size()<64;++j){
            U m=fn[j];
            if(m<0x00100000||m>0x003F6D00||(m&3)||
               std::find(methods.begin(),methods.end(),m)!=methods.end())continue;
            methods.push_back(m);
            out+="METHOD TABLE="+hex8(t)+" SLOT="+hex8(j*4)+" ENTRY="+hex8(m)+"\n";
            cameraWriterWindow(out,m,0x200,unread);
        }
    }
    for(unsigned k=0;k<4;++k)out+="CLASS="+hex8(tables[k])+" RAW_COUNT="+std::to_string(count[k])+"\n";
    out+="PAGES="+std::to_string(pages)+" SECOND_PAGES="+std::to_string(secondPages)+
         " MISSING="+std::to_string(missing)+" INSTANCES="+std::to_string(items.size())+
         " REFS="+std::to_string(total)+" KEPT="+std::to_string(kept)+" UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\nカメラ関連候補："+std::to_string(items.size())+
               "\n読み取りのみ")();
}


// v0.9.13: the original counter calls a sea-camera owner dispatch.
// Export the dispatch, animation table, and nearby branch targets while
// paused. No native calls, writes, hooks, or live sampling.
static void seaCutDispatchExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止してください。")();return;
    }
    const U guards[][2]={{0x0018BB08,0xE59F00AC},{0x0018BB0C,0xE3A02000},
        {0x0018BB10,0xE3A0100C},{0x0018BB14,0xE5900000},
        {0x0018BB18,0xEB0461B4},{0x0018BBBC,0x004D5BA8}};
    for(const auto &g:guards){
        U v=0;if(!ship::nativeWord(codeMemory,g[0],v)||v!=g[1]){
            MessageBox("反撃時のカメラ呼出命令が一致しません。変更なし。")();return;
        }
    }
    U owner=0,o[10]={},c[0x70/4]={},child[0x1A8/4]={};
    if(!reflectReadGlobal(0x004D5BA8,owner)||!ammoRead(owner,o,sizeof(o))||
       o[0]!=0x00423624||o[1]!=0x0044FE9C||
       !ammoRead(o[7],c,sizeof(c))||c[0]!=0x00450030||
       !ammoRead(c[4],child,sizeof(child))||child[0]!=0x0044ED64){
        MessageBox("海上カメラの管理先を確認できません。変更なし。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_dispatch_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.13 - native camera dispatch, read only\n";
    out+="COUNTER_CALL=0018BB18 TARGET=002A41F0 ARG1=0000000C ARG2=00000000\n";
    out+="OWNER="+hex8(owner)+" STATE_WORD="+hex8(o[9])+
        " CAM="+hex8(o[7])+" OTHER="+hex8(o[8])+" CHILD="+hex8(c[4])+"\n";
    unsigned unread=0;
    specialRamWindow(out,owner,0x28,unread);
    specialRamWindow(out,o[7],0x70,unread);
    specialRamWindow(out,c[4],0x1A8,unread);
    const U windows[][2]={{0x0018BA80,0x140},{0x002A41D0,0x300},
        {0x00185C68,0x5A0},{0x003F9CE4,0xB0},{0x00423624,0x40},
        {0x0027FCB0,0x200},{0x002A52F0,0x100}};
    for(const auto &w:windows)specialCodeWindow(out,w[0],w[1],unread);
    // Only direct branches and PC-relative literal loads from the dispatch
    // and camera state selection; never walk the heap or execute a target.
    std::vector<U> targets,literals;
    const U ranges[][2]={{0x002A41EC,0x002A4350},{0x00185E4C,0x00185FC0},
        {0x00186060,0x00186228}};
    for(const auto &r:ranges)for(U a=r[0];a<r[1];a+=4){
        U w=0;if(!ship::nativeWord(codeMemory,a,w)){++unread;continue;}
        if((w>>28)!=15&&(w&0x0E000000)==0x0A000000){
            int32_t displacement=static_cast<int32_t>((w&0x00FFFFFF)<<8)>>6;
            U dest=a+8+displacement;
            if(dest>=0x00100000&&dest<0x003F7000&&
               (dest<r[0]||dest>=r[1])&&targets.size()<32&&
               std::find(targets.begin(),targets.end(),dest)==targets.end()){
                targets.push_back(dest);out+="BRANCH "+hex8(a)+" -> "+hex8(dest)+"\n";
            }
        }
        if((w&0x0F7F0000)==0x051F0000){
            U at=(w&0x00800000)?a+8+(w&0xFFF):a+8-(w&0xFFF);
            U v=0;if(!ship::nativeWord(codeMemory,at,v))continue;
            out+="LITERAL "+hex8(a)+" -> "+hex8(at)+" = "+hex8(v)+"\n";
            if(v>=0x003F7000&&v<0x004D5000&&!(v&3)&&literals.size()<16&&
               std::find(literals.begin(),literals.end(),v)==literals.end())literals.push_back(v);
        }
    }
    for(U p:targets)specialCodeWindow(out,p,0x100,unread);
    for(U p:literals)specialCodeWindow(out,p,0x80,unread);
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ・変更なし")();
}


// v0.9.51: v0.9.14's native camera invocation has been removed.
// Inspect the faulting instructions and resource records while paused.
// No game writes, native invocations, hooks, or background scans.

// Experimental native binding dispatch on the existing game update callback.
static U eruptionOwner=0, eruptionCam=0, eruptionBind=0, eruptionAnim=0, eruptionNormal=0, eruptionTicks=0;
static U eruptionStatus=0;
static U eruptionFail=0, eruptionActual=0, eruptionExpected=0, eruptionPhase=0;
// Observe the verified virtual slot without assuming the native function signature.
static constexpr U timingSlot=0x0044ED70, timingOriginal=0x002FF270;
struct TimingHit { U tick,phase,self,caller,stage,mask[2],words[48]; };
static TimingHit timingHits[64];
static U timingCount=0,timingTotal=0;
static bool timingPatched=false;
static U preFlipSelf=0,preFlipRaw=0,preFlipValue=0,preFlipWrites=0,preFlipCopied=0,preFlipErrors=0;
static bool preFlipPending=false;

extern "C" __attribute__((used,noinline)) void shipTimingObserve(U self,U caller,U stage){
    if(!eruptionTrialActive)return;
    ++timingTotal;
    if(eruptionTicks%25!=0||timingCount>=64)return;
    TimingHit &h=timingHits[timingCount++];h=TimingHit{};
    h.tick=eruptionTicks;h.phase=eruptionPhase;h.self=self;h.caller=caller;h.stage=stage;
    U vt=0;if(!smokeRead(self,vt)||vt!=0x0044ED64)return;
    U child=0,camVT=0;
    bool target=caller==0x002FA4FC&&eruptionPhase==2&&smokeRead(eruptionCam,camVT)&&camVT==0x00450030&&smokeRead(eruptionCam+0x10,child)&&child==self;
    if(false&&stage==0&&target&&!preFlipPending&&timingCount<64){
        U raw=0;float x=0;
        if(smokeRead(self+0x58,raw)){std::memcpy(&x,&raw,4);
            if(std::isfinite(x)&&std::fabs(x)<500.0f&&memory.writable(self+0x58)){
                preFlipSelf=self;preFlipRaw=raw;preFlipValue=raw^0x80000000u;
                if(memory.write(self+0x58,preFlipValue)){preFlipPending=true;++preFlipWrites;}else ++preFlipErrors;
            }else ++preFlipErrors;
        }else ++preFlipErrors;
    }
    const U offsets[]={0x4C,0x8C,0xBC,0x148};
    for(U i=0;i<48;++i)if(smokeRead(self+offsets[i/12]+4*(i%12),h.words[i]))h.mask[i/32]|=1u<<(i%32);
    if(stage==1&&preFlipPending&&self==preFlipSelf){
        U a=0,b=0,w=0;
        if(smokeRead(self+0x98,a)&&smokeRead(self+0xC8,b)&&a==preFlipValue&&b==preFlipValue)++preFlipCopied;
        if(smokeRead(self+0x58,w)&&w==preFlipValue){if(!memory.write(self+0x58,preFlipRaw))++preFlipErrors;}
        else ++preFlipErrors;
        preFlipPending=false;
    }
}
extern "C" __attribute__((naked,noinline,target("arm"))) void shipTimingEntry(){
    asm volatile(
        "push {r4-r6,lr}\n"
        "mov r4,r0\n"
        "mov r5,lr\n"
        "push {r0-r3,r12,lr}\n"
        "mrs r2,cpsr\n"
        "vmrs r3,fpscr\n"
        "push {r2,r3}\n"
        "vpush {d0-d7}\n"
        "mov r1,r5\n"
        "mov r2,#0\n"
        "bl shipTimingObserve\n"
        "vpop {d0-d7}\n"
        "pop {r2,r3}\n"
        "vmsr fpscr,r3\n"
        "msr cpsr_f,r2\n"
        "pop {r0-r3,r12,lr}\n"
        // Preserve the first four possible stack arguments, without changing r0-r3.
        "sub sp,sp,#16\n"
        "ldr r12,[sp,#32]\n" "str r12,[sp,#0]\n"
        "ldr r12,[sp,#36]\n" "str r12,[sp,#4]\n"
        "ldr r12,[sp,#40]\n" "str r12,[sp,#8]\n"
        "ldr r12,[sp,#44]\n" "str r12,[sp,#12]\n"
        "ldr r12,1f\n"
        "blx r12\n"
        "add sp,sp,#16\n"
        "push {r0-r3,r12,lr}\n"
        "mrs r2,cpsr\n"
        "vmrs r3,fpscr\n"
        "push {r2,r3}\n"
        "vpush {d0-d7}\n"
        "mov r0,r4\n"
        "mov r1,r5\n"
        "mov r2,#1\n"
        "bl shipTimingObserve\n"
        "vpop {d0-d7}\n"
        "pop {r2,r3}\n"
        "vmsr fpscr,r3\n"
        "msr cpsr_f,r2\n"
        "pop {r0-r3,r12,lr}\n"
        "pop {r4-r6,pc}\n"
        ".align 2\n"
        "1: .word 0x002FF270\n");
}
static U timingEntry(){return U(uintptr_t(&shipTimingEntry));}
static bool timingRestore(){
    if(!timingPatched)return true;
    U w=0;if(!reflectReadGlobal(timingSlot,w))return false;
    if(w!=timingOriginal){if(w!=timingEntry()||!Process::Patch(timingSlot,timingOriginal)||!reflectReadGlobal(timingSlot,w)||w!=timingOriginal)return false;}
    timingPatched=false;return true;
}
static bool eruptionBad(U code,U actual=0,U expected=0){eruptionFail=code;eruptionActual=actual;eruptionExpected=expected;return false;}
static bool eruptionFind(U owner,U index,const std::string &wanted,U &result){
    U begin=0,end=0,rec=0,data=0,size=0,rel=0,tag=0,count=0,bytes=0;
    if(index>1||!smokeRead(owner+12,begin)||!smokeRead(owner+16,end)||end<begin||end-begin!=24||
       !smokeRead(begin+12*index,rec)||!smokeRead(rec+0x24,data)||!smokeRead(data,tag)||tag!=0x58464743||
       !smokeRead(data+12,size)||size<0x100||size>0x100000||!smokeRead(data+0x80,rel)||!rel)return false;
    uint64_t d=uint64_t(data)+0x80+rel, endData=uint64_t(data)+size;
    if(d+12>endData||!smokeRead(U(d),tag)||tag!=0x54434944||!smokeRead(U(d)+4,bytes)||
       !smokeRead(U(d)+8,count)||count>32||bytes<12+16*(count+1)||d+bytes>endData)return false;
    for(U j=0;j<count;++j){
        U e=U(d)+12+16*(j+1),nr=0,dr=0;
        if(!smokeRead(e+8,nr)||!smokeRead(e+12,dr)||!nr||!dr)continue;
        int64_t n=int64_t(e)+8+int32_t(nr),a=int64_t(e)+12+int32_t(dr);
        if(n<data||n>=int64_t(endData)||a<data||a+0x20>int64_t(endData))continue;
        std::string name;bool done=false;
        for(U k=0;k<48&&n+k<int64_t(endData);++k){U q=U(n+k),w=0;if(!smokeRead(q&~3u,w))break;U ch=(w>>((q&3)*8))&255;if(!ch){done=true;break;}name+=char(ch);}
        if(done&&name==wanted&&smokeRead(U(a),tag)&&tag==0x4D4E4143){result=U(a);return true;}
    }return false;
}
// Validate the actual controller vector, not manager+0x10.
static bool eruptionControllers(U bind,U normal,U anim,bool running){
    U manager=0,vt=0,begin=0,end=0,index=0;
    if(!smokeRead(bind+8,manager))return eruptionBad(111,bind+8);
    if(!smokeRead(manager,vt))return eruptionBad(112,manager);
    if(vt!=0x0044FF24)return eruptionBad(113,vt,0x0044FF24);
    if(!smokeRead(manager+0x24,begin))return eruptionBad(114,manager+0x24);
    if(!smokeRead(manager+0x28,end))return eruptionBad(115,manager+0x28);
    if(end<begin||end-begin!=8)return eruptionBad(116,end,begin+8);
    if(!smokeRead(manager+0x64,index))return eruptionBad(117,manager+0x64);
    if(index>=2)return eruptionBad(118,index,1);
    for(U i=0;i<2;++i){
        U p=0,fn=0,stored=0,base=120+10*i;
        if(!smokeRead(begin+4*i,p))return eruptionBad(base,begin+4*i);
        if(!smokeRead(p,vt))return eruptionBad(base+1,p);
        if(vt!=0x0044E688)return eruptionBad(base+2,vt,0x0044E688);
        // This fixed vtable slot is readable during the battle callback.
        // GameCodeReader requires Process::IsPaused(), so use the existing
        // permission-checked global reader only for this validated slot.
        if(!reflectReadGlobal(0x0044E6AC,fn))return eruptionBad(base+3,0x0044E6AC,0x002FA69C);
        if(fn!=0x002FA69C)return eruptionBad(base+4,fn,0x002FA69C);
        if(!smokeRead(p+0x54,stored))return eruptionBad(base+5,p+0x54);
        if(stored!=normal&&(!running||stored!=anim))return eruptionBad(base+6,stored,normal);
    }
    return true;
}
static U sourceCloneAddress();
static bool sourceMode;
static bool eruptionLive(){
    U owner=0,cam=0,bind=0,vt=0,normal=0,anim=0,state=0;
    if(!specialBattlePair())return eruptionBad(1);
    if(!memory.read(ship::SHIP_PLAYER,vt)||vt!=ship::SHIP_NORMAL_TABLE)return eruptionBad(2,vt,ship::SHIP_NORMAL_TABLE);
    if(!memory.read(ship::SHIP_PARTS,vt)||vt!=ship::SPECIAL_PARTS)return eruptionBad(3,vt,ship::SPECIAL_PARTS);
    if(!reflectReadGlobal(0x004D5BA8,owner)||owner!=eruptionOwner)return eruptionBad(4,owner,eruptionOwner);
    if(!smokeRead(owner+0x24,state)||state!=0)return eruptionBad(5,state,0);
    if(!smokeRead(owner+0x1C,cam)||cam!=eruptionCam)return eruptionBad(6,cam,eruptionCam);
    if(!smokeRead(cam+0x64,bind)||bind!=eruptionBind)return eruptionBad(7,bind,eruptionBind);
    if(!smokeRead(bind,vt)||vt!=0x00450204)return eruptionBad(8,vt,0x00450204);
    if(!eruptionFind(owner,0,"Normal",normal)||normal!=eruptionNormal)return eruptionBad(9,normal,eruptionNormal);
    if(!eruptionFind(owner,1,"eruption",anim)||anim!=eruptionAnim)return eruptionBad(10,anim,eruptionAnim);
    if(!eruptionControllers(bind,normal,(sourceMode&&eruptionTicks!=0)?sourceCloneAddress():anim,eruptionTicks!=0))return false;
    return true;
}
// Read-only snapshots: bounded storage, no file I/O in the battle callback.
struct EruptionPose { U tick,phase,cam,child,view; U c[28],ch[96],m[13]; U cmask, hmask[3],mmask; };
static EruptionPose eruptionPoses[16];
static U eruptionPoseCount=0;
// Bounded read-only graph snapshots; no speculative native calls.
struct RenderNode { U addr,words[100],mask[4]; };
static RenderNode renderGraph[16][16];
static const char *renderNames[]={"OWNER","ROOT","SCENE","WRAPPER","SCENE_CAM","SCENE_CHILD","OWNER_CAM2","OWNER_CHILD2","ROOT_VIEW","ANIM_LINK14","ANIM_LINK18","ANIM_LINK1C","WRAPPER_CAM1C","WRAPPER_CHILD1C","ROOT_VIEW64","ROOT_LINK68"};
static void renderRead(RenderNode &n,U addr,U count){
    n=RenderNode{}; n.addr=addr;if(!addr)return;
    for(U i=0;i<count;++i)if(smokeRead(addr+i*4,n.words[i]))n.mask[i/32]|=1u<<(i%32);
}
static U renderPtr(const RenderNode &n,U off){U i=off/4;return (n.mask[i/32]&(1u<<(i%32)))?n.words[i]:0;}
static void renderCapture(U index){
    RenderNode *n=renderGraph[index]; U root=0;
    reflectReadGlobal(0x004D5BFC,root);
    renderRead(n[0],eruptionOwner,16);renderRead(n[1],root,40);
    renderRead(n[2],renderPtr(n[1],0x2C),40);
    renderRead(n[3],renderPtr(n[2],0x2C),16);
    renderRead(n[4],renderPtr(n[3],4),28);
    renderRead(n[5],renderPtr(n[4],0x10),100);
    renderRead(n[6],renderPtr(n[0],0x20),28);
    renderRead(n[7],renderPtr(n[6],0x10),100);
    renderRead(n[8],renderPtr(n[1],0x60),32);
    renderRead(n[12],renderPtr(n[3],0x1C),28);
    renderRead(n[13],renderPtr(n[12],0x10),100);
    renderRead(n[14],renderPtr(n[1],0x64),32);
    renderRead(n[15],renderPtr(n[1],0x68),48);
    U a=0;for(U i=0;i<3;++i){a=0;smokeRead(eruptionCam+0x14+i*4,a);renderRead(n[9+i],a,48);}
}
static void eruptionCapture(U tick,U phase){
    if(eruptionPoseCount>=16)return;
    EruptionPose &p=eruptionPoses[eruptionPoseCount++]; p=EruptionPose{};
    p.tick=tick;p.phase=phase;p.cam=eruptionCam;
    renderCapture(eruptionPoseCount-1);
    for(U i=0;i<28;++i)if(smokeRead(p.cam+4*i,p.c[i]))p.cmask|=1u<<i;
    if((p.cmask&17u)==17u&&p.c[0]==0x00450030){
        U vt=0; if(smokeRead(p.c[4],vt)&&vt==0x0044ED64){
            p.child=p.c[4];
            for(U i=0;i<96;++i)if(smokeRead(p.child+4*i,p.ch[i]))p.hmask[i/32]|=1u<<(i%32);
        }
    }
    U root=0,vt=0,v=0;
    if(reflectReadGlobal(0x004D5BFC,root)&&smokeRead(root,vt)&&vt==0x0042D048&&
       smokeRead(root+0x60,v)&&smokeRead(v,vt)&&vt==0x0042FD14){
        p.view=v;for(U i=0;i<13;++i)if(smokeRead(v+4*i,p.m[i]))p.mmask|=1u<<i;
    }
}
static bool eruptionMirror=false;
static U mirrorChild=0,mirrorCount=0,mirrorSkipped=0,mirrorVerified=0;
static U mirrorRaw[5]={},mirrorWritten[5]={};
// Reflection of both coordinate bases: S R S, S t, S=diag(-1,1,1).
static const U mirrorOffsets[]={0x18,0x28,0x2C,0x30,0x3C};
static bool mirrorLink(U &link){
    U vt=0,back=0;
    return smokeRead(eruptionCam,vt)&&vt==0x00450030&&smokeRead(eruptionCam+0x1C,link)&&smokeRead(link+0x70,back)&&back==eruptionCam;
}
static bool mirrorPending=false;
static bool mirrorRestore(){
    if(!mirrorPending)return true;
    U child=0;
    if(!mirrorLink(child)||child!=mirrorChild)return false;
    bool ok=true;
    for(U i=0;i<5;++i){U v=0;if(!memory.read(child+mirrorOffsets[i],v)){ok=false;continue;}
        if(v==mirrorWritten[i]&&!memory.write(child+mirrorOffsets[i],mirrorRaw[i]))ok=false;
    }
    if(ok)mirrorPending=false;
    return ok;
}
static bool mirrorStep(){
    U child=0,raw[5]={};
    if(!mirrorLink(child)||
       (mirrorChild&&child!=mirrorChild))return eruptionBad(201,child,mirrorChild);
    // Validate position and 3x3 basis before reflecting X.
    for(U i=0;i<12;++i){U w=0;float f=0;if(!memory.read(child+0x18+4*i,w))return eruptionBad(202,child);
        std::memcpy(&f,&w,4);if(!std::isfinite(f)||std::fabs(f)>((i<3)?500.0f:1.1f))return eruptionBad(203,w);}
    bool same=mirrorPending;
    for(U i=0;i<5;++i){U off=mirrorOffsets[i];if(!memory.read(child+off,raw[i])||!memory.writable(child+off))return eruptionBad(204,child+off);
        if(raw[i]!=mirrorWritten[i])same=false;}
    if(same){++mirrorSkipped;return true;}
    // Do not flip unchanged entries twice if the engine refreshed only part of the matrix.
    for(U i=0;i<5;++i){if(mirrorPending&&raw[i]==mirrorWritten[i])raw[i]=mirrorRaw[i];}
    mirrorChild=child;mirrorPending=true;
    for(U i=0;i<5;++i){mirrorRaw[i]=raw[i];mirrorWritten[i]=raw[i]^0x80000000u;}
    for(U i=0;i<5;++i)if(!memory.write(child+mirrorOffsets[i],mirrorWritten[i])){mirrorRestore();return eruptionBad(205,child+mirrorOffsets[i]);}
    ++mirrorCount;
    for(U i=0;i<5;++i){U w=0;if(!memory.read(child+mirrorOffsets[i],w)||w!=mirrorWritten[i]){mirrorRestore();return eruptionBad(207,w,mirrorWritten[i]);}}
    ++mirrorVerified;return true;
}

static const U sourceExpected[]={0x4D4E4143u,0x07000000u,0x00000657u,0x0000065Cu,0x00000000u,0x437A0000u,0x00000003u,0x00000014u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x54434944u,0x0000004Cu,0x00000003u,0xFFFFFFFFu,0x00000003u,0x00000000u,0x00000000u,0x00000046u,0x00010000u,0x00000624u,0x00000024u,0x000000AEu,0x00020001u,0x00000639u,0x000001ACu,0x000000CEu,0x00030002u,0x0000060Eu,0x00000228u,0x007F0000u,0x000005F8u,0x00000005u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x0000000Cu,0x00000094u,0x000000ECu,0x00000000u,0x437A0000u,0x00000000u,0x00000004u,0x00000001u,0x00000004u,0x00000000u,0x437A0000u,0x00000008u,0x00000006u,0x3B83126Fu,0x00000000u,0x41000000u,0x00000000u,0x00000000u,0x42480000u,0x41200000u,0x3D8B20D1u,0x3D8B22C9u,0x42B40000u,0x00000000u,0x00000000u,0x00000000u,0x430C0000u,0x00000000u,0x00000000u,0x00000000u,0x43440000u,0x40A00000u,0xBE2CB734u,0xBE2C8AE9u,0x437A0000u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x437A0000u,0x00000000u,0x00000004u,0x00000001u,0x00000004u,0x00000000u,0x437A0000u,0x00000008u,0x00000003u,0x3B83126Fu,0x00000000u,0x42400000u,0x00000000u,0x00000000u,0x42480000u,0x41F00000u,0xBDCCCCCDu,0xBDCCCCCDu,0x437A0000u,0x41A00000u,0x00000000u,0x00000000u,0x00000000u,0x437A0000u,0x00000000u,0x00000004u,0x00000001u,0x00000004u,0x00000000u,0x437A0000u,0x00000008u,0x00000005u,0x3B83126Fu,0x00000000u,0x429C0000u,0x00000000u,0x00000000u,0x42480000u,0x429B999Au,0xBB80172Cu,0xBB80177Au,0x42B40000u,0x429B6666u,0x00000000u,0x00000000u,0x42F00000u,0x429BE666u,0x3A83126Fu,0x3A83126Fu,0x437A0000u,0x429C0000u,0x00000000u,0x00000000u,0x00000000u,0x00000485u,0x00000000u,0x00000004u,0x00000000u,0x437A0000u,0x00000000u,0x00000004u,0x00000001u,0x00000004u,0x00000000u,0x437A0000u,0x00000008u,0x00000005u,0x3B83126Fu,0x00000000u,0x3F32B8C2u,0x00000000u,0x00000000u,0x42480000u,0x3F060A92u,0xBBA99B75u,0xBBA99C16u,0x42B40000u,0x3EA0D97Cu,0x00000000u,0x00000000u,0x43480000u,0x3F32B8C2u,0x00000000u,0x00000000u,0x437A0000u,0x3F32B8C2u,0x00000000u,0x00000000u,0x00000000u,0x000003DEu,0x00000004u,0x0000000Cu,0x00000154u,0x000002DCu,0x00000000u,0x437A0000u,0x00000000u,0x00000000u,0x00000003u,0x0000000Cu,0x0000003Cu,0x000000DCu,0x00000000u,0x42780000u,0x00000008u,0x00000002u,0x3C842108u,0x00000000u,0x41000000u,0x00000000u,0x00000000u,0x42780000u,0x415E147Bu,0x3E4CCCCDu,0x00000000u,0x42780000u,0x42C80000u,0x000000C4u,0x00000012u,0x3CD79436u,0x00000000u,0x415E147Bu,0x40000000u,0x415C7AE1u,0x40800000u,0x41747AE1u,0x40C00000u,0x416E147Bu,0x41000000u,0x41863D71u,0x41200000u,0x418570A4u,0x41400000u,0x418CA3D7u,0x41600000u,0x418970A4u,0x41800000u,0x419570A4u,0x41900000u,0x41930A3Du,0x41A00000u,0x419D70A4u,0x41B00000u,0x419A3D71u,0x41B80000u,0x41A170A4u,0x41C80000u,0x419F0A3Du,0x41D00000u,0x41A4A3D7u,0x41D80000u,0x41A170A4u,0x41E00000u,0x41A88F5Cu,0x42180000u,0x41A88F5Cu,0x42C80000u,0x437A0000u,0x00000008u,0x00000004u,0x3BDA740Eu,0x00000000u,0x41A88F5Cu,0x00000000u,0x00000000u,0x41F00000u,0xC1200000u,0x00000000u,0x00000000u,0x42700000u,0xC1200000u,0x00000000u,0x00000000u,0x43160000u,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x437A0000u,0x00000000u,0x00000000u,0x00000003u,0x0000000Cu,0x0000004Cu,0x0000010Cu,0x00000000u,0x42700000u,0x00000008u,0x00000003u,0x3C888889u,0x00000000u,0x41600000u,0x00000000u,0x00000000u,0x42480000u,0x418B3333u,0x3E028A62u,0x3E028DD1u,0x42700000u,0x41B4E148u,0x3F4E61C4u,0x3F4E6359u,0x42700000u,0x42B40000u,0x000000C4u,0x00000016u,0x3D088889u,0x00000000u,0x41B4E148u,0x40000000u,0x41C747AEu,0x40A00000u,0x41BDAE14u,0x40E00000u,0x41D8147Bu,0x41100000u,0x41CA7AE1u,0x41300000u,0x41E347AEu,0x41500000u,0x41D67AE1u,0x41600000u,0x41EF47AEu,0x41800000u,0x41E347AEu,0x41880000u,0x41FA7AE1u,0x41980000u,0x41F0147Bu,0x41A00000u,0x4203A3D7u,0x41A80000u,0x420070A4u,0x41B00000u,0x42093D71u,0x41B80000u,0x42053D71u,0x41C00000u,0x420CD70Au,0x41C80000u,0x4209A3D7u,0x41D00000u,0x420FA3D7u,0x41D80000u,0x420CD70Au,0x41E00000u,0x4210D70Au,0x41E80000u,0x420ED70Au,0x41F00000u,0x42120A3Du,0x42B40000u,0x437A0000u,0x00000008u,0x00000005u,0x3BCCCCCDu,0x00000000u,0x42120A3Du,0x00000000u,0x00000000u,0x41200000u,0x42120A3Du,0x00000000u,0x00000000u,0x42480000u,0x41A00000u,0x00000000u,0x00000000u,0x428C0000u,0x41A00000u,0x00000000u,0x00000000u,0x43200000u,0x41600000u,0x00000000u,0x00000000u,0x00000000u,0x437A0000u,0x00000000u,0x00000004u,0x00000001u,0x00000004u,0x00000000u,0x437A0000u,0x00000008u,0x00000002u,0x3B83126Fu,0x00000000u,0x00000000u,0x00000000u,0x00000000u,0x437A0000u,0x00000000u,0x00000000u,0x00000000u};
struct SourceKey { U offset, original; };
static const SourceKey sourceKeys[]={{0xE0,0x41000000},
{0xF0,0x41200000},
{0xF4,0x3D8B20D1},
{0xF8,0x3D8B22C9},
{0x120,0x40A00000},
{0x124,0xBE2CB734},
{0x128,0xBE2C8AE9},
{0x2F0,0x41000000},
{0x300,0x415E147B},
{0x304,0x3E4CCCCD},
{0x324,0x415E147B},
{0x32C,0x415C7AE1},
{0x334,0x41747AE1},
{0x33C,0x416E147B},
{0x344,0x41863D71},
{0x34C,0x418570A4},
{0x354,0x418CA3D7},
{0x35C,0x418970A4},
{0x364,0x419570A4},
{0x36C,0x41930A3D},
{0x374,0x419D70A4},
{0x37C,0x419A3D71},
{0x384,0x41A170A4},
{0x38C,0x419F0A3D},
{0x394,0x41A4A3D7},
{0x39C,0x41A170A4},
{0x3A4,0x41A88F5C},
{0x3AC,0x41A88F5C},
{0x3C8,0x41A88F5C},
{0x3D8,0xC1200000},
{0x3E8,0xC1200000}};
// Keep the entire relative-pointer span, including the trailing strings, alive.
alignas(16) static U sourceClone[0x6B4/4];
static U sourceApplied=0,sourceWrites=0,sourceOffset=0,sourceCopied=0;

static U sourceCloneAddress(){return U(reinterpret_cast<uintptr_t>(sourceClone));}
static bool sourceIdentity(){U owner=0,a=0;return reflectReadGlobal(0x004D5BA8,owner)&&owner==eruptionOwner&&eruptionFind(owner,1,"eruption",a)&&a==eruptionAnim;}
static bool sourceRestore(){
    if(!sourceApplied)return true;
    // Never overwrite or reuse a clone while a controller may still reference it.
    U cam=0,bind=0,vt=0;
    if(!sourceIdentity()||!smokeRead(eruptionOwner+0x1C,cam)||cam!=eruptionCam||!smokeRead(cam+0x64,bind)||bind!=eruptionBind||!smokeRead(bind,vt)||vt!=0x00450204||!eruptionControllers(bind,eruptionNormal,eruptionAnim,false))return false;
    sourceApplied=0;return true;
}
static bool sourceApply(){
    sourceOffset=0;sourceCopied=0;
    if(sourceApplied)return eruptionBad(310,sourceApplied,0);
    if(!sourceIdentity())return eruptionBad(311);
    U begin=0,rec=0,data=0,size=0;
    if(!smokeRead(eruptionOwner+12,begin)||!smokeRead(begin+12,rec)||!smokeRead(rec+0x24,data)||!smokeRead(data+12,size)||size!=0x3904||uint64_t(data)+0x3250!=eruptionAnim)return eruptionBad(318,size,0x3904);
    for(U i=0;i<sizeof(sourceClone)/4;++i){sourceOffset=4*i;
        if(!smokeRead(eruptionAnim+sourceOffset,sourceClone[i]))return eruptionBad(312,eruptionAnim+sourceOffset,0);
        ++sourceCopied;}
    for(U i=0;i<sizeof(sourceExpected)/sizeof(U);++i){sourceOffset=4*i;
        if(sourceClone[i]!=sourceExpected[i])return eruptionBad(313,sourceClone[i],sourceExpected[i]);}
    // Verify all referenced names from the captured resource.
    const char *names[]={"eruption","CameraAnimation","Transform","ViewUpdater.TargetPosition","ProjectionUpdater.Fovy"};
    const U offsets[]={0x65F,0x668,0x678,0x682,0x69D};
    for(U i=0;i<5;++i){sourceOffset=offsets[i];if(std::memcmp(reinterpret_cast<const char*>(sourceClone)+offsets[i],names[i],std::strlen(names[i])+1)!=0)return eruptionBad(319,offsets[i],0);}
    for(const auto &k:sourceKeys){sourceOffset=k.offset;if(sourceClone[k.offset/4]!=k.original)return eruptionBad(314,sourceClone[k.offset/4],k.original);}
    for(const auto &k:sourceKeys){sourceClone[k.offset/4]=k.original^0x80000000u;++sourceWrites;}
    sourceApplied=1;sourceOffset=0;return true;
}

static U sourceReturnWait=0,sourceReturnCalls=0;
static void eruptionTick(){
    if(!eruptionLive()){sourceRestore();if(eruptionMirror)mirrorRestore();eruptionTrialActive=false;eruptionStatus=3;return;}
    using Dispatch=void(*)(void*,U,const void*,U);
    if(eruptionPhase==3){
        ++sourceReturnWait;
        if(sourceRestore()){
            eruptionFail=eruptionActual=eruptionExpected=0;
            eruptionTrialActive=false;eruptionStatus=2;eruptionPhase=4;eruptionCapture(250,4);return;
        }
        // Only retry if the validated controller vector still holds Normal or our clone.
        if(!eruptionLive()){eruptionTrialActive=false;eruptionStatus=3;return;}
        if(sourceReturnWait==2){
            ++sourceReturnCalls;
            reinterpret_cast<Dispatch>(uintptr_t(0x00295D68))(reinterpret_cast<void*>(uintptr_t(eruptionBind)),0,reinterpret_cast<const void*>(uintptr_t(eruptionNormal)),0);
        }
        if(sourceReturnWait>=30){eruptionTrialActive=false;eruptionStatus=3;eruptionPhase=4;eruptionCapture(250,4);}
        return;
    }
    if(eruptionTicks==0){
        eruptionCapture(0,0);
        if(sourceMode&&!sourceApply()){eruptionTrialActive=false;eruptionStatus=3;return;}
        eruptionStatus=1;eruptionTicks=1;eruptionPhase=1;
        reinterpret_cast<Dispatch>(uintptr_t(0x00295D68))(reinterpret_cast<void*>(uintptr_t(eruptionBind)),0,reinterpret_cast<const void*>(uintptr_t(sourceMode?sourceCloneAddress():eruptionAnim)),0);
        eruptionPhase=2;eruptionCapture(1,2);
    }else if(++eruptionTicks>=250){
        eruptionCapture(250,2);
        if(eruptionMirror&&!mirrorRestore()){eruptionBad(206);eruptionTrialActive=false;eruptionStatus=3;return;}
        eruptionTrialActive=false;eruptionStatus=2;eruptionPhase=3;
        reinterpret_cast<Dispatch>(uintptr_t(0x00295D68))(reinterpret_cast<void*>(uintptr_t(eruptionBind)),0,reinterpret_cast<const void*>(uintptr_t(eruptionNormal)),0);
        if(sourceMode){
            sourceReturnCalls=1;sourceReturnWait=0;
            eruptionTrialActive=true;eruptionStatus=1;
        }else{eruptionPhase=4;eruptionCapture(250,4);}
    }else {
        if(eruptionMirror&&!mirrorStep()){
            mirrorRestore();eruptionTrialActive=false;eruptionStatus=3;eruptionPhase=3;
            reinterpret_cast<Dispatch>(uintptr_t(0x00295D68))(reinterpret_cast<void*>(uintptr_t(eruptionBind)),0,reinterpret_cast<const void*>(uintptr_t(eruptionNormal)),0);
            eruptionPhase=4;
        }
        if(eruptionTicks%25==0)eruptionCapture(eruptionTicks,eruptionPhase);
    }
}
static void eruptionAutoAfterTick(){
    U gate=__atomic_load_n(&autoGate,__ATOMIC_ACQUIRE);
    if(gate==3||gate==4){
        if(!eruptionTrialActive)__atomic_store_n(&autoGate,5u,__ATOMIC_RELEASE);
        else if(gate==3&&eruptionTicks>=autoDamageTick)__atomic_store_n(&autoGate,4u,__ATOMIC_RELEASE);
    }
}
static void eruptionAutoPoll(){
    U root=0,q=0;
    if(!reflectRoots(root,q)||root!=eruptionAutoRoot||q!=eruptionAutoQueue||!eruptionLive()){
        __atomic_store_n(&autoGate,5u,__ATOMIC_RELEASE);
        __atomic_store_n(&eruptionAutoWaiting,0u,__ATOMIC_RELEASE);
        eruptionBad(330);eruptionStatus=3;return;
    }
    U gate=__atomic_load_n(&autoGate,__ATOMIC_ACQUIRE);
    if(gate==1){
        if(!__atomic_exchange_n(&eruptionAutoSignal,0u,__ATOMIC_ACQ_REL))return;
        autoWaitStart=svcGetSystemTick();
        __atomic_store_n(&autoGate,2u,__ATOMIC_RELEASE);return;
    }
    if(gate!=2)return;
    uint64_t elapsed=svcGetSystemTick()-autoWaitStart;
    if(elapsed<uint64_t(autoDelayMs)*268123ULL)return;
    autoDelayActual=U(elapsed/268123ULL);
    __atomic_store_n(&eruptionAutoWaiting,0u,__ATOMIC_RELEASE);
    __atomic_store_n(&autoGate,3u,__ATOMIC_RELEASE);
    eruptionAutoTriggered=1;eruptionTrialActive=true;eruptionTick();eruptionAutoAfterTick();
}
static void eruptionStartMode(bool mirror,bool automatic=false){
    if(eruptionTrialActive||__atomic_load_n(&eruptionAutoWaiting,__ATOMIC_ACQUIRE)||timingPatched){MessageBox("先に状態確認・終了を実行してください。")();return;}
    if(sourceApplied){MessageBox("元データ未復元。ゲームを再起動してください。")();return;}
    autoDelayActual=0;autoWaitStart=0;__atomic_store_n(&autoGate,0u,__ATOMIC_RELEASE);
    eruptionAutoMode=automatic;eruptionAutoTriggered=0;eruptionAutoRoot=eruptionAutoQueue=0;
    __atomic_store_n(&eruptionAutoSignal,0u,__ATOMIC_RELEASE);
    sourceReturnWait=sourceReturnCalls=0;sourceMode=mirror;sourceWrites=0;sourceOffset=0;sourceCopied=0;mirror=false;
    if(timingPatched){MessageBox("前回の追跡が未解除です。状態確認・終了を実行してください。")();return;}
    if(mirrorPending){MessageBox("前回の反転試験が未復帰です。ゲームを再起動してください。")();return;}
    U owner=0,cam=0,bind=0,vt=0,anim=0,normal=0,duration=0,tracks=0,w=0;
    std::string report; bool all=true;
    auto check=[&](bool ok,const char *label){all=all&&ok;report+=std::string(ok?"OK: ":"NG: ")+label+"\n";return ok;};
    check(Process::IsPaused(),"一時停止");
    if(automatic){U pending=0,rate=0;ship::ReflectSnapshot snap;
        check(reflectRunner&&reflectQueueGuard()&&reflectRoots(eruptionAutoRoot,eruptionAutoQueue)&&
            ship::reflectRead(memory,eruptionAutoRoot,snap)==ship::ReflectReady&&snap.hits==0&&
            ship::reflectQueueRead(memory,eruptionAutoQueue,snap,pending,rate),"反撃開始条件（被弾0）");}
    check(cameraTraceIdle()&&!cameraTrace.active&&!eyeTrial.pending,"他の試験停止");
    check(specialCodeGuard(),"日本版コード");
    check(specialBattlePair(),"戦闘データ");
    check(ship::eq(memory,ship::SHIP_PLAYER,ship::SHIP_NORMAL_TABLE)&&
          ship::eq(memory,ship::SHIP_PARTS,ship::SPECIAL_PARTS),"味方敵専用船ID判定");
    bool own=check(reflectReadGlobal(0x004D5BA8,owner)&&smokeRead(owner,vt)&&vt==0x00423624,"カメラ管理先");
    bool camera=check(own&&smokeRead(owner+0x1C,cam)&&smokeRead(cam,vt)&&vt==0x00450030,"カメラ本体");
    bool binding=check(camera&&smokeRead(cam+0x64,bind)&&smokeRead(bind,vt)&&vt==0x00450204,"制御参照");
    check(own&&eruptionFind(owner,0,"Normal",normal),"通常演出");
    bool found=check(own&&eruptionFind(owner,1,"eruption",anim),"反撃演出");
    check(found&&smokeRead(anim+0x14,duration)&&duration==0x437A0000&&smokeRead(anim+0x18,tracks)&&tracks==3,"演出形式");
    check(ship::nativeWord(codeMemory,0x00295D68,w)&&w==0xE92D4070,"再生関数");
    check(reflectReadGlobal(SMOKE_SLOT,w)&&w==SMOKE_ORIGINAL,"フック未使用");
    check(ship::nativeWord(codeMemory,timingSlot,w)&&w==timingOriginal&&ship::nativeWord(codeMemory,timingOriginal,w)&&w==0xE92D47F0,"更新関数・追跡先");
    U manager=0,controller=0;
    check(binding&&smokeRead(bind+8,manager)&&smokeRead(manager,vt)&&vt==0x0044FF24,"制御管理先");
    if(manager){U begin=0;if(smokeRead(manager+0x24,begin))smokeRead(begin,controller);}
    check(binding&&normal&&anim&&eruptionControllers(bind,normal,anim,false),"実再生先");
    U playerClass=0,parts=0;
    memory.read(ship::SHIP_PLAYER,playerClass);
    memory.read(ship::SHIP_PARTS,parts);
    report+="\n船クラス="+hex8(playerClass)+"\n装備ID="+hex8(parts);
    report+="\n管理先="+hex8(manager)+"\n候補="+hex8(controller)+"\n再生前確認";
    MessageBox reportBox(report);
    reportBox();
    if(!all)return;
    eruptionOwner=owner;eruptionCam=cam;eruptionBind=bind;eruptionAnim=anim;eruptionNormal=normal;
    eruptionMirror=mirror;mirrorChild=mirrorCount=mirrorSkipped=mirrorVerified=0;mirrorPending=false;
    eruptionPoseCount=0;eruptionTicks=0;eruptionStatus=0;eruptionFail=eruptionActual=eruptionExpected=eruptionPhase=0;
    if(!eruptionLive()||!MessageBox("実験的な再生です。クラッシュの可能性があります。セーブせず試しますか？",DialogType::DialogYesNo)()||!eruptionLive())return;
    timingCount=timingTotal=0;
    preFlipSelf=preFlipRaw=preFlipValue=preFlipWrites=preFlipCopied=preFlipErrors=0;preFlipPending=false;
    timingPatched=true;
    if(!Process::Patch(timingSlot,timingEntry())||!reflectReadGlobal(timingSlot,w)||w!=timingEntry()){
        timingRestore();MessageBox("更新追跡準備失敗。再起動してください。")();return;}
    eruptionTrialActive=!automatic;smoke.state=4;smoke.patched=true;
    if(!Process::Patch(SMOKE_SLOT,smokeCallback())||!reflectReadGlobal(SMOKE_SLOT,w)||w!=smokeCallback()){
        eruptionTrialActive=false;smokeRestore();timingRestore();MessageBox("準備失敗。再起動してください。")();return;}
    if(automatic){
        if(!reflectTrial.start(memory,eruptionAutoRoot,eruptionAutoQueue)){
            eruptionTrialActive=false;smokeRestore();timingRestore();eruptionBad(331);eruptionStatus=3;
            MessageBox("反撃開始失敗。状態確認・終了を実行してください。")();return;
        }
        __atomic_store_n(&autoGate,1u,__ATOMIC_RELEASE);
        __atomic_store_n(&eruptionAutoWaiting,1u,__ATOMIC_RELEASE);
        reflectRunner->Enable();
        MessageBox("反撃＋カメラ連動：ON（最初の1回のみ）\nメニューを閉じ、被弾12回まで待ってください。")();
    }else MessageBox("再生試験待ち。メニューを閉じて10秒待ってください。")();
}
static void eruptionStart(MenuEntry*){eruptionStartMode(false);}
static void eruptionMirrorStart(MenuEntry*){eruptionStartMode(true);}
static void eruptionAutoStart(MenuEntry*){
    if(eruptionTrialActive||__atomic_load_n(&eruptionAutoWaiting,__ATOMIC_ACQUIRE)||timingPatched)return;
    Keyboard delay("被弾条件成立からカメラ開始まで（ミリ秒）0～6000");delay.IsHexadecimal(false);
    U d=autoDelayMs;if(delay.Open(d,autoDelayMs)!=0||d>6000)return;
    Keyboard damage("カメラ開始から反撃ダメージ登録まで（更新回数）1～180");damage.IsHexadecimal(false);
    U t=autoDamageTick;if(damage.Open(t,autoDamageTick)!=0||t<1||t>180)return;
    autoDelayMs=d;autoDamageTick=t;eruptionStartMode(true,true);
}
static void eruptionReport(MenuEntry*){
    if(eruptionTrialActive){MessageBox("試験中。メニューを閉じて待ってください。")();return;}
    if(eruptionAutoMode){
        __atomic_store_n(&eruptionAutoWaiting,0u,__ATOMIC_RELEASE);
        __atomic_store_n(&eruptionAutoSignal,0u,__ATOMIC_RELEASE);
        reflectTrial.stop();if(reflectRunner)reflectRunner->Disable();
        __atomic_store_n(&autoGate,0u,__ATOMIC_RELEASE);
    }
    bool ok=eruptionOwner?smokeRestore():true;
    bool timingOK=timingRestore();
    bool sourceOK=sourceRestore();
    std::string out="v0.9.51\nSTATUS="+std::to_string(eruptionStatus)+" PHASE="+std::to_string(eruptionPhase)+" TICKS="+std::to_string(eruptionTicks)+
        "\nFAIL="+std::to_string(eruptionFail)+" ACTUAL="+hex8(eruptionActual)+" EXPECTED="+hex8(eruptionExpected)+
        "\nOWNER="+hex8(eruptionOwner)+" CAM="+hex8(eruptionCam)+" BIND="+hex8(eruptionBind)+"\nNORMAL="+hex8(eruptionNormal)+" ANIM="+hex8(eruptionAnim)+"\nHOOK_RESTORED="+std::to_string(ok)+"\n";
    out+="AUTO_MODE="+std::to_string(eruptionAutoMode)+" AUTO_TRIGGERED="+std::to_string(eruptionAutoTriggered)+
        " REFLECT_BURSTS="+std::to_string(reflectTrial.bursts)+" REFLECT_SHOTS="+std::to_string(reflectTrial.shots)+"\n";
    out+="DELAY_MS="+std::to_string(autoDelayMs)+" ACTUAL_MS="+std::to_string(autoDelayActual)+" DAMAGE_TICK="+std::to_string(autoDamageTick)+"\n";
    out+="RETURN_WAIT="+std::to_string(sourceReturnWait)+" RETURN_CALLS="+std::to_string(sourceReturnCalls)+"\n";
    out+="CLONE_ADDR="+hex8(sourceCloneAddress())+" CLONE_WORDS="+std::to_string(sourceCopied)+"\n";
    out+="SOURCE_OFFSET="+hex8(sourceOffset)+"\n";
    out+="SOURCE_MODE="+std::to_string(sourceMode)+" SOURCE_WRITES="+std::to_string(sourceWrites)+" SOURCE_PENDING="+std::to_string(sourceApplied)+" SOURCE_RESTORED="+std::to_string(sourceOK)+"\n";
    out+="MIRROR="+std::to_string(eruptionMirror)+" WRITES="+std::to_string(mirrorCount)+" VERIFIED="+std::to_string(mirrorVerified)+" SKIPPED="+std::to_string(mirrorSkipped)+" PENDING="+std::to_string(mirrorPending)+"\n";
    out+="TIMING_RESTORED="+std::to_string(timingOK)+" TOTAL="+std::to_string(timingTotal)+" RECORDED="+std::to_string(timingCount)+"\n";
    out+="PREFLIP_WRITES="+std::to_string(preFlipWrites)+" COPIED="+std::to_string(preFlipCopied)+" ERRORS="+std::to_string(preFlipErrors)+" PENDING="+std::to_string(preFlipPending)+"\n";
    bool saved=false;std::string filename;
    for(U i=0;i<100;++i){
        char n[64];std::snprintf(n,sizeof(n),"ship_camera_delay_%02u.txt",i);
        std::string path=std::string("/luma/plugins/000400000005C300/")+n;
        int exists=File::Exists(path);if(exists==1)continue;if(exists!=0)break;
        File f;if(File::Open(f,path,File::RWC|File::SYNC)!=0)break;
        bool good=true;
        auto emit=[&](const std::string &line){if(good&&f.Write(line.data(),U(line.size()))!=0)good=false;};
        emit(out);emit("SAMPLE_INTERVAL=25\nPOSE_COUNT="+std::to_string(eruptionPoseCount)+"\n");
        for(U j=0;j<eruptionPoseCount&&good;++j){
            const EruptionPose &p=eruptionPoses[j];
            emit("TICK="+std::to_string(p.tick)+" PHASE="+std::to_string(p.phase)+" CAM="+hex8(p.cam)+" CHILD="+hex8(p.child)+" VIEW="+hex8(p.view)+"\n");
            auto dump=[&](const char *name,const U *w,U count,const U *mask){
                std::string line=name;for(U k=0;k<count;++k){line+=" "+hex8(k*4)+":";line+=((mask[k/32]>>(k%32))&1)?hex8(w[k]):std::string("NA");}emit(line+"\n");
            };
            dump("CAM_WORDS",p.c,28,&p.cmask);dump("CHILD_WORDS",p.ch,96,p.hmask);dump("VIEW_WORDS",p.m,13,&p.mmask);
            for(U k=0;k<16&&good;++k){const RenderNode &r=renderGraph[j][k];emit(std::string("GRAPH ")+renderNames[k]+" ADDR="+hex8(r.addr)+"\n");dump("GRAPH_WORDS",r.words,100,r.mask);}
        }
        for(U j=0;j<timingCount&&good;++j){const TimingHit &h=timingHits[j];emit("CALL TICK="+std::to_string(h.tick)+" PHASE="+std::to_string(h.phase)+" SELF="+hex8(h.self)+" LR="+hex8(h.caller)+" STAGE="+(h.stage?"AFTER":"BEFORE")+"\n");
            const U offsets[]={0x4C,0x8C,0xBC,0x148};std::string line="MATRIX";for(U k=0;k<48;++k){line+=" "+hex8(offsets[k/12]+4*(k%12))+":";line+=(h.mask[k/32]&(1u<<(k%32)))?hex8(h.words[k]):std::string("NA");}emit(line+"\n");}
        emit("EXPORT_COMPLETE\n");saved=good&&f.Flush()==0;if(f.Close()!=0)saved=false;filename=n;break;
    }
    if(sourceOK)eruptionOwner=0;
    MessageBox reportBox(out+"\n"+(saved?filename:std::string("TXT保存失敗")));
    reportBox();
}

// Read-only ARM instruction candidates; register identity and execution order are not inferred.
static void eruptionTimingExport(MenuEntry*){
    if(!Process::IsPaused()||!specialCodeGuard()||!cameraTraceIdle()||eruptionTrialActive||timingPatched){MessageBox("戦闘中に他の試験を終了して実行してください。")();return;}
    U owner=0,begin=0,end=0;
    if(!reflectReadGlobal(0x004D5BA8,owner)||!smokeRead(owner+12,begin)||!smokeRead(owner+16,end)||end<begin||end-begin!=24){MessageBox("演出データ未確認。変更なし。")();return;}
    std::string out="v0.9.51 CANM FULL TRACKS (read only)\n";
    U found=0,unread=0;
    for(U i=0;i<2;++i){
        U rec=0,data=0,size=0,tag=0,rel=0;
        if(!smokeRead(begin+12*i,rec)||!smokeRead(rec+0x24,data)||!smokeRead(data,tag)||tag!=0x58464743||!smokeRead(data+12,size)||size<0x100||size>0x100000||!smokeRead(data+0x80,rel))continue;
        uint64_t limit=uint64_t(data)+size;
        out+="RESOURCE="+std::to_string(i)+" BASE="+hex8(data)+" SIZE="+hex8(size)+" DICT_REL="+hex8(rel)+"\n";
        const char *names[]={"Normal","eruption"};
        for(const char *name:names){
            U anim=0;if(!eruptionFind(owner,i,name,anim))continue;
            ++found;out+=std::string("ANIMATION=")+name+" PTR="+hex8(anim)+" OFFSET="+hex8(anim-data)+"\n";
            // Bounded raw words; relative-pointer candidates are not asserted to be tracks.
            if(anim<data||uint64_t(anim)+0x80>limit){++unread;continue;}
            U cap=U(limit-anim); if(cap>0x2000)cap=0x2000;
            out+="DUMP_BYTES="+hex8(cap)+"\n";
            for(U off=0;off<cap&&uint64_t(anim)+off+4<=limit;off+=4){
                U w=0; if(!smokeRead(anim+off,w)){++unread;continue;}
                out+=hex8(off)+": "+hex8(w);
                int64_t target=int64_t(anim)+off+int32_t(w);
                if(off<0xB0&&w&&target>=data&&target+4<=int64_t(limit)&&!(target&3))out+=" REL_CANDIDATE="+hex8(U(target)-data);
                out+="\n";
            }
        }
    }
    out+="FOUND="+std::to_string(found)+" UNREAD="+std::to_string(unread)+"\n";
    for(U i=0;i<100;++i){char n[64];std::snprintf(n,sizeof(n),"ship_camera_tracks_%02u.txt",i);std::string path=std::string("/luma/plugins/000400000005C300/")+n;int e=File::Exists(path);if(e==1)continue;if(e!=0)break;
        if(tableSave(path,out)){MessageBox(std::string("TXT保存成功\n")+n)();return;}break;}
    MessageBox("TXT保存失敗")();
}

static void seaCutFaultExport(MenuEntry*) {
    if(!Process::IsPaused()||!nameDiagnosticReady(false)||!cameraTraceIdle()||
       cameraTrace.active||eyeTrial.pending||!specialCodeGuard()||!specialBattlePair()){
        MessageBox("船バトル中に自動機能・記録・試験を停止してください。")();return;
    }
    U owner=0,o[10]={},c[0x70/4]={},other[0x70/4]={};
    if(!reflectReadGlobal(0x004D5BA8,owner)||!ammoRead(owner,o,sizeof(o))||
       o[0]!=0x00423624||o[1]!=0x0044FE9C||
       !ammoRead(o[7],c,sizeof(c))||c[0]!=0x00450030||
       !ammoRead(o[8],other,sizeof(other))||other[0]!=0x00450030){
        MessageBox("カメラ管理先を確認できません。変更なし。")();return;
    }
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_preflight_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.51 - camera fault investigation, read only\n";
    out+="PREVIOUS_FAULT_PC=002FA6C0 LR=00295E20 FAR=00000014\n";
    out+="OWNER="+hex8(owner)+" STATE="+hex8(o[9])+" CAM="+hex8(o[7])+
        " SECOND="+hex8(o[8])+" RECORD_BEGIN="+hex8(o[3])+" END="+hex8(o[4])+"\n";
    unsigned unread=0;
    std::vector<U> seen;
    auto dump=[&](const std::string &label,U p,U n){
        if(!p||seen.size()>=96||!n||n>0x200||
           std::find(seen.begin(),seen.end(),p)!=seen.end())return;
        U v=0;if(!smokeRead(p,v)){out+="RAM_UNREAD "+label+" "+hex8(p)+"\n";return;}
        seen.push_back(p);
        out+="\nRAM "+label+" BASE="+hex8(p)+" SIZE="+hex8(n)+"\n";
        for(U i=0;i<n;i+=4){
            bool ok=smokeRead(p+i,v);if(!ok)++unread;
            if(!(i&15))out+=hex8(p+i)+":";
            out+=" "+(ok?hex8(v):std::string("????????"));
            if((i&15)==12||i+4==n)out+="\n";
        }
    };
    // Resolve the static dispatch name table without invoking native code.
    std::string dispatchName;
    U dispatchWord=0,dispatchPtr=0,limit=0;
    if(ship::nativeWord(codeMemory,0x002A41F0,dispatchWord)&&dispatchWord==0xE92D4010&&
       ship::nativeWord(codeMemory,0x003F9CE4+12*4,dispatchPtr)&&
       dispatchPtr>=0x004592E0&&dispatchPtr<0x00459400){
        bool terminated=false;
        for(U k=0;k<48&&dispatchPtr+k<0x00459400;++k){
            U a=dispatchPtr+k,w=0;
            if(!ship::nativeWord(codeMemory,a&~3u,w))break;
            U ch=(w>>((a&3)*8))&255;
            if(!ch){terminated=true;break;}
            if(ch<32||ch>126)break;
            dispatchName+=char(ch);
        }
        if(!terminated)dispatchName.clear();
    }
    out+="LOOKUP12_NAME="+dispatchName+" PTR="+hex8(dispatchPtr)+"\n";
    U state=o[9]&255,recordIndex=(o[9]>>16)&255;
    out+="LOOKUP_STATE_BYTE="+hex8(state)+" RECORD_INDEX_BYTE="+hex8(recordIndex)+"\n";
    if(state<13&&ship::nativeWord(codeMemory,0x003F9D18+state*4,limit))
        out+="LOOKUP_CURRENT_PRIORITY="+hex8(limit)+"\n";
    if(ship::nativeWord(codeMemory,0x003F9D18+12*4,limit))
        out+="LOOKUP12_PRIORITY="+hex8(limit)+"\n";
    if(recordIndex<2&&o[4]>=o[3]&&o[4]-o[3]==24){
        U record=0;
        if(smokeRead(o[3]+12*recordIndex,record))
            out+="LOOKUP_SELECTED_RECORD="+hex8(record)+"\n";
    }
    dump("OWNER",owner,0x28);
    if(o[3]&&o[4]>=o[3]&&o[4]-o[3]==24){
        dump("RECORDS",o[3],24);
        for(unsigned i=0;i<2;++i){
            U p=0,data=0,dict=0;
            if(!smokeRead(o[3]+12*i,p))continue;
            out+="RESOURCE_RECORD "+std::to_string(i)+" = "+hex8(p)+"\n";
            dump("RESOURCE_RECORD_OBJECT",p,0x80);
            // CGFX offsets are relative to the field, not absolute pointers.
            if(p&&smokeRead(p+0x24,data)){
                U magic=0,size=0;
                out+="RESOURCE_DATA="+hex8(data)+"\n";
                if(!smokeRead(data,magic)||magic!=0x58464743||
                   !smokeRead(data+12,size)||size<0x100||size>0x100000){
                    out+="RESOURCE_HEADER_INVALID\n";continue;
                }
                dump("RESOURCE_DATA",data,0x100);
                if(smokeRead(data+0x80,dict)){
                    uint64_t target=uint64_t(data)+0x80+dict;
                    out+="RESOURCE_FIELD80_REL="+hex8(dict)+"\n";
                    U tag=0,bytes=0,count=0;
                    if(dict&&target+12<=uint64_t(data)+size&&
                       smokeRead(U(target),tag)&&tag==0x54434944&&
                       smokeRead(U(target)+4,bytes)&&smokeRead(U(target)+8,count)&&
                       bytes>=12&&target+bytes<=uint64_t(data)+size){
                        out+="DICT="+hex8(U(target))+" SIZE="+hex8(bytes)+" COUNT="+hex8(count)+"\n";
                        dump("RESOURCE_DICT",U(target),std::min<U>(bytes&~3u,0x200));
                        // Export bounded dictionary entries and relative name/data targets.
                        for(U j=0;j<count&&j<32&&uint64_t(12)+16*(j+2)<=bytes;++j){
                            U entry=U(target)+12+16*(j+1);
                            // Decode unaligned CGFX names using checked aligned reads.
                            U nr=0,dr=0;
                            if(smokeRead(entry+8,nr)&&smokeRead(entry+12,dr)&&nr&&dr){
                                int64_t np=int64_t(entry)+8+int32_t(nr);
                                int64_t dp=int64_t(entry)+12+int32_t(dr);
                                std::string name; bool terminated=false;
                                if(np>=data&&np<int64_t(data)+size){
                                    for(unsigned k=0;k<64&&np+k<int64_t(data)+size;++k){
                                        U a=U(np+k),word=0;
                                        if(!smokeRead(a&~3u,word))break;
                                        unsigned ch=(word>>((a&3)*8))&255;
                                        if(!ch){terminated=true;break;}
                                        if(ch<32||ch>126)break;
                                        name+=char(ch);
                                    }
                                }
                                if(terminated&&dp>=data&&dp+4<=int64_t(data)+size){
                                    out+="ANIM resource="+std::to_string(i)+" dict_index="+std::to_string(j)+
                                        " name="+name+" object="+hex8(U(dp))+"\n";
                                    if(!dispatchName.empty()&&name==dispatchName){
                                        U tag12=0;bool valid12=smokeRead(U(dp),tag12)&&tag12==0x4D4E4143;
                                        out+="LOOKUP12_MATCH resource="+std::to_string(i)+" selected="+std::to_string(i==recordIndex)+" object="+hex8(U(dp))+" CANM="+std::to_string(valid12)+"\n";
                                        if(valid12&&i==1&&name=="eruption"){
                                            U duration=0,tracks=0,rel=0,dictTag=0;
                                            bool header=dp+0x20<=int64_t(data)+size&&smokeRead(U(dp)+0x14,duration)&&smokeRead(U(dp)+0x18,tracks)&&smokeRead(U(dp)+0x1C,rel);
                                            int64_t nested=dp+0x1C+int32_t(rel);
                                            bool nestedOK=header&&nested>=data&&nested+12<=int64_t(data)+size&&smokeRead(U(nested),dictTag)&&dictTag==0x54434944;
                                            U binding=0,secondBinding=0;
                                            bool bindings=smokeRead(o[7]+0x64,binding)&&smokeRead(o[8]+0x64,secondBinding);
                                            out+="PREFLIGHT_RESOURCE1="+hex8(p)+" ANIM="+hex8(U(dp))+" DURATION_BITS="+hex8(duration)+" TRACKS="+std::to_string(tracks)+" NESTED_DICT_OK="+std::to_string(nestedOK)+"\n";
                                            out+="PREFLIGHT_BINDINGS_READ="+std::to_string(bindings)+" ACTIVE="+hex8(binding)+" SECOND="+hex8(secondBinding)+"\n";
                                            out+="PREFLIGHT_DATA_OK="+std::to_string(header&&nestedOK&&tracks==3&&duration==0x437A0000)+"\n";
                                            out+="PREFLIGHT_NATIVE_CALL=NOT_EXECUTED\n";
                                        }

                                    }
                                    if(name=="eruption"){
                                        out+="ERUPTION dictionary_index_only="+std::to_string(j)+"\n";
                                        // Search only the two validated camera objects and owner.
                                        for(U base:{owner,o[7],o[8]}){
                                            U limit=base==owner?0x28:0x70;
                                            for(U k=0;k<limit;k+=4){
                                                U v=0;if(!smokeRead(base+k,v))continue;
                                                if(v==U(dp)||v==U(np)||v==entry||v==U(target))
                                                    out+="ERUPTION_REF "+hex8(base+k)+" = "+hex8(v)+"\n";
                                            }
                                        }
                                    }
                                }
                            }
                            for(U off:{8u,12u}){
                                U rel=0; if(!smokeRead(entry+off,rel)||!rel)continue;
                                int64_t dest=int64_t(entry)+off+int32_t(rel);
                                if(dest>=data&&dest+4<=int64_t(data)+size){
                                    out+="DICT_REL "+hex8(entry+off)+" -> "+hex8(U(dest))+"\n";
                                    U n=std::min<U>(off==8?0x40:0x100,U(int64_t(data)+size-dest)&~3u);
                                    dump(off==8?"DICT_NAME":"DICT_OBJECT",U(dest),n);
                                }
                            }
                        }
                    }else out+="DICT_NOT_VALIDATED\n";
                }
            }
        }
    }
    for(U cam:{o[7],o[8]}){
        U words[0x70/4]={};if(!ammoRead(cam,words,sizeof(words)))continue;
        dump("CAMERA",cam,0x70);
        for(U off:{0xCu,0x10u,0x14u,0x18u,0x1Cu,0x64u}){
            U p=words[off/4];
            out+="CAM_LINK "+hex8(cam)+" + "+hex8(off)+" = "+hex8(p)+"\n";
            dump("CAM_LINK",p,off==0x64?0x140:0x1A8);
            if(off==0x64&&p){
                for(U sub:{4u,8u,12u,16u,20u,24u,28u,32u,36u,40u,44u,48u}){
                    U q=0;if(smokeRead(p+sub,q))dump("BINDING_LINK",q,0x80);
                }
            }
        }
    }
    // v0.9.51: inspect the live Normal binding and its paired controllers.
    // These are candidate argument objects, not a validated native ABI.
    // No invocation, patch, or game-memory write is performed.
    out+="\nARGUMENT_CANDIDATES_READ_ONLY\n";
    std::vector<U> argNodes;
    auto argNode=[&](U p,const char *label){
        if(p<0x08100000||p>=0x08800000||(p&3)||argNodes.size()>=40||
           std::find(argNodes.begin(),argNodes.end(),p)!=argNodes.end())return;
        U v=0;if(!smokeRead(p,v))return;
        argNodes.push_back(p);
        out+="ARG_NODE "+std::string(label)+" "+hex8(p)+" FIRST="+hex8(v)+"\n";
    };
    for(U cam:{o[7],o[8]}){
        U bind=0,manager=0,group=0;
        if(!smokeRead(cam+0x64,bind))continue;
        out+="ARG_CAMERA="+hex8(cam)+" BIND="+hex8(bind)+"\n";
        argNode(bind,"binding");
        if(bind>=0x08100000&&bind<0x08800000&&smokeRead(bind+8,manager)){
            argNode(manager,"manager");
            if(manager>=0x08100000&&manager<0x08800000){
                if(smokeRead(manager+8,group))argNode(group,"group");
                for(U off:{0x20u,0x24u,0x28u,0x40u,0x44u}){
                    U q=0;if(smokeRead(manager+off,q))argNode(q,"manager_field");
                }
            }
        }
    }
    // Bounded two-level walk from verified binding roots; report exact
    // resource-object references and potential virtual dispatch tables.
    const size_t roots=argNodes.size();
    for(size_t i=0;i<roots;++i)for(U off=0;off<0x60;off+=4){
        U q=0;if(smokeRead(argNodes[i]+off,q))argNode(q,"child");
    }
    for(U p:argNodes){
        out+="ARG_OBJECT="+hex8(p)+"\n";
        for(U off=0;off<0xA0;off+=4){
            U v=0;if(!smokeRead(p+off,v)){++unread;continue;}
            out+="ARG_WORD "+hex8(p+off)+" = "+hex8(v)+"\n";
            if(v>=0x14000000&&v<0x1C000000){
                U tag=0;if(smokeRead(v,tag)&&tag==0x4D4E4143)
                    out+="ARG_CANM_REF "+hex8(p+off)+" -> "+hex8(v)+"\n";
            }
        }
        U vt=0;if(smokeRead(p,vt)&&vt>=0x00400000&&vt<0x004B0000&&!(vt&3)){
            specialCodeWindow(out,vt,0x40,unread);
            U fn=0;if(ship::nativeWord(codeMemory,vt+0x24,fn)&&fn>=0x00100000&&fn<0x003F7000&&!(fn&3)){
                out+="ARG_VTABLE24 "+hex8(vt)+" -> "+hex8(fn)+"\n";
                specialCodeWindow(out,fn,0x80,unread);
            }
        }
    }
    for(U p:argNodes){
        U vt=0,anim=0;
        if(!smokeRead(p,vt)||vt!=0x0044E688||!smokeRead(p+0x54,anim))continue;
        out+="CONTROLLER="+hex8(p)+" STORED_ARG="+hex8(anim)+"\n";
        if(anim){U tag=0;if(smokeRead(anim,tag))out+="STORED_ARG_TAG="+hex8(tag)+"\n";}
    }
    // Read the two fault frames, their dispatch, lookup, strings, and
    // bounded direct targets. These are addresses in the user diagnostic.
    const U windows[][2]={{0x002FA640,0x200},{0x00295D68,0x200},
        {0x00280560,0x100},{0x002A41F0,0x68},{0x002BCCB0,0x140},
        {0x002A9944,0x200},{0x00287968,0x30},{0x00185E4C,0x180},
        {0x003F9CE4,0x68},{0x004592E0,0xC0}};
    for(const auto &w:windows)specialCodeWindow(out,w[0],w[1],unread);
    std::vector<U> targets;
    for(unsigned i=0;i<7;++i){
        const auto &r=windows[i];
        for(U a=r[0];a<r[0]+r[1];a+=4){
            U w=0;if(!ship::nativeWord(codeMemory,a,w))continue;
            if((w>>28)==15||(w&0x0E000000)!=0x0A000000)continue;
            int32_t displacement=static_cast<int32_t>((w&0x00FFFFFF)<<8)>>6;
            U dest=a+8+displacement;
            if(dest<0x00100000||dest>=0x003F7000||targets.size()>=28)continue;
            bool covered=false;
            for(const auto &x:windows)if(dest>=x[0]&&dest<x[0]+x[1])covered=true;
            if(covered||std::find(targets.begin(),targets.end(),dest)!=targets.end())continue;
            targets.push_back(dest);
            out+="BRANCH "+hex8(a)+" -> "+hex8(dest)+"\n";
        }
    }
    for(U p:targets)specialCodeWindow(out,p,0x100,unread);
    out+="UNREAD_WORDS="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n読み取りのみ・変更なし")();
}

// v0.9.11: inspect the candidate's child transforms and the owners of all
// view matrices, including embedded matrices with no direct pointer reference.
// One paused export; no writes, native calls, or per-frame scan.
static void seaGraphExport(MenuEntry*) {
    if(!nameDiagnosticReady(false)||!cameraTraceIdle()||cameraTrace.active||
       eyeTrial.pending||!specialCodeGuard()||!Process::IsPaused()){
        MessageBox("船バトル中に自動機能・試験・記録を停止してください。")();return;
    }
    UpperEyeTrial a;UpperEyeSample sample{};
    if(!seaEyeRead(a,true,sample)){
        MessageBox("通常の敵船との戦闘で実行してください。")();return;
    }
    if(!MessageBox("海上視点の内部座標・行列の所有元を調べます。\n一時停止中の読み取りのみです。実行しますか？",DialogType::DialogYesNo)())return;
    if(!Process::IsPaused()||!cameraTraceIdle()||!seaEyeRead(a,false,sample))return;
    std::string path,filename;
    for(unsigned i=0;i<100;++i){
        char n[48];std::snprintf(n,sizeof(n),"ship_camera_graph_%02u.txt",i);
        filename=n;path="/luma/plugins/000400000005C300/"+filename;
        int e=File::Exists(path);if(e==0)break;
        if(e!=1){MessageBox("SDフォルダを確認できません。")();return;}
        path.clear();
    }
    if(path.empty()){MessageBox("出力先が満杯です。")();return;}
    std::string out="Slime MoriMori 3 JP v0.9.11 - view matrix allocation and camera child graph, read only\n";
    out+="SEA_OWNER="+hex8(a.seaOwner)+" SEA_CAM="+hex8(a.seaCam)+" SEA_CHILD="+hex8(a.seaChild)+
         " SECOND="+hex8(a.seaOther)+" LOWER_CAM="+hex8(a.cam)+" LOWER_VIEW="+hex8(a.view)+"\n";
    std::vector<U> dumped,classes,refs,matrices;
    unsigned unread=0,pages=0,missing=0;
    auto add=[&](std::vector<U> &list,U p){if(std::find(list.begin(),list.end(),p)==list.end())list.push_back(p);};
    auto inRam=[](U p){return p>=0x08100000&&p<0x08800000&&!(p&3);};
    auto window=[&](const std::string &label,U p,U n){
        if(!inRam(p)||!n||n>0x300||dumped.size()>=180||
           std::find(dumped.begin(),dumped.end(),p)!=dumped.end())return;
        U b[0x300/4]={};if(!ammoRead(p,b,n))return;
        dumped.push_back(p);
        out+="\nRAM "+label+" BASE="+hex8(p)+" SIZE="+hex8(n)+"\n";
        for(U i=0;i<n;i+=4){
            if(!(i&15))out+=hex8(p+i)+":";
            out+=" "+hex8(b[i/4]);
            if((i&15)==12||i+4==n)out+="\n";
        }
        U vt=b[0];
        if(vt>=0x00410000&&vt<=0x004B72C0&&!(vt&3))add(classes,vt);
    };
    // Allocation headers can have flag bits in their high halfword.
    // Verify the next-header address exactly; report as a candidate only.
    auto ownerOf=[&](U p,U &size)->U{
        size=0;if(!inRam(p))return 0;
        U start=(p&~U(0xFFF));
        if(start>=0x08103000)start-=0x3000;else start=0x08100000;
        U end=(p&~U(0xFFF))+0x1000;
        std::vector<U> w((end-start)/4,0);
        if(!ammoRead(start,w.data(),end-start))return 0;
        for(int i=int((p-start)/4)-4;i>=0;--i) {
            if((w[i]&0xFFFF)!=0x5544)continue;
            U n=w[i+1],base=start+U(i+4)*4;
            if(n<4||n>0x20000||(n&3)||uint64_t(base)+n<=p||
               w[i+3]!=base+n)continue;
            U nh[4]={};if(!ammoRead(w[i+3],nh,16)||
               (nh[0]&0xFFFF)!=0x5544||nh[2]!=base-16)continue;
            size=n;return base;
        }
        return 0;
    };
    auto describe=[&](const std::string &label,U p,U n){
        if(!inRam(p)||refs.size()>=64)return;
        add(refs,p);window(label,p,n);
        U size=0,owner=ownerOf(p,size);
        out+="OWNER_OF="+hex8(p)+" BASE="+hex8(owner)+" SIZE="+hex8(size)+
             " OFFSET="+hex8(owner?p-owner:0)+"\n";
        if(owner){add(refs,owner);window("ALLOCATION",owner,std::min(size,U(0x300)));}
        if(p>=0x08100080)window("BEFORE",p-0x80,0x80);
    };
    describe("SEA_GLOBAL",a.seaOwner,0x28);
    for(U cam:{a.seaCam,a.seaOther,a.cam}){
        describe("CAMERA",cam,0x70);
        U c[0x70/4]={};if(!ammoRead(cam,c,sizeof(c)))continue;
        for(unsigned j=3;j<=7;++j){
            if(!inRam(c[j]))continue;
            out+="CAM_LINK="+hex8(cam)+" OFFSET="+hex8(j*4)+" PTR="+hex8(c[j])+"\n";
            describe("CAM_CHILD",c[j],0x200);
        }
    }
    alignas(4) U buf[1024]={};
    for(U page=0x08100000;page<0x08800000;page+=0x1000){
        if(!Process::IsPaused())return;
        if(!ammoRead(page,buf,sizeof(buf))){++missing;continue;}++pages;
        for(unsigned i=0;i<1024&&matrices.size()<24;++i)
            if(buf[i]==0x0042FD14)matrices.push_back(page+i*4);
    }
    for(U p:matrices){
        describe("VIEW_MATRIX",p,0x100);
        U m[13]={};if(!ammoRead(p,m,sizeof(m)))continue;
        float eye[3]={};for(unsigned j=0;j<3;j++)for(unsigned i=0;i<3;i++)
            eye[j]-=eyeFloat(m[1+i*4+j])*eyeFloat(m[1+i*4+3]);
        out+="MATRIX_EYE="+hex8(p)+" "+hex8(eyeBits(eye[0]))+","+hex8(eyeBits(eye[1]))+","+hex8(eyeBits(eye[2]))+"\n";
    }
    std::sort(refs.begin(),refs.end());
    std::vector<unsigned> hits(refs.size(),0);
    unsigned kept=0;
    for(U page=0x08100000;page<0x08800000;page+=0x1000){
        if(!Process::IsPaused())return;
        if(!ammoRead(page,buf,sizeof(buf)))continue;
        for(unsigned i=0;i<1024;++i){
            U v=buf[i];if(!inRam(v))continue;
            auto it=std::lower_bound(refs.begin(),refs.end(),v);
            if(it==refs.end()||*it!=v)continue;
            unsigned j=unsigned(it-refs.begin());++hits[j];
            if(hits[j]>12||kept>=160)continue;++kept;
            U addr=page+i*4,size=0,owner=ownerOf(addr,size);
            out+="REF TARGET="+hex8(v)+" AT="+hex8(addr)+" OWNER="+hex8(owner)+" SIZE="+hex8(size)+"\n";
            if(owner)window("REF_OWNER",owner,std::min(size,U(0x200)));
            if(!owner||addr-owner>=0x200)window("REF_CONTEXT",addr-0x20,0x60);
        }
    }
    for(unsigned j=0;j<refs.size();++j)
        out+="REF_COUNT="+hex8(refs[j])+" COUNT="+std::to_string(hits[j])+"\n";
    // Fixed global pointer literal references locate the native controller.
    unsigned xrefs=0,codePages=0;
    std::vector<U> contexts,methods;
    const U cb=0x00100000,ce=0x003F7000;
    alignas(4) uint8_t raw[4096];
    for(U page=cb;page<ce;page+=4096){
        if(!Process::IsPaused())return;
        bool exec=false;if(!codeMemory.page(page,raw,exec))continue;++codePages;
        for(U i=0;i<4096;i+=4){
            U w=0;std::memcpy(&w,raw+i,4);
            if((w>>28)==15||(w&0x0F7F0000)!=0x051F0000)continue;
            U at=page+i;int64_t lp=int64_t(at)+8+((w&0x00800000)?1:-1)*int64_t(w&0xFFF);
            U literal=0;
            if(lp>=page&&lp<=int64_t(page)+4092&&!(lp&3))std::memcpy(&literal,raw+(lp-page),4);
            else if(lp>=cb&&lp<=ce-4&&!(lp&3))ship::nativeWord(codeMemory,U(lp),literal);
            if(literal!=0x004D5BA8)continue;
            ++xrefs;if(xrefs>96)continue;
            out+="GLOBAL_XREF="+hex8(at)+" LITERAL="+hex8(U(lp))+"\n";
            U p=at&~U(0x3F);if(p>=cb+0x80)p-=0x80;
            add(contexts,std::min(p,ce-0x200));
        }
    }
    for(U p:contexts)cameraWriterWindow(out,p,0x200,unread);
    for(U vt:classes){
        if(!Process::IsPaused())return;
        if(methods.size()>=64)break;
        U fn[16]={};
        if(!codeMemory.read(vt,fn,sizeof(fn)))continue;
        cameraWriterWindow(out,vt,0x40,unread);
        for(unsigned j=0;j<12&&methods.size()<64;++j){
            U p=fn[j];if(p<cb||p>ce-0x200||(p&3)||
                std::find(methods.begin(),methods.end(),p)!=methods.end())continue;
            methods.push_back(p);
            out+="METHOD TABLE="+hex8(vt)+" SLOT="+hex8(j*4)+" ENTRY="+hex8(p)+"\n";
            cameraWriterWindow(out,p,0x200,unread);
        }
    }
    out+="MATRICES="+std::to_string(matrices.size())+" REFS_KEPT="+std::to_string(kept)+
         " PAGES="+std::to_string(pages)+" MISSING="+std::to_string(missing)+
         " CODE_PAGES="+std::to_string(codePages)+" GLOBAL_XREF_COUNT="+std::to_string(xrefs)+
         " UNREAD="+std::to_string(unread)+"\n";
    if(!tableSave(path,out)){MessageBox("TXT保存失敗。")();return;}
    MessageBox("TXT保存成功\n"+filename+"\n行列候補："+std::to_string(matrices.size())+
               "\n参照："+std::to_string(kept)+"\n読み取りのみ")();
}

static std::string hex16(uint16_t v) {
    char buf[8]; std::snprintf(buf,sizeof(buf),"%04X",unsigned(v)); return std::string(buf);
}
static std::string layoutSummary(const ship::NameLayout &l,const ship::Crew &c) {
    std::string msg="名前表示診断：候補 "+std::to_string(l.matches);
    if(l.matches==1) {
        for(unsigned i=0;i<3;++i)
            msg+="\n"+std::to_string(i+1)+": "+crewHex(c.id[i])+" "+hex8(l.slots[i].address)+
                 " 長さ"+std::to_string(l.slots[i].length);
    } else msg+="\n一意に特定できません";
    msg+="\n未読ページ: "+std::to_string(l.skipped)+"\n書き込みなし";
    return msg;
}
void diagnoseNames(MenuEntry*) {
    for(U ptr:nativeJournal.active) if(ptr) { MessageBox("名前診断は変更前の名前が必要です。先に全ての名前を復元してください。")(); return; }
    ship::Crew c{};
    if(!nameDiagnosticReady(true,&c)) return;
    if(!MessageBox("港の仲間編成画面で実行してください。\n確認済みの3人を編成すると解析できます。\n読み取りのみ実行しますか？",DialogType::DialogYesNo)()) return;
    if(!nameDiagnosticReady(true,&c)) return;
    lastNameLayout=ship::findNameLayout(nameMemory,c);
    nameLayoutCrew=c;
    nameLayoutReady=true;
    std::string msg=layoutSummary(lastNameLayout,c);
    MessageBox box(msg); box();
}
void diagnoseNameDetail(MenuEntry*) {
    if(!nameLayoutReady||lastNameLayout.matches!=1) {
        MessageBox("先に3人の表示名診断を実行してください。")(); return;
    }
    Keyboard kb("前回の表示名診断",std::vector<std::string>{"1人目","2人目","3人目"});
    int n=kb.Open();
    if(n<0||n>=3) return;
    const ship::NameSlot &s=lastNameLayout.slots[n];
    std::string msg=crewLabel(nameLayoutCrew.id[n])+"\n名前: "+hex8(s.address)+" / "+std::to_string(s.length)+"文字";
    msg+="\nUTF16:";
    for(unsigned i=0;i<=s.length;++i) {
        if(i%4==0) msg+="\n";
        msg+=hex16(s.chars[i])+" ";
    }
    msg+="\n参照: "+hex8(s.nextObject)+"\nA: "+hex8(s.linkedA)+" B: "+hex8(s.linkedB);
    MessageBox box(msg); box();
}
static void nameScanSummary() {
    if(!nameScanReady) { MessageBox("先に名前候補を探索してください。")(); return; }
    std::string msg="完全一致 / 直後0000";
    for(unsigned k=0;k<ship::NAME_KEYS;++k)
        msg+="\n"+std::string(ship::crewName(ship::nameKeys[k].id))+": "+
             std::to_string(nameResults.total[k])+" / "+std::to_string(nameResults.zero[k]);
    msg+="\n読取頁:"+std::to_string(nameResults.scanned)+" 未読:"+std::to_string(nameResults.skipped);
    MessageBox box(msg); box();
}
void scanNameSources(MenuEntry*) {
    ship::Crew c{};
    if(!nameDiagnosticReady(true,&c)) return;
    if(!MessageBox("既知5名の完全一致を探索します。\n約1.6MBの限定領域を読み取ります。\n数秒かかる場合があります。\n実行しますか？",DialogType::DialogYesNo)()) return;
    if(!nameDiagnosticReady(true,&c)) return;
    ship::NameResults result{};
    ship::nameScanRange(nameMemory,ship::NAME_STATIC_MIN,ship::NAME_STATIC_END,result);
    ship::nameScanRange(nameMemory,ship::NAME_RAM_MIN,ship::NAME_RAM_END,result);
    nameResults=std::move(result);
    nameScanReady=true;
    nameScanSummary();
}
void showNameScan(MenuEntry*) { nameScanSummary(); }
void showNameHit(MenuEntry*) {
    if(!nameDiagnosticReady(false)) return;
    if(!nameScanReady) { MessageBox("先に名前候補を探索してください。")(); return; }
    std::vector<std::string> cats;
    for(unsigned k=0;k<ship::NAME_KEYS;++k)
        cats.push_back(std::string(ship::crewName(ship::nameKeys[k].id))+" "+std::to_string(nameResults.total[k])+"件");
    Keyboard picker("名前を選択",cats);
    int k=picker.Open();
    if(k<0||unsigned(k)>=ship::NAME_KEYS) return;
    const auto &hits=nameResults.hits[k];
    if(hits.empty()) { MessageBox("候補なし")(); return; }
    std::vector<unsigned> order;
    // Zero-terminated candidates first, but not proof of name source.
    for(unsigned pass=0;pass<2;++pass) for(unsigned i=0;i<hits.size();++i)
        if((hits[i].hasNext&&hits[i].next==0)==(pass==0)) order.push_back(i);
    std::vector<std::string> items;
    for(unsigned i:order) {
        const auto &h=hits[i];
        items.push_back(hex8(h.address)+" "+(h.hasNext?"後:"+hex16(h.next):"後:未読"));
    }
    Keyboard list("名前候補（0000優先・最大128件）",items);
    int n=list.Open();
    if(n<0||unsigned(n)>=order.size()) return;
    const ship::NameHit &h=hits[order[n]];
    const ship::NameKey &key=ship::nameKeys[k];
    uint8_t data[24]{};
    if(!nameMemory.read(h.address-8,data,24)||!ship::nameMatch(data+8,key)) {
        MessageBox("現在のデータと一致しないか、周辺が読めません。\n再探索してください。")(); return;
    }
    std::string msg=hex8(h.address)+" "+ship::crewName(key.id)+"\n前:";
    for(unsigned i=0;i<4;++i) msg+=" "+hex16(ship::name16(data+i*2));
    msg+="\n名:";
    for(unsigned i=0;i<key.length;++i) msg+=" "+hex16(ship::name16(data+8+i*2));
    msg+="\n後:";
    for(unsigned i=0;i<4;++i) msg+=" "+hex16(ship::name16(data+8+key.length*2+i*2));
    msg+="\n名前の参照元かは未確認";
    MessageBox box(msg); box();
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
    PluginMenu *m=new PluginMenu("船ステータス変更",0,9,51,"Ship Stats JP - test (v0.9.51)\n日本版専用・試作版\n装備反映上限：HP30000 / 攻撃5000 / 速度1000\nセーブのバックアップを推奨します。");
    m->SynchronizeWithFrame(true);
    m->OnFirstOpening=profileFirstOpening;
    *m += new MenuEntry("最大HPを設定",nullptr,hp);
    *m += new MenuEntry("こうげきを設定",nullptr,atk);
    *m += new MenuEntry("はやさを設定",nullptr,spd);
    *m += new MenuEntry("HP変更 ON/OFF",nullptr,toggleHp);
    *m += new MenuEntry("こうげき・はやさ ON/OFF",nullptr,toggleStats);
    *m += new MenuEntry("自動反映 ON/OFF",nullptr,arm);
    *m += new MenuEntry("設定・動作状態を確認",nullptr,report);
    *m += new MenuEntry("HP診断1：ポインタ",nullptr,diagnose);
    *m += new MenuEntry("HP診断2：戦闘データ",nullptr,diagnose2);
    *m += new MenuEntry("装備画面に反映（自動取得）",nullptr,equipAuto);
    *m += new MenuEntry("装備画面に反映（手動）",nullptr,equipApply);
    *m += new MenuEntry("装備変更を戻す",nullptr,equipRestore);
    MenuFolder *enemyShip=new MenuFolder("敵専用船");
    *enemyShip += new MenuEntry("現在の船体・装備ID",nullptr,shipPartStatus);
    *enemyShip += new MenuEntry("敵専用船に変更（港のみ）",nullptr,shipPartApply);
    *enemyShip += new MenuEntry("元の船に戻す（今回の起動中）",nullptr,shipPartRestore);
    *enemyShip += new MenuEntry("能力自動 ON/OFF（装填・反撃）",nullptr,specialAutoToggle);
    *enemyShip += new MenuEntry("能力自動：動作状況",nullptr,specialAutoReport);
    specialAutoRunner=new MenuEntry("能力自動処理（操作不要）",specialAutoRun);
    *enemyShip += specialAutoRunner;
    *enemyShip += new MenuEntry("弾の飛距離：横速度設定",nullptr,ammoBoostSpeed);
    *enemyShip += new MenuEntry("弾の飛距離：縦初速設定",nullptr,ammoBoostVertical);
    MenuFolder *shipDiag=new MenuFolder("詳細・診断（旧個別操作）");
    *shipDiag += new MenuEntry("自動装填・反撃の参照検索・修正版（読取のみ）",nullptr,specialAbilityExport);
    *shipDiag += new MenuEntry("戦闘状態のスナップショット（読取のみ）",nullptr,specialStateExport);
    *shipDiag += new MenuEntry("反撃演出：状態をTXT保存（読取のみ）",nullptr,specialEffectExport);
    *shipDiag += new MenuEntry("反撃演出：味方の演出環境を確認（読取のみ）",nullptr,specialEffectProbe);
    *shipDiag += new MenuEntry("煙・怒り3段階：試す（実験）",nullptr,smokeStart);
    *shipDiag += new MenuEntry("船体の色：3段階試す（実験）",nullptr,colourStart);
    *shipDiag += new MenuEntry("反撃演出：煙・怒り・色の連動（実験）",nullptr,combinedStart);
    *shipDiag += new MenuEntry("演出試験：状態確認・終了",nullptr,smokeReport);
    *shipDiag += new MenuEntry("反撃演出：船体の色処理をTXT保存（読取のみ）",nullptr,stageColourExport);
    *shipDiag += new MenuEntry("反撃演出：視点の参照をTXT保存（読取のみ）",nullptr,counterViewExport);
    *shipDiag += new MenuEntry("反撃演出：下画面の揺れを1回試す（実験）",nullptr,viewStart);
    *shipDiag += new MenuEntry("反撃演出：船の特殊動作を1回試す（実験）",nullptr,motionStart);
    *shipDiag += new MenuEntry("反撃演出：動作制御フラグ試験（実験）",nullptr,lockedMotionStart);
    *shipDiag += new MenuEntry("反撃演出：上画面の参照をTXT保存（読取のみ）",nullptr,upperCameraExport);
    *shipDiag += new MenuEntry("敵側の反撃：カメラ記録開始（読取のみ）",nullptr,cameraTraceStart);
    *shipDiag += new MenuEntry("通常弾：命中処理の記録開始（読取のみ）",nullptr,cameraBaselineStart);
    *shipDiag += new MenuEntry("命中・カメラ記録終了・TXT保存",nullptr,cameraTraceSave);
    *shipDiag += new MenuEntry("反撃演出：カメラ本体と制御処理をTXT保存（読取のみ）",nullptr,cameraCodeExport);
    *shipDiag += new MenuEntry("上画面視点：座標設定処理をTXT保存（読取のみ）",nullptr,cameraWriterExport);
    *shipDiag += new MenuEntry("上画面視点：座標処理の呼出元をTXT保存（読取のみ）",nullptr,cameraCallerExport);
    *shipDiag += new MenuEntry("上画面視点：戦闘カメラ制御をTXT保存（読取のみ）",nullptr,cameraControlExport);
    *shipDiag += new MenuEntry("上画面視点：参照元をTXT保存（読取のみ）",nullptr,cameraOwnerExport);
    *shipDiag += new MenuEntry("視点：全カメラをTXT保存（読取のみ）",nullptr,cameraAllExport);
    *shipDiag += new MenuEntry("反撃演出：開始タイミング調整（1回試験）",nullptr,eruptionAutoStart);
    *shipDiag += new MenuEntry("反撃演出：複製データX反転試験（実験）",nullptr,eruptionMirrorStart);
    *shipDiag += new MenuEntry("反撃演出：軽量カメラ追跡試験（実験）",nullptr,eruptionStart);
    *shipDiag += new MenuEntry("反撃演出：全トラックをTXT保存（読取のみ）",nullptr,eruptionTimingExport);
    *shipDiag += new MenuEntry("反撃演出：再生試験の状態確認・終了",nullptr,eruptionReport);
    *shipDiag += new MenuEntry("反撃演出：再生前チェックをTXT保存（読取のみ）",nullptr,seaCutFaultExport);
    *shipDiag += new MenuEntry("反撃演出：カメラ切替処理をTXT保存（読取のみ）",nullptr,seaCutDispatchExport);
    *shipDiag += new MenuEntry("海上視点：内部座標・行列調査（読取のみ）",nullptr,seaGraphExport);
    *shipDiag += new MenuEntry("上画面視点：高さ変更を1回試す（実験）",nullptr,upperEyeStart);
    *shipDiag += new MenuEntry("上画面視点：元座標の高さ変更（実験）",nullptr,upperChildStart);
    *shipDiag += new MenuEntry("上画面視点：注視点補正を1回試す（実験）",nullptr,upperManagerStart);
    *shipDiag += new MenuEntry("海上視点候補：高さ変更（実験）",nullptr,seaEyeStart);
    *shipDiag += new MenuEntry("海上視点候補：内部座標変更（実験）",nullptr,seaSourceStart);
    *shipDiag += new MenuEntry("上画面視点：状態確認・終了",nullptr,upperEyeReport);
    eyeRunner=new MenuEntry("上画面視点記録処理（操作不要）",upperEyeRun);
    *shipDiag += eyeRunner;
    cameraTraceRunner=new MenuEntry("カメラ記録処理（操作不要）",cameraTraceRun);
    *shipDiag += cameraTraceRunner;
    *shipDiag += new MenuEntry("自動装填：弾の状態をTXT保存（読取のみ）",nullptr,ammoSnapshot);
    *shipDiag += new MenuEntry("弾の軌道：記録開始（読取のみ）",nullptr,ammoTraceStart);
    *shipDiag += new MenuEntry("弾の軌道：記録を終了・TXT保存",nullptr,ammoTraceSave);
    *shipDiag += new MenuEntry("甲板の弾：全体検索・TXT保存（読取のみ）",nullptr,ammoDeckSave);
    ammoRunner=new MenuEntry("弾の軌道記録処理（操作不要）",ammoTraceRun);
    *shipDiag += ammoRunner;
    *shipDiag += new MenuEntry("弾の飛距離 ON/OFF（試作）",nullptr,ammoBoostToggle);
    *shipDiag += new MenuEntry("弾の飛距離：動作状況",nullptr,ammoBoostReport);
    ammoBoostRunner=new MenuEntry("弾の飛距離自動処理（操作不要）",ammoBoostRun);
    *shipDiag += ammoBoostRunner;
    *shipDiag += new MenuEntry("反撃能力 ON/OFF（戦闘中の試作）",nullptr,reflectToggle);
    *shipDiag += new MenuEntry("反撃能力の動作状況",nullptr,reflectReport);
    reflectRunner=new MenuEntry("反撃自動処理（操作不要）",reflectRun);
    *shipDiag += reflectRunner;
    *shipDiag += new MenuEntry("敵船・味方船データをTXT保存",nullptr,shipSurveyExport);
    *enemyShip += shipDiag;
    *m += enemyShip;
    MenuFolder *crew=new MenuFolder("仲間ID変更（試作）");
    *crew += new MenuEntry("現在の仲間IDを確認",nullptr,crewReport);
    *crew += new MenuEntry("1人目のIDを変更",nullptr,crew1);
    *crew += new MenuEntry("2人目のIDを変更",nullptr,crew2);
    *crew += new MenuEntry("3人目のIDを変更",nullptr,crew3);
    *crew += new MenuEntry("仲間変更を戻す",nullptr,crewRestore);
    *crew += new MenuEntry("確認済みID一覧",nullptr,crewIds);
    *crew += new MenuEntry("敵側IDを取得（戦闘中）",nullptr,enemyCapture);
    *crew += new MenuEntry("最後に取得した敵ID",nullptr,enemyLast);
    *crew += new MenuEntry("取得した敵IDを仲間にコピー",nullptr,enemyCopy);
    *crew += new MenuEntry("ID一覧から仲間を選ぶ",nullptr,crewCatalog);
    *crew += new MenuEntry("全ID一覧を確認（読み取りのみ）",nullptr,crewBrowse);
    *crew += new MenuEntry("表示名の仮登録（起動中のみ）",nullptr,crewAlias);
    MenuFolder *native=new MenuFolder("ゲーム内の名前変更（試作）");
    *native += new MenuEntry("敵専用キャラの名前を設定",nullptr,nativeSet);
    *native += new MenuEntry("名前を元に戻す",nullptr,nativeRestore);
    *native += new MenuEntry("名前テーブルから自動取得",nullptr,nativeScan);
    *native += new MenuEntry("名前変更の状態を確認",nullptr,nativeStatus);
    *native += new MenuEntry("現在の名前をSDに保存",nullptr,profileSave);
    *native += new MenuEntry("保存名を読み込み・再適用",nullptr,profileManual);
    *native += new MenuEntry("保存名の確認",nullptr,profileReport);
    *native += new MenuEntry("保存名の消去",nullptr,profileClear);
    *crew += native;
    MenuFolder *ability=new MenuFolder("特殊能力・作戦の調査（読取のみ）");
    *ability += new MenuEntry("キャラ構造の候補を調査",nullptr,abilityRecord);
    *ability += new MenuEntry("作戦変更前のデータを記録",nullptr,tacticCapture);
    *ability += new MenuEntry("作戦変更後のデータを比較",nullptr,tacticCompare);
    *ability += new MenuEntry("変化したアドレスを確認",nullptr,tacticList);
    MenuFolder *bt=new MenuFolder("船バトル作戦の比較（読取のみ）");
    *bt += new MenuEntry("1：作戦1を記録",nullptr,battleTacticStart);
    *bt += new MenuEntry("2：作戦2へ変更後に比較1",nullptr,battleTacticB);
    *bt += new MenuEntry("3：作戦1に戻して比較2",nullptr,battleTacticA);
    *bt += new MenuEntry("4：作戦2へ再変更して比較3",nullptr,battleTacticB2);
    *bt += new MenuEntry("追加：作戦を切り替えて比較",nullptr,battleTacticMore);
    *bt += new MenuEntry("対照：作戦を変えず比較",nullptr,battleTacticControl);
    *bt += new MenuEntry("比較の状態を確認",nullptr,battleTacticStatus);
    *bt += new MenuEntry("変化候補の一覧",nullptr,battleTacticList);
    *bt += new MenuEntry("候補をTXTに保存",nullptr,battleTacticExport);
    *bt += new MenuEntry("比較をリセット",nullptr,battleTacticReset);
    *ability += bt;
    MenuFolder *tt=new MenuFolder("作戦名・参照元検索（読取のみ）");
    *tt += new MenuEntry("作戦名と参照先を検索",nullptr,tacticTextSearch);
    *tt += new MenuEntry("検索結果の集計",nullptr,tacticTextReport);
    *tt += new MenuEntry("作戦名候補の一覧",nullptr,tacticTextList);
    *tt += new MenuEntry("作戦名・参照先をTXT保存",nullptr,tacticTextExport);
    *ability += tt;
    *ability += new MenuEntry("作戦テーブル診断・TXT保存（読取のみ）",nullptr,tacticTableExport);
    *ability += new MenuEntry("3キャラ作戦ペア検索・TXT保存（読取のみ）",nullptr,tacticPairExport);
    *ability += new MenuEntry("作戦コード参照検索・TXT保存（読取のみ）",nullptr,tacticCodeExport);
    *ability += new MenuEntry("共通文字列番号・参照検索（読取のみ）",nullptr,messageTableExport);
    *ability += new MenuEntry("文字列管理テーブル・関数検索（読取のみ）",nullptr,descriptorExport);
    *ability += new MenuEntry("文字列関数・呼出元検索（読取のみ）",nullptr,lookupExport);
    MenuFolder *local=new MenuFolder("作戦番号ペア調査（読取のみ）");
    *local += new MenuEntry("1：変更前を記録・TXT保存",nullptr,localCapture);
    *local += new MenuEntry("2：作戦変更後に比較・TXT保存",nullptr,localAfter);
    *ability += local;
    *crew += ability;
    MenuFolder *names=new MenuFolder("名前データ診断（読取のみ）");
    *names += new MenuEntry("3人の表示名を診断",nullptr,diagnoseNames);
    *names += new MenuEntry("表示名診断の詳細",nullptr,diagnoseNameDetail);
    *names += new MenuEntry("名前の参照元候補を探索",nullptr,scanNameSources);
    *names += new MenuEntry("探索結果の集計",nullptr,showNameScan);
    *names += new MenuEntry("名前候補のアドレス・周辺",nullptr,showNameHit);
    *crew += names;
    *m += crew;
    runner=new MenuEntry("自動処理（操作不要）",run);
    *m += runner;
    m->Run();
    eruptionTrialActive=false;sourceRestore();timingRestore();
    if(smoke.patched){smoke.state=4;smokeRestore();}
    engine.arm(false);
    specialAutoStop();
    reflectTrial.stop();
    ammoTraceStop();
    ammoBoostStop();
    cameraTraceStop(4);
    if(eyeRunner)eyeRunner->Disable();
    eyeRunner=nullptr;
    delete m;
    cameraTraceRunner=nullptr;
    specialAutoRunner=nullptr;
    reflectRunner=nullptr;
    ammoRunner=nullptr;
    ammoBoostRunner=nullptr;
    runner=nullptr;
    return 0;
}
}
#endif
