#include "pch.h"
#ifdef TOSHI_SKU_SWITCH
#include "GUI/ASwitchLoadingPrompts.h"

#include <GUI/T2GUIRenderer.h>
#include <GUI/TSwitchPrompts.h>

#include <algorithm>
#include <array>
#include <cstring>
#include <vector>

using namespace Toshi;

namespace ASwitchLoadingPrompts
{
	namespace
	{
		using Pad = TInputDeviceController;
		constexpr auto A = Pad::BUTTON_CONTEXT_3;
		constexpr auto B = Pad::BUTTON_CONTEXT_2;
		constexpr auto X = Pad::BUTTON_CONTEXT_4;
		constexpr auto Y = Pad::BUTTON_CONTEXT_1;
		constexpr auto L = Pad::BUTTON_SHOULDER_LEFT_1;
		constexpr auto R = Pad::BUTTON_SHOULDER_RIGHT_1;
		constexpr auto ZL = Pad::BUTTON_SHOULDER_LEFT_2;
		constexpr auto ZR = Pad::BUTTON_SHOULDER_RIGHT_2;
		constexpr auto LS = Pad::STICK_LEFT;
		constexpr auto RS = Pad::STICK_RIGHT;
		constexpr auto DPad = Pad::VIRTSTK_DPAD;
		constexpr auto Up = Pad::BUTTON_DPAD_UP;
		constexpr auto Down = Pad::BUTTON_DPAD_DOWN;
		constexpr auto Right = Pad::BUTTON_DPAD_RIGHT;
		constexpr auto Minus = Pad::BUTTON_SELECT;

		// Rectangles are measured on the original 640x480 painting at half scale.
		// An empty glyph removes an illustration of the PC mouse alongside its keys.
		struct Prompt
		{
			TINT x1, y1, x2, y2;
			TINT glyph = 0, second = 0, third = 0;
		};

