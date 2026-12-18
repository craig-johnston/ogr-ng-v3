#include "../../../src/cpu/ogr_v31_champion.h"
#include "../../../tools/ogr_verify/ref_engines.h"
#include <array>
#include <cmath>
#include <filesystem>
#include <fstream>
#include <iomanip>
#include <numeric>
#include <sstream>
#include "prices.h"
#include "walks.inc"
#include "hooks.inc"

using namespace ogr_v31_cpu;
using namespace ogr29_spec;
using Clock = std::chrono::steady_clock;
static V31ChampionEngine engine;
static const char* old = "<dnetc-client-base>/ogr/";

static void check(bool ok, const std::string& msg) {
    if (!ok) {
        fprintf(stderr, "FAIL: %s\n", msg.c_str());
        exit(1);
    }
}

static void init(bool normal) {
    check(SetPriorityClass(GetCurrentProcess(), normal ? NORMAL_PRIORITY_CLASS : BELOW_NORMAL_PRIORITY_CLASS), "priority");
    auto& spec = engine.mutable_spec_for_testing();
    ogr_cache::Cache c;
    std::string err;
    const char* f = getenv("OGR_TABLES");
    if (!f) f = "../../../build/cache_i/ogr_v31_b16.tables";
    bool ok = ogr_cache::load(f,16,c,&err,2,1);
    check(ok, err);
    ogr_cache::fill_spec(c,spec);
    check(spec.verify_frozen_crcs() && spec.protocol_spec_crc32() == 0x5700AEB3u, "table CRC");
    engine.rebuild_hot_context_from_spec();
    check(SetThreadAffinityMask(GetCurrentThread(),1) != 0, "pin CPU 0");
    load_book(false);
    load_book(true);
    fprintf(stderr,"B16 0x%08X one worker CPU0 %s\n",spec.protocol_spec_crc32(),normal ? "NORMAL" : "BELOW_NORMAL");
}

static void custom(int n, int T) {
    if (n < 20) engine.mutable_spec_for_testing().build_order_pchoose(n, T, 1);
}

struct Idle {
    static constexpr bool pricing=false, replace=false, pivot=false;
    void placed(int) {}
    void leaves(int) {}
    void finish(u64) {}
    template<int W>
    bool gate(const CanonicalSpecTables&,int,int,int,int,int,int&,const u64*,const u64*,
              u64,u64,u64,u64,u64,u64,u64) { return true; }
};
struct Native : Idle {};
template<bool Replace> struct Priced : Idle {
    static constexpr bool pricing=true, replace=Replace;
};
struct Joint : Priced<true> {
    static constexpr bool pivot=true;
};

template<class Policy>
static V31StubResultRecord run(Policy& p, int n, const std::vector<int>& gaps) {
    V31StubWorkunit u;
    u.nMarks = n;
    u.allow_custom_order = n < 20;
    u.diffs = gaps;
    V31StubResultRecord r;
    const auto& s = engine.spec();
    r.status = validate_stub(s,n,gaps,n<20);
    check(r.valid(),"bad stub");
    auto* hot = &engine.mutable_hot_ctx_for_testing();
    if constexpr (std::is_same_v<Policy,Native>) {
        if (s.target_len[n] > 640) execute_champion_v31_kernel<6>(s,hot,u,r);
        else execute_champion_v31_kernel<5>(s,hot,u,r);
    } else {
        if (s.target_len[n] > 640) lab_kernel<6>(p,s,hot,u,r);
        else lab_kernel<5>(p,s,hot,u,r);
    }
    return r;
}

static u64 topmask(int h) {
    return h >= 64 ? ~0ULL : h <= 0 ? 0 : ~0ULL << (64-h);
}

