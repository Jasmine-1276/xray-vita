#ifndef perlinH
#define perlinH

#define SAMPLE_SIZE 256

class ENGINE_API CPerlinNoiseCustom
{
protected:
	int		mSeed;
	bool	mReady;

	int		p					[SAMPLE_SIZE];
protected:
	int		mOctaves;
	float	mFrequency;
	float	mAmplitude;
	xr_vector<float> mTimes;
public:
			CPerlinNoiseCustom	(int seed):
								mOctaves(2),mFrequency(1),mAmplitude(1),mSeed(seed),mReady(false){}
	IC void	SetParams			(int oct, float freq, float amp)
	{
		mOctaves				= oct;
		mFrequency				= freq;
		mAmplitude				= amp;
	}
	IC void	SetOctaves			(int oct)	{mOctaves	= oct; mTimes.resize(mOctaves);}
	IC void	SetFrequency		(float freq){mFrequency	= freq;}
	IC void	SetAmplitude		(float amp)	{mAmplitude	= amp;}
};

class ENGINE_API CPerlinNoise1D: public CPerlinNoiseCustom
{
private:
	float	noise				(float arg);
	float	g1					[SAMPLE_SIZE];

	void	init				();
	float	mPrevContiniousTime;
public:
			CPerlinNoise1D		(int seed):CPerlinNoiseCustom(seed){mPrevContiniousTime=0.0f;}
	float	Get					(float x);
	float	GetContinious		(float v);
};

#endif

