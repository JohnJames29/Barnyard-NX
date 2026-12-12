#pragma once
#include "Typedefs.h"

#define ISZERO( X )                 ( ( X ) == 0 )
#define NOTZERO( X )                ( !ISZERO( X ) )
#define HASANYFLAG( STATE, FLAG )   ( ( ( STATE ) & ( FLAG ) ) != 0 )
#define HASALLFLAGS( STATE, FLAGS ) ( ( ( STATE ) & ( FLAGS ) ) == ( FLAGS ) )
#define STRINGIFY8( X )             #X
#define STRINGIFY16( x )            L##x
#define STRINGIFY( X )              STRINGIFY8( X )
#define BITFLAG( x )                ( 1U << ( x ) )
#define CONCATTOKEN( x, y )         x##y
#define OVERRIDE                    override

#define TVERSION( VER_MAJOR, VER_MINOR ) ( ( VER_MAJOR << 16U ) | VER_MINOR )

#define RETURN_ARG_COUNT( _1_, _2_, _3_, _4_, _5_, count, ... ) count
#define EXPAND_ARGS( args )                                     RETURN_ARG_COUNT args
#define COUNT_ARGS_MAX5( ... )                                  EXPAND_ARGS( ( __VA_ARGS__, 5, 4, 3, 2, 1, 0 ) )

#define OVERLOAD_MACRO2( name, count ) name##count
#define OVERLOAD_MACRO1( name, count ) OVERLOAD_MACRO2( name, count )
#define OVERLOAD_MACRO( name, count )  OVERLOAD_MACRO1( name, count )

#define GLUE( x, y )               x y
#define CALL_OVERLOAD( name, ... ) GLUE( OVERLOAD_MACRO( name, COUNT_ARGS_MAX5( __VA_ARGS__ ) ), ( __VA_ARGS__ ) )

#include <Mod/ModAPI.h>

#ifdef TOSHI_DYNAMIC_LINKING

#  ifdef TOSHI_USER_ENGINE

#	define TOSHI_API declspec( dllexport )

#  else // TOSHI_USER_ENGINE

#	define TOSHI_API declspec( dllimport )

#  endif // !TOSHI_USER_ENGINE

#else // TOSHI_DYNAMIC_LINKING

// TODO: not used, should've got rid of it, but I'm lazy to do it now
#  define TOSHI_API MODAPI

#endif // !TOSHI_DYNAMIC_LINKING

