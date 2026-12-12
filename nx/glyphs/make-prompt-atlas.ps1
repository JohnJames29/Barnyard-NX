param(
	[Parameter(Mandatory)][string]$KenneyZip,
	[string]$Output = (Join-Path $PSScriptRoot 'switch-prompts.tga')
)

$ErrorActionPreference = 'Stop'
Add-Type -AssemblyName System.Drawing
Add-Type -AssemblyName System.IO.Compression.FileSystem

# TInputDeviceController doodads in order, starting with BUTTON_DPAD_UP.
$names = @(
	'dpad_up', 'dpad_right', 'dpad_down', 'dpad_left',
	'button_minus', 'button_plus', 'stick_l_press', 'stick_r_press',
	'button_y', 'button_b', 'button_a', 'button_x', 'button_l', 'button_zl', 'button_r', 'button_zr',
	'stick_l_up', 'stick_l_right', 'stick_l_down', 'stick_l_left',
	'stick_r_up', 'stick_r_right', 'stick_r_down', 'stick_r_left', 'stick_l', 'stick_r', 'dpad'
)

$zip = [IO.Compression.ZipFile]::OpenRead((Resolve-Path $KenneyZip))
$atlas = [Drawing.Bitmap]::new(512, 256, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
$graphics = [Drawing.Graphics]::FromImage($atlas)
$graphics.InterpolationMode = [Drawing.Drawing2D.InterpolationMode]::HighQualityBicubic
try {
	for ($i = 0; $i -lt $names.Count; $i++) {
		$stream = $zip.GetEntry("Nintendo Switch/Default/switch_$($names[$i]).png").Open()
		$bitmap = [Drawing.Bitmap]::new($stream)
		try {
			$x = ($i % 8) * 64 + 2
			$y = [Math]::Floor($i / 8) * 64 + 2
			$graphics.DrawImage($bitmap, [int]$x, [int]$y, 60, 60)
		} finally {
			$bitmap.Dispose()
			$stream.Dispose()
		}
	}
	$bounds = [Drawing.Rectangle]::new(0, 0, $atlas.Width, $atlas.Height)
	$bitmapData = $atlas.LockBits($bounds, [Drawing.Imaging.ImageLockMode]::ReadOnly, [Drawing.Imaging.PixelFormat]::Format32bppArgb)
	try {
		# Uncompressed top-origin BGRA, the OpenGL texture loader's native override format.
		$header = [byte[]]::new(18)
		$header[2] = 2
		$header[13] = 2
		$header[15] = 1
		$header[16] = 32
		$header[17] = 0x28
		$bgra = [byte[]]::new($atlas.Width * $atlas.Height * 4)
		[Runtime.InteropServices.Marshal]::Copy($bitmapData.Scan0, $bgra, 0, $bgra.Length)
		[IO.File]::WriteAllBytes($Output, [byte[]]($header + $bgra))
	} finally {
		$atlas.UnlockBits($bitmapData)
	}
} finally {
	$graphics.Dispose()
	$atlas.Dispose()
	$zip.Dispose()
}
