// Standalone verifier: no OGR headers, cached tables, optimization library, or
// trust in a tree trace. Use the two nonnegative integer price files as hints.
#ifdef _WIN32
#define WIN32_LEAN_AND_MEAN
#define NOMINMAX
#include <windows.h>
#endif
#include <algorithm>
#include <array>
#include <bitset>
#include <chrono>
#include <cstdlib>
#include <fstream>
#include <iostream>
#include <string>
#include <vector>
using namespace std;
using Z=long long;
using Pair=pair<int,int>;
using Set=bitset<769>;

void insist(bool yes) {
    if (!yes) { cerr << "NOT VERIFIED\n"; exit(1); }
}
int number(ifstream& in,int least,int most) {
    Z z;
    insist(bool(in>>z) && least<=z && z<=most);
    return int(z);
}

// Each price list is a family of nested subsets; coeff[r] counts copies
// of a subset of size r. lhs is computed on known positions, not on gaps.
struct Test {
    int through;
    vector<Pair> left,right,coeff;
};
struct Book {
    int size=0;
    vector<Test> tests;
};
struct Ticket { int i,j,w; };
struct Verifier {
    int n,last,T;
    int place[30]{};
    Pair range[30][30];
    Book rules[30];
    Z trials[30]{},survive[30]{},good[30]{};
    vector<Ticket> root;
    // Bounds on single entries. For each prefix of the sorted price vector,
    // either this entry has to be in that prefix, or the prefix must avoid it.
    void global() {
        vector<int> cost;
        int K=0;
        for(auto e:root) {
            cost.push_back(e.w);
            if(!e.i) K+=e.w;
        }
        for(int u=1;u<=last;++u) {
            int z=0;
            for(auto e:root) z+=e.w*((e.j==u)-(e.i==u));
            insist(z==(u==last?K:0));
        }
        sort(cost.rbegin(),cost.rend());cost.push_back(0);
        vector<Pair> layers;
        Z minimum=0;
        for(int r=1;r<int(cost.size());++r) if(cost[r-1]>cost[r]) {
            int c=cost[r-1]-cost[r];
            layers.emplace_back(r,c);
            minimum+=Z(r)*(r+1)/2*c;
        }
        insist(K>0 && Z(K)*(T-1)<minimum && minimum<=Z(K)*T);
        Z s=Z(K)*T-minimum;
        cout << "K="<<K<<" base="<<minimum<<" slack="<<s<<'\n';
        for(auto e:root) {
            int l=T+1,h=0;
            for(int d=1;d<=T;++d) {
                Z charge=0;
                for(auto [r,c]:layers) charge+=Z(c)*(e.w>cost[r]?max(0,d-r):max(0,r+1-d));
                if(charge<=s) {l=min(l,d); h=d;}
            }
            range[e.i][e.j]={l,h};
        }
    }
    // At depth t, a..b is the bridge between the two innermost known marks.
    // The variable part of every open pair is an interval in this bridge.
    void add(int t,const vector<Ticket>& list) {
        int a=(t+1)/2,b=last-t/2;
        vector<int> sorted;
        int past[30]{},starts[30]{},ends[30]{};
        for(auto [i,j,c]:list) {
            if(!c || !((a<i && i<b) || (a<j && j<b))) continue;
            sorted.push_back(c);
            if(i<a) past[i]+=c;
            if(j>b) past[j]+=c;
            starts[max(i,a)]+=c; ends[min(j,b)]+=c;
        }
        if(sorted.empty()) return;
        Test test{};
        int active=0;
        for(int i=a;i<b;++i) {
            active+=starts[i]-ends[i];
            test.through=max(test.through,active);
        }
        for(int i=0;i<a;++i) if(past[i]) test.left.emplace_back(i,past[i]);
        for(int j=b+1;j<=last;++j) if(past[j]) test.right.emplace_back(j,past[j]);
        sort(sorted.rbegin(),sorted.rend());
        rules[t].size=max(rules[t].size,(int)sorted.size());
        sorted.push_back(0);
        for(int i=1;i<(int)sorted.size();++i) if(sorted[i]!=sorted[i-1])
            test.coeff.emplace_back(i,sorted[i-1]-sorted[i]);
        rules[t].tests.push_back(std::move(test));
    }
    void read(int order) {
        n=order;last=n-1;
        insist(order==30 || order==29);
        T=n==30?630:585;
        ifstream main("dual.cert");
        for(int z=29;z<=n;++z) {
            number(main,z,z);number(main,1,20000);
            for(int i=0;i<z;++i) for(int j=i+1;j<z;++j) {
                int w=number(main,0,20000);
                if(z==n) root.push_back({i,j,w});
            }
        }
        global();
        for(int t=1;t<n-2;++t) add(t,root);
        ifstream hint("extra-"+to_string(n)+"-"+to_string(T)+".cert");
        number(hint,n,n);number(hint,T,T);
        int z=number(hint,0,200);
        for(int h=0;h<z;++h) {
            int t=number(hint,1,n-3), m=number(hint,0,435);
            int a=(t+1)/2,b=last-t/2;
            vector<Ticket> prices;
            for(int i=0;i<n;++i) for(int j=i+1;j<n;++j)
                if((i>a && i<b) || (j>a && j<b)) prices.push_back({i,j,number(hint,0,1000001)});
            insist((int)prices.size()==m);
            for(int d=t;d<n-2;++d) add(d,prices);
        }
        cout << "order="<<n<<" exact length="<<T<<" extra matrices="<<z<<'\n';
    }
    // A value is allowed to be missing from D even if its future use would
    // contradict the geometry. This only weakens the lower bound.
    int limit(int a,int b,const Set& D) const {
        const Book& bank=rules[a+last-b];
        int m=b-a,h=place[b]-place[a];
        int l=0,s=0,partial[436]{};
        for(int d=1;l<max(m,bank.size) && d<=T;++d) if(!D[d]) {
            s+=d;partial[++l]=s;
        }
        if(l<m || l<bank.size || partial[m]>h) return 0;
        for(const Test& t:bank.tests) {
            Z upper=Z(t.through)*h,lower=0;
            for(auto [i,c]:t.left) upper+=Z(c)*(place[a]-place[i]);
            for(auto [j,c]:t.right) upper+=Z(c)*(place[j]-place[b]);
            for(auto [r,c]:t.coeff) lower+=Z(c)*partial[r];
            if(upper<lower) return 0;
        }
        return h-partial[m-1];
    }
    void search(int a,int b,const Set& D,int gap) {
        // The next mark is placed in descending coordinate order. D is never
        // edited in place; all differences, including those > T/2, are used.
        bool left=a==last-b;
        int j=left?a+1:b-1, t=a+last-b+1;
        int l=place[a]+1,h=place[b]-1;
        if(left) h=min(h,place[a]+gap);
        else l=max(l,place[b]-gap);
        for(int i=0;i<=a;++i) {
            l=max(l,place[i]+range[i][j].first);h=min(h,place[i]+range[i][j].second);
        }
        for(int i=b;i<n;++i) {
            l=max(l,place[i]-range[j][i].second);h=min(h,place[i]-range[j][i].first);
        }
        for(int y=h;y>=l;--y) {
            if(t==2 && T-y<=place[1]) continue;
            ++trials[t];
            Set child=D;
            bool ok=true;
            for(int i=0;ok && i<=a;++i) {
                int d=y-place[i]; ok=!child[d];child.set(d);
            }
            for(int i=last;ok && i>=b;--i) {
                int d=place[i]-y; ok=!child[d];child.set(d);
            }
            if(!ok) continue;
            ++good[t];
            place[j]=y;
            // A complete valid ruler refutes the certificate, before any price check.
            insist(t<n-2);
            int x=left?j:a,z=left?b:j;
            int g=limit(x,z,child);
            if(g) {++survive[t];search(x,z,child,g);}
        }
    }
    void check() {
        Set used;used.set(T);place[last]=T;
        search(0,last,used,T);
        Z count=0;
        for(int t=1;t<n-1;++t) if(trials[t]) {
            count+=trials[t];
            cout<<t<<" "<<trials[t]<<" "<<good[t]<<" "<<survive[t]<<'\n';
        }
        cout<<"VERIFIED G("<<n<<") >= "<<T+1<<"; candidates "<<count<<'\n';
    }
};
int main(int argc,char** argv) {
#ifdef _WIN32
    insist(SetPriorityClass(GetCurrentProcess(),BELOW_NORMAL_PRIORITY_CLASS)!=0);
#endif
    insist(argc==2);
    auto start=chrono::steady_clock::now();
    Verifier v;v.read(atoi(argv[1]));v.check();
    cout<<"seconds "<<chrono::duration<double>(chrono::steady_clock::now()-start).count()<<'\n';
}