struct Capture : Idle {
    u64 rng=0x1223334444deULL;
    int id=0;
    double wt=0;
    bool include_pivot=false;
    template<int W>
    bool gate(const CanonicalSpecTables& spec,int n,int dep,int m,int hm,int,int& lim,
              const u64* d,const u64* c,u64 l0,u64 l1,u64 l2,u64 l3,u64 l4,u64 l5,u64) {
        rng^=rng<<13; rng^=rng>>7; rng^=rng<<17;
        int k=n-1-dep;
        int p=(n-2)/2,q=n-1-p;
        if (include_pivot) {
            if (k<5 || dep<p-2 || dep>q && k>6) return true;
            unsigned mask=k<=6?255:dep>p?31:dep==p?15:3;
            if (rng&mask) return true;
        } else if ((rng&127) || k<7 || k>18) return true;
        u64 l[]={l0,l1,l2,l3,l4,l5};
        int h=spec.target_len[n]-m;
        if (h<=W*64) h=prev_avail_W(c,h,W*64);
        printf("%d %d %.10g %d %d %d %d",n,id,wt,k,h,firstblank_W(c,W),lim-m);
        for (int j=0;j<3;++j) {
            int a=0;
            for(int t=0;t<W;++t) if(l[t]) {
                int b=(int)_lzcnt_u64(l[t]);
                a=t*64+b+1; l[t]^=1ULL<<(63-b); break;
            }
            printf(" %d",a?a:769);
        }
        int sum=0, count=0;
        for (int t=0;t<12;++t) {
            unsigned mask=(t<W*4)?(d[t/4]>>(48-16*(t&3)))&65535:0;
            unsigned pack=spec.et_pack16[mask];
            sum+=(int)(pack&65535)+16*count;
            count+=pack>>16;
            printf(" %d",sum);
        }
        if(include_pivot) printf(" %d %d %d",std::max(0,p-dep),std::max(0,q-dep),
                         dep>=q?0:h-1-(dep<p?m:hm));
        printf("\n");
        return true;
    }
};

// Greedy partition of the open slots into blocks of pairwise conflicting positions.
// Diagnostics use the DIST-only graph, not any higher-order conflicts.
template<int W>
static bool cover(u64* pool, const u64* d, int k) {
    for (int j=1;j<k;++j) {
        u64 can[W];
        for (int i=0;i<W;++i) can[i]=pool[i];
        for (int i=0;i<W;++i) while (can[i]) {
            int b = (int)_lzcnt_u64(can[i]);
            pool[i] ^= 1ULL << (63-b);
            int shift = b+1;
            for (int t=i;t<W;++t) {
                u64 here = shift==64 ? 0 : d[t-i] >> shift;
                if (t>i) here |= d[t-i-1] << (64-shift);
                can[t] &= here;
            }
        }
        u64 any=0;
        for (int i=0;i<W;++i) any |= pool[i];
        if (!any) return false;
    }
    return true;
}

template<int W>
static __declspec(noinline) bool color(int k,int h,const u64* d,const u64* c) {
    u64 pool[W];
    int z=0;
    for(int i=0;i<W;++i) {
        pool[i]=~c[i]&topmask(h-64*i);
        z+=(int)__popcnt64(pool[i]);
    }
    return z>96 || cover<W>(pool,d,k);
}

struct Colored : Idle {
    template<int W>
    bool gate(const CanonicalSpecTables& spec,int n,int dep,int m,int,int,int&,
              const u64* d,const u64* c,u64,u64,u64,u64,u64,u64,u64) {
        int k=n-1-dep,h=spec.target_len[n]-m;
        return k<3 || k>13 || h>64*W || !color_eligible(n,k) || color<W>(k,h,d,c);
    }
    static bool color_eligible(int n,int k) {
        return k<=n-1-((n-1+2-((n-1)&1))/2);
    }
};

