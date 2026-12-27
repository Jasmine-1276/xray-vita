////////////////////////////////////////////////////////////////////////////
//	Module 		: problem_solver.h
//	Created 	: 24.02.2004
//  Modified 	: 10.03.2004
//	Author		: Dmitriy Iassenev
//	Description : Problem solver
////////////////////////////////////////////////////////////////////////////

#pragma once

#include "associative_vector.h"
#include "object_type_traits.h"

#ifdef XR_PORT
extern int	xr_plan_keep;		// "g_plan_keep": 1 plans found before are used again, 2 as well as searched, and differences logged, 0 always searched
extern bool	xr_plan_weights;	// a script or a mod has weights of its own: they may change at any time, so always search
extern bool	xr_plan_own;		// set by the game's own weight of a script's action
extern u32	xr_plan_most;		// plans kept for each planner
extern u64	xr_plan_ticks[2];
extern u32	xr_plan_count[2][5];	// decisions, handling of weapons:	// used again, searched, searched for comparison, different
#endif

template <
	typename _operator_condition,
	typename _condition_state,
	typename _operator,
	typename _condition_evaluator,
	typename _operator_id_type,
	bool	 _reverse_search = false,
	typename _operator_ptr_t = _operator*,
	typename _condition_evaluator_ptr_t = _condition_evaluator*
>
class CProblemSolver {
public:
	enum {
		reverse_search = _reverse_search,
	};

public:
	typedef _operator_condition								COperatorCondition;
	typedef _operator										COperator;
	typedef _condition_state								CState;
	typedef _condition_evaluator							CConditionEvaluator;
	typedef _operator_ptr_t									_operator_ptr;
	typedef _condition_evaluator_ptr_t						_condition_evaluator_ptr;
	typedef typename _operator_condition::_condition_type	_condition_type;
	typedef typename _operator_condition::_value_type		_value_type;
	typedef typename _operator::_edge_value_type			_edge_value_type;
	typedef CState											_index_type;
	typedef _operator_id_type								_edge_type;

	struct SOperator {
		_operator_id_type	m_operator_id;
		_operator_ptr		m_operator;

		IC					SOperator(const _operator_id_type &operator_id, _operator_ptr _op) :
								m_operator_id(operator_id),
								m_operator(_op)
		{
		}

		bool				operator<(const _operator_id_type &operator_id) const
		{
			return			(m_operator_id < operator_id);
		}

		_operator_ptr		get_operator() const
		{
			return			(m_operator);
		}
	};
	typedef xr_vector<SOperator>											OPERATOR_VECTOR;
	typedef typename OPERATOR_VECTOR::const_iterator						const_iterator;
	typedef associative_vector<_condition_type,_condition_evaluator_ptr>	EVALUATORS;

protected:
	OPERATOR_VECTOR				m_operators;
	EVALUATORS					m_evaluators;
	xr_vector<_edge_type>		m_solution;
	CState						m_target_state;
	mutable CState				m_current_state;
	mutable CState				m_temp;
	mutable bool				m_applied;
	bool						m_actuality;
	bool						m_solution_changed;
	bool						m_failed;
#ifdef XR_PORT
	// What earlier searches asked, in their order, and found (xr_plan_keep, "g_plan_keep"). A search depends on nothing but the operators, the goal and
	// these answers: if the same questions get the same answers, the plan is the same. So is a failure, the longest search of all; it leaves the plan from before as it is.
	struct xr_plan				{ CState target; xr_vector<COperatorCondition> asked; xr_vector<_edge_type> solution; bool failed; };
	xr_vector<xr_plan*>			m_xr_plans;
	u32							m_xr_next;			// the one to go when a new one comes
	bool						m_xr_target_changed;
	mutable xr_vector<COperatorCondition>	m_xr_asked;	// by the search that runs now
	mutable u32					m_xr_told;			// so many of them it has been told
	IC		void						xr_forget				();
	IC		bool						xr_known				();
	IC		void						xr_search				();
#endif

private:
	// XR_PORT: the search direction chooses an overload
	IC		bool						is_goal_reached_impl	(const _index_type	&vertex_index, bool_tag<false>) const {return is_goal_reached_impl(vertex_index);}
	IC		bool						is_goal_reached_impl	(const _index_type	&vertex_index, bool_tag<true>) const {return is_goal_reached_impl(vertex_index,true);}

	IC		bool						is_goal_reached_impl	(const _index_type	&vertex_index) const;
	IC		bool						is_goal_reached_impl	(const _index_type	&vertex_index, bool) const;
	
	IC		_edge_value_type			estimate_edge_weight_impl(const _index_type	&vertex_index, bool_tag<false>) const {return estimate_edge_weight_impl(vertex_index);}
	IC		_edge_value_type			estimate_edge_weight_impl(const _index_type	&vertex_index, bool_tag<true>) const {return estimate_edge_weight_impl(vertex_index,true);}

	IC		_edge_value_type			estimate_edge_weight_impl(const _index_type	&vertex_index) const;
	IC		_edge_value_type			estimate_edge_weight_impl(const _index_type	&vertex_index, bool) const;

protected:
#ifdef DEBUG
	IC		void						validate_properties		(const CState &conditions) const;
#endif


public:
	// common interface
	IC									CProblemSolver			();
	virtual								~CProblemSolver			();
			void						init					();
	virtual void						setup					();
	IC		bool						actual					() const;

	// graph interface
	IC		_edge_value_type			get_edge_weight			(const _index_type	&vertex_index0,	const _index_type &vertex_index1,	const const_iterator	&i) const;
	IC		bool						is_accessible			(const _index_type	&vertex_index) const;
	IC		const _index_type			&value					(const _index_type	&vertex_index,	const_iterator		&i,				bool					reverse_search) const;
	IC		void						begin					(const _index_type	&vertex_index,	const_iterator		&b,				const_iterator			&e) const;
	IC		bool						is_goal_reached			(const _index_type	&vertex_index) const;
	IC		_edge_value_type			estimate_edge_weight	(const _index_type	&vertex_index) const;

	// operator interface
	IC		virtual void				add_operator			(const _edge_type	&operator_id,	_operator_ptr _op);
	IC		void						remove_operator			(const _edge_type	&operator_id);
	IC		_operator_ptr				get_operator			(const _operator_id_type &operator_id);
	IC		const OPERATOR_VECTOR		&operators				() const;

	// state interface
	IC		void						set_target_state		(const CState		&state);
	IC		const CState				&current_state			() const;
	IC		const CState				&target_state			() const;

	// evaluator interface
	IC		virtual void				add_evaluator			(const _condition_type &condition_id, _condition_evaluator_ptr evaluator);
	IC		void						remove_evaluator		(const _condition_type &condition_id);
	IC		_condition_evaluator_ptr	evaluator				(const _condition_type &condition_id) const;
	IC		const EVALUATORS			&evaluators				() const;
	IC		void						evaluate_condition		(typename xr_vector<COperatorCondition>::const_iterator &I, typename xr_vector<COperatorCondition>::const_iterator &E, const _condition_type &condition_id) const;

	// solver interface
	IC		void						solve					();
	IC		const xr_vector<_edge_type>	&solution				() const;
	virtual	void						clear					();
};

#ifndef AI_COMPILER
#	include "ai_space.h"
#endif

#include "graph_engine.h"
#include "object_broker.h"

#include "problem_solver_inline.h"