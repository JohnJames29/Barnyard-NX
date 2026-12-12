# Barnyard-NX: builds the Switch button glyph overrides (32-bit TGA) from the Kenney Input Prompts PNGs (CC0).
# The game's texture override loader (AMaterialLibrary, Data\Textures\<name>) replaces the original glyph textures.
# Mapping follows the Switch input mapping (TPad_Switch, by label): Xbox/GameCube A and PS2 cross = Switch A,
# B / circle = B, X / square = X, Y / triangle = Y; the PC arrow keys = D-pad. enter_icon is the world-space door arrow, not a prompt: never replace it.
# Usage: make-glyphs.ps1 <folder with switch_button_a/b/x/y.png> <output folder>
param( [string]$Src, [string]$Out )
Add-Type -AssemblyName System.Drawing

$map = @{
	'a' = @( 'gc_A', 'gc_A_sm', 'ps2_cross', 'ps2_cross_big', 'ps2_cross_big_old', 'ps2_cross_big_lit' )
	'b' = @( 'gc_B', 'gc_B_sm', 'ps2_circle', 'ps2_circle_big', 'ps2_circle_big_old', 'ps2_circle_big_lit' )
	'x' = @( 'gc_X', 'gc_X_sm', 'ps2_squ', 'ps2_squ_big', 'ps2_squ_big_old', 'ps2_squ_big_lit' )
	'dpad' = @( 'PC_Arrow_Keys' )
	'y' = @( 'gc_Y', 'gc_Y_sm', 'ps2_tri', 'ps2_tri_big', 'ps2_tri_big_old', 'ps2_tri_big_lit' )
}

New-Item -ItemType Directory -Force $Out | Out-Null

foreach ( $k in $map.Keys )
{
	$bmp = [System.Drawing.Bitmap]::FromFile( ( Join-Path $Src $( if ( $k -eq 'dpad' ) { "switch_dpad.png" } else { "switch_button_$k.png" } ) ) )
	$w = $bmp.Width; $h = $bmp.Height
	$ms = New-Object System.IO.MemoryStream
	$hdr = New-Object byte[] 18
	$hdr[2] = 2                                  # uncompressed true colour
	$hdr[12] = $w -band 0xFF; $hdr[13] = $w -shr 8
	$hdr[14] = $h -band 0xFF; $hdr[15] = $h -shr 8
	$hdr[16] = 32; $hdr[17] = 0x08               # 32 bpp, 8 alpha bits, bottom-left origin
	$ms.Write( $hdr, 0, 18 )
	for ( $y = $h - 1; $y -ge 0; $y-- )
	{
		for ( $x = 0; $x -lt $w; $x++ )
		{
			$c = $bmp.GetPixel( $x, $y )
			$ms.WriteByte( $c.B ); $ms.WriteByte( $c.G ); $ms.WriteByte( $c.R ); $ms.WriteByte( $c.A )
		}
	}
	$bmp.Dispose()
	$bytes = $ms.ToArray()
	foreach ( $n in $map[$k] ) { [System.IO.File]::WriteAllBytes( ( Join-Path $Out "$n.tga" ), $bytes ) }
}
