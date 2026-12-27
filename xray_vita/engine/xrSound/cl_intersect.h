//---------------------------------------------------------------------------
#ifndef intersectH
#define intersectH

namespace CDB
{
	//----------------------------------------------------------------------
	// Name  : intersectRaySphere()
	// Input : rO - origin of ray in world space
	//         rV - _vector_ describing direction of ray in world space
	//         sO - Origin of sphere
	//         sR - radius of sphere
	// Notes : Normalized directional vectors expected
	// -----------------------------------------------------------------------
	IC bool IntersectRaySphere(const Fvector& rO, const Fvector& rV, const Fvector& sO, float sR)
	{
		Fvector Q;
		Q.sub(sO,rO);

		float c = Q.magnitude();
		float v = Q.dotproduct(rV);
		float d = sR*sR - (c*c - v*v);

		// If there was no intersection, return -1
		return (d > 0.0);
	}

	//-- Ray-Triangle : 2nd level of indirection --------------------------------
	IC bool TestRayTri(const Fvector& C, const Fvector& D, Fvector** p, float& u, float& v, float& range, bool bCull)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float det,inv_det;
		// find vectors for two edges sharing vert0
		edge1.sub(*p[1], *p[0]);
		edge2.sub(*p[2], *p[0]);
		// begin calculating determinant - also used to calculate U parameter
		pvec.crossproduct(D, edge2);
		// if determinant is near zero, ray lies in plane of triangle
		det = edge1.dotproduct(pvec);
		if (bCull){						// define TEST_CULL if culling is desired
			if (det < EPS)  return false;
			tvec.sub(C, *p[0]);							// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec);			// calculate U parameter and test bounds
			if (u < 0.0 || u > det) return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = D.dotproduct(qvec);			// calculate V parameter and test bounds
			if (v < 0.0 || u + v > det) return false;
			range = edge2.dotproduct(qvec);		// calculate t, scale parameters, ray intersects triangle
			inv_det = 1.0f / det;
			range *= inv_det;
			u *= inv_det;
			v *= inv_det;
		}else{											// the non-culling branch
			if (det > -EPS && det < EPS) return false;
			inv_det = 1.0f / det;
			tvec.sub(C, *p[0]);							// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec)*inv_det;	// calculate U parameter and test bounds
			if (u < 0.0f || u > 1.0f)    return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = D.dotproduct(qvec)*inv_det;	// calculate V parameter and test bounds
			if (v < 0.0f || u + v > 1.0f) return false;
			range = edge2.dotproduct(qvec)*inv_det;// calculate t, ray intersects triangle
		}
		return true;
	}
	//-- Ray-Triangle : 1st level of indirection --------------------------------
	IC bool TestRayTri(const Fvector& C, const Fvector& D, Fvector* p, float& u, float& v, float& range, bool bCull)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float det,inv_det;
		// find vectors for two edges sharing vert0
		edge1.sub(p[1], p[0]);
		edge2.sub(p[2], p[0]);
		// begin calculating determinant - also used to calculate U parameter
		pvec.crossproduct(D, edge2);
		// if determinant is near zero, ray lies in plane of triangle
		det = edge1.dotproduct(pvec);
		if (bCull){						// define TEST_CULL if culling is desired
			if (det < EPS)  return false;
			tvec.sub(C, p[0]);							// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec);			// calculate U parameter and test bounds
			if (u < 0.0f || u > det) return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = D.dotproduct(qvec);			// calculate V parameter and test bounds
			if (v < 0.0f || u + v > det) return false;
			range = edge2.dotproduct(qvec);		// calculate t, scale parameters, ray intersects triangle
			inv_det = 1.0f / det;
			range *= inv_det;
			u *= inv_det;
			v *= inv_det;
		}else{											// the non-culling branch
			if (det > -EPS && det < EPS) return false;
			inv_det = 1.0f / det;
			tvec.sub(C, p[0]);							// calculate distance from vert0 to ray origin
			u = tvec.dotproduct(pvec)*inv_det;	// calculate U parameter and test bounds
			if (u < 0.0f || u > 1.0f)    return false;
			qvec.crossproduct(tvec, edge1);				// prepare to test V parameter
			v = D.dotproduct(qvec)*inv_det;	// calculate V parameter and test bounds
			if (v < 0.0f || u + v > 1.0f) return false;
			range = edge2.dotproduct(qvec)*inv_det;// calculate t, ray intersects triangle
		}
		return true;
	}

	//-- Ray-Triangle(always return range) : 1st level of indirection --------------------------------
	IC bool TestRayTri2(const Fvector& C, const Fvector& D, Fvector* p, float& range)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float det,inv_det,u,v;

		// find vectors for two edges sharing vert0
		edge1.sub(p[1], p[0]);
		edge2.sub(p[2], p[0]);
		// begin calculating determinant - also used to calculate U parameter
		pvec.crossproduct(D, edge2);
		// if determinant is near zero, ray lies in plane of triangle
		det = edge1.dotproduct(pvec);

		if (_abs(det) < EPS_S)		{ range=-1; return false; }
		inv_det = 1.0f / det;
		tvec.sub(C, p[0]);					// calculate distance from vert0 to ray origin
		u = tvec.dotproduct(pvec)*inv_det;	// calculate U parameter and test bounds
		qvec.crossproduct(tvec, edge1);		// prepare to test V parameter
		range = edge2.dotproduct(qvec)*inv_det;// calculate t, ray intersects plane
		if (u < 0.0f || u > 1.0f)		return false;
		v = D.dotproduct(qvec)*inv_det;		// calculate V parameter and test bounds
		if (v < 0.0f || u + v > 1.0f) return false;
		return true;
	}
	IC bool TestRayTri2(const Fvector& C, const Fvector& D, Fvector** p, float& range)
	{
		Fvector edge1, edge2, tvec, pvec, qvec;
		float det,inv_det,u,v;

		// find vectors for two edges sharing vert0
		edge1.sub(*p[1], *p[0]);
		edge2.sub(*p[2], *p[0]);
		// begin calculating determinant - also used to calculate U parameter
		pvec.crossproduct(D, edge2);
		// if determinant is near zero, ray lies in plane of triangle
		det = edge1.dotproduct(pvec);

		if (_abs(det) < EPS_S)		{ range=-1; return false; }
		inv_det = 1.0f / det;
		tvec.sub(C, *p[0]);					// calculate distance from vert0 to ray origin
		u = tvec.dotproduct(pvec)*inv_det;	// calculate U parameter and test bounds
		qvec.crossproduct(tvec, edge1);		// prepare to test V parameter
		range = edge2.dotproduct(qvec)*inv_det;// calculate t, ray intersects plane
		if (u < 0.0f || u > 1.0f)		return false;
		v = D.dotproduct(qvec)*inv_det;		// calculate V parameter and test bounds
		if (v < 0.0f || u + v > 1.0f) return false;
		return true;
	}
	//---------------------------------------------------------------------------
	// The tests below are written for this port. Two convex bodies are apart if there is an axis on which their shadows do not touch
	// (separating axis theorem); for a box and a triangle or a ray it is enough to try the few axes made of their edges and faces.

	// "p" has the corners as seen from the middle of a box with the directions of A and the half sizes "half": is L such an axis?
	IC bool ApartOnAxis(const Fmatrix33& A, const Fvector& half, const Fvector p[3], const Fvector& L)
	{
		const float	box	= half.x*_abs(A.i.dotproduct(L)) + half.y*_abs(A.j.dotproduct(L)) + half.z*_abs(A.k.dotproduct(L));
		const float	a	= p[0].dotproduct(L), b = p[1].dotproduct(L), c = p[2].dotproduct(L);
		return			_min(a,_min(b,c))>box || _max(a,_max(b,c))<-box;
	}

	IC bool TestBBoxTri(const Fmatrix33& A, const Fvector& T, const Fvector& extA, Fvector* p, BOOL bCulling)
	{
		Fvector			at[3], edge[3], N, L;
		for (int k=0; k<3; k++)		at[k].sub(p[k],T);
		for (int k=0; k<3; k++)		edge[k].sub(at[(k+1)%3],at[k]);
		N.crossproduct				(edge[0],edge[1]);
		if (bCulling && A.k.dotproduct(N)>=0.f)		return false;
		if (ApartOnAxis(A,extA,at,N))				return false;
		const Fvector*	side[3]	= {&A.i,&A.j,&A.k};
		for (int s=0; s<3; s++) {
			if (ApartOnAxis(A,extA,at,*side[s]))	return false;
			for (int k=0; k<3; k++) {
				L.crossproduct		(*side[s],edge[k]);
				if (ApartOnAxis(A,extA,at,L))		return false;
			}
		}
		return			true;
	}
	//---------------------------------------------------------------------------
	// Square of the distance from the point P to the triangle with the corner "orig" and the edges e0, e1 from there
	IC float SqrDistancePointTri(const Fvector& P, const Fvector& orig, const Fvector& e0, const Fvector& e1)
	{
		Fvector			at, d;
		at.sub			(P,orig);
		// where P stands over the triangle's plane: at = u*e0 + v*e1 + something upright
		const float		a00 = e0.dotproduct(e0), a01 = e0.dotproduct(e1), a11 = e1.dotproduct(e1);
		const float		b0 = at.dotproduct(e0), b1 = at.dotproduct(e1);
		const float		det = a00*a11 - a01*a01;
		const float		u = a11*b0 - a01*b1, v = a00*b1 - a01*b0;
		if (det>0.f && u>=0.f && v>=0.f && u+v<=det) {
			d.mad		(at,e0,-u/det);
			d.mad		(e1,-v/det);
			return		d.square_magnitude();
		}
		// else one of the three edges is the nearest
		float			best = flt_max;
		Fvector			from[3], along[3];
		from[0].set		(0,0,0);	along[0].set(e0);
		from[1].set		(0,0,0);	along[1].set(e1);
		from[2].set		(e0);		along[2].sub(e1,e0);
		for (int k=0; k<3; k++) {
			d.sub		(at,from[k]);
			const float	length = along[k].square_magnitude();
			float		t = length>0.f ? d.dotproduct(along[k])/length : 0.f;
			clamp		(t,0.f,1.f);
			d.mad		(along[k],-t);
			best		= _min(best,d.square_magnitude());
		}
		return			best;
	}
	IC bool TestSphereTri(const Fvector& sphereOrigin, float sphereRadius, Fvector* p)
	{
		Fvector			e0, e1;
		e0.sub			(p[1],p[0]);
		e1.sub			(p[2],p[0]);
		return			SqrDistancePointTri(sphereOrigin,p[0],e0,e1) <= sphereRadius*sphereRadius;
	}
	IC bool TestSphereOBB(const Fsphere& S, const Fobb& B)
	{
		Fvector			at;
		at.sub			(S.P,B.m_translate);
		const float		out[3] = {	_abs(at.dotproduct(B.m_rotate.i))-B.m_halfsize.x,
									_abs(at.dotproduct(B.m_rotate.j))-B.m_halfsize.y,
									_abs(at.dotproduct(B.m_rotate.k))-B.m_halfsize.z };
		float			square = 0.f;
		for (int k=0; k<3; k++)		if (out[k]>0.f)	square += out[k]*out[k];
		return			square <= S.R*S.R;
	}
	IC bool TestRayOBB(const Fvector3& origin, const Fvector3& direction, const Fobb& B)
	{
		Fvector			from, D, O, half = B.m_halfsize;
		from.sub		(origin,B.m_translate);
		// both as the box sees them
		O.set			(from.dotproduct(B.m_rotate.i),from.dotproduct(B.m_rotate.j),from.dotproduct(B.m_rotate.k));
		D.set			(direction.dotproduct(B.m_rotate.i),direction.dotproduct(B.m_rotate.j),direction.dotproduct(B.m_rotate.k));
		for (int k=0; k<3; k++)
			if (_abs(O[k])>half[k] && O[k]*D[k]>=0.f)	return false;		// beside it and not coming nearer
		for (int k=0; k<3; k++) {
			const int	a = (k+1)%3, b = (k+2)%3;
			if (_abs(D[a]*O[b]-D[b]*O[a]) > half[a]*_abs(D[b])+half[b]*_abs(D[a]))	return false;
		}
		return			true;
	}
//----------------------------------------------------------------------------
};


#endif
