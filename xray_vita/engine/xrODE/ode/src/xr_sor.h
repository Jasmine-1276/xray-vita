/* Vita port: the rounds of the quick solver (included by quickstep.cpp only).
 * The same row step as the original, with two changes:
 * 1. The rows of a round lie in memory in the order they are used, so the processor can read ahead.
 * 2. A pile of bodies is split. A body of the dead (parts held together by joints) is one cluster; rows within different
 *    clusters do not touch the same parts and are solved at the same time. Then come the contacts between clusters,
 *    in groups of pairs that share no cluster. The order within a part is still shuffled every fourth round.
 * The split and the order depend on the problem only, so the result is the same with any number of threads. */
#include "xr_pool.h"

struct xr_row { dReal J[12], iMJ[12]; dReal b, Ad, lo, hi; int b1, b2, findex, index; };	/* 4 cache lines of the Vita */
struct xr_part { int first, count; uint32_t seed; };
struct xr_phase { int first, count, rows; };
struct xr_sor {
  dRealMutablePtr J, iMJ, lambda, fc, b, Ad, lo, hi;
  int *jb, *findex, *order, *place, iteration;
  xr_row *rows; xr_part *parts; int part0;
};

static void xr_sor_part (void *arg, int n)
{
  const xr_sor &s = *(const xr_sor*) arg;
  xr_part &p = s.parts[s.part0+n];
  dRealMutablePtr const lambda = s.lambda, fc = s.fc;
  xr_row *r = s.rows+p.first, *const end = r+p.count;

  if ((s.iteration & 3) == 0) {
    int *o = s.order+p.first; uint32_t seed = p.seed;
    for (int i=1; i<p.count; i++) {
      seed ^= seed<<13; seed ^= seed>>17; seed ^= seed<<5;
      const int k = int((uint64_t(seed)*uint32_t(i+1))>>32), t = o[i]; o[i] = o[k]; o[k] = t;
    }
    p.seed = seed;
    for (int i=0; i<p.count; i++) {
      const int k = o[i]; xr_row &d = r[i];
      memcpy (d.J,s.J+12*k,12*sizeof(dReal)); memcpy (d.iMJ,s.iMJ+12*k,12*sizeof(dReal));
      d.b = s.b[k]; d.Ad = s.Ad[k]; d.lo = s.lo[k]; d.hi = s.hi[k];
      d.b1 = 6*s.jb[2*k]; d.b2 = 6*s.jb[2*k+1]; d.findex = s.findex[k]; d.index = k;
    }
  }

  for (; r<end; r++) {
    __builtin_prefetch (r+2); __builtin_prefetch (r[2].iMJ-4); __builtin_prefetch (r[2].iMJ+4); __builtin_prefetch (&r[2].b);
    dReal lo = r->lo, hi = r->hi;
    if (r->findex >= 0) { hi = dFabs (hi*lambda[r->findex]); lo = -hi; }	/* friction: depends on the pressure */
    dRealMutablePtr const f1 = fc+r->b1, f2 = fc+r->b2;
    const dReal old = lambda[r->index];
    xr_v4 a4 = xr_load4(f1), c4; xr_v2 a2 = xr_load2(f1+4), c2;
    xr_v4 s4 = xr_mul4(a4,xr_load4(r->J)); xr_v2 s2 = xr_mul2(a2,xr_load2(r->J+4));
    if (r->b2 >= 0) {
      c4 = xr_load4(f2); c2 = xr_load2(f2+4);
      s4 = xr_madd4(s4,c4,xr_load4(r->J+6)); s2 = xr_madd2(s2,c2,xr_load2(r->J+10));
    }
    dReal delta = r->b - old*r->Ad - xr_sum42(s4,s2);
    const dReal to = old+delta;
    if (to < lo) { delta = lo-old; lambda[r->index] = lo; }
    else if (to > hi) { delta = hi-old; lambda[r->index] = hi; }
    else lambda[r->index] = to;
    const xr_v4 d4 = xr_set4(delta); const xr_v2 d2 = xr_set2(delta);
    xr_store4(f1,xr_madd4(a4,d4,xr_load4(r->iMJ))); xr_store2(f1+4,xr_madd2(a2,d2,xr_load2(r->iMJ+4)));
    if (r->b2 >= 0) {
      xr_store4(f2,xr_madd4(c4,d4,xr_load4(r->iMJ+6))); xr_store2(f2+4,xr_madd2(c2,d2,xr_load2(r->iMJ+10)));
    }
  }
}

