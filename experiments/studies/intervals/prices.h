#pragma once
// A proof is a list of subsets of intervals, hinge widths and integer multipliers.
// Neither coefficients nor rounded LP solutions are trusted inputs.
namespace ogr_v31_cpu {

struct alignas(32) Bundle {
    __m256i chunk[8], hg, neg, cap, inv;
};
struct Cut {
    int v, b, profit, a, c[8], u, a2;
};
static Bundle bundles[15]{};
static Cut cuts[15][8]{};
struct Extra {
    Bundle main;
    __m256i middle;
    Cut lines[8];
    bool active;
};
static Extra extras[18][3][5]{};
constexpr int scale_bits=20;

static void load_book(bool extra) {
    std::ifstream f(extra?"pivot.cert":"cuts.cert");
    auto require=[&](bool cond) {
        if (!cond || !f) { fprintf(stderr,"invalid price certificate\n"); exit(2); }
    };
    auto read=[&](int lo,int hi) {
        int v=0;
        f>>v;
        require(v>=lo && v<=hi);
        return v;
    };
    for (int block=0;block<(extra?27:8);++block) {
        alignas(32) int data[13][8]{};
        int k=extra?read(5,17):read(block+7,block+7);
        int left=extra?read(0,2):0,right=extra?read(left,4):0;
        require(right<k && (!extra || right || k<=6));
        auto& bank=extras[k][left][right];
        if(extra) { require(!bank.active); bank.active=true; }
        for (int lane=0;lane<8;++lane) {
            auto& out=extra?bank.lines[lane]:cuts[k][lane];
            out=Cut{};
            if(lane) {
                read(k,k);
                if(extra) { read(left,left); read(right,right); }
            }
            out.u=extra?read(0,right?3000:0):0;
            int history=read(0,extra?2:1), count=read(1,64);
            int load[18]{};
            std::vector<std::pair<int,int>> pairs;
            for (int j=1;j<=k;++j) for (int i=-history;i<j;++i) pairs.emplace_back(i,j);
            for (int t=0;t<count;++t) {
                int mult=read(1,270), w=read(17,129), size=read(1,(int)pairs.size());
                require((w-1)%16==0);
                out.c[(w-17)/16]+=mult;
                out.profit+=mult*w*size;
                bool seen[192]{};
                for (int q=0;q<size;++q) {
                    int id=read(0,(int)pairs.size()-1);
                    require(!seen[id]); seen[id]=true;
                    auto [i,j]=pairs[id];
                    if (i==-1) out.a+=mult;
                    if (i==-2) out.a2+=mult;
                    for (int b=std::max(0,i);b<j;++b) load[b]+=mult;
                }
            }
            for(int i=0;i<right;++i) load[i]-=out.u*(1+(i<left));
            out.v=*std::max_element(load,load+k);
            out.b=out.v-load[0];
            for(int i=1;i<k;++i) out.profit+=out.v-load[i];
            require(out.v>0 && out.v<=3000 && out.a<=3000 && out.a2<=3000 && out.profit<=10000000);
            auto pack=[&](int lo,int hi) {
                require(lo>=0 && lo<32768 && hi>=0 && hi<32768);
                return lo+(hi<<16);
            };
            // C_(17+16*j) is the sum of local weights plus 16*(j-i) per free bit in chunk i.
            for (int i=0;i<8;++i) {
                int weight=0, pop=0;
                for(int j=i;j<8;++j) {
                    weight+=out.c[j];
                    pop+=16*(j-i)*out.c[j];
                }
                require(weight<=270);
                data[i][lane]=pack(weight,pop);
            }
            data[8][lane]=pack(out.v,out.a);
            data[9][lane]=-out.profit+(out.b==0);
            data[10][lane]=out.b?769*out.b:1;
            data[11][lane]=out.b?((1<<scale_bits)+out.b-1)/out.b:769<<scale_bits;
            data[12][lane]=pack(out.u,out.a2);
            require((int64_t)data[10][lane]*data[11][lane] < INT32_MAX);
        }
        static_assert(sizeof(Bundle)==sizeof(data[0])*12);
        std::memcpy(extra?&bank.main:&bundles[k],data,sizeof(Bundle));
        if(extra) std::memcpy(&bank.middle,data[12],32);
    }
    std::string trailing;
    if(f>>trailing) { fprintf(stderr,"extra certificate data\n"); exit(2); }
}

static __forceinline bool post_allowed(int k,int next,int q) {
    return next>q && k>=7 && k<=14;
}

static __forceinline bool eval_prices(const V31HotContext* ctx,const Bundle& q,__m256i hg,int mark,
                                      int fb,int& lim,u64 d0,u64 d1) {
    const u32* pk=ctx->et_pack16;
    auto term=[&](int i,u64 m) {
        return _mm256_madd_epi16(q.chunk[i],_mm256_set1_epi32(pk[m&65535]));
    };
    const __m256i a=_mm256_add_epi32(term(0,d0>>48),term(1,d0>>32));
    const __m256i b=_mm256_add_epi32(term(2,d0>>16),term(3,d0));
    const __m256i c=_mm256_add_epi32(term(4,d1>>48),term(5,d1>>32));
    const __m256i d=_mm256_add_epi32(term(6,d1>>16),term(7,d1));
    const __m256i right=_mm256_add_epi32(_mm256_add_epi32(q.neg,hg),
        _mm256_add_epi32(_mm256_add_epi32(a,b),_mm256_add_epi32(c,d)));
    // Upward-rounded reciprocals only weaken a bound. b=0 gives a sign test.
    const __m256i z=_mm256_max_epi32(_mm256_setzero_si256(),_mm256_min_epi32(q.cap,right));
    const __m256i steps=_mm256_srli_epi32(_mm256_mullo_epi32(z,q.inv),scale_bits);
    const __m128i shortsteps=_mm_packus_epi32(_mm256_castsi256_si128(steps),_mm256_extracti128_si256(steps,1));
    const int maxstep=_mm_extract_epi16(_mm_minpos_epu16(shortsteps),0);
    lim=std::min(lim,mark+maxstep);
    return maxstep>=fb;
}

static __declspec(noinline) bool price_gate(const V31HotContext* ctx,int k,int h,int mark,int fb,
                                           int& lim,u64 d0,u64 d1,u64 l0,u64 l1) {
    const auto& q=bundles[k];
    int g=l0 ? fb64_not_all1(~l0) : 65+(int)_lzcnt_u64(l1);
    const __m256i hg=_mm256_madd_epi16(q.hg,_mm256_set1_epi32(h+(g<<16)));
    return eval_prices(ctx,q,hg,mark,fb,lim,d0,d1);
}

static __declspec(noinline) bool pivot_gate(const V31HotContext* ctx,int k,int h,int p,int q,int dep,int hm,
                                           int mark,int fb,int& lim,u64 d0,u64 d1,u64 l0,u64 l1) {
    if(k<5 || k>17 || dep<p-2 || (dep>=q && k>=7)) return true;
    const auto& bank=extras[k][std::max(0,p-dep)][std::max(0,q-dep)];
    if(!bank.active) return true;
    auto gap=[&]() { return l0 ? fb64_not_all1(~l0) : 65+(int)_lzcnt_u64(l1); };
    int g=gap();
    if(l0) l0^=1ULL<<(64-g);
    else if(l1) l1^=1ULL<<(128-g);
    int g2=gap();
    int B=dep>=q?0:h-1-(dep<p?mark:hm);
    if(B<0) return false;
    auto x=_mm256_madd_epi16(bank.main.hg,_mm256_set1_epi32(h+(g<<16)));
    auto y=_mm256_madd_epi16(bank.middle,_mm256_set1_epi32(B+(g2<<16)));
    return eval_prices(ctx,bank.main,_mm256_add_epi32(x,y),mark,fb,lim,d0,d1);
}
} // namespace ogr_v31_cpu
