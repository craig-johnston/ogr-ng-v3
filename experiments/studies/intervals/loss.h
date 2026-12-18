#pragma once
// Optional proof search using just the root matrix. The additive losses, unlike
// one-edge assignment bounds, can be summed over all as-yet unplaced marks.
#include <algorithm>
#include <array>
#include <cstdint>
#include <vector>

class SlotLoss {
    using Z=long long;
    using Row=std::array<int,769>;
    int n=0,T=0;
    int placed[30]{};
    bool fixed[30]{};
    int weight[30][30]{},count[436]{};
    std::vector<int> prices;
    std::vector<Row> cost,domain;

    template<class Search>
    void step(Search& s,int depth,Z value) {
        if(depth==n) {
            s.solution();
            return;
        }
        if(++s.work>s.limit) { s.stopped=true;return; }
        auto& f=s.frames[depth-1];
        ++f.choices;
        int slots[769],size=0,stamp[769]{},sums[770]{},free[770]{},k=0;
        for(int y=1;y<T;++y) {
            if(s.used[y]) continue;
            sums[k+1]=sums[k]+y;free[++k]=y;
            bool ok=true;
            for(int r=0;r<depth;++r) {
                int d=std::abs(y-s.x[placed[r]]);
                if(s.used[d] || stamp[d]==y) {ok=false;break;}
                stamp[d]=y;
            }
            if(ok) slots[size++]=y;
        }
        if(size<n-depth) return;
        // Each price drop contributes a hinge halfway between two free values.
        // Sweep the breakpoints to get the common part H of the doubled loss
        // 2*w*d + H[d] - C[class(w)]. No floating-point quantities are needed.
        int rank=0,C[436]{},u=0,z=0,H[769]{};
        Z left=2*value;
        for(int r=0;r<int(prices.size());++r) {
            rank+=count[r];
            if(rank>k) return;
            int delta=prices[r]-(r+1<int(prices.size())?prices[r+1]:0);
            if(!delta) continue;
            left-=2*Z(delta)*sums[rank];
            int hinge=free[rank]+(rank<k?free[rank+1]:T);
            C[r]=delta*hinge;
            for(int j=u+1;2*j<hinge;++j) {
                H[j]=z-2*prices[r]*j;
                u=j;
            }
            z-=C[r];
        }
        if(left<0) return;
        for(int r=int(prices.size())-2;r>=0;--r) C[r]+=C[r+1];
        for(int j=1;j<=u;++j) H[j]-=z;
        int fixed_cost[769]{};
        for(int u=0;u<size;++u) for(int r=0;r<depth;++r)
            fixed_cost[u]+=H[std::abs(slots[u]-s.x[placed[r]])];
        int begin[30]{},end[30]{},cheapest[30]{};
        Z remaining=left;
        for(int i=1;i<n-1;++i) if(!fixed[i]) {
            int a=i-1,b=i+1;
            while(!fixed[a]) --a;
            while(!fixed[b]) ++b;
            if(k<std::max(i-a,b-i)) return;
            int lo=s.x[a]+sums[i-a],hi=s.x[b]-sums[b-i];
            if(i==1 && fixed[n-2]) hi=std::min(hi,T-s.x[n-2]-1);
            if(i==n-2 && fixed[1]) hi=std::min(hi,T-s.x[1]-1);
            int slope=0,offset=0;
            for(int r=0;r<depth;++r) {
                int j=placed[r];
                int c=weight[i][j];
                int d=(j<i?2:-2)*prices[c];
                slope+=d;
                offset-=d*s.x[j]+C[c];
                if(j<i) {
                    lo=std::max(lo,s.x[j]+s.lo[j][i]);
                    hi=std::min(hi,s.x[j]+s.hi[j][i]);
                } else {
                    lo=std::max(lo,s.x[j]-s.hi[i][j]);
                    hi=std::min(hi,s.x[j]-s.lo[i][j]);
                }
            }
            begin[i]=int(std::lower_bound(slots,slots+size,lo)-slots);
            end[i]=int(std::upper_bound(slots,slots+size,hi)-slots);
            cheapest[i]=int(left)+1;
            for(int u=begin[i];u<end[i];++u) {
                int bill=fixed_cost[u]+slope*slots[u]+offset;
                if(bill<0) std::abort();
                cost[i][u]=bill;
                cheapest[i]=std::min(cheapest[i],bill);
            }
            remaining-=cheapest[i];
            if(remaining<0) return;
        }
        int active[30],num=0,len[30]{};
        for(int i=1;i<n-1;++i) if(!fixed[i]) {
            active[num++]=i;
            for(int u=begin[i];u<end[i];++u) if(cost[i][u]<=remaining+cheapest[i])
                domain[i][len[i]++]=u;
        }
        ++f.legal;
        if(depth>=8) {
            // Necessary star support: if i is fixed to y, every other unplaced
            // mark j needs a partner that can coexist with y. Charge the ij
            // edge and j's fixed neighbours once, ignoring all j--j' edges.
            bool sums_used[1537]{},taken[769]{};
            for(int r=0;r<depth;++r) {
                taken[s.x[placed[r]]]=true;
                for(int q=0;q<=r;++q) sums_used[s.x[placed[r]]+s.x[placed[q]]]=true;
            }
            for(int pass=0;pass<2;++pass) {
                std::sort(active,active+num,[&](int i,int j){return len[i]!=len[j]?len[i]<len[j]:i<j;});
                bool changed=false;
                for(int a=0;a<num;++a) {
                    int i=active[a],now=0;
                    for(int e=0;e<len[i];++e) {
                        int v=domain[i][e],y=slots[v];
                        int room=int(remaining)+cheapest[i]-cost[i][v];
                        for(int b=0;b<num && room>=0;++b) {
                            int j=active[b];
                            if(j==i) continue;
                            int h=weight[i][j],p=std::min(i,j),q=std::max(i,j);
                            int best=room+1;
                            for(int e2=0;e2<len[j];++e2) {
                                int v2=domain[j][e2],z=slots[v2],d=j>i?z-y:y-z;
                                if(d<s.lo[p][q] || d>s.hi[p][q] || s.used[d]) continue;
                                int bill=cost[j][v2]-cheapest[j]+2*prices[h]*d+H[d]-C[h];
                                if(bill>=best || sums_used[y+z] ||
                                   (y>=d && taken[y-d]) || (y+d<=T && taken[y+d]) ||
                                   (z>=d && taken[z-d]) || (z+d<=T && taken[z+d])) continue;
                                best=bill;
                                if(!best) break;
                            }
                            room-=best;
                        }
                        if(room>=0) domain[i][now++]=v;
                    }
                    if(!now) return;
                    changed|=now<len[i];len[i]=now;
                }
                if(!changed) break;
            }
        }
        int idx=*std::min_element(active,active+num,[&](int i,int j){return len[i]!=len[j]?len[i]<len[j]:i<j;});
        ++f.passed;
        // The child overwrites the scratch domains, so keep this one by value.
        std::vector<int> picks;
        for(int i=0;i<len[idx];++i) {
            int u=domain[idx][i];
            picks.push_back(slots[u]);
        }
        placed[depth]=idx;
        fixed[idx]=true;
        for(int r=0;r<depth;++r) --count[weight[idx][placed[r]]];
        for(int y:picks) {
#ifdef PROOF_TESTS
            if(s.witness && (*s.witness)[idx]!=y) continue;
            if(s.witness) ++s.witnessSteps;
#endif
            s.x[idx]=y;
            Z paid=0;
            for(int r=0;r<depth;++r) {
                int j=placed[r],d=std::abs(y-s.x[j]);
                s.used[d]=1;
                paid+=prices[weight[idx][j]]*d;
            }
            step(s,depth+1,value-paid);
            for(int r=0;r<depth;++r) s.used[std::abs(y-s.x[placed[r]])]=0;
            if(s.stopped) break;
        }
        for(int r=0;r<depth;++r) ++count[weight[idx][placed[r]]];
        fixed[idx]=false;
    }
public:
    template<class Search>
    void run(Search& s) {
        n=s.n;T=s.L;
        prices=s.prices;
        prices.erase(std::unique(prices.begin(),prices.end()),prices.end());
        cost.resize(n);domain.resize(n);
        for(int i=0;i<n;++i) for(int j=i+1;j<n;++j) {
            int c=int(std::find(prices.begin(),prices.end(),s.w[i][j])-prices.begin());
            weight[i][j]=weight[j][i]=c;
            if(i!=0 || j!=n-1) ++count[c];
        }
        placed[0]=0;placed[1]=n-1;
        fixed[0]=fixed[n-1]=true;
        if(s.budget>=0) step(s,2,Z(s.K-s.w[0][n-1])*T);
    }
};
