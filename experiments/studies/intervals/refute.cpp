// Integer, fixed-length two-ended search. Every cut is rederived from nonnegative
// weights, not from a solver status. A capped run is NOT a proof.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <array>
#include <chrono>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <string>
#include <vector>
#include "loss.h"
#ifdef PROOF_TESTS
#include "../../../src/cpu/ogr_v31_champion.h"
#include "../../../tools/ogr_verify/ref_engines.h"
#include <sstream>
#include "walks.inc"
#endif

using Matrix=std::array<std::array<int,30>,30>;
using i64=int64_t;
static void require(bool ok) { if(!ok) { puts("ERROR"); exit(2); } }
static int read(std::ifstream& f,int lo,int hi) {
    int v=0;f>>v; require(f && lo<=v && v<=hi); return v;
}
static bool open_edge(int t,int M,int i,int j) {
    int a=(t+1)/2,b=M-t/2;
    return j>a && i<b && (i>a || j<b);
}
struct Bound {
    int v;
    std::vector<std::pair<int,int>> jumps,boundary;
};
struct Frame {
    int m=0,need=0;
    std::vector<Bound> cuts;
    unsigned long long choices=0,legal=0,passed=0;
};
struct Search {
    int n,M,L,K,load[30]{};
    Matrix w{},lo{},hi{};
    std::vector<int> prices;
    i64 base=0,budget=0;
    int x[30]{},gap[30]{};
    unsigned char used[769]{};
    Frame frames[30];
    unsigned long long work=0,limit=0;
    bool stopped=false;
    int answers=0;
#ifdef PROOF_TESTS
    uint64_t digest=0;
    const std::vector<int>* witness=nullptr;
    int witnessSteps=0;
#endif
    void init(int order,int len) {
        n=order;L=len;M=n-1;
        require(n>=4 && n<=30 && L>=1 && L<=768);
        std::ifstream f(order<=28?"small.cert":"dual.cert");
        if(order<=28) for(int i=4;i<order;++i) {
            read(f,i,i);read(f,1,20000);
            for(int j=0;j<i*(i-1)/2;++j) read(f,0,20000);
        }
        if(order==30) {
            read(f,29,29);read(f,1,20000);
            for(int i=0;i<406;++i) read(f,0,20000);
        }
        read(f,n,n);K=read(f,1,20000);
        for(int i=0;i<M;++i) for(int j=i+1;j<=M;++j) {
            int c=w[i][j]=read(f,0,K);
            prices.push_back(c);
            for(int u=i;u<j;++u) load[u]+=c;
        }
        std::sort(prices.rbegin(),prices.rend());
        for(int u=0;u<M;++u) require(load[u]==K);
        for(int i=0;i<(int)prices.size();++i) base+=i64(i+1)*prices[i];
        budget=i64(K)*L-base;
        // The one-entry relaxed assignment cost depends only on the price, not the pair.
        std::vector<std::array<int,3>> ranges;
        for(int i=0;i<M;++i) for(int j=i+1;j<=M;++j) {
            int c=w[i][j];
            auto it=std::find_if(ranges.begin(),ranges.end(),[&](auto r){return r[0]==c;});
            if(it==ranges.end()) {
                auto a=prices;
                a.erase(std::find(a.begin(),a.end(),c));
                int low=L+1,high=0;
                for(int d=1;d<=L;++d) {
                    i64 total=i64(c)*d;
                    for(int z=0;z<(int)a.size();++z) total+=i64(a[z])*(z+1+(z+1>=d));
                    if(total<=i64(K)*L) {low=std::min(low,d); high=d;}
                }
                ranges.push_back({c,low,high});it=ranges.end()-1;
            }
            lo[i][j]=(*it)[1];hi[i][j]=(*it)[2];
        }
        used[L]=1;x[M]=L;
        for(int t=0;t<M-1;++t) {
            frames[t].need=frames[t].m=M-t;
            add(t,w);
        }
    }
    void add(int t,const Matrix& q) {
        auto& f=frames[t];
        const int a=(t+1)/2,b=M-t/2;
        int u[30]{};
        std::vector<int> c;
        for(int i=0;i<M;++i) for(int j=i+1;j<=M;++j) if(q[i][j] && open_edge(t,M,i,j)) {
            c.push_back(q[i][j]);
            for(int s=i;s<j;++s) u[s]+=q[i][j];
        }
        if(c.empty()) return;
        f.need=std::max(f.need,(int)c.size());
        Bound r;
        r.v=*std::max_element(u+a,u+b);
        for(int s=0;s<M;++s) if((s<a || s>=b) && u[s]!=r.v) r.boundary.emplace_back(s,r.v-u[s]);
        std::sort(c.rbegin(),c.rend()); c.push_back(0);
        for(int i=1;i<(int)c.size();++i) if(c[i-1]>c[i]) r.jumps.emplace_back(i,c[i-1]-c[i]);
        f.cuts.push_back(std::move(r));
    }
    void extras(int back) {
#ifdef PROOF_TESTS
        int target=n==30?630:585;
        std::ifstream f("extra-"+std::to_string(n)+"-"+std::to_string(target)+".cert");
        read(f,n,n);read(f,target,target);int count=read(f,0,10000);
#else
        std::ifstream f("extra-"+std::to_string(n)+"-"+std::to_string(L)+".cert");
        read(f,n,n);read(f,L,L);int count=read(f,0,10000);
#endif
        for(int r=0;r<count;++r) {
            int t=read(f,1,M-2),size=read(f,0,435);
            Matrix q{};
            for(int i=0;i<M;++i) for(int j=i+1;j<=M;++j) if(open_edge(t,M,i,j)) {
                q[i][j]=read(f,0,1000001);
                --size;
            }
            require(!size);
            for(int j=t;j<=t+back && j<M-1;++j) add(j,q);
        }
    }
    bool accepts(int t,int span,int& next) {
        const auto& f=frames[t];
        int sums[436],z=0,tot=0;
        sums[0]=0;
        for(int i=1;z<f.need && i<=L;++i) if(!used[i]) {
            sums[++z]=(tot+=i);
            if(z==f.m && tot>span) return false;
        }
        if(z<f.need) return false;
        next=span-sums[f.m-1];
        for(const auto& c:f.cuts) {
            i64 slack=i64(c.v)*L;
            for(auto [s,v]:c.boundary) slack-=i64(v)*gap[s];
            for(auto [j,v]:c.jumps) slack-=i64(v)*sums[j];
            if(slack<0) return false;
        }
        return true;
    }
    void solution() {
        ++answers;
#ifdef PROOF_TESTS
        int out[30],p=(n-2)/2;
        for(int i=0;i<n;++i) out[i]=x[p]+x[M-p]<L?x[i]:L-x[M-i];
        require(ogr29_spec::verify_canonical_golomb_marks(out,n,L));
        digest^=ogr29_spec::hash_ruler_marks(0,out,n);
#else
        printf("FOUND");for(int i=0;i<n;++i) printf(" %d",x[i]); puts("");
#endif
    }
    void visit(int t,int maxgap) {
        if(t==M-1) {
            solution();
            return;
        }
        const bool ltr=!(t&1);
        const int a=(t+1)/2,b=M-t/2,idx=ltr?a+1:b-1;
        int from=x[a]+1,to=x[b]-1;
        if(ltr) to=std::min(to,x[a]+maxgap);
        else from=std::max(from,x[b]-maxgap);
        if(t==1) to=std::min(to,L-x[1]-1);
        for(int i=0;i<=a;++i) {
            from=std::max(from,x[i]+lo[i][idx]);to=std::min(to,x[i]+hi[i][idx]);
        }
        for(int j=b;j<=M;++j) {
            from=std::max(from,x[j]-hi[idx][j]);to=std::min(to,x[j]-lo[idx][j]);
        }
        auto& f=frames[t+1];
        int now[30];
#ifdef PROOF_TESTS
        if(witness) {
            int y=(*witness)[idx];
            require(y>=from && y<=to);
            from=to=y;
            ++witnessSteps;
        }
#endif
        for(int y=from;y<=to;++y) {
            if(++work>limit) {stopped=true;return;}
            ++f.choices;
            int cnt=0;
            bool ok=true;
            for(int i=a;i>=0;--i) {
                int d=y-x[i];
                if(used[d]) {ok=false;break;}
                used[d]=1;now[cnt++]=d;
            }
            if(ok) for(int j=b;j<=M;++j) {
                int d=x[j]-y;
                if(used[d]) {ok=false;break;}
                used[d]=1;now[cnt++]=d;
            }
            if(ok) {
                ++f.legal;
                x[idx]=y;
                gap[ltr?a:b-1]=ltr?y-x[a]:x[b]-y;
                int cap=0;
                if(t+1==M-1 || accepts(t+1,x[b-!ltr]-x[a+ltr],cap)) {
                    ++f.passed;visit(t+1,cap);
                }
            }
            while(cnt) used[now[--cnt]]=0;
            if(stopped) return;
        }
    }
};
#ifdef PROOF_TESTS
int main() {
    require(SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS)!=0);
    auto spec=std::make_unique<CanonicalSpecTables>();
    ogr_cache::Cache c;
    std::string err;
    require(ogr_cache::load("../../../build/cache_i/ogr_v31_b16.tables",16,c,&err,2,1));
    ogr_cache::fill_spec(c,*spec);
    require(spec->verify_frozen_crcs());
    for(int n=4;n<=12;++n) {
        int T=PROVEN_OGR_LB[n-1];
        spec->build_order_pchoose(n,T,1);
        auto ref=solve_cpu_leafbatch(*spec,n,{},false,true);
        Search s;s.init(n,T);s.limit=15000000;
        if(s.budget>=0) s.visit(0,T);
        require(!s.stopped && ref.valid() && s.answers==ref.found && s.digest==ref.solution_digest);
        Search v;v.init(n,T);v.limit=1500000;
        SlotLoss().run(v);
        printf("complete %d T=%d solutions=%d digest=%016llx trials=%llu loss_states=%llu\n",
               n,T,s.answers,s.digest,s.work,v.work);
        if(v.stopped || v.answers!=ref.found || v.digest!=ref.solution_digest)
            printf("loss %s solutions=%d digest=%016llx\n",v.stopped?"capped":"mismatch",v.answers,v.digest);
        require(!v.stopped && v.answers==ref.found && v.digest==ref.solution_digest);
    }
    std::ifstream file("<dnetc-client-base>/ogr/novel_poc/data/optimal_rulers.txt");
    require(file.good());
    auto all=rulers;
    for(std::string line;std::getline(file,line);) if(!line.empty() && line[0]!='#') {
        std::istringstream in(line);
        std::vector<int> v;
        for(int a;in>>a;) v.push_back(a);
        all.push_back(v);
    }
    int mask=0,steps=0,tested=0;
    for(auto v:all) {
        int n=(int)v.size(),T=v.back();
        if(n<4) continue;
        if(v[1]>T-v[n-2]) {
            std::reverse(v.begin(),v.end()); for(int& x:v) x=T-x;
        }
        Search s;s.init(n,T);
        if(n>=29) s.extras(25);
        s.witness=&v;s.limit=100;
        if(s.budget>=0) s.visit(0,T);
        require(!s.stopped && s.answers==1 && s.witnessSteps==n-2);
        Search u;u.init(n,T);u.witness=&v;u.limit=100;
        SlotLoss().run(u);
        require(!u.stopped && u.answers==1 && u.digest==s.digest && u.witnessSteps==n-2);
        steps+=s.witnessSteps;mask|=1<<n;++tested;
    }
    require(mask==0x7ffffff0);
    printf("PASS orders 4..30 (orders 1..3 have no gate), fixtures=%d, endpoint extensions=%d\n",tested,steps);
}
#else
int main(int argc,char** argv) {
    require(SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS)!=0 && argc==5);
    auto start=std::chrono::steady_clock::now();
    Search s;
    s.init(atoi(argv[1]),atoi(argv[2]));
    s.limit=std::strtoull(argv[3],nullptr,10);
    int back=atoi(argv[4]);
    if(back>=0) s.extras(back);
    printf("n %d L %d K %d base %lld budget %lld extra %d\n",s.n,s.L,s.K,s.base,s.budget,back);
    if(back==-2) SlotLoss().run(s);
    else if(s.budget>=0) s.visit(0,s.L);
    printf(back==-2?"depth states pass branches\n":"t choices legal pass cuts\n");
    for(int i=1;i<s.M;++i) {
        const auto& f=s.frames[i];
        if(!f.choices) continue;
        if(back==-2) printf("%d %llu %llu %llu\n",i-1,f.choices,f.legal,f.passed);
        else printf("%d %llu %llu %llu %zu\n",i,f.choices,f.legal,f.passed,f.cuts.size());
    }
    printf("%s trials %llu rulers %d seconds %.5f\n",s.stopped?"CAPPED":"COMPLETE",s.work,s.answers,
        std::chrono::duration<double>(std::chrono::steady_clock::now()-start).count());
    return s.stopped?3:s.answers?1:0;
}
#endif
