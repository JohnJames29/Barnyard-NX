#pragma once
//-----------------------------------------------------------------------------
// Barnyard-NX: pointer fields of data that is loaded from TRB files.
//
// TRB sections are memory images made for a 32-bit process: every pointer slot
// in them is 4 bytes and RELC patches it in place. The structures the game maps
// onto that memory declare those slots as TPtr32<T>:
//  - on 32-bit builds TPtr32<T> is T*, so the PC builds are unchanged;
//  - on 64-bit builds it is a 32-bit offset from g_uiTPtr32Base (0 is null).
//
// The platform picks the base so that everything the game can store in those
// fields (TRB sections, the heap, the executable's data) lies in the 4 GiB above
// it, see TPtr32_SetBase. Storing a pointer outside of that window is a bug and
// is caught by TPtr32_OutOfRange.
//-----------------------------------------------------------------------------
#include <cstddef>
#include <cstdint>
#include <type_traits>

#if UINTPTR_MAX == 0xFFFFFFFFu

template <class T>
using TPtr32 = T*;

#  define TPTR32_NATIVE 1

// The raw pointer of a TPtr32 field, for code that has to work on both kinds of builds
template <class T>
inline T* TPtr32_Get( T* a_pPointer ) { return a_pPointer; }

// A function pointer slot of TRB data, see the 64-bit version
template <class F>
using TFuncPtr32 = F;

#else // 64-bit

extern uintptr_t g_uiTPtr32Base;

[[noreturn]] void TPtr32_OutOfRange( const void* a_pPointer );

// Sets the base of the 4 GiB window, must be called before anything is loaded
void TPtr32_SetBase( uintptr_t a_uiBase );

inline uint32_t TPtr32_Encode( const void* a_pPointer )
{
	if ( !a_pPointer ) return 0;

	const uintptr_t uiOffset = uintptr_t( a_pPointer ) - g_uiTPtr32Base;
	if ( uiOffset - 1 >= 0xFFFFFFFFu ) [[unlikely]]
		TPtr32_OutOfRange( a_pPointer );

	return uint32_t( uiOffset );
}

inline void* TPtr32_Decode( uint32_t a_uiOffset )
{
	return a_uiOffset ? reinterpret_cast<void*>( g_uiTPtr32Base + a_uiOffset ) : nullptr;
}

template <class T>
class TPtr32
{
public:
	TPtr32() = default;
	TPtr32( std::nullptr_t ) : m_uiOffset( 0 ) {}
	TPtr32( int a_iNull ) : m_uiOffset( 0 ) { if ( a_iNull != 0 ) TPtr32_OutOfRange( nullptr ); } // = 0 / = NULL like a pointer
	TPtr32( T* a_pPointer ) : m_uiOffset( TPtr32_Encode( a_pPointer ) ) {}

	// Allows TPtr32<const T> from TPtr32<T>
	template <class U, class = std::enable_if_t<std::is_convertible_v<U*, T*>>>
	TPtr32( const TPtr32<U>& a_rOther ) : m_uiOffset( a_rOther.GetOffset() ) {}

	TPtr32& operator=( T* a_pPointer )
	{
		m_uiOffset = TPtr32_Encode( a_pPointer );
		return *this;
	}

	TPtr32& operator=( std::nullptr_t )
	{
		m_uiOffset = 0;
		return *this;
	}

	TPtr32& operator=( int a_iNull )
	{
		if ( a_iNull != 0 ) TPtr32_OutOfRange( nullptr );
		m_uiOffset = 0;
		return *this;
	}

	T* Get() const { return static_cast<T*>( TPtr32_Decode( m_uiOffset ) ); }

	operator T*() const { return Get(); }

	// Allows static_cast<U*>( TPtr32<void> ) like with a raw void pointer
	template <class U, class = std::enable_if_t<!std::is_same_v<U, T>>>
	explicit operator U*() const { return static_cast<U*>( Get() ); }
	T* operator->() const { return Get(); }