		constexpr Prompt movement[] = {
			{ 44, 55, 76, 78, L }, { 20, 78, 101, 101, LS }, { 24, 102, 98, 125, B }, { 38, 128, 83, 152, A },
			{ 159, 55, 182, 78, Minus }, { 159, 78, 182, 101, Y }, { 42, 161, 81, 194 },
			{ 102, 155, 138, 169, RS }, { 102, 169, 186, 182, R }, { 102, 182, 194, 196, ZL }
		};
		constexpr Prompt inventory[] = {
			{ 119, 55, 140, 76, Y }, { 99, 75, 140, 97, LS },
			{ 98, 96, 140, 119, A }, { 119, 179, 140, 200, Y }
		};
		constexpr Prompt bicycle[] = {
			{ 45, 56, 78, 79, L }, { 23, 80, 102, 104, LS }, { 27, 106, 99, 130, B },
			{ 42, 132, 86, 156, Down, Up }, { 42, 160, 79, 193, RS },
			{ 104, 170, 188, 184, ZL }, { 104, 184, 195, 198, ZR }
		};
		constexpr Prompt milkweed[] = {
			{ 89, 98, 132, 120, A }, { 107, 123, 133, 147, Y }, { 142, 148, 180, 176, R }
		};
		constexpr Prompt metal[] = { { 109, 113, 153, 137, A }, { 217, 135, 242, 159, Y } };
		constexpr Prompt sunglasses[] = {
			{ 105, 63, 188, 80, R }, { 156, 82, 252, 99, ZL }, { 182, 102, 276, 118, ZL },
			{ 106, 178, 133, 200, Y }
		};
		constexpr Prompt messages[] = {
			{ 104, 112, 128, 135, Y }, { 104, 134, 128, 157, Right }, { 82, 157, 128, 184, A }
		};
		constexpr Prompt recipe[] = { { 97, 61, 141, 88, A }, { 107, 91, 130, 117, Y } };
		constexpr Prompt goldrush[] = { { 104, 103, 148, 128, A } };
		constexpr Prompt pool[] = { { 51, 92, 174, 139, LS }, { 51, 159, 179, 182, A } };
		constexpr Prompt bar[] = { { 69, 74, 134, 120, LS }, { 107, 130, 135, 157, A } };
		constexpr Prompt beady[] = { { 61, 87, 133, 114, Y, B, A }, { 59, 124, 133, 149, X } };
		constexpr Prompt mailman[] = { { 59, 87, 134, 113, Y, B, A }, { 59, 124, 137, 147, X } };
		constexpr Prompt chicks[] = {
			{ 49, 56, 84, 80, L }, { 27, 78, 110, 102, LS }, { 33, 103, 105, 126, B },
			{ 45, 128, 91, 151, A }, { 48, 157, 86, 191 },
			{ 113, 154, 150, 168, RS }, { 113, 169, 197, 183, R }, { 113, 184, 205, 196, ZL }
		};
		constexpr Prompt coop[] = {
			{ 35, 69, 82, 103 }, { 105, 63, 143, 80, RS }, { 105, 79, 190, 94, R }, { 105, 93, 199, 109, ZL },
			{ 19, 110, 102, 134, LS }, { 29, 134, 102, 155, B }, { 58, 154, 102, 179, A }, { 69, 178, 103, 201, L }
		};
		constexpr Prompt chickenLaunch[] = { { 32, 85, 93, 128, LS }, { 25, 138, 99, 162, A } };
		constexpr Prompt cowTipping[] = {
			{ 60, 88, 134, 112, B }, { 79, 118, 116, 153, LS }, { 45, 156, 136, 172, R, A }, { 40, 173, 135, 190, Y }
		};
		constexpr Prompt darts[] = { { 59, 106, 133, 132, A } };
		constexpr Prompt golf[] = { { 42, 73, 105, 121, LS }, { 62, 130, 87, 153, A }, { 51, 162, 91, 197 }, { 109, 170, 203, 188, R } };
		constexpr Prompt honey[] = {
			{ 30, 64, 94, 109, LS }, { 25, 113, 100, 137, B }, { 45, 138, 78, 163, L }, { 46, 166, 80, 198, RS }
		};
		constexpr Prompt joyride[] = {
			{ 67, 74, 93, 100, A }, { 67, 96, 93, 119, X }, { 56, 119, 103, 144, LS }, { 55, 144, 100, 179, RS }
		};
		constexpr Prompt mud[] = { { 77, 90, 101, 115, A }, { 25, 135, 99, 160, B } };
		constexpr Prompt sharp[] = {
			{ 36, 57, 100, 102, LS }, { 32, 101, 106, 124, B }, { 51, 127, 85, 151, L }, { 47, 158, 87, 194 },
			{ 108, 153, 146, 168, RS }, { 108, 168, 194, 182, R }, { 108, 182, 203, 198, ZL }
		};
		constexpr Prompt showdown[] = {
			{ 61, 88, 135, 113, B }, { 79, 120, 116, 153, LS }, { 44, 156, 135, 172, R, A }, { 40, 173, 136, 190, Y }
		};
		constexpr Prompt veggie[] = {
			{ 59, 64, 93, 88, L }, { 34, 86, 115, 110, LS }, { 39, 111, 113, 135, B },
			{ 53, 137, 91, 170, RS }, { 63, 169, 90, 193, A }
		};
		constexpr Prompt whack[] = { { 37, 101, 99, 148 }, { 109, 88, 147, 103, LS }, { 109, 138, 195, 153, A } };