struct Row {
    double nodes=0, calls=0, r=0, z=0, first=0, le64=0, le48=0, le32=0, kills=0, saved=0;
};
struct Profile {
    static constexpr bool pricing=false, replace=false, pivot=false;
    Row a[32]{};
    double weight=1;
    u64 entry[32]{}, tick=0;
    unsigned open=0;
    void close(int k) {
        while (open & ((2u<<k)-1u)) {
            unsigned j=_tzcnt_u32(open);
            a[j].saved+=weight*(tick-entry[j]);
            open&=open-1;
        }
    }
    void placed(int k) { close(k); ++tick; a[k].nodes+=weight; }
    void leaves(int n) { tick+=n; a[1].nodes+=weight*n; }
    void finish(u64 nodes) { close(30); check(tick==nodes,"tick"); tick=0; }
    template<int W>
    bool gate(const CanonicalSpecTables& spec, int n, int dep, int mark, int, int, int& lim,
              const u64* d, const u64* c, u64,u64,u64,u64,u64,u64, u64 nodes) {
        int k=n-1-dep, h=spec.target_len[n]-mark, z=std::max(0,h-64*W), first=std::max(0,lim-mark-64*W);
        u64 pool[W];
        for(int i=0;i<W;++i) {
            pool[i]=~c[i]&topmask(h-i*64);
            z+=(int)__popcnt64(pool[i]);
            first+=(int)__popcnt64(pool[i]&topmask(lim-mark-i*64));
        }
        auto& r=a[k];
        r.calls+=weight; r.r+=weight*h; r.z+=weight*z; r.first+=weight*first;
        r.le64+=weight*(z<=64); r.le48+=weight*(z<=48); r.le32+=weight*(z<=32);
        if(k>=2 && h<=64*W && z<=96 && !cover<W>(pool,d,k)) {
            r.kills+=weight;
            entry[k]=nodes;
            open|=1u<<k;
        }
        return true;
    }
    void print(int n, double total) const {
        printf("n k nodes_pct calls_pct room slots first le32_pct le48_pct le64_pct descendants kills_pct saved_pct\n");
        double below=0;
        for(int k=1;k<n;++k) {
            auto r=a[k]; double den=r.calls?r.calls:1;
            if(r.nodes||r.calls) printf("%d %d %.3f %.3f %.1f %.1f %.2f %.1f %.1f %.1f %.1f %.2f %.3f\n",
                n,k,r.nodes*100/total,r.calls*100/total,r.r/den,r.z/den,r.first/den,
                100*r.le32/den,100*r.le48/den,100*r.le64/den,below/den,100*r.kills/den,100*r.saved/total);
            below+=r.nodes;
        }
        check(std::abs(below-total)<=1e-8*total,"placement counters");
    }
};

static std::vector<WalkRecord> walks(int n,int s,int count,u64 seed=0) {
    check(count>0 && count%4==0 && s>=1 && s<n-3 && s<=22,"walk arguments");
    if(!seed) seed=n>=26?0x202612060000ULL+16*(n/10)+n%10:0x202612070000ULL+n;
    return draw(engine.spec(),n,s,count,seed);
}

static void profile(int n,int s,int count) {
    Profile p;
    double total=0,upper=0;
    u64 raw=0;
    custom(n,DEFAULT_TARGET_LEN[n-1]);
    if (!s) {
        check(n<=14,"exact profile limit");
        raw=run(p,n,{}).nodes;
        total=(double)raw;
    } else {
        for(const auto& w:walks(n,s,count)) {
            upper+=w.upper_v3_est/count;
            if (!w.alive_at_split) continue;
            p.weight=1.0/(w.q_mix*count);
            auto r=run(p,n,w.diffs);
            raw+=r.nodes; total+=p.weight*r.nodes;
        }
    }
    printf("profile n=%d s=%d count=%d raw=%llu weighted_sub=%.8g upper=%.8g\n",n,s,count,raw,total,upper);
    p.print(n,total);
}

enum Variant { BASE, PLUS, SWAP, JOINT, COLOR, NUM };
static const char* names[]={"v31","plus","swap","idle","color"};

static V31StubResultRecord solve(int v,int n,const std::vector<int>& g) {
    Native base;
    Priced<false> plus;
    Priced<true> swap;
    Joint joint;
    Colored color;
    switch(v) {
        case BASE:return run(base,n,g);
        case PLUS:return run(plus,n,g);
        case SWAP:return run(swap,n,g);
        case JOINT:{ Idle idle; return run(idle,n,g); }
        case COLOR:return run(color,n,g);
        default:abort();
    }
}

template<class A,class B>
static bool same(const A& a,const B& b,int n) {
    return a.valid() && b.valid() && a.found==b.found && a.first_len==b.first_len &&
           a.solution_digest==b.solution_digest && std::equal(a.first_marks,a.first_marks+n,b.first_marks);
}

static void reference(int n,const std::vector<int>& gaps,const GoldenConsensusVector* target=nullptr) {
    auto ref=solve_cpu_leafbatch(engine.spec(),n,gaps,false,n<20);
    check(ref.valid(),"reference input");
    if(target) check(ref.found==target->expected_found && ref.first_len==target->expected_first_len &&
                     ref.nodes==target->v31_b16_nodes,"frozen golden");
    printf("ref %d %d %d %llu %016llX",n,(int)gaps.size(),target?target->id:0,ref.found,ref.solution_digest);
    for(int v=0;v<NUM;++v) {
        auto r=solve(v,n,gaps);
        check(same(ref,r,n) && (v || ref.nodes==r.nodes),names[v]);
        printf(" %llu",r.nodes);
    }
    printf("\n");
}

