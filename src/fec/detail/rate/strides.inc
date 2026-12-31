// SPDX-License-Identifier: BSD-3-Clause
inline int burst_stride(const Plan &g){
    if(g.n==512&&g.k==384)return 5;
    if(g.n==1024&&g.k==768)return 5;
    if(g.n==2048&&g.k==1536)return 5;
    if(g.n==576&&g.k==480)return 7;
    if(g.n==1024&&g.k==853)return 3;
    if(g.n==2048&&g.k==1707)return 2;
    if(g.n==512&&g.k==448)return 3;
    if(g.n==1024&&g.k==896)return 3;
    if(g.n==2048&&g.k==1792)return 3;
    if(g.n==768&&g.k==512)return 3;
    if(g.n==768&&g.k==576)return 7;
    if(g.n==1280&&g.k==1024)return 3;
    if(g.n==1536&&g.k==1280)return 3;
    if(g.n==1001&&g.k==797)return 2;
    if(g.n==2048&&g.k==1366)return 3;
    return 1;
}
