// Gradient noise (Ken Perlin's method) along a line, for the gusts of the wind; noise() is written for this port. Every whole number has
// a slope; between two of them their lines blend smoothly.
#include "stdafx.h"
#pragma hdrstop

#include "perlin.h"

void CPerlinNoise1D::init()
{
	// the same numbers in the same order as in the original
	for (int i=0; i<SAMPLE_SIZE; i++)
	{
		p[i]	= i;
		g1[i]	= (float)((rand()%(2*SAMPLE_SIZE))-SAMPLE_SIZE)/SAMPLE_SIZE;
	}
	for (int i=SAMPLE_SIZE-1; i>0; i--)	std::swap(p[i],p[rand()%SAMPLE_SIZE]);
}

float CPerlinNoise1D::noise(float arg)
{
	if (!mReady){ 
		srand(mSeed);
		mReady = true;
		init();
	}
	const float	at		= arg + 4096;
	const int	left	= (int)at;
	const float	in		= at - left;
	const float	a		= in*g1[p[left&(SAMPLE_SIZE-1)]];
	const float	b		= (in-1.0f)*g1[p[(left+1)&(SAMPLE_SIZE-1)]];
	return				a + in*in*(3.0f-2.0f*in)*(b-a);
}

float CPerlinNoise1D::Get(float v)
{
	float result	= 0.0f;
	float amp		= mAmplitude;
	v				*=mFrequency;
	for(int i=0; i<mOctaves; i++){
		result		+= noise(v)*amp;
		v			*= 2.0f;
		amp			*= 0.5f;
	}
	return result;
}

float CPerlinNoise1D::GetContinious(float v)
{
	float t_v=v;
	if (mPrevContiniousTime!=0.0f)
	{
		v-=mPrevContiniousTime;
	}
	mPrevContiniousTime=t_v;
	float result	= 0.0f;
	float amp		= mAmplitude;
	v				*=mFrequency;
	for(int i=0; i<mOctaves; i++){
		float		octave_time=mTimes[i];
		mTimes[i]	=octave_time+v;
		result		+= noise(octave_time+v)*amp;
		v			*= 2.0f;
		amp			*= 0.5f;
	}
	return result;
}
