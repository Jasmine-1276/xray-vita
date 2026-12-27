#include "stdafx.h"
#pragma hdrstop

#include "noise.h"

// Gradient noise (Ken Perlin's method) in three dimensions, written for this port. Every corner of a grid of unit cubes has a direction;
// a point gets the smooth mean of what the eight corners around it say. The tables are filled as the original game fills them, so
// the particles move as they do there.
enum { CORNERS = 256 };

struct NoiseTables
{
	float	direction	[CORNERS][3];
	int		order		[CORNERS];

	NoiseTables()
	{
		srand			(1);
		for (int i=0; i<CORNERS; i++) {
			float		v[3], square;
			do {
				for (int k=0; k<3; k++)	v[k] = float((rand()%(2*CORNERS))-CORNERS)/CORNERS;
				square	= v[0]*v[0] + v[1]*v[1] + v[2]*v[2];
			} while (square>1.0);
			const float	length = _sqrt(square);
			for (int k=0; k<3; k++)		direction[i][k] = v[k]/length;
			order[i]	= i;
		}
		order[rand()%CORNERS]	= 0;	// the original's first swap is with an empty place behind the table
		for (int i=CORNERS-2; i>0; i-=2)	std::swap(order[i],order[rand()%CORNERS]);
	}
	const float*	at	(int x, int y, int z) const
	{
		return			direction[(order[(order[x&255]+y%CORNERS)&255]+z%CORNERS)&255];
	}
};

IC float	blend		(float t, float a, float b)	{ return a + t*(b-a); }

float	noise3(const Fvector& vec)
{
	static const NoiseTables	T;	// made once, also if two threads come first
	int			cell[3];
	float		in[3], smooth[3];
	for (int k=0; k<3; k++) {
		const float	t = vec[k] + 10000.f;
		const int	whole = iFloor(t);
		cell[k]		= whole&(CORNERS-1);
		in[k]		= t - whole;
		smooth[k]	= in[k]*in[k]*(3.f-2.f*in[k]);
	}
	float		plane[2];
	for (int z=0; z<2; z++) {
		float	line[2];
		for (int y=0; y<2; y++) {
			float	corner[2];
			for (int x=0; x<2; x++) {
				const float*	d = T.at(cell[0]+x,((cell[1]+y)&(CORNERS-1)),((cell[2]+z)&(CORNERS-1)));
				corner[x]	= (in[0]-x)*d[0] + (in[1]-y)*d[1] + (in[2]-z)*d[2];
			}
			line[y]	= blend(smooth[0],corner[0],corner[1]);
		}
		plane[z]	= blend(smooth[1],line[0],line[1]);
	}
	return		1.5f*blend(smooth[2],plane[0],plane[1]);
}

// Several layers, each finer and weaker than the one before
float	fractalsum3(const Fvector& v, float freq, int octaves)
{
	const float	first = freq;
	float		sum = 0.f;
	for (int i=0; i<octaves; i++, freq*=2.059f) {
		Fvector	at;
		at.set	(v[0]*freq,v[1]*freq,v[2]*freq);
		sum		+= noise3(at)/freq;
	}
	return		sum*first;
}
