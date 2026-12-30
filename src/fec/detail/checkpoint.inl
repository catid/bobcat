namespace zt_impl {
// Let C(d,n) be the number of forward rows required to recover an
// interval with d checkpoint slots. C(1,n) = n(n-1)/2. For d>1 minimize
// C(d,i)+i+C(d-1,n-i). The smallest minimizing split is nondecreasing.
// The successive cost differences reach r through length checkpoint_choose(d+r,d).
// Compute the minimizing split from that binomial boundary, without
// a length-indexed table. Here 1 <= d <= 8 and n <= 914.
constexpr int checkpoint_choose(int a,int b) noexcept {
    int u=1;
    for(int i=1;i<=b;++i)u=u*(a-i+1)/i;
    return u;
}
constexpr int checkpoint_split(int d,int n) noexcept {
    int r=1;
    while(checkpoint_choose(d+r,d)<n)++r;
    return mx(1,mx(checkpoint_choose(d+r-2,d),n-checkpoint_choose(d+r-1,d-1)));
}

} // namespace zt_impl