static int scalar_limit(const Cut (&lines)[8],int h,int g,const bool* used,int B=0,int g2=769) {
    int cap[8]{};
    for(int w=0;w<8;++w)
        for(int d=1;d<17+16*w;++d) if(!used[d]) cap[w]+=17+16*w-d;
    int mx=769;
    for(const auto& a:lines) {
        int rhs=a.v*h+a.u*B+a.a*std::min(g,129)+a.a2*std::min(g2,129)-a.profit;
        for(int i=0;i<8;++i) rhs+=a.c[i]*cap[i];
        if(rhs<0) return 0;
        if(a.b) mx=std::min(mx,rhs/a.b);
    }
    return mx;
}

static int vector_limit(int k,int h,int g,const bool* used,int g2=769,int n=0,int hm=0,int m=0) {
    u64 d[2]{},l[2]{};
    for(int j=1;j<=128;++j) {
        u64 bit=1ULL<<(63-((j-1)&63));
        if (used[j]) d[(j-1)/64]|=bit;
        if (j==g || j==g2) l[(j-1)/64]|=bit;
    }
    int lim=m+769;
    if(n) {
        int p=(n-2)/2;
        if (!pivot_gate(&engine.mutable_hot_ctx_for_testing(),k,h,p,n-1-p,n-1-k,hm,
                        m,1,lim,d[0],d[1],l[0],l[1])) return 0;
    } else price_gate(&engine.mutable_hot_ctx_for_testing(),k,h,m,1,lim,d[0],d[1],l[0],l[1]);
    return lim-m;
}

static int tested=0,rows_tested=0,prices_tested=0,colors_tested=0,pivots_tested=0;
static void witness(const std::vector<int>& x) {
    ++tested;
    bool used[769]{};
    int n=(int)x.size();
    check(n>=1 && n<=30 && x[0]==0 && x.back()<=768,"witness format");
    for(int p=0;p<n;++p) {
        ++rows_tested;
        for(int j=0;j<p;++j) {
            int d=x[p]-x[j];
            check(d>0 && !used[d],"non-Golomb witness");
            used[d]=true;
        }
        int k=n-p-1, h=x.back()-x[p],g=p?x[p]-x[p-1]:769;
        if(k>=7 && k<=14) {
            int sc=scalar_limit(cuts[k],h,g,used),vec=vector_limit(k,h,g,used);
            check(vec>=sc && sc>=x[p+1]-x[p],"price lost witness");
            ++prices_tested;
        }
        int a=(n-2)/2,b=n-1-a;
        if(n>=4 && k>=5 && k<=17 && p>=a-2 &&
           (p>=b || x[a]+x[b]<x.back())) {
            auto& bank=extras[k][std::max(0,a-p)][std::max(0,b-p)];
            if(bank.active) {
                int g2=p>=2?x[p]-x[p-2]:769;
                int B=p>=b?0:h-1-x[std::min(p,a)];
                int sc=scalar_limit(bank.lines,h,g,used,B,g2);
                int vec=vector_limit(k,h,g,used,g2,n,x[a],x[p]);
                check(vec>=sc && sc>=x[p+1]-x[p],"pivot lost witness");
                ++pivots_tested;
            }
        }
        if(k>=3 && k<=13 && h<=384) {
            u64 d[6]{},c[6]{};
            for(int t=1;t<=x.back();++t) if(used[t]) {
                if(t<=384) d[(t-1)/64]|=1ULL<<(63-(t-1)%64);
                for(int i=0;i<=p;++i) {
                    int s=x[i]+t-x[p];
                    if(s>0 && s<=h) c[(s-1)/64]|=1ULL<<(63-(s-1)%64);
                }
            }
            check(color<6>(k,h,d,c),"cover lost witness");
            ++colors_tested;
        }
    }
}

