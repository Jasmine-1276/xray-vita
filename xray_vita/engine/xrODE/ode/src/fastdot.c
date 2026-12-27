/* generated code, do not edit. */

#include "ode/matrix.h"


#ifdef XR_PORT
#include "xr_vec.h"
dReal dDot (const dReal *a, const dReal *b, int n)
{
  xr_v4 s = xr_set4(0), r = s;
  float sum;
  for (; n >= 8; n -= 8, a += 8, b += 8) { s = xr_madd4(s,xr_load4(a),xr_load4(b)); r = xr_madd4(r,xr_load4(a+4),xr_load4(b+4)); }
  if (n >= 4) { s = xr_madd4(s,xr_load4(a),xr_load4(b)); n -= 4; a += 4; b += 4; }
  sum = xr_sum4(xr_add4(s,r));
  for (; n > 0; n--) sum += (*a++) * (*b++);
  return sum;
}
#else
dReal dDot (const dReal *a, const dReal *b, int n)
{  
  dReal p0,q0,m0,p1,q1,m1,sum;
  sum = 0;
  n -= 2;
  while (n >= 0) {
    p0 = a[0]; q0 = b[0];
    m0 = p0 * q0;
    p1 = a[1]; q1 = b[1];
    m1 = p1 * q1;
    sum += m0;
    sum += m1;
    a += 2;
    b += 2;
    n -= 2;
  }
  n += 2;
  while (n > 0) {
    sum += (*a) * (*b);
    a++;
    b++;
    n--;
  }
  return sum;
}
#endif