#define TOSHI_NAMESPACE       Toshi
#define TOSHI_NAMESPACE_USING using namespace TOSHI_NAMESPACE;
#define TOSHI_NAMESPACE_START \
	namespace TOSHI_NAMESPACE \
	{
#define TOSHI_NAMESPACE_END }

#ifdef TOSHI_FINAL
#  define TOSHI_NO_LOGS
#endif

#ifdef TOSHI_DEBUG
#  ifdef TOSHI_SKU_WINDOWS
#	define TBREAK() __debugbreak()
#	define TOSHI_ENABLE_ASSERTS
#  endif // TOSHI_SKU_WINDOWS
#endif   // TOSHI_DEBUG

#ifndef TBREAK
#  define TBREAK() do {} while( TFALSE )
#endif // TBREAK

#if defined( TOSHI_SKU_POSIX ) && !defined( TOSHI_USER_ENGINE ) && !defined( BNX_LAYOUT_DIAG ) // Barnyard-NX: BNX_LAYOUT_DIAG checks them all
// The game's objects aren't read from data, the wasm layout of derived classes differs from MSVC's
#  define TSTATICASSERT( ... ) static_assert( true )
#else
#define TSTATICASSERT( ... )              static_assert( __VA_ARGS__, "Compile time assert failed: " #__VA_ARGS__ )
#endif
#if UINTPTR_MAX == 0xFFFFFFFFu
#  define TREINTERPRETCAST( TYPE, VALUE ) ( reinterpret_cast<TYPE>( VALUE ) )
#else // Barnyard-NX: also accepts TPtr32 fields of TRB data
#  define TREINTERPRETCAST( TYPE, VALUE ) ( reinterpret_cast<TYPE>( TPtr32_Unwrap( VALUE ) ) )
#endif
#define TSTATICCAST( POINTERTYPE, VALUE ) ( static_cast<POINTERTYPE*>( VALUE ) )
#define TCAST( TYPE, VALUE )              ( static_cast<TYPE>( VALUE ) )
#define TARRAYSIZE( ARRAY )               ( sizeof( ARRAY ) / sizeof( *ARRAY ) )
#define TOFFSETOF( CLASS, MEMBER )        offsetof( CLASS, MEMBER )
#define TALIGNAS( VALUE )                 alignas( VALUE )
#define TINLINE                           inline
#define TFORCEINLINE                      __forceinline
#define TNOINLINE                         __declspec( noinline )
#ifdef TOSHI_SKU_POSIX
#  define TNODISCARD
#else
#define TNODISCARD                        [[nodiscard]]
#endif

// Barnyard-NX: lets GCC check printf style arguments (-Wformat, BNX_DIAG builds), e.g. a TPtr32
// field passed for %s; indices count from 1 and include the implicit this of member functions
#if defined( __GNUC__ )
#  define TPRINTF_FORMAT( FORMAT_INDEX, ARGS_INDEX ) __attribute__( ( format( printf, FORMAT_INDEX, ARGS_INDEX ) ) )
#else
#  define TPRINTF_FORMAT( FORMAT_INDEX, ARGS_INDEX )
#endif

#define TANONYMOUSVAR_1( Y )                CONCATTOKEN( _anonymous, Y )
#define TANONYMOUSVAR( TYPE )               TYPE TANONYMOUSVAR_1( __COUNTER__ )
#define TANONYMOUSVARC( TYPE, COUNTER )     TYPE TANONYMOUSVAR_1( COUNTER )
#define TANONYMOUSVARC_GET( TYPE, COUNTER ) TANONYMOUSVAR_1( COUNTER )

#define TDEPRECATED                  [[deprecated]]
#define TDEPRECATED_REASON( REASON ) [[deprecated( REASON )]]

#define TDECLARE_POINTER_HANDLE( NAME ) typedef void* NAME

#define TENUM_TO_STRING_START( ENUM_NAME )                                               \
	TFORCEINLINE const TCHAR* CONCATTOKEN( ENUM_NAME, _TO_STRING )( ENUM_NAME a_eValue ) \
	{                                                                                    \
		switch ( a_eValue )                                                              \
		{

#define TENUM_TO_STRING_ITEM( VALUE ) \
	case VALUE: return #VALUE;

#define TENUM_TO_STRING_ITEM_NAME( VALUE, NAME ) \
	case VALUE: return #NAME;

#define TENUM_TO_STRING_END() \
	}                         \
	return "UNKNOWN";         \
	}

#define TOSHI_ENABLE_ASSERTS

#ifdef TOSHI_ENABLE_ASSERTS
#  define TCALL_ONCE_IF( CONDITION ) \
	  static TBOOL s_bFlag;          \
	  if ( !s_bFlag && ( CONDITION ) && ( s_bFlag = TTRUE ) )
#  define TWIP()                                                                       \
	  {                                                                                \
		  TCALL_ONCE_IF( TTRUE )                                                       \
		  {                                                                            \
			  TWARN( "Work in progress: '%s', at line %d\n", __FUNCTION__, __LINE__ ); \
		  }                                                                            \
	  }
#  define TTODO( DESC )                                                               \
	  {                                                                               \
		  TCALL_ONCE_IF( TTRUE )                                                      \
		  {                                                                           \
			  TWARN( "TODO: %s ('%s', at line %d)\n", DESC, __FUNCTION__, __LINE__ ); \
		  }                                                                           \
	  }
#  define TFIXME( DESC )                                                               \
	  {                                                                                \
		  TCALL_ONCE_IF( TTRUE )                                                       \
		  {                                                                            \
			  TWARN( "FIXME: %s ('%s', at line %d)\n", DESC, __FUNCTION__, __LINE__ ); \
		  }                                                                            \
	  }
#  define TIMPLEMENT()                                          \
	  {                                                         \
		  TCALL_ONCE_IF( TTRUE )                                \
		  {                                                     \
			  TWARN( "%s is not implemented\n", __FUNCTION__ ); \
		  }                                                     \
	  }
#  define TIMPLEMENT_D( DESC )                                            \
	  {                                                                   \
		  TCALL_ONCE_IF( TTRUE )                                          \
		  {                                                               \
			  TWARN( "%s is not implemented: %s\n", __FUNCTION__, DESC ); \
		  }                                                               \
	  }
#  ifdef TOSHI_SKU_POSIX
#	define TASSERT( X, ... )                                                         \
		{                                                                             \
			TCALL_ONCE_IF( !( X ) )                                                   \
			if ( 1 == TDebug_AssertHandler( #X, __FILE__, __LINE__, ##__VA_ARGS__ ) ) \
				TBREAK();                                                             \
		}
#  else
#	define TASSERT( X, ... )                                                       \
		{                                                                           \
			TCALL_ONCE_IF( !( X ) )                                                 \
			if ( 1 == TDebug_AssertHandler( #X, __FILE__, __LINE__, __VA_ARGS__ ) ) \
				TBREAK();                                                           \
		}
#  endif
#  define TVALIDPTR( PTR ) TASSERT( TDebug_IsValidAddress( PTR ) )
#else // TOSHI_ENABLE_ASSERTS
#  define TWIP() do {} while( TFALSE )
#  define TTODO( DESC ) do {} while( TFALSE )
#  define TFIXME( DESC ) do {} while( TFALSE )
#  define TIMPLEMENT() do {} while( TFALSE )
#  define TIMPLEMENT_D( DESC ) do {} while( TFALSE )
#  define TASSERT( X, ... ) ( TFALSE ) do {} while( TFALSE )
#  define TVALIDPTR( PTR ) do {} while( TFALSE )
#endif // TOSHI_ENABLE_ASSERTS

#define TUNREACHABLE()                                     \
	{                                                      \
		TASSERT( TFALSE, "Unreachable code is reached!" ); \
		__assume( 0 );                                     \
	}

#if defined( TOSHI_SKU_SWITCH ) && defined( TOSHI_FINAL )
#  define TLOGUP()
#  define TLOGDOWN()
#  define TINFO( ... ) do {} while( TFALSE )
#  define TWARN( ... ) Switch_LogDiagnostic( "warning", __VA_ARGS__ )
#  define TERROR( ... ) Switch_LogDiagnostic( "error", __VA_ARGS__ )
#  define TCRITICAL( ... ) Switch_LogDiagnostic( "critical", __VA_ARGS__ )
#  define TTRACE( ... ) do {} while( TFALSE )
void Switch_LogDiagnostic( const char* a_szLevel, const char* a_szFormat, ... ) __attribute__(( format( printf, 2, 3 ) ));
#elif !defined( TOSHI_NO_LOGS )
#  define TLOGUP()         Toshi::TUtil::LogUp();
#  define TLOGDOWN()       Toshi::TUtil::LogDown();
#  define TINFO( ... )     Toshi::TUtil::Log( Toshi::TUtil::LogType_Info, __VA_ARGS__ )
#  define TWARN( ... )     Toshi::TUtil::Log( Toshi::TUtil::LogType_Warning, __VA_ARGS__ )
#  define TERROR( ... )    Toshi::TUtil::Log( Toshi::TUtil::LogType_Error, __VA_ARGS__ )
#  define TCRITICAL( ... ) Toshi::TUtil::Log( Toshi::TUtil::LogType_Critical, __VA_ARGS__ )
#  define TTRACE( ... )    TDebug_FinalPrintf( __VA_ARGS__ )
#else // TOSHI_NO_LOGS
#  define TLOGUP()
#  define TLOGDOWN()
#  define TINFO( ... ) do {} while( TFALSE )
#  define TWARN( ... ) do {} while( TFALSE )
#  define TERROR( ... ) do {} while( TFALSE )
#  define TCRITICAL( ... ) do {} while( TFALSE )
#  define TTRACE( ... ) do {} while( TFALSE )
#endif // TOSHI_NO_LOGS

#ifndef TOSHI_USER_ENGINE
#  define TOSHI_USER_CLIENT
#endif // !TOSHI_USER_ENGINE