		struct Picture
		{
			const TCHAR* name;
			const Prompt* prompts;
			TINT count;
		};

#define PICTURE( name, prompts ) { "bkg_" #name, prompts, TARRAYSIZE( prompts ) }
		constexpr Picture pictures[] = {
			PICTURE( SIM_How_to_Move, movement ), PICTURE( SIM_inventory, inventory ), PICTURE( SIM_bike, bicycle ),
			PICTURE( SIM_Milkweed, milkweed ), PICTURE( SIM_metal, metal ), PICTURE( SIM_sunglasses, sunglasses ),
			PICTURE( SIM_text_messages, messages ), PICTURE( SIM_recipe, recipe ), PICTURE( SIM_Goldrush, goldrush ),
			PICTURE( Barn_Pool, pool ), PICTURE( Barntender, bar ), PICTURE( Beady, beady ), PICTURE( Bike_Race, bicycle ),
			PICTURE( Chasing_Chicks, chicks ), PICTURE( Chicken_Coop_Defender, coop ), PICTURE( Chicken_Launch, chickenLaunch ),
			PICTURE( Cow_Tipping, cowTipping ), PICTURE( Darts, darts ), PICTURE( Gopher_Golf, golf ), PICTURE( Honey, honey ),
			PICTURE( Joy_Ride, joyride ), PICTURE( Mailman, mailman ), PICTURE( Mud_Jump, mud ), PICTURE( Sharp_Squirter, sharp ),
			PICTURE( Showdown, showdown ), PICTURE( statues, mailman ), PICTURE( Veggie, veggie ), PICTURE( Whack_a_Rack, whack )
		};
#include "ASwitchLoadingPromptLayouts.inc"
#undef PICTURE

		const Picture* FindPicture( const TCHAR* a_szName, TINT a_iLength )
		{
			for ( const auto& picture : pictures )
				if ( TINT( strlen( picture.name ) ) == a_iLength && T2String8::CompareNoCase( picture.name, a_szName, a_iLength ) == 0 )
					return &picture;
			for ( const auto& picture : localizedPictures )
				if ( TINT( strlen( picture.name ) ) == a_iLength && T2String8::CompareNoCase( picture.name, a_szName, a_iLength ) == 0 )
					return &picture;
			return TNULL;
		}

		template <size_t N>
		TBOOL IsCardFamily( const Picture& a_rPicture, const TCHAR ( &a_szPrefix )[ N ] )
		{
			return T2String8::CompareNoCase( a_rPicture.name, a_szPrefix, N - 1 ) == 0;
		}

		TBOOL IsBicycleCard( const Picture& a_rPicture )
		{
			return IsCardFamily( a_rPicture, "bkg_SIM_bike" ) || IsCardFamily( a_rPicture, "bkg_Bike_Race" );
		}

		TBOOL IsGold( const TUINT8* p ) { return p[ 2 ] >= 223 && p[ 1 ] >= 139 && p[ 1 ] - p[ 0 ] >= 83; }

		// Left edge (card pixels) of the gold caption to the right of each prompt, measured on the original painting
		// when the card loads. The glyphs are drawn right next to their caption: the PC keys they replace were wider.
		struct CaptionEdges
		{
			const Picture* picture = TNULL;
			TINT           x[ 16 ] = {};
			TINT           left[ 16 ] = {}; // right edge of a caption that continues left of the prompt ("Press [A] to..."), -1 none
		};
		CaptionEdges s_aCaptionEdges[ 8 ];
		TINT         s_iNextCaptionEdges = 0;

		const CaptionEdges* FindCaptionEdges( const Picture* a_pPicture )
		{
			for ( const auto& edges : s_aCaptionEdges )
				if ( edges.picture == a_pPicture ) return &edges;
			return TNULL;
		}

		TUINT32 ReadDDS32( const TUINT8* a_pBytes, TINT a_iOffset )
		{
			TUINT32 value;
			memcpy( &value, a_pBytes + a_iOffset, sizeof( value ) );
			return value;
		}

		template <class Pixel, class Mirror>
		void RepairPaper( const Picture& a_rPicture, TINT a_iWidth, TINT a_iHeight, TBOOL a_bShadedRows, TBOOL a_bReplaceGold, const Pixel& a_rPixel, const Mirror& a_rMirror )
		{
			using Colour = std::array<TFLOAT, 3>;
			struct Run { TINT first, end, y; };
			constexpr TUINT8 outside = 0, repair = 1, paper = 2, caption = 3;
			std::vector<Run> runs;
			std::vector<TUINT8> mask( a_iWidth * a_iHeight );
			std::vector<Colour> colours( mask.size() );
			const TBOOL bInventory = IsCardFamily( a_rPicture, "bkg_SIM_inventory" );
			const TBOOL bBicycle = IsBicycleCard( a_rPicture );
			const TBOOL bBrightPaper = IsCardFamily( a_rPicture, "bkg_SIM_text_messages" ) ||
			                          IsCardFamily( a_rPicture, "bkg_SIM_recipe" ) || IsCardFamily( a_rPicture, "bkg_SIM_Milkweed" );
			const TINT feather = bBrightPaper || IsCardFamily( a_rPicture, "bkg_Barntender" ) ? 7 : 0;
			std::vector<TUINT8> weights( feather ? mask.size() : 0 );
			const TINT bottom = bBicycle ? 400 : a_iHeight - 1;
			auto isPaper = [&]( const TUINT8* p ) {
				const TINT r = p[ 2 ], g = p[ 1 ], b = p[ 0 ];
				return r >= ( a_bShadedRows ? 117 : 92 ) && r - g >= 9 && r - g <= 51 && g - b >= 14 && g - b <= 70 && ( bBrightPaper || r <= 235 || r - g >= 27 );
			};
			for ( TINT i = 0; i < a_rPicture.count; ++i )
			{
				const auto& r = a_rPicture.prompts[ i ];
				const TINT grow = !bInventory && ( a_bShadedRows || r.y2 - r.y1 <= 18 ) ? 3 : 0;
				const TINT x1 = std::max( 1, r.x1 * 2 - grow ), x2 = std::min( a_iWidth - 1, r.x2 * 2 + grow );
				const TINT y1 = std::max( 1, r.y1 * 2 - grow ), y2 = std::min( bottom, r.y2 * 2 + grow );
				for ( TINT y = std::max( 1, y1 - feather ); y < std::min( bottom, y2 + feather ); ++y )
				{
					if ( !feather )
					{
						std::fill( mask.begin() + y * a_iWidth + x1, mask.begin() + y * a_iWidth + x2, repair );
						continue;
					}
					for ( TINT x = std::max( 1, x1 - feather ); x < std::min( a_iWidth - 1, x2 + feather ); ++x )
					{
						const TINT distance = std::max( { 0, x1 - x, y1 - y, x - x2 + 1, y - y2 + 1 } );
						if ( distance && !isPaper( a_rPixel( x, y ) ) ) continue;
						const TINT j = y * a_iWidth + x;
						weights[ j ] = std::max( weights[ j ], TUINT8( 255 * ( feather - distance + 1 ) / ( feather + 1 ) ) );
						mask[ j ] = repair;
					}
				}
			}

			auto isGold = []( const TUINT8* p ) { return p[ 2 ] >= 223 && p[ 1 ] >= 139 && p[ 1 ] - p[ 0 ] >= 83; };
			if ( !a_bReplaceGold )
			{
				// Preserve the gold captions and their outline where a key sits close to the text.
				constexpr TINT outline = 3;
				for ( TINT y = outline; y < a_iHeight - outline; ++y )
				{
					for ( TINT x = outline; x < a_iWidth - outline; ++x )
					{
						if ( !isGold( a_rPixel( x, y ) ) ) continue;
						for ( TINT dy = -outline; dy <= outline; ++dy )
							std::fill_n( mask.begin() + ( y + dy ) * a_iWidth + x - outline, outline * 2 + 1, caption );
					}
				}
			}
			for ( TINT y = 0; y < a_iHeight; ++y )
			{
				for ( TINT x = 0; x < a_iWidth; ++x )
				{
					const auto* p = a_rPixel( x, y );
					const TINT i = y * a_iWidth + x;
					// The footer runs immediately beneath the bottom controls on some cards.
					if ( mask[ i ] == outside && y < 398 && isPaper( p ) )
					{
						mask[ i ] = paper;
						colours[ i ] = { TFLOAT( p[ 0 ] ), TFLOAT( p[ 1 ] ), TFLOAT( p[ 2 ] ) };
					}
				}
			}
			auto samplePaper = [&]( TINT x, TINT y, TINT step ) -> const TUINT8* {
				const TUINT8* samples[ 18 ];
				TINT count = 0;
				for ( TINT n = 0, sampleX = x; n < 18 && sampleX >= 0 && sampleX < a_iWidth; ++n, sampleX += step )
				{
					const auto* p = a_rPixel( sampleX, y );
					if ( mask[ y * a_iWidth + sampleX ] == paper ) samples[ count++ ] = p;
				}
				if ( count < 4 ) return TNULL;
				std::sort( samples, samples + count, []( const auto* a, const auto* b ) { return a[ 2 ] < b[ 2 ]; } );
				const auto* estimate = samples[ count * 2 / 3 ];
				const auto* edge = a_rPixel( x, y );
				return isPaper( edge ) && std::abs( edge[ 2 ] - estimate[ 2 ] ) < 15 ? edge : estimate;
			};

			for ( TINT y = 1; y < a_iHeight - 1; ++y )
			{
				for ( TINT x = 1; x < a_iWidth - 1; )
				{
					if ( mask[ y * a_iWidth + x ] != repair ) { ++x; continue; }
					const TINT first = x;
					while ( mask[ y * a_iWidth + x ] == repair ) ++x;
					runs.push_back( { first, x, y } );
					const auto* left = samplePaper( first - 1, y, -1 );
					const auto* right = samplePaper( x, y, 1 );
					if ( !left ) left = right ? right : a_rPixel( first - 1, y );
					if ( !right ) right = left;
					for ( TINT i = first; i < x; ++i )
					{
						const TFLOAT along = TFLOAT( i - first + 1 ) / ( x - first + 1 );
						for ( TINT c = 0; c < 3; ++c )
							colours[ y * a_iWidth + i ][ c ] = left[ c ] + ( right[ c ] - left[ c ] ) * along;
					}
				}
			}

			// Fill holes from the surrounding paper, leaving nearby text and illustrations
			// out of the boundary conditions. The banded cards need stronger row continuity.
			const TINT passes = a_bShadedRows && !bBicycle ? 32 : 96;
			for ( TINT pass = 0; pass < passes; ++pass )
			{
				for ( const auto& run : runs )
				{
					// The bicycle instructions have horizontal bands above the trick captions.
					const TBOOL bBanded = a_bShadedRows && ( !bBicycle || run.y < 326 );
					if ( bBanded && pass >= 32 ) continue;
					const TFLOAT horizontal = bBanded ? 5.0f : 1.0f;
					const TFLOAT inverseWeight = 1.0f / ( 2.0f * horizontal + 2.0f );
					const TFLOAT relaxation = bBanded ? 1.0f : 1.72f;
					for ( TINT x = run.first; x < run.end; ++x )
					{
						auto& colour = colours[ run.y * a_iWidth + x ];
						for ( TINT c = 0; c < 3; ++c )
						{
							auto neighbour = [&]( TINT dx, TINT dy ) -> TFLOAT {
								const TINT at = ( run.y + dy ) * a_iWidth + x + dx;
								if ( mask[ at ] == repair ) return colours[ at ][ c ];
								if ( mask[ at ] == paper && ( !bBanded || std::abs( colours[ at ][ c ] - colour[ c ] ) < 22.0f ) ) return colours[ at ][ c ];
								return colour[ c ];
							};
							const TFLOAT blended = ( horizontal * ( neighbour( -1, 0 ) + neighbour( 1, 0 ) ) + neighbour( 0, -1 ) + neighbour( 0, 1 ) ) * inverseWeight;
							colour[ c ] += relaxation * ( blended - colour[ c ] );
						}
					}
				}
			}

			for ( const auto& run : runs )
			{
				for ( TINT x = run.first; x < run.end; ++x )
				{
					auto* dst = a_rPixel( x, run.y );
					const TINT i = run.y * a_iWidth + x;
					const TFLOAT opacity = feather ? weights[ i ] / 255.0f : 1.0f;
					for ( TINT c = 0; c < 3; ++c )
					{
						const TFLOAT blended = dst[ c ] + ( colours[ i ][ c ] - dst[ c ] ) * opacity;
						dst[ c ] = TUINT8( std::clamp( blended, 0.0f, 255.0f ) + 0.5f );
					}
					a_rMirror( x, run.y, dst );
				}
			}
		}
	}

	void ReplaceBakedPrompts( AMaterialLibrary::TTL& a_rLibrary )
	{
		constexpr TINT tileSize = 255;
		constexpr TINT width = 638;
		constexpr TINT height = 477;
		if ( a_rLibrary.iNumTextures != 6 )
			return;

		struct Tile
		{
			TUINT8* pixels = TNULL;
			TINT width = 0, channels = 0;

			TUINT8* Pixel( TINT x, TINT y ) const
			{
				return pixels + ( y * width + x ) * channels;
			}
		};
		Tile tiles[ 6 ];
		const Picture* picture = TNULL;
		for ( TINT i = 0; i < 6; ++i )
		{
			const auto& info = a_rLibrary.pTextureInfos[ i ];
			const TCHAR* name = info.szFileName;
			for ( const TCHAR* p = name; *p; ++p )
				if ( *p == '/' || *p == '\\' )
					name = p + 1;
			const TINT length = strlen( name );
			if ( length < 10 || T2String8::CompareNoCase( name, "bkg_", 4 ) != 0 ||
			     name[ length - 6 ] != '_' || T2String8::CompareNoCase( name + length - 4, ".tga" ) != 0 )
				return;
			const TINT tile = name[ length - 5 ] - '1';
			const Picture* tilePicture = FindPicture( name, length - 6 );
			if ( !tilePicture || ( picture && picture != tilePicture ) || tile < 0 || tile >= 6 || tiles[ tile ].pixels )
				return;
			picture = tilePicture;

			auto* bytes = static_cast<TUINT8*>( info.pData.Get() );
			if ( !bytes || info.uiDataSize < 128 || memcmp( bytes, "DDS ", 4 ) != 0 || ReadDDS32( bytes, 84 ) != 0 )
				return;
			const TINT bits = ReadDDS32( bytes, 88 );
			const TINT tileWidth = ReadDDS32( bytes, 16 );
			if ( ( bits != 24 && bits != 32 ) || tileWidth != ( tile % 3 == 2 ? 128 : 256 ) ||
			     ReadDDS32( bytes, 12 ) != 256 || info.uiDataSize < TUINT( 128 + tileWidth * 256 * ( bits / 8 ) ) )
				return;
			tiles[ tile ] = { bytes + 128, tileWidth, bits / 8 };
		}

		const TBOOL bHasGoldPlus = T2String8::CompareNoCase( picture->name, "bkg_Barn_Pool", 13 ) == 0;
		auto pixel = [&]( TINT x, TINT y ) {
			return tiles[ y / tileSize * 3 + x / tileSize ].Pixel( x % tileSize, y % tileSize );
		};
		auto mirror = [&]( TINT x, TINT y, const TUINT8* colour ) {
			// Original tiles overlap by one pixel. Keep their shared edges in sync.
			const TINT col = x / tileSize, row = y / tileSize;
			const TBOOL mirrorX = col > 0 && x % tileSize == 0;
			const TBOOL mirrorY = row > 0 && y % tileSize == 0;
			if ( mirrorX ) memcpy( tiles[ row * 3 + col - 1 ].Pixel( tileSize, y % tileSize ), colour, 3 );
			if ( mirrorY ) memcpy( tiles[ ( row - 1 ) * 3 + col ].Pixel( x % tileSize, tileSize ), colour, 3 );
			if ( mirrorX && mirrorY ) memcpy( tiles[ ( row - 1 ) * 3 + col - 1 ].Pixel( tileSize, tileSize ), colour, 3 );
		};
		CaptionEdges* pEdges = const_cast<CaptionEdges*>( FindCaptionEdges( picture ) );
		if ( !pEdges ) pEdges = &s_aCaptionEdges[ s_iNextCaptionEdges++ % TARRAYSIZE( s_aCaptionEdges ) ];
		pEdges->picture = picture;
		for ( TINT i = 0; i < picture->count && i < TINT( TARRAYSIZE( pEdges->x ) ); ++i )
		{
			const auto& r  = picture->prompts[ i ];
			const TINT  y1 = std::max( 1, r.y1 * 2 ), y2 = std::min( height - 1, r.y2 * 2 );
			pEdges->x[ i ] = -1;
			for ( TINT x = r.x2 * 2; r.glyph && x < std::min( width - 1, r.x2 * 2 + 200 ) && pEdges->x[ i ] < 0; ++x )
			{
				TINT n = 0;
				for ( TINT y = y1; y < y2; ++y )
					n += IsGold( pixel( x, y ) );
				if ( n >= 2 ) pEdges->x[ i ] = x;
			}
			// The rectangle may reach into its caption: walk back to where the caption starts,
			// bridging letter gaps of up to 10 columns.
			const TBOOL bInside = r.glyph && pEdges->x[ i ] >= 0 && pEdges->x[ i ] <= r.x2 * 2 + 10;
			for ( TINT x = pEdges->x[ i ] - 1, gap = 0; bInside && x > r.x1 * 2 && gap <= 10; --x )
			{
				TINT n = 0;
				for ( TINT y = y1; y < y2; ++y )
					n += IsGold( pixel( x, y ) );
				if ( n >= 2 ) { pEdges->x[ i ] = x; gap = 0; }
				else ++gap;
			}
			pEdges->left[ i ] = -1;
			for ( TINT x = r.x1 * 2; r.glyph && x > std::max( 1, r.x1 * 2 - 120 ) && pEdges->left[ i ] < 0; --x )
			{
				// Middle rows only: a neighbouring row's caption must not read as a sentence start.
				TINT n = 0;
				for ( TINT y = y1 + ( y2 - y1 ) / 4; y < y2 - ( y2 - y1 ) / 4; ++y )
					n += IsGold( pixel( x, y ) );
				if ( n >= 2 ) pEdges->left[ i ] = x;
			}
		}

		const TBOOL bShadedRows = IsCardFamily( *picture, "bkg_Chasing_Chicks" ) ||
		                           IsCardFamily( *picture, "bkg_SIM_How_to_Move" ) || IsBicycleCard( *picture );
		RepairPaper( *picture, width, height, bShadedRows, bHasGoldPlus, pixel, mirror );
	}