	template <class U = T, class = std::enable_if_t<!std::is_void_v<U>>>
	U& operator*() const { return *Get(); }

	explicit operator bool() const { return m_uiOffset != 0; }

	TPtr32& operator++()
	{
		*this = Get() + 1;
		return *this;
	}

	TPtr32 operator++( int )
	{
		TPtr32 old = *this;
		*this      = Get() + 1;
		return old;
	}

	TPtr32& operator+=( std::ptrdiff_t a_iCount )
	{
		*this = Get() + a_iCount;
		return *this;
	}

	uint32_t GetOffset() const { return m_uiOffset; }

private:
	uint32_t m_uiOffset;
};

// The raw pointer of a TPtr32 field, for code that has to work on both kinds of builds
template <class T>
inline T* TPtr32_Get( const TPtr32<T>& a_rPointer ) { return a_rPointer.Get(); }

template <class T>
inline T* TPtr32_Get( T* a_pPointer ) { return a_pPointer; }

// TREINTERPRETCAST works on the raw pointer of a TPtr32 like it does on a T*
template <class V>
constexpr V&& TPtr32_Unwrap( V&& a_rValue ) noexcept { return static_cast<V&&>( a_rValue ); }

template <class T>
inline T* TPtr32_Unwrap( TPtr32<T>& a_rPointer ) { return a_rPointer.Get(); }

template <class T>
inline T* TPtr32_Unwrap( const TPtr32<T>& a_rPointer ) { return a_rPointer.Get(); }

template <class T>
inline T* TPtr32_Unwrap( TPtr32<T>&& a_rPointer ) { return a_rPointer.Get(); }

// A function pointer slot of TRB data (4 bytes in the files, written at load time by the game):
// the signed distance of the function from TFuncPtr32_Anchor, all code being in one executable.
// 0 is null, the anchor itself is never stored.
void TFuncPtr32_Anchor();

template <class F>
class TFuncPtr32
{
	static_assert( std::is_pointer_v<F> && std::is_function_v<std::remove_pointer_t<F>> );

public:
	TFuncPtr32() = default;
	TFuncPtr32( std::nullptr_t ) : m_iOffset( 0 ) {}
	TFuncPtr32( F a_pFunction ) : m_iOffset( Encode( a_pFunction ) ) {}

	TFuncPtr32& operator=( F a_pFunction )
	{
		m_iOffset = Encode( a_pFunction );
		return *this;
	}

	TFuncPtr32& operator=( std::nullptr_t )
	{
		m_iOffset = 0;
		return *this;
	}

	F Get() const
	{
		return m_iOffset ? reinterpret_cast<F>( uintptr_t( &TFuncPtr32_Anchor ) + intptr_t( m_iOffset ) ) : nullptr;
	}

	// Called like the function pointer itself
	operator F() const { return Get(); }

	explicit operator bool() const { return m_iOffset != 0; }

private:
	static int32_t Encode( F a_pFunction )
	{
		if ( !a_pFunction ) return 0;

		const intptr_t iOffset = intptr_t( reinterpret_cast<uintptr_t>( a_pFunction ) - uintptr_t( &TFuncPtr32_Anchor ) );
		if ( iOffset == 0 || iOffset != intptr_t( int32_t( iOffset ) ) ) [[unlikely]]
			TPtr32_OutOfRange( reinterpret_cast<const void*>( a_pFunction ) );

		return int32_t( iOffset );
	}

	int32_t m_iOffset;
};

static_assert( sizeof( TPtr32<void> ) == 4 );
static_assert( sizeof( TFuncPtr32<void ( * )()> ) == 4 );
static_assert( std::is_trivially_copyable_v<TPtr32<void>> );
static_assert( std::is_trivially_default_constructible_v<TPtr32<void>> );

#endif // 64-bit

// Checks a structure that is read from TRB data: always on, also on 64-bit platforms
#define TTRB_LAYOUT_ASSERT( TYPE, SIZE ) static_assert( sizeof( TYPE ) == ( SIZE ), "TRB layout of " #TYPE " is wrong" )