static void positives(bool corpus) {
    unsigned orders=0;
    auto both=[&](std::vector<int> x) {
        if(!corpus) {
            orders|=1u<<x.size();
            check(x.back()==DEFAULT_TARGET_LEN[x.size()-1],"known length");
        }
        witness(x);
        std::reverse(x.begin(),x.end());
        int L=x.front();
        for(int& a:x) a=L-a;
        witness(x);
    };
    auto file=[&](std::string path) {
        std::ifstream in(path);
        check(in.good(),path);
        std::string line;
        while(std::getline(in,line)) {
            if(line.empty() || line[0]=='#') continue;
            std::istringstream row(line);
            std::vector<int> x;
            for(int a;row>>a;) x.push_back(a);
            both(x);
        }
    };
    if(corpus) {
        for(int n=8;n<=16;++n)
            file(old+std::string("math_poc/review_audit/rulers_")+std::to_string(n)+"_15.txt");
        check(tested==2*265775,"corpus size");
    } else {
        both({0});
        file(old+std::string("novel_poc/data/optimal_rulers.txt"));
        for(auto x:rulers) both(x);
        check(orders==0x7ffffffeu,"missing order");
    }
    printf("positives orientations=%d prefix_states=%d price_states=%d cover_states=%d pivot_states=%d\n",
           tested,rows_tested,prices_tested,colors_tested,pivots_tested);
}

static void verify() {
    positives(false);
    bool d[769]{};
    u64 rng=0x185cfa87dedeULL;
    auto next=[&](){ rng^=rng<<13; rng^=rng>>7; rng^=rng<<17; return rng; };
    int weak=0;
    for(int t=0;t<50000;t++) {
        int k=7+t%8, g=1+(int)(next()%769), h=1+(int)(next()%768);
        unsigned density=t%101;
        for(int j=1;j<=128;++j) d[j]=(next()%100<density);
        int sc=scalar_limit(cuts[k],h,g,d),vec=vector_limit(k,h,g,d);
        check(vec>=sc && vec<=sc+1,"packed mismatch");
        weak+=(vec!=sc);
        int n=10+(int)(next()%21),p=(n-2)/2,q=n-1-p;
        int dep=p-2+int(next()%5);
        k=n-1-dep;
        if(k<5 || k>17) continue;
        auto& bank=extras[k][std::max(0,p-dep)][std::max(0,q-dep)];
        if(!bank.active) continue;
        int hm=h==1?0:(int)(next()%h),g2=g+1+(int)(next()%760);
        int B=dep>=q?0:h-1-hm;
        sc=scalar_limit(bank.lines,h,g,d,B,g2);
        vec=vector_limit(k,h,g,d,g2,n,hm,hm);
        check(vec>=sc && vec<=sc+1,"packed pivot mismatch");
    }
    printf("SIMD scalar comparisons 50000, rounded up %d, tightened 0\n",weak);
    printf("source n split golden_id solutions digest v31 plus swap joint color\n");
    for(int n=4;n<=13;++n) {
        custom(n,DEFAULT_TARGET_LEN[n-1]);
        reference(n,{});
        if(n<=11) {
            custom(n,DEFAULT_TARGET_LEN[n-1]+4);
            reference(n,{});
        }
    }
    for(auto x:rulers) {
        int n=(int)x.size(),s=n-9;
        std::vector<int> g;
        for(int i=1;i<=s;++i) g.push_back(x[i]-x[i-1]);
        reference(n,g);
    }
    auto golden=[](const auto& a) {
        for(const auto& t:a) reference(t.marks,{t.diffs,t.diffs+t.length},&t);
    };
    golden(GOLDEN_VECTORS_20);
    golden(GOLDEN_VECTORS_OGR30);
    puts("PASS reference + frozen");
}

