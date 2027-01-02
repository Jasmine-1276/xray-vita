#include "stdafx.h"
#pragma hdrstop

XRCORE_API BOOL			g_bEnableStatGather	= FALSE;

CStatTimer::CStatTimer()
{
	accum	= 0;
	result	= 0.f;
	count	= 0;
}

void	CStatTimer::FrameStart	()
{
	accum	= 0;
	count	= 0;
}
void	CStatTimer::FrameEnd	()
{
	float _time			= 1000.f*float(double(accum)/double(CPU::qpc_freq)	)	;
	if (_time > result)	result	=	_time		;
	else				result	=	0.99f*result + 0.01f*_time;
}

#ifdef XR_PORT
XRCORE_API pauseMngr		g_pauseMngr;

void pauseMngr::Pause(BOOL b)
{
	if(m_paused == b)return;
	for (u32 i=0; i<m_count; i++)	m_timers[i]->Pause(b);
	m_paused = b;
}

void pauseMngr::Register (CTimer_paused* t){
	R_ASSERT	(m_count<sizeof(m_timers)/sizeof(*m_timers));
	m_timers[m_count++] = t;
}

void pauseMngr::UnRegister (CTimer_paused* t){
	for (u32 i=0; i<m_count; i++)
		if (m_timers[i]==t)	{ m_timers[i] = m_timers[--m_count]; return; }
}
#else
XRCORE_API pauseMngr	g_pauseMngr;


pauseMngr::pauseMngr	():m_paused(FALSE)
{
	m_timers.reserve	(3);
}

void pauseMngr::Pause(BOOL b)
{
	if(m_paused == b)return;

	xr_vector<CTimer_paused*>::iterator it = m_timers.begin();
	for(;it!=m_timers.end();++it)
		(*it)->Pause(b);

	m_paused = b;
}

void pauseMngr::Register (CTimer_paused* t){
		m_timers.push_back(t);
}

void pauseMngr::UnRegister (CTimer_paused* t){
	xr_vector<CTimer_paused*>::iterator it = std::find(m_timers.begin(),m_timers.end(),t);
	if( it!=m_timers.end() )
		m_timers.erase(it);
}
#endif
