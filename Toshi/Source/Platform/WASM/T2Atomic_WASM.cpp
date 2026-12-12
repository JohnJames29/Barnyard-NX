#include "ToshiPCH.h"
#include "T2Atomic_WASM.h"

#ifdef __EMSCRIPTEN__
#  include <emscripten/threading.h>
#  define POSIX_FUTEX_WAIT( ADDR, VALUE ) emscripten_futex_wait( ADDR, VALUE, HUGE_VAL )
#  define POSIX_FUTEX_WAKE( ADDR )        emscripten_futex_wake( ADDR, 1 )
#else
#  include "TPosixHooks.h"
#  define POSIX_FUTEX_WAIT( ADDR, VALUE ) Posix_FutexWait( ADDR, VALUE )
#  define POSIX_FUTEX_WAKE( ADDR )        Posix_FutexWake( ADDR )
#endif
#include <limits.h>
#include <math.h>

//-----------------------------------------------------------------------------
// Enables memory debugging.
// Note: Should be the last include!
//-----------------------------------------------------------------------------
#include "Core/TMemoryDebugOn.h"

TOSHI_NAMESPACE_START

TINT32 T2Atomic32::Load( MemoryOrders a_eOrder ) const
{
	return __atomic_load_n( &m_iValue, a_eOrder == MEMORY_ORDER_STRONG ? __ATOMIC_SEQ_CST : __ATOMIC_RELAXED );
}

TINT32 T2Atomic32::Exchange( TINT32 a_iValue )
{
	return __atomic_exchange_n( &m_iValue, a_iValue, __ATOMIC_SEQ_CST );
}

TINT32 T2Atomic32::Add( TINT32 a_iValue )
{
	return __atomic_fetch_add( &m_iValue, a_iValue, __ATOMIC_SEQ_CST );
}

TINT32 T2Atomic32::Or( TINT32 a_iMask )
{
	return __atomic_fetch_or( &m_iValue, a_iMask, __ATOMIC_SEQ_CST );
}

TINT32 T2Atomic32::And( TINT32 a_iMask )
{
	return __atomic_fetch_and( &m_iValue, a_iMask, __ATOMIC_SEQ_CST );
}

TINT32 T2Atomic32::CompareExchange( TINT32 a_iValue, TINT32 a_iCompare )
{
	TINT32 iExpected = a_iCompare;
	__atomic_compare_exchange_n( &m_iValue, &iExpected, a_iValue, false, __ATOMIC_SEQ_CST, __ATOMIC_SEQ_CST );
	return iExpected;
}

void T2Atomic32::WaitForChange( TINT32 a_iValue )
{
	while ( Load( T2Atomic32::MEMORY_ORDER_WEAK ) == a_iValue )
	{
		POSIX_FUTEX_WAIT( Address(), a_iValue );
	}
}

void T2Atomic32::WaitForChange()
{
	WaitForChange( Load( T2Atomic32::MEMORY_ORDER_WEAK ) );
}

void T2Atomic32::Signal()
{
	POSIX_FUTEX_WAKE( Address() );
}

TOSHI_NAMESPACE_END
