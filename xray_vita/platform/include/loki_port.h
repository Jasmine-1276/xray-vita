// The part of Loki the game uses, as standard C++. The bundled copy was written for the first
// Visual C++ with templates and does not compile elsewhere.
#pragma once
#include <type_traits>
#include <static_check.h>

#define ASSERT_TYPELIST(list) typedef int assert_typelist_unused

namespace Loki {

class NullType {};
class EmptyType {};

template <typename T, typename U>
struct Typelist {
    typedef T Head;
    typedef U Tail;
};

namespace TL {
// position of a type in a list, -1 if it is not there
template <typename List, typename T>
struct IndexOf {
    enum { rest = IndexOf<typename List::Tail, T>::value, value = rest == -1 ? -1 : 1 + rest };
};
template <typename T>
struct IndexOf<NullType, T> { enum { value = -1 }; };
template <typename T, typename Tail>
struct IndexOf<Typelist<T, Tail>, T> { enum { value = 0 }; };

// the list without the first T
template <typename List, typename T>
struct Erase { typedef Typelist<typename List::Head, typename Erase<typename List::Tail, T>::Result> Result; };
template <typename T>
struct Erase<NullType, T> { typedef NullType Result; };
template <typename T, typename Tail>
struct Erase<Typelist<T, Tail>, T> { typedef Tail Result; };
}  // namespace TL

template <typename T, typename U>
struct SuperSubclassStrict { enum { value = std::is_base_of<T, U>::value && !std::is_same<T, U>::value }; };

template <typename List, template <typename, typename> class Unit, typename Root = EmptyType>
class GenLinearHierarchy;

namespace Private {
template <typename List, template <typename, typename> class Unit, typename Root>
struct LinearBase {
    typedef Unit<typename List::Head, GenLinearHierarchy<typename List::Tail, Unit, Root> > Result;
};
template <typename T, template <typename, typename> class Unit, typename Root>
struct LinearBase<Typelist<T, NullType>, Unit, Root> { typedef Unit<T, Root> Result; };
}  // namespace Private

template <typename List, template <typename, typename> class Unit, typename Root>
class GenLinearHierarchy : public Private::LinearBase<List, Unit, Root>::Result {
public:
    typedef typename Private::LinearBase<List, Unit, Root>::Result LinBase;
};

}  // namespace Loki
