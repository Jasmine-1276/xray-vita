#pragma once

#define TEMPLATE_SPECIALIZATION template <\
	typename _Object\
>

#define CStateAbstract CState<_Object>

TEMPLATE_SPECIALIZATION
CStateAbstract::CState(_Object *obj, void *data) 
{
	reset		();

	this->object		= obj;
	_data		= data;
}

TEMPLATE_SPECIALIZATION
CStateAbstract::~CState() 
{
	free_mem();
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::reinit()
{
	if (this->current_substate != u32(-1)) get_state_current()->critical_finalize();

	for (STATE_MAP_IT it = substates.begin(); it != substates.end(); it++) 
		it->second->reinit();

	reset();
}


TEMPLATE_SPECIALIZATION
void CStateAbstract::initialize() 
{
	this->time_state_started	= Device.dwTimeGlobal;

	this->current_substate	= u32(-1); // means need reselect state
	this->prev_substate		= u32(-1);
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::execute() 
{ 
	// проверить внешние условия изменения состояния
	check_force_state();

	// если состояние не выбрано, перевыбрать
	if (this->current_substate == u32(-1)) {
		reselect_state();
		VERIFY(this->current_substate != u32(-1));
	}

	// выполнить текущее состояние
	CSState *state = get_state(this->current_substate);
	state->execute();

	// сохранить текущее состояние
	this->prev_substate = this->current_substate;

	// проверить на завершение текущего состояния
	if (state->check_completion()) {
		state->finalize();
		this->current_substate = u32(-1);
	} 
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::finalize()
{
	reset();
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::critical_finalize()
{
	if (this->current_substate != u32(-1)) get_state_current()->critical_finalize();
	reset();
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::reset() 
{
	this->current_substate	= u32(-1);
	this->prev_substate		= u32(-1);
	this->time_state_started	= 0;
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::select_state(u32 new_state_id) 
{
	if (this->current_substate == new_state_id) return;	
	CSState *state;

	// если предыдущее состояние активно, завершить его
	if (this->current_substate != u32(-1)) {
		state = get_state(this->current_substate);
		state->critical_finalize();
	}

	// установить новое состояние
	state = get_state(this->current_substate = new_state_id);
	
	// инициализировать новое состояние
	setup_substates();

	state->initialize();
}

TEMPLATE_SPECIALIZATION
CStateAbstract* CStateAbstract::get_state(u32 state_id)
{
	STATE_MAP_IT it = substates.find(state_id);
	VERIFY(it != substates.end());

	return it->second;
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::add_state(u32 state_id, CSState *s) 
{
	substates.insert(mk_pair(state_id, s));
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::free_mem()
{
	for (STATE_MAP_IT it = substates.begin(); it != substates.end(); it++) xr_delete(it->second);
}

TEMPLATE_SPECIALIZATION
void CStateAbstract::fill_data_with	(void *ptr_src, u32 size)
{
	VERIFY(ptr_src);
	VERIFY(_data);

	CopyMemory(_data, ptr_src, size);
}

TEMPLATE_SPECIALIZATION
CStateAbstract *CStateAbstract::get_state_current()
{
	if (substates.empty() || (this->current_substate == u32(-1))) return 0;
	
	STATE_MAP_IT it = substates.find(this->current_substate);
	VERIFY(it != substates.end());

	return it->second;
}
TEMPLATE_SPECIALIZATION
EMonsterState CStateAbstract::get_state_type()
{
	if (substates.empty() || (this->current_substate == u32(-1))) return eStateUnknown;
	
	EMonsterState state = get_state_current()->get_state_type();
	return ( (state == eStateUnknown) ? EMonsterState(this->current_substate) : state);
}

#undef TEMPLATE_SPECIALIZATION