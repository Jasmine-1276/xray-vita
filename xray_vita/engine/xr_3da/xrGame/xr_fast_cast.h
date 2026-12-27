// smart_cast for the port. dynamic_cast walks the class tree and compares names: microseconds on the Vita for a class
// like CAI_Stalker, and the game asks thousands of times a frame. The answer depends only on the object's table of
// virtual functions (one per class and base), so it is worked out once per table and remembered.
#pragma once
#include <type_traits>
#include <stdlib.h>

namespace xr_fast_cast {
struct node { const void* table; ptrdiff_t shift; bool is; node* next; };

template <typename T, typename P> __attribute__((noinline)) const node* learn(P* p, const void* table, node*& head) {
	const T		result	= dynamic_cast<T>(p);
	node*		n		= (node*)malloc(sizeof(node));
	n->table			= table;
	n->is				= result != 0;
	n->shift			= result ? (const volatile char*)result - (const volatile char*)p : 0;
	n->next				= __atomic_load_n(&head,__ATOMIC_ACQUIRE);	// two threads may both add it: harmless
	while (!__atomic_compare_exchange_n(&head,&n->next,n,false,__ATOMIC_RELEASE,__ATOMIC_ACQUIRE)) ;
	return				n;
}

struct to_base {}; struct lookup {}; struct plain {};

template <typename T, typename P> inline T cast(P* p, to_base)	{ return p; }
template <typename T, typename P> inline T cast(P* p, plain)	{ return dynamic_cast<T>(p); }
template <typename T, typename P> inline T cast(P* p, lookup)
{
	if (!p)				return 0;
	static node*		heads[8];
	const void*			table	= *(const void* const*)(const void*)p;
	node*&				head	= heads[(size_t(table)>>4 ^ size_t(table)>>7) & 7];
	const node*			n		= __atomic_load_n(&head,__ATOMIC_CONSUME);
	while (n && n->table != table)	n = n->next;
	if (!n)				n = learn<T,P>(p,table,head);
	return				n->is ? (T)((char*)(p) + n->shift) : 0;
}
}

template <typename T, typename P> inline typename std::enable_if<std::is_pointer<T>::value,T>::type smart_cast(P* p)
{
	typedef typename std::conditional<std::is_void<typename std::remove_pointer<T>::type>::value, xr_fast_cast::plain,
			typename std::conditional<std::is_convertible<P*,T>::value, xr_fast_cast::to_base, xr_fast_cast::lookup>::type>::type how;
	return				xr_fast_cast::cast<T,P>(p,how());
}
template <typename T, typename P> inline typename std::enable_if<std::is_reference<T>::value,T>::type smart_cast(P& p)
{
	return				dynamic_cast<T>(p);
}
