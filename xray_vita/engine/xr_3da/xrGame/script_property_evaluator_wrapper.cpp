////////////////////////////////////////////////////////////////////////////
//	Module 		: script_property_evaluator_wrapper.cpp
//	Created 	: 19.03.2004
//  Modified 	: 26.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Script property evaluator wrapper
////////////////////////////////////////////////////////////////////////////

#include "pch_script.h"
#include "script_property_evaluator_wrapper.h"
#include "script_game_object.h"
#include "ai_space.h"
#include "script_engine.h"
#include "profiler.h"

void CScriptPropertyEvaluatorWrapper::setup			(CScriptGameObject *object, CPropertyStorage *storage)
{
	luabind::call_member<void>	(this,"setup",object,storage);
}

void CScriptPropertyEvaluatorWrapper::setup_static	(CScriptPropertyEvaluator *evaluator, CScriptGameObject *object, CPropertyStorage *storage)
{
	evaluator->CScriptPropertyEvaluator::setup(object,storage);
}

bool CScriptPropertyEvaluatorWrapper::evaluate		()
{
	START_PROFILE("script/evaluator")
#ifdef XR_PORT
	const int	known = xr_fast_check==2 ? -1 : xr_answer();
	if (known>=0 && !xr_fast_check)	return (known!=0);
	if (known>=0)	{
		const bool	asked = luabind::call_member<bool>(this,"evaluate");
		xr_fast_asked[5]++;
		if (asked!=(known!=0))	{ if (xr_fast_wrong[5]++<50) Msg("! pose condition %d of %s: script %d, here %d",xr_kind,m_object->Name(),asked,known); }
		return	(asked);
	}
#endif
	try {
		return	(luabind::call_member<bool>(this,"evaluate"));
	}
#ifdef DEBUG
	catch(luabind::cast_failed &exception) {
#ifdef LOG_ACTION
		ai().script_engine().script_log (ScriptStorage::eLuaMessageTypeError,"SCRIPT RUNTIME ERROR : evaluator [%s] returns value with not a %s type!",m_evaluator_name,exception.info()->name());
#else
		ai().script_engine().script_log (ScriptStorage::eLuaMessageTypeError,"SCRIPT RUNTIME ERROR : evaluator returns value with not a %s type!",exception.info()->name());
#endif
	}
#endif
	catch(...) {
		ai().script_engine().script_log (ScriptStorage::eLuaMessageTypeError,"SCRIPT RUNTIME ERROR : evaluator returns value with not a bool type!");
	}
	return		(false);
	STOP_PROFILE
}

bool CScriptPropertyEvaluatorWrapper::evaluate_static	(CScriptPropertyEvaluator *evaluator)
{
	return		(evaluator->CScriptPropertyEvaluator::evaluate());
}