	void Draw( const TCHAR* a_szPicture, T2GUIRenderer* a_pRenderer )
	{
		if ( !a_szPicture ) return;
		const auto* picture = FindPicture( a_szPicture, strlen( a_szPicture ) );
		if ( !picture ) return;

		const TFLOAT        aspectScale = SwitchPrompts::GetHorizontalScale( 638.0f, 477.0f );
		const CaptionEdges* pEdges      = FindCaptionEdges( picture );
		const TBOOL bControlColumn = IsCardFamily( *picture, "bkg_SIM_inventory" ) ||
		                            IsCardFamily( *picture, "bkg_SIM_text_messages" ) || IsCardFamily( *picture, "bkg_Barn_Pool" );
		const TBOOL bBar = IsCardFamily( *picture, "bkg_Barntender" );
		const TBOOL bWhack = IsCardFamily( *picture, "bkg_Whack_a_Rack" );
		const TBOOL bSunglasses = IsCardFamily( *picture, "bkg_SIM_sunglasses" );
		const TBOOL bBicycle = IsBicycleCard( *picture );
		TINT trickColumn = 320;
		if ( bBicycle )
			for ( TINT i = 0; i < picture->count; ++i )
				if ( picture->prompts[ i ].glyph == ZL || picture->prompts[ i ].glyph == ZR )
					trickColumn = std::min( trickColumn, picture->prompts[ i ].x2 );
		for ( TINT i = 0; i < picture->count; ++i )
		{
			const auto& r = picture->prompts[ i ];
			if ( !r.glyph ) continue;
			const TINT buttons[] = { r.glyph, r.second, r.third };
			const TINT count = r.third ? 3 : ( r.second ? 2 : 1 );
			constexpr TFLOAT gap = 5.0f;
			TFLOAT height = std::clamp( ( r.y2 - r.y1 ) * 1.28f, 25.0f, 33.0f );
			TFLOAT widths[ 3 ];
			TFLOAT totalWidth = 0.0f;
			for ( TINT n = 0; n < count; ++n )
			{
				widths[ n ] = SwitchPrompts::GetWidth( SwitchPrompts::Glyph( buttons[ n ] ), height ) * aspectScale;
				totalWidth += widths[ n ];
			}
			const TFLOAT gaps = ( count - 1 ) * gap;
			const TFLOAT fit = std::min( 1.0f, ( ( r.x2 - r.x1 ) * 2.0f - gaps ) / totalWidth );
			height *= fit;
			TFLOAT centreX = bControlColumn ? 2.0f * r.x2 - 22.0f : TFLOAT( r.x1 + r.x2 );
			if ( bSunglasses && i < 3 )
				centreX = 2.0f * r.x1 + 7.0f + totalWidth * fit * 0.5f;
			if ( bBicycle && ( r.glyph == ZL || r.glyph == ZR ) )
				centreX = 2.0f * trickColumn - 24.0f;
			if ( bBar ) centreX = 2.0f * r.x2 - 20.0f;
			if ( bWhack ) centreX = 2.0f * r.x1 - 20.0f;
			// Next to the caption, when the caption is right of the glyph's default place
			const TBOOL bPlaced = bWhack || ( bSunglasses && i < 3 ) || ( bBicycle && ( r.glyph == ZL || r.glyph == ZR ) );
			if ( !bPlaced && pEdges && i < TINT( TARRAYSIZE( pEdges->x ) ) && pEdges->x[ i ] > 0 )
			{
				// Between the two parts of a sentence ("Press [A] to..."), otherwise right next to the caption
				if ( pEdges->left[ i ] > 0 )
					centreX = ( pEdges->left[ i ] + pEdges->x[ i ] ) * 0.5f;
				else
					centreX = std::max( centreX, pEdges->x[ i ] - 12.0f - ( totalWidth * fit + gaps ) * 0.5f );
			}
			TFLOAT x = centreX - 319.0f - ( totalWidth * fit + gaps ) * 0.5f;
			TFLOAT y = r.y1 + r.y2 - 239.5f - height * 0.5f;
			if ( bBicycle && r.glyph == RS ) y -= 17.0f;
			if ( bBar && r.glyph == LS ) y += ( r.y2 - r.y1 ) * 0.38f;
			if ( bWhack ) y += r.y2 - r.y1 + 10.0f;
			for ( TINT n = 0; n < count; ++n )
			{
				const auto glyph = SwitchPrompts::Glyph( buttons[ n ] );
				const TFLOAT width = widths[ n ] * fit;
				// Match the warm face, dark outline and down-right shadow of the painted captions.
				a_pRenderer->SetColour( 0x80352317 );
				SwitchPrompts::Draw( a_pRenderer, glyph, x + 1.7f, y + 2.8f, width, height );
				a_pRenderer->SetColour( 0xFF3A291D );
				constexpr TFLOAT edge = 1.45f;
				SwitchPrompts::Draw( a_pRenderer, glyph, x - edge, y, width, height );
				SwitchPrompts::Draw( a_pRenderer, glyph, x + edge, y, width, height );
				SwitchPrompts::Draw( a_pRenderer, glyph, x, y - edge, width, height );
				SwitchPrompts::Draw( a_pRenderer, glyph, x, y + edge, width, height );
				a_pRenderer->SetColour( 0xFFFFF1CB );
				SwitchPrompts::Draw( a_pRenderer, glyph, x, y, width, height );
				x += width + gap;
			}
		}
		a_pRenderer->SetColour( 0xFFFFFFFF );
	}
}
#endif