static void compare(int n,int s,int count,u64 seed,int reps,int variants,int panel,bool archive=false) {
    check(n>=10 && n<=30 && reps>=1 && reps<=9 && variants<=NUM && variants>=3 &&
          panel>0 && panel<=count && (!s || (panel%4)==0),"limits");
    const int p=(n-2)/2,q=n-1-p;
    for(int d=1;d<s;++d) {
        int k=n-1-d;
        check(d<q && !(variants>JOINT && k>=5 && k<=17 && d>=p-2 &&
              extras[k][std::max(0,p-d)][q-d].active),"split after changed rule");
    }
    custom(n,DEFAULT_TARGET_LEN[n-1]);
    std::vector<WalkRecord> jobs;
    if(archive) {
        auto saved=walks(n,s,24000);
        std::ifstream in("panel"+std::to_string(n)+".ids");
        for(int j=0;j<count;++j) {
            int id,P,D;
            double q;
            u64 nodes;
            check(bool(in>>id>>P>>D>>q>>nodes) && id>=0 && id<24000,"archive id");
            auto w=saved[id];
            check(w.P==P && w.d32==D && std::abs(w.q_mix/q-1)<1e-10 && w.alive_at_split,"walk replay");
            w.sub_v3=nodes;
            w.walk_id=j;
            jobs.push_back(w);
        }
    } else if(s) jobs=walks(n,s,count,seed);
    else {
        check(n<=14 && count==1,"exact limit");
        jobs.resize(1); jobs[0].alive_at_split=true;
    }
    printf("id tilt q upper alive");
    for(int v=0;v<variants;++v) printf(" %s",names[v]);
    puts("");
    std::vector<V31StubResultRecord> ref(count);
    u64 total[NUM]{};
    for(auto& w:jobs) {
        printf("%d %d %.17g %.17g %d",w.walk_id,w.tilt_id,w.q_mix,w.upper_v3_est,(int)w.alive_at_split);
        for(int v=0;v<variants;++v) {
            V31StubResultRecord r;
            if(w.alive_at_split) {
                r=solve(v,n,w.diffs);
                if(!v && archive) check(r.nodes==w.sub_v3,"archived subtree");
                if(!v) ref[w.walk_id]=r;
                check(same(r,ref[w.walk_id],n),"compare digest");
                if(w.walk_id<panel) total[v]+=r.nodes;
            }
            printf(" %llu",r.nodes);
        }
        puts("");
    }
    std::vector<std::array<std::array<double,9>,NUM>> times(panel);
    for(int pass=0;pass<reps;++pass) for(int i=0;i<variants;++i) {
        int v=(i+pass)%variants;
        u64 nodes=0,digest=0;
        auto start=Clock::now();
        for(int id=0;id<panel;++id) if(jobs[id].alive_at_split) {
            const auto& w=jobs[id];
            auto t0=Clock::now();
            auto r=solve(v,n,w.diffs);
            times[id][v][pass]=std::chrono::duration<double,std::nano>(Clock::now()-t0).count();
            nodes+=r.nodes;
            digest^=r.solution_digest;
        }
        double ms=std::chrono::duration<double,std::milli>(Clock::now()-start).count();
        check(nodes==total[v],"timed nodes");
        printf("time %d %s %llu %.6f %016llx\n",pass,names[v],nodes,ms,digest);
    }
    for(int id=0;id<panel;++id) if(jobs[id].alive_at_split) {
        printf("median_ns %d",id);
        for(int v=0;v<variants;++v) {
            auto& row=times[id][v];
            std::sort(row.begin(),row.begin()+reps);
            printf(" %.1f",.5*(row[(reps-1)/2]+row[reps/2]));
        }
        puts("");
    }
}

// Record inputs *after* WT to time individual kernels on the same surviving states.
struct Inputs : Idle {
    struct Item {
        u64 d[6]{},c[6]{},l0,l1;
        int words,k,m,h,room,fb,hm,lim;
    };
    std::vector<Item> post,pre;
    unsigned tick=0;
    template<int W>
    bool gate(const CanonicalSpecTables& spec,int n,int dep,int m,int hm,int,int& lim,
              const u64* d,const u64* c,u64 l0,u64 l1,u64,u64,u64,u64,u64) {
        int p=(n-2)/2,q=n-1-p,k=n-1-dep;
        if((++tick%53) || dep<p-2 || k<7 || k>17) return true;
        if(dep>=q ? k>13 : !extras[k][std::max(0,p-dep)][q-dep].active) return true;
        Item z{};
        z.m=m; z.lim=lim; z.hm=hm; z.words=W; z.k=k; z.l0=l0; z.l1=l1;
        for(int i=0;i<W;++i){z.d[i]=d[i]; z.c[i]=c[i];}
        z.room=spec.target_len[n]-m;
        z.h=z.room>64*W?z.room:prev_avail_W(c,z.room,64*W);
        z.fb=firstblank_W(c,W);
        if(dep<q) pre.push_back(z);
        else if(z.room<=W*64) post.push_back(z);
        return true;
    }
};

