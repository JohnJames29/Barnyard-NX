#pragma once
// Barnyard-NX: Options > Graphics. The settings are kept in sdmc:/switch/Barnyard-NX/graphics.ini, not in the save,
// so saves stay compatible with every version. The defaults are the original graphics at 30 FPS.

namespace SwitchGraphics
{

enum PRESET
{
	PRESET_PERFORMANCE,
	PRESET_ORIGINAL,
	PRESET_ENHANCED,
	PRESET_CUSTOM,
	PRESET_NUMOF
};

struct Settings
{
	TINT  iFrameRate       = 30;    // 30 or 60
	TBOOL bFPSCounter      = TFALSE;
	TINT  iRenderDistance  = 100;   // percent of the original distances (applied when the world is loaded)
	TBOOL bHighDetailGrass = TTRUE; // TFALSE draws the grass as a plain world mesh (applied when the world is loaded)
	TINT  iResolution      = 100;   // percent of the native size (1920x1080 docked, 1280x720 handheld)
	TINT  iAnisotropy      = 1;     // 1 = trilinear only
	TINT  iMSAA            = 0;     // samples, 0 = off

	TBOOL operator==( const Settings& a_rOther ) const;
};

// The values the menu offers
constexpr TINT FRAME_RATES[]      = { 30, 60 };
constexpr TINT RENDER_DISTANCES[] = { 75, 100, 125, 150 };
constexpr TINT RESOLUTIONS[]      = { 67, 83, 100 };
constexpr TINT ANISOTROPIES[]     = { 1, 2, 4, 8, 16 };
constexpr TINT MSAA_SAMPLES[]     = { 0, 4 }; // 2x is left out: Ryujinx draws it wrongly, so it could not be verified

Settings&       Get();
const Settings& GetApplied();

// The quality settings of a preset (the frame rate limit and the FPS counter are kept)
Settings GetPreset( PRESET a_ePreset, const Settings& a_rBase );
PRESET   FindPreset( const Settings& a_rSettings );

// Reads graphics.ini (the defaults if it's missing or invalid), at boot
void Load();
TBOOL Save();

// Applies the frame rate limit, the scene target (resolution, MSAA) and the texture filtering now. The render
// distance and the grass detail are read when the world is loaded.
void Apply();

// Values the GPU supports (the menu skips the others)
TBOOL IsAnisotropySupported( TINT a_iAnisotropy );
TBOOL IsMSAASupported( TINT a_iSamples );

// Called every frame by the renderer: the scene target around the 3D scene, the FPS counter
void BeginScene();
void EndScene();
void UpdateFPSCounter();

} // namespace SwitchGraphics
