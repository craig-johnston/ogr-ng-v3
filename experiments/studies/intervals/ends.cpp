// Bounded diagnostic: enumerate two ends under the integral distance-assignment relaxation.
// No frozen table or outside lower bound is used.
#define NOMINMAX
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <algorithm>
#include <array>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <fstream>
#include <numeric>
#include <vector>

static void need(bool ok) { if(!ok) { puts("invalid"); exit(1); } }
struct Dual {
    int n,K,w[31][31]{},base=0;
    std::vector<std::pair<int,int>> cuts;
    void load(std::ifstream& in,int order) {
        in>>n>>K;
        need(in && n==order && K>=1 && K<=20000);
        int load[31]{};
        std::vector<int> s;
        for(int i=0;i<n;++i) for(int j=i+1;j<n;++j) {
            int& v=w[i][j]; in>>v;
            need(in && 0<=v && v<=K);
            for(int b=i;b<j;++b) load[b]+=v;
            s.push_back(v);
        }
        for(int b=0;b<n-1;++b) need(load[b]==K);
        std::sort(s.rbegin(),s.rend());
        s.push_back(0);
        for(int i=0;i+1<(int)s.size();++i) {
            base+=(i+1)*s[i];
            if(s[i]!=s[i+1]) cuts.push_back({i+1,s[i]-s[i+1]});
        }
    }
};

struct Tree {
    Dual d;
    int L=0,M=0,end=0;
    int x[31]{};
    bool seen[769]{};
    int debt[31][31][770]{};
    uint64_t trials[31]{},alive[31]{},work=0,limit=0;
    int minimum[31]{};
    int64_t assigned=0;
    int left_count=0,right_count=0;
    // Best price assignment ignoring geometry, but fixing all known pairs.
    bool consistent(int a,int b) const {
        int64_t lo=assigned;
        int left=M-b+1;
        int ord=1, sum=0, pos=0;
        for(auto [t,g]:d.cuts) {
            for(int i=pos+1;i<=t;i++) {
                int u=free_rank[i][0],v=free_rank[i][1];
                if((u<=a || u>=left) && (v<=a || v>=left)) continue;
                while(ord<=L && seen[ord]) ++ord;
                if(ord>L) return false;
                sum+=ord++;
            }
            lo+=g*sum;
            pos=t;
        }
        return lo<=int64_t(d.K)*L;
    }
    int free_rank[480][2]{};
    void init() {
        M=d.n-1;
        x[M]=L;
        seen[L]=true;
        need(d.w[0][M]==0);
        std::vector<std::array<int,3>> v;
        for(int i=0;i<M;++i) for(int j=i+1;j<=M;++j)
            v.push_back({d.w[i][j],i,j});
        std::sort(v.rbegin(),v.rend());
        for(int j=0;j<(int)v.size();++j) {
            auto [c,a,b]=v[j];
            free_rank[j+1][0]=a; free_rank[j+1][1]=b;
            for(int s=0;s<=L;++s) {
                int prev=0;
                for(auto [t,delta]:d.cuts) {
                    debt[a][b][s]+=delta*(j<t?std::max(0,s-t-1):std::max(0,t-s));
                    prev=t;
                }
            }
        }
        std::fill_n(minimum,31,1<<29);
    }
    void dfs(int depth,int available) {
        if(work>=limit || depth==end) return;
        const int a=(depth+1)/2,b=M-depth/2;
        bool side=(depth&1)==0;
        int idx=side?a+1:b-1;
        int seen_now[31];
        for(int s=depth==1?x[1]+1:1;s<=(x[b]-x[a])-(b-a-1);++s) {
            if(seen[s]) continue;
            int y=side?x[a]+s:x[b]-s, paid=0, ds=0;
            int64_t delta=0;
            x[idx]=y;
            bool ok=true;
            auto edge=[&](int i,int j) {
                int u=x[j]-x[i];
                if(seen[u]) {ok=false;return;}
                seen_now[ds++]=u;seen[u]=true;
                delta+=d.w[i][j]*u;
                paid+=debt[i][j][u];
            };
            for(int i=a;i>=0 && ok;--i) edge(i,idx);
            for(int j=b;j<=M && ok;++j) edge(idx,j);
            if(ok) {
                ++trials[depth+1]; ++work;
                minimum[depth+1]=std::min(minimum[depth+1],paid+d.K*L-d.base-available);
                assigned+=delta;
                if(paid<=available && consistent(a+side,M-b+1+!side)) {
                    ++alive[depth+1];
                    dfs(depth+1,available-paid);
                }
                assigned-=delta;
            }
            while(ds) seen[seen_now[--ds]]=false;
            if(work>=limit) break;
        }
    }
};
static Tree t;

int main(int argc,char** argv) {
    SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS);
    need(argc==5);
    int n=atoi(argv[1]);
    t.L=atoi(argv[2]);t.end=atoi(argv[3]);t.limit=std::strtoull(argv[4],nullptr,10);
    need((n==29||n==30)&&t.L>0&&t.L<=768&&t.end<n-1);
    std::ifstream f("dual.cert");
    Dual unused;
    if(n==30) unused.load(f,29);
    t.d.load(f,n);
    t.init();
    int budget=t.d.K*t.L-t.d.base;
    t.dfs(0,budget);
    printf("n=%d L=%d K=%d budget=%d checked=%llu %s\n",n,t.L,t.d.K,budget,t.work,t.work<t.limit?"finished":"capped");
    for(int i=1;i<=t.end;++i) printf("%2d %llu %llu minDebt=%d\n",i,t.trials[i],t.alive[i],t.minimum[i]);
}