static void micro(int n) {
    check(n==29 || n==30,"micro order");
    Inputs in;
    for(const auto& w:walks(n,n-19,512,0x642AA61420ULL+n)) if(w.alive_at_split) run(in,n,w.diffs);
    int p=(n-2)/2,q=n-1-p;
    const auto* ctx=&engine.mutable_hot_ctx_for_testing();
    auto sample=[](const char* key,const std::vector<Inputs::Item>& a,auto check_one,int reps) {
        int z=(int)std::min<size_t>(a.size(),8192);
        check(z>100,"short sample");
        double cost[5];
        u64 score=0;
        for(int pass=-1;pass<5;++pass) {
            auto start=Clock::now();
            for(int r=0;r<reps;++r) for(int j=0;j<z;++j) score+=check_one(a[j]);
            if(pass>=0) cost[pass]=std::chrono::duration<double,std::nano>(Clock::now()-start).count()/(z*reps);
        }
        std::sort(cost,cost+5);
        printf("%s states %d reps %d ns_per_check %.3f [%.3f,%.3f] checksum %llu\n",
            key,z,reps,cost[2],cost[0],cost[4],score);
    };
    sample("WT",in.post,[&](const auto& z) {
        int lim=z.lim;
        bool yes=z.words<=3?
            eval_wt_v31_stage2_cold(ctx,z.k,z.h,z.fb,z.m,lim,z.d[0],z.d[1],z.d[2],z.c[0],z.c[1],z.c[2]):
            n==29?eval_wt_v31_outer_cold<320>(ctx,z.k,z.room,z.h,z.fb,z.m,lim,z.d,z.c):
                  eval_wt_v31_outer_cold<384>(ctx,z.k,z.room,z.h,z.fb,z.m,lim,z.d,z.c);
        return yes?lim-z.m:0;
    },64);
    sample("price",in.post,[&](const auto& z) {
        int lim=z.lim;
        bool yes=price_gate(ctx,z.k,z.h,z.m,z.fb,lim,z.d[0],z.d[1],z.l0,z.l1);
        return yes?lim-z.m:0;
    },64);
    sample("color",in.post,[](const auto& z) {
        switch(z.words) {
            case 2:return color<2>(z.k,z.room,z.d,z.c);
            case 3:return color<3>(z.k,z.room,z.d,z.c);
            case 5:return color<5>(z.k,z.room,z.d,z.c);
            default:return color<6>(z.k,z.room,z.d,z.c);
        }
    },4);
    sample("pivot",in.pre,[&](const auto& z) {
        int lim=z.lim;
        bool yes=pivot_gate(ctx,z.k,z.h,p,q,n-1-z.k,z.hm,z.m,z.fb,lim,z.d[0],z.d[1],z.l0,z.l1);
        return yes?lim-z.m:0;
    },64);
}

int main(int argc,char** argv) {
    bool normal = argc>1 && std::string(argv[argc-1])=="--normal";
    if(normal) --argc;
    init(normal);
    check(argc>1,"mode required");
    std::string mode=argv[1];
    if(mode=="profile" && argc==5) profile(atoi(argv[2]),atoi(argv[3]),atoi(argv[4]));
    else if(mode=="pivot") {
        Capture p;
        p.include_pivot=true;
        const int jobs[][3]={{13,0,1},{17,6,1536},{20,7,1024},{26,10,640},{27,10,320},
                             {28,11,768},{29,10,1024},{30,11,2048}};
        for(auto& j:jobs) {
            int n=j[0];
            custom(n,DEFAULT_TARGET_LEN[n-1]);
            if(!j[1]) { p.wt=1; run(p,n,{}); continue; }
            for(const auto& w:walks(n,j[1],j[2])) if(w.alive_at_split) {
                p.id=w.walk_id;
                p.wt=1.0/w.q_mix;
                run(p,n,w.diffs);
            }
        }
    }
    else if(mode=="capture") {
        Capture p;
        for(int n:{20,29,30}) for(const auto& w:walks(n,n==20?7:n-19,1024)) if(w.alive_at_split) {
            p.id=w.walk_id;
            p.wt=1.0/w.q_mix;
            run(p,n,w.diffs);
        }
    }
    else if(mode=="verify") verify();
    else if(mode=="corpus") positives(true);
    else if(mode=="micro" && argc==3) micro(atoi(argv[2]));
    else if(mode=="replay" && argc==4) {
        int n=atoi(argv[2]),count=atoi(argv[3]);
        check((n==29||n==30) && count<=1024,"replay panel");
        compare(n,n-19,count,0,3,NUM,count,true);
    }
    else if(mode=="compare" && (argc==8 || argc==9))
        compare(atoi(argv[2]),atoi(argv[3]),atoi(argv[4]),_strtoui64(argv[5],nullptr,0),
                atoi(argv[6]),atoi(argv[7]),atoi(argv[argc==9?8:4]));
    else check(false,"lab profile n split walks | capture | pivot | verify | corpus | micro n | replay n count | compare n split walks seed reps variants [panel] [--normal]");
}