/* cluster: of each body, or 0 to not split. J, b, Ad are scaled already, hi is the limit before friction */
static void xr_sor_run (int m, int nb, dRealMutablePtr J, dRealMutablePtr iMJ, int *jb, dRealMutablePtr lambda, dRealMutablePtr fc,
			dRealMutablePtr b, dRealMutablePtr Ad, dRealMutablePtr lo, dRealMutablePtr hi, int *findex,
			const int *cluster, int iterations)
{
  int i,k,np = 0,nph = 0;
  int *order = (int*) alloca (m*sizeof(int));
  xr_part *parts = (xr_part*) alloca ((m+1)*sizeof(xr_part));
  xr_phase *phases = (xr_phase*) alloca (36*sizeof(xr_phase));

  int clusters = 0;
  if (cluster && m >= 200) for (i=0; i<nb; i++) if (cluster[i] >= clusters) clusters = cluster[i]+1;
  if (clusters < 2) {
    for (i=0; i<m; i++) order[i] = i;
    parts[0].first = 0; parts[0].count = m; np = 1;
    phases[0].first = 0; phases[0].count = 1; phases[0].rows = m; nph = 1;
  }
  else {
    /* the part of each row: its cluster, or the pair of clusters it connects */
    int *part = (int*) alloca (m*sizeof(int));
    int *size = (int*) alloca ((clusters+m)*sizeof(int));
    int *pa = (int*) alloca (m*sizeof(int)), *pb = (int*) alloca (m*sizeof(int)), *colour = (int*) alloca ((clusters+m)*sizeof(int));
    int pairs = 0;
    for (i=0; i<clusters; i++) { size[i] = 0; colour[i] = 0; }
    for (i=0; i<m; i++) {
      int c1 = cluster[jb[2*i]], c2 = jb[2*i+1] >= 0 ? cluster[jb[2*i+1]] : c1;
      if (c1 == c2) { part[i] = c1; size[c1]++; continue; }
      if (c1 > c2) { k = c1; c1 = c2; c2 = k; }
      for (k=pairs-1; k>=0; k--) if (pa[k]==c1 && pb[k]==c2) break;	/* rows of a pair mostly follow each other */
      if (k < 0) { k = pairs++; pa[k] = c1; pb[k] = c2; size[clusters+k] = 0; }
      part[i] = clusters+k; size[clusters+k]++;
    }
    /* pairs that share no cluster get the same colour. The last colour is for what is left, as one part */
    uint32_t *used = (uint32_t*) alloca (clusters*sizeof(uint32_t)); int colours = 0;
    memset (used,0,clusters*sizeof(uint32_t));
    for (k=0; k<pairs; k++) {
      const uint32_t u = used[pa[k]]|used[pb[k]];
      int c = ~u ? __builtin_ctz (~u) : 32;
      if (c < 32) { used[pa[k]] |= 1u<<c; used[pb[k]] |= 1u<<c; }
      colour[clusters+k] = c+1; if (c+2 > colours) colours = c+2;
    }
    if (colours < 1) colours = 1;
    int *at = (int*) alloca ((clusters+pairs)*sizeof(int)), next = 0;
    for (int c=0; c<colours; c++) {
      xr_phase &f = phases[nph]; f.first = np; f.rows = 0;
      /* large parts first: the last ones then fill up the time */
      for (;;) {
	int best = -1;
	for (k=0; k<clusters+pairs; k++) if (colour[k]==c && size[k]>0 && (best<0 || size[k]>size[best])) best = k;
	if (best < 0) break;
	if (c == 33 && np > f.first) { at[best] = next; parts[np-1].count += size[best]; }
	else { parts[np].first = at[best] = next; parts[np].count = size[best]; np++; }
	next += size[best]; f.rows += size[best]; colour[best] = -1;
      }
      f.count = np-f.first; if (f.count) nph++;
    }
    for (i=0; i<m; i++) order[at[part[i]]++] = i;
  }
  /* the shuffle starts from the problem itself: no state that threads would share */
  uint32_t seed = 2463534242u;
  for (i=0; i<m; i++) { uint32_t v; memcpy (&v,&b[i],4); seed = (seed^v)*16777619u; }
  for (k=0; k<np; k++) { seed = seed*1664525u+1013904223u; parts[k].seed = (seed^(seed>>15))|1u; }

  xr_sor s;
  s.J = J; s.iMJ = iMJ; s.lambda = lambda; s.fc = fc; s.b = b; s.Ad = Ad; s.lo = lo; s.hi = hi;
  s.jb = jb; s.findex = findex; s.order = order; s.place = 0; s.parts = parts;
  const bool large = m > 500;
  s.rows = (xr_row*) (large ? malloc ((m+2)*sizeof(xr_row)) : alloca ((m+2)*sizeof(xr_row)));
  for (s.iteration=0; s.iteration<iterations; s.iteration++) for (k=0; k<nph; k++) {
    s.part0 = phases[k].first;
    if (phases[k].rows >= 96) xr_pool_run (&xr_sor_part,&s,phases[k].count);
    else for (i=0; i<phases[k].count; i++) xr_sor_part (&s,i);
  }
  if (large) free (s.rows);
}

/* bodies connected by joints other than contacts form a cluster */
static void xr_clusters (dxBody * const *body, int nb, dxJoint *const *joint, int nj, int *cluster)
{
  int i,n = 0;
  for (i=0; i<nb; i++) cluster[i] = i;
  for (i=0; i<nj; i++) {
    if (joint[i]->vtable->typenum == dJointTypeContact || !joint[i]->node[0].body || !joint[i]->node[1].body) continue;
    int a = joint[i]->node[0].body->tag, b = joint[i]->node[1].body->tag;
    while (cluster[a] != a) a = cluster[a];
    while (cluster[b] != b) b = cluster[b];
    if (a < b) cluster[b] = a; else cluster[a] = b;		/* the root is the lowest number */
  }
  for (i=0; i<nb; i++) cluster[i] = cluster[i]==i ? n++ : cluster[cluster[i]];	/* roots come first: already renumbered */
}
