// Copies a Barnyard-NX release build into the installer site and rewrites manifest.json.
// Usage (from the repository root): node web/update-release.mjs [path/to/Barnyard-NX.nro]
// Default NRO: build-switch-final/Barnyard-NX.nro. The version comes from BNX_VERSION in nx/CMakeLists.txt.
import { createHash } from 'node:crypto';
import { mkdirSync, readFileSync, readdirSync, writeFileSync, existsSync, rmSync } from 'node:fs';
import { dirname, join } from 'node:path';
import { fileURLToPath } from 'node:url';

const web = dirname( fileURLToPath( import.meta.url ) );
const repo = join( web, '..' );
const nro = process.argv[2] || join( repo, 'build-switch-final', 'Barnyard-NX.nro' );
const version = /set\(\s*BNX_VERSION\s+"([^"]+)"/.exec( readFileSync( join( repo, 'nx', 'CMakeLists.txt' ), 'utf8' ) )[1];

const release = join( web, 'release' );
rmSync( release, { recursive: true, force: true } );

// [ source, path served by the site, path under switch/Barnyard-NX/ ]
const files = [ [ nro, 'release/Barnyard-NX.nro', 'Barnyard-NX.nro' ] ];
const glyphs = join( repo, 'nx', 'glyphs', 'Misc' );
for ( const f of readdirSync( glyphs ).filter( f => f.toLowerCase().endsWith( '.tga' ) ).sort() )
	files.push( [ join( glyphs, f ), `release/Data/Textures/Misc/${f}`, `Data/Textures/Misc/${f}` ] );
files.push( [ join( repo, 'License.md' ), 'release/licenses/OpenBarnyard-License.md', 'licenses/OpenBarnyard-License.md' ] );
files.push( [ join( repo, 'nx', 'glyphs', 'License-Kenney.txt' ), 'release/licenses/Kenney-Input-Prompts-CC0.txt', 'licenses/Kenney-Input-Prompts-CC0.txt' ] );
files.push( [ join( repo, 'docs', 'third-party-notices.md' ), 'release/licenses/Third-Party-Notices.md', 'licenses/Third-Party-Notices.md' ] );
const thirdParty = join( repo, 'docs', 'third-party' );
for ( const f of readdirSync( thirdParty ).sort() )
	files.push( [ join( thirdParty, f ), `release/licenses/third-party/${f}`, `licenses/third-party/${f}` ] );

const manifestPath = join( web, 'manifest.json' );
const old = existsSync( manifestPath ) ? JSON.parse( readFileSync( manifestPath, 'utf8' ) ) : {};
const manifest = { version, source: old.source || 'https://github.com/JohnJames29/Barnyard-NX', files: [] };
for ( const [ src, path, target ] of files ) {
	const data = /\.(md|txt)$/i.test( src )
		? Buffer.from( readFileSync( src, 'utf8' ).replace( /\r\n/g, '\n' ).replace( /[ \t]+$/gm, '' ).trimEnd() + '\n' )
		: readFileSync( src );
	mkdirSync( dirname( join( web, path ) ), { recursive: true } );
	writeFileSync( join( web, path ), data );
	manifest.files.push( { path, target, size: data.length, sha256: createHash( 'sha256' ).update( data ).digest( 'hex' ) } );
}
writeFileSync( manifestPath, JSON.stringify( manifest, null, '\t' ) + '\n' );
console.log( `Barnyard-NX ${version}: ${manifest.files.length} files, NRO sha256 ${manifest.files[0].sha256}` );
