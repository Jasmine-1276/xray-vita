////////////////////////////////////////////////////////////////////////////
//	Module 		: script_callback_ex_void.h
//	Created 	: 06.02.2004
//  Modified 	: 11.01.2005
//	Author		: Sergey Zhemeitsev and Dmitriy Iassenev
//	Description : Script callbacks with return value but specialized with void
////////////////////////////////////////////////////////////////////////////

#pragma once

template <>
class CScriptCallbackEx<void> : public CScriptCallbackEx_<void> {
public:
	// XR_PORT: variadic, in place of macros that only MSVC accepts. An object that is gone
	// means a function without one, as before.
	template <typename... args>
	IC return_type operator() (args... a) const
	{
		if (this->m_functor) {
			if (this->m_object.is_valid())
				(this->m_functor(this->m_object,a...));
			else
				(this->m_functor(a...));
		}
	}
};
