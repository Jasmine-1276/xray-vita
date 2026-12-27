////////////////////////////////////////////////////////////////////////////
//	Module 		: script_callback_ex_non_void.h
//	Created 	: 06.02.2004
//  Modified 	: 11.01.2005
//	Author		: Sergey Zhemeitsev and Dmitriy Iassenev
//	Description : Script callbacks with return value
////////////////////////////////////////////////////////////////////////////

#pragma once

template <typename _return_type>
class CScriptCallbackEx : public CScriptCallbackEx_<_return_type> {
public:
	typedef _return_type	return_type;

	// XR_PORT: variadic, in place of macros that only MSVC accepts. An object that is gone
	// means a function without one, as before.
	template <typename... args>
	IC return_type operator() (args... a) const
	{
		if (this->m_functor) {
			if (this->m_object.is_valid())
				return return_type	(this->m_functor(this->m_object,a...));
			else
				return return_type	(this->m_functor(a...));
		}
		return return_type	(0);
	}
};
