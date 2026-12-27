/* Vita port: a quicker way to the same answer as dSolveLCP (included by lcp.cpp only).
 * 1. Rows without limits (joints) are eliminated once, not carried through every solve.
 * 2. On the small rest, many rows reach or leave their limits in one round, not one at a time (projected Newton method).
 *    If it does not end, the caller uses the old method: A, b, lo, hi are not changed
 *   . */
#include "xr_vec.h"
#define XR_SWEEPS 2	/* 1 to 4 take the same time; more are slower */

/* y -= a[0]*x0 + a[1]*x1 + a[2]*x2 + a[3]*x3 */
static inline void xr_sub4rows (dReal *y, const dReal *x0, const dReal *x1, const dReal *x2, const dReal *x3, const dReal *a, int n)
{
  if (a[0]==0 && a[1]==0 && a[2]==0 && a[3]==0) return;
  const xr_v4 a0 = xr_set4(-a[0]), a1 = xr_set4(-a[1]), a2 = xr_set4(-a[2]), a3 = xr_set4(-a[3]);
  int i = 0;
  for (; i <= n-4; i += 4) {
    xr_v4 v = xr_load4(y+i);
    v = xr_madd4(v,a0,xr_load4(x0+i)); v = xr_madd4(v,a1,xr_load4(x1+i));
    v = xr_madd4(v,a2,xr_load4(x2+i)); v = xr_madd4(v,a3,xr_load4(x3+i));
    xr_store4(y+i,v);
  }
  for (; i < n; i++) y[i] -= a[0]*x0[i]+a[1]*x1[i]+a[2]*x2[i]+a[3]*x3[i];
}
static inline void xr_subrow (dReal *y, const dReal *x, dReal a, int n)
{
  if (a==0) return;
  const xr_v4 v = xr_set4(-a); int i = 0;
  for (; i <= n-4; i += 4) xr_store4(y+i,xr_madd4(xr_load4(y+i),v,xr_load4(x+i)));
  for (; i < n; i++) y[i] -= a*x[i];
}

/* Finds x within its limits where S*x-q is 0, or pushes against the limit x is at. That is the lowest point of
 * x'*S*x/2 - q'*x. Each round solves for all rows that are free to move, cuts the step off at the limits, and takes it only
 * if it leads down, so it cannot go round in circles. Rows at a limit become free only once the others are solved:
 * then some sweeps (which only lead down as well) choose the next free rows.
 * x: start, within the limits. The first m rows take part. */
static bool xr_box (int m, const dReal *S, int sk, const dReal *q, const dReal *lo, const dReal *hi,
		    dReal *x, dReal *g, dReal *F, dReal *d, dReal *s, dReal *t, int *C, dReal tol)
{
  int i,k,nc = 0;
  dReal *r = (dReal*) ALLOCA ((m+1)*sizeof(dReal)), *St = (dReal*) ALLOCA ((m+1)*sizeof(dReal));
  for (i=0; i<m; i++) r[i] = dRecip (S[i*sk+i]);
  bool solved = true;		/* the free rows of the last round are solved */
  bool known = false;		/* St is S times the last step */
  for (int round=0; round<60; round++) {
    if (solved) {
      bool right = true;			/* does every row at a limit push against it? */
      for (i=0,k=0; i<m; i++) {
	g[i] = dDot (S+i*sk,x,m) - q[i];
	if (k<nc && C[k]==i) k++;
	else if (lo[i]!=hi[i] && !(x[i] <= lo[i] && g[i] >= -tol) && !(x[i] >= hi[i] && g[i] <= tol)) right = false;
      }
      if (right) { for (k=0; k<nc; k++) g[C[k]] = 0; return true; }
      /* no: a few sweeps, row by row, find out cheaply which rows belong at a limit */
      for (int sweep=0; sweep<XR_SWEEPS; sweep++) for (i=0; i<m; i++) if (lo[i]!=hi[i]) {
	const dReal to = x[i]-(dDot (S+i*sk,x,m)-q[i])*r[i];
	x[i] = !(to > lo[i]) ? lo[i] : !(to < hi[i]) ? hi[i] : to;
      }
      known = false; nc = m;
      for (i=0; i<m; i++) C[i] = i;
    }
    int n = 0;					/* free: the rows that are not at a limit */
    for (k=0; k<nc; k++) { i = C[k]; if (x[i] > lo[i] && x[i] < hi[i]) C[n++] = i; }
    nc = n;
    if (known) for (k=0; k<nc; k++) g[C[k]] += St[C[k]];
    else for (k=0; k<nc; k++) g[C[k]] = dDot (S+C[k]*sk,x,m) - q[C[k]];
    for (;;) {
      if (!nc) break;
      __atomic_add_fetch (&xr_lcp[1],1,__ATOMIC_RELAXED);
      const int fk = dPAD(nc);
      for (i=0; i<nc; i++) {
	const dReal *a = S+C[i]*sk; dReal *f = F+i*fk;
	for (k=0; k<=i; k++) f[k] = a[C[k]];
	s[i] = -g[C[i]];
      }
      dFactorLDLT (F,d,nc,fk);
      dSolveLDLT (F,d,s,nc,fk);
      int n = 0;				/* rows at a limit that want to go beyond it are not free after all */
      for (k=0; k<nc; k++) { i = C[k]; if (!(x[i] <= lo[i] && s[k] <= 0) && !(x[i] >= hi[i] && s[k] >= 0)) C[n++] = i; }
      if (n==nc) break;
      nc = n;
    }
    solved = true;
    if (!nc) continue;
    dReal first = 1;				/* the part of the step up to the first limit */
    for (k=0; k<nc; k++) {
      i = C[k]; const dReal room = s[k] < 0 ? lo[i]-x[i] : hi[i]-x[i];
      if (dFabs(s[k])*first > dFabs(room)) first = room/s[k];
    }
    dReal part = 1;
    known = false;
    if (first < 1) {
      solved = false;
      dReal slope = 0;
      for (k=0; k<nc; k++) slope += g[C[k]]*s[k];
      while (part > first) {
	dSetZero (t,m);
	for (k=0; k<nc; k++) { i = C[k]; const dReal to = x[i]+part*s[k]; t[i] = (to < lo[i] ? lo[i] : to > hi[i] ? hi[i] : to)-x[i]; }
	dReal down = 0;
	for (k=0; k<nc; k++) { i = C[k]; St[i] = dDot (S+i*sk,t,m); down += t[i]*(g[i]+REAL(0.5)*St[i]); }
	if (down < 0) { known = true; break; }
	/* the lowest point of the parabola through what is known */
	dReal next = slope < 0 ? REAL(-0.5)*slope*part/(down-slope*part) : 0;
	if (next > REAL(0.5)) next = REAL(0.5); else if (!(next > REAL(0.1))) next = REAL(0.1);
	part *= next;
      }
      if (part < first) part = first;
    }
    for (k=0; k<nc; k++) {
      i = C[k]; const dReal to = x[i]+part*s[k], room = s[k] < 0 ? lo[i]-x[i] : hi[i]-x[i];
      x[i] = dFabs(part*s[k]) >= dFabs(room)*REAL(0.999999) ? (s[k] < 0 ? lo[i] : hi[i]) : to;
    }
  }
  return false;
}

static __attribute__((noinline)) bool xr_solve_lcp (int n, dReal *A, dReal *x, const dReal *b, dReal *w, int nub,
						     const dReal *lo0, const dReal *hi0, const int *findex)
{
  const int nskip = dPAD(n);
  int i,j,k,nu = 0,m1 = 0,m;
  int *U = (int*) ALLOCA (n*sizeof(int)), *R = (int*) ALLOCA (n*sizeof(int)), *where = (int*) ALLOCA (n*sizeof(int));
  /* three groups: no limits, own limits, limits that depend on another row (friction) */
  for (i=0; i<n; i++) {
    where[i] = -1;
    if (i<nub || ((!findex || findex[i]<0) && lo0[i]==-dInfinity && hi0[i]==dInfinity)) U[nu++] = i;
    else if (!findex || findex[i]<0) { where[i] = m1; R[m1++] = i; }
  }
  m = m1;
  if (findex) for (i=nub; i<n; i++) if (findex[i]>=0) {
    if (where[findex[i]]<0 || where[findex[i]]>=m1) return false;
    where[i] = m; R[m++] = i;
  }
  const int sk = dPAD(m), uk = dPAD(nu);
  dReal *S = (dReal*) ALLOCA ((m*sk+4)*sizeof(dReal)), *F = (dReal*) ALLOCA ((m*sk+4)*sizeof(dReal));
  dReal *L = (dReal*) ALLOCA ((nu*uk+4)*sizeof(dReal)), *Y = (dReal*) ALLOCA ((nu*sk+4)*sizeof(dReal));
  dReal *d = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *q = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *u = (dReal*) ALLOCA ((n+4)*sizeof(dReal));
  dReal *lo = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *hi = (dReal*) ALLOCA ((n+4)*sizeof(dReal));
  dReal *y = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *g = (dReal*) ALLOCA ((n+4)*sizeof(dReal));
  int *C = (int*) ALLOCA ((n+1)*sizeof(int));
# define XR_A(i,j) ((i)>(j) ? A[(i)*nskip+(j)] : A[(j)*nskip+(i)])

  for (i=0; i<m; i++) {
    for (j=0; j<=i; j++) S[i*sk+j] = XR_A(R[i],R[j]);
    q[i] = b[R[i]]; lo[i] = lo0[R[i]]; hi[i] = hi0[R[i]];
  }
  if (nu) {
    for (i=0; i<nu; i++) {
      for (j=0; j<=i; j++) L[i*uk+j] = A[U[i]*nskip+U[j]];
      u[i] = b[U[i]];
    }
    dFactorLDLT (L,d,nu,uk);
    dSolveL1 (L,u,nu,uk);
    /* Y = L \ A(U,R) */
    for (k=0; k<nu; k++) {
      dReal *yk = Y+k*sk; const dReal *l = L+k*uk; const int ik = U[k];
      for (j=0; j<m; j++) yk[j] = XR_A(ik,R[j]);
      for (j=0; j<=k-4; j += 4) xr_sub4rows (yk,Y+j*sk,Y+(j+1)*sk,Y+(j+2)*sk,Y+(j+3)*sk,l+j,m);
      for (; j<k; j++) xr_subrow (yk,Y+j*sk,l[j],m);
    }
    /* S -= Y'*D*Y, q -= Y'*D*u */
    for (k=0; k<=nu-4; k += 4) {
      const dReal *y0 = Y+k*sk,*y1 = y0+sk,*y2 = y1+sk,*y3 = y2+sk;
      for (i=0; i<m; i++) {
	const dReal a[4] = {y0[i]*d[k],y1[i]*d[k+1],y2[i]*d[k+2],y3[i]*d[k+3]};
	xr_sub4rows (S+i*sk,y0,y1,y2,y3,a,i+1);
	q[i] -= a[0]*u[k]+a[1]*u[k+1]+a[2]*u[k+2]+a[3]*u[k+3];
      }
    }
    for (; k<nu; k++) {
      const dReal *y0 = Y+k*sk;
      for (i=0; i<m; i++) { const dReal a = y0[i]*d[k]; xr_subrow (S+i*sk,y0,a,i+1); q[i] -= a*u[k]; }
    }
  }
  for (i=0; i<m; i++) for (j=0; j<i; j++) S[j*sk+i] = S[i*sk+j];
  dReal big = 0;
  for (i=0; i<m; i++) { const dReal a = dFabs(q[i]); if (a > big) big = a; }
  const dReal tol = big*REAL(1e-6);

  dSetZero (y,n+4);
  dReal *d2 = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *s = (dReal*) ALLOCA ((n+4)*sizeof(dReal)), *t = (dReal*) ALLOCA ((n+4)*sizeof(dReal));
  if (!xr_box (m1,S,sk,q,lo,hi,y,g,F,d2,s,t,C,tol)) return false;
  if (m > m1) {
    for (i=m1; i<m; i++) {
      const dReal f = y[where[findex[R[i]]]];
      hi[i] = f==0 ? 0 : dFabs(hi[i]*f); lo[i] = -hi[i];
    }
    if (!xr_box (m,S,sk,q,lo,hi,y,g,F,d2,s,t,C,tol)) return false;
  }
  /* back to the rows without limits: L'*xu = D*(u - Y*y) */
  for (k=0; k<nu; k++) u[k] = (u[k] - dDot (Y+k*sk,y,m))*d[k];
  if (nu) dSolveL1T (L,u,nu,uk);
  for (i=0; i<nu; i++) { x[U[i]] = u[i]; w[U[i]] = 0; }
  for (i=0; i<m; i++) { x[R[i]] = y[i]; w[R[i]] = g[i]; }
  for (i=0; i<n; i++) if (!(dFabs(x[i]) < dInfinity)) return false;
  return true;
# undef XR_A
}
