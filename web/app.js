// Barnyard-NX installer. Everything runs in the browser; selected game files are only read locally.
// SPDX-License-Identifier: MIT
'use strict';

const ROOT = 'switch/Barnyard-NX/';

// The seven languages Barnyard-NX supports, by locale file. Japanese is left out: the fonts have no Japanese glyphs.
const LANGS = [
	[ 'eng-uk', 'English (UK)' ], [ 'eng', 'English (US)' ], [ 'nld', 'Nederlands' ], [ 'ger', 'Deutsch' ],
	[ 'ita', 'Italiano' ], [ 'spa', 'Español' ], [ 'fre', 'Français' ],
];

// Essential game data. Missing any of these is an error: the game cannot start or load its world without them.
// Everything else is copied as it is found, so patched, modded and regional copies work.
const REQUIRED_FILES = [ 'lib_startup.trb', 'lib_frontend.trb', 'lib_maingame.trb', 'lib_mainfreeunits.trb', 'QuestLst.trb', 'GameTimeFXSettings.trb' ];
const REQUIRED_DIRS = [ 'Assets', 'GUI', 'Matlibs', 'Models', 'ModelTypes', 'Networks', 'Quests', 'ScriptedSequence', 'Sound', 'Sound/FSB', 'Terrain', 'Units' ];
const MAGIC = { trb: 'TSFL', ttl: 'TSFL', tkl: 'TSFL', trz: 'TSFL', fsb: 'FSB', bik: 'BIK' };
const COMPLETE_COUNT = 5393; // files in Data of the PC release
const JUNK = /^(thumbs\.db|desktop\.ini|\.ds_store|\._.*)$/i;

const $ = id => document.getElementById( id );
let manifest = null;
let game = null; // { files: [ { rel, file } ], ok } from the last scan

function mode() { return document.querySelector( 'input[name=mode]:checked' ).value; }
function fmtSize( n ) { return n >= 1 << 30 ? ( n / ( 1 << 30 ) ).toFixed( 2 ) + ' GB' : ( n / ( 1 << 20 ) ).toFixed( 1 ) + ' MB'; }
function esc( s ) { return String( s ).replace( /[&<>"]/g, c => ( { '&': '&amp;', '<': '&lt;', '>': '&gt;', '"': '&quot;' } )[c] ); }

async function init() {
	try {
		manifest = await ( await fetch( 'manifest.json', { cache: 'no-cache' } ) ).json();
		$( 'version' ).textContent = manifest.version;
		if ( manifest.source ) $( 'sourceLink' ).href = manifest.source;
	} catch ( e ) {
		$( 'version' ).textContent = 'unknown';
		showDone( 'err', 'Could not load the release information (manifest.json). Reload the page; if it keeps failing, the site may be updating.' );
	}
	if ( window.showDirectoryPicker ) { $( 'sdBtn' ).hidden = false; $( 'sdHint' ).hidden = false; }
	document.querySelectorAll( 'input[name=mode]' ).forEach( r => r.addEventListener( 'change', updateUI ) );
	$( 'folder' ).addEventListener( 'change', e => scan( Array.from( e.target.files ) ) );
	$( 'zipBtn' ).addEventListener( 'click', () => run( buildZip ) );
	$( 'sdBtn' ).addEventListener( 'click', () => run( writeSD ) );
	updateUI();
}

function updateUI() {
	const full = mode() === 'full';
	$( 'sourceBox' ).hidden = !full;
	$( 'outStep' ).textContent = full ? '3' : '2';
	const ready = manifest && ( !full || ( game && game.ok ) );
	$( 'zipBtn' ).disabled = $( 'sdBtn' ).disabled = !ready;
}

//-----------------------------------------------------------------------------
// Checking the selected game folder
//-----------------------------------------------------------------------------
async function readMagic( file ) {
	return new TextDecoder( 'latin1' ).decode( await file.slice( 0, 4 ).arrayBuffer() );
}

async function scan( files ) {
	game = null;
	updateUI();
	const report = $( 'report' );
	report.hidden = false;
	report.innerHTML = '<div class="msg info">Checking your files…</div>';
	const errors = [], warnings = [], infos = [];

	// The Data folder is the one holding lib_startup.trb and Locale, wherever it is in the selection.
	// (Data/Assets and Data/ModelTypes/Libs have their own lib_startup.trb, without Locale.)
	const paths = files.map( f => f.webkitRelativePath || f.name );
	const dirs = new Set( paths.map( p => p.toLowerCase().replace( /[^/]*$/, '' ) ) );
	let anchors = paths.filter( p => /(^|\/)lib_startup\.trb$/i.test( p ) ).sort( ( a, b ) => a.length - b.length );
	const withLocale = anchors.filter( p => dirs.has( p.toLowerCase().replace( /lib_startup\.trb$/, '' ) + 'locale/' ) );
	if ( withLocale.length ) anchors = withLocale;
	if ( !anchors.length ) {
		report.innerHTML = msg( 'err', 'No Barnyard game data found in this folder. Choose the Barnyard installation folder (the one that contains <code>Data</code>) or the <code>Data</code> folder itself.' );
		return;
	}
	if ( anchors.length > 1 ) warnings.push( `This folder holds more than one copy of the game data. Using <code>${esc( anchors[0].replace( /lib_startup\.trb$/i, '' ) )}</code>.` );
	const prefix = anchors[0].slice( 0, anchors[0].length - 'lib_startup.trb'.length );

	const list = [];
	for ( const f of files ) {
		const p = f.webkitRelativePath || f.name;
		if ( !p.startsWith( prefix ) || JUNK.test( f.name ) ) continue;
		list.push( { rel: p.slice( prefix.length ), file: f } );
	}
	const byLower = new Map( list.map( e => [ e.rel.toLowerCase(), e ] ) );
	const total = list.reduce( ( n, e ) => n + e.file.size, 0 );

	for ( const name of REQUIRED_FILES )
		if ( !byLower.has( name.toLowerCase() ) ) errors.push( `Missing essential file <code>Data/${name}</code>.` );
	for ( const dir of REQUIRED_DIRS ) {
		const d = dir.toLowerCase() + '/';
		if ( !list.some( e => e.rel.toLowerCase().startsWith( d ) ) ) errors.push( `Missing or empty folder <code>Data/${dir}</code>.` );
	}

	// File formats. Console versions use big-endian files (TSFB) that the PC-based port cannot read.
	const checked = list.filter( e => MAGIC[e.rel.split( '.' ).pop().toLowerCase()] );
	const odd = [];
	let consoleData = false;
	for ( let i = 0; i < checked.length; i += 64 ) {
		const batch = checked.slice( i, i + 64 );
		const magics = await Promise.all( batch.map( e => readMagic( e.file ) ) );
		batch.forEach( ( e, j ) => {
			const want = MAGIC[e.rel.split( '.' ).pop().toLowerCase()];
			if ( magics[j].startsWith( want ) ) return;
			if ( magics[j] === 'TSFB' ) consoleData = true;
			odd.push( e.rel );
		} );
	}
	const requiredOdd = odd.filter( r => REQUIRED_FILES.some( n => n.toLowerCase() === r.toLowerCase() ) );
	if ( consoleData ) errors.push( 'These look like files from a console version of Barnyard. Barnyard-NX needs the Windows PC version.' );
	else if ( requiredOdd.length ) errors.push( `Essential files are not in the expected format: ${requiredOdd.map( r => `<code>${esc( r )}</code>` ).join( ', ' )}. They may be damaged; try a fresh copy from your installation.` );
	else if ( odd.length ) warnings.push( `${odd.length} file(s) are not in the usual format (for example <code>${esc( odd[0] )}</code>). They may be modified or damaged. They are included as they are; if the game stops when loading something, replace them from your original installation.` );

	// Languages. The game starts in English (UK); if a regional copy lacks that locale, use another one in its place.
	const langs = LANGS.map( ( [ code, label ] ) => ( { code, label, found: byLower.has( `locale/${code}.trb` ) } ) );
	const extra = [];
	if ( !langs[0].found ) {
		const sub = langs.find( l => l.found );
		if ( sub ) {
			extra.push( { rel: 'Locale/eng-uk.trb', file: byLower.get( `locale/${sub.code}.trb` ).file } );
			warnings.push( `<code>Locale/eng-uk.trb</code> is missing, so the game will start in ${sub.label}. This regional setup has not been tested.` );
		} else errors.push( 'No supported language files found in <code>Data/Locale</code>.' );
	}
	if ( !list.some( e => /^movies\/.+\.bik$/i.test( e.rel ) ) ) warnings.push( 'No movies found in <code>Data/Movies</code>. Cutscene movies will be missing.' );
	if ( list.length < COMPLETE_COUNT * 0.9 ) warnings.push( `Only ${list.length} files found; a complete installation has about ${COMPLETE_COUNT}. If something is missing, the game may stop when it needs it.` );

	infos.push( `${list.length} files, ${fmtSize( total )}.` );
	game = { files: list.concat( extra ), ok: errors.length === 0 };

	let html = '';
	if ( game.ok ) html += msg( 'ok', warnings.length ? 'Your game files can be used. Please read the notes below.' : 'Your game files look good.' );
	html += errors.map( m => msg( 'err', m ) ).join( '' ) + warnings.map( m => msg( 'warn', m ) ).join( '' );
	html += msg( 'info', infos.join( ' ' ) + '<div class="langs">' + langs.map( l => `<span class="lang${l.found ? '' : ' missing'}">${l.label}</span>` ).join( '' ) + '</div>' );
	report.innerHTML = html;
	updateUI();
}

function msg( kind, html ) { return `<div class="msg ${kind}">${html}</div>`; }

//-----------------------------------------------------------------------------
// Building the package
//-----------------------------------------------------------------------------
// Files of the Barnyard-NX release (program, glyph overrides, licenses), fetched from this site and checked.
async function fetchRelease() {
	const out = [];
	for ( const f of manifest.files ) {
		const res = await fetch( f.path, { cache: 'no-cache' } );
		if ( !res.ok ) throw new Error( `Could not download ${f.path} (${res.status}).` );
		const blob = await res.blob();
		const hash = Array.from( new Uint8Array( await crypto.subtle.digest( 'SHA-256', await blob.arrayBuffer() ) ), b => b.toString( 16 ).padStart( 2, '0' ) ).join( '' );
		if ( hash !== f.sha256 ) throw new Error( `${f.path} did not download correctly (checksum mismatch). Reload the page and try again.` );
		out.push( { rel: f.target, file: blob, release: true } );
	}
	return out;
}

// Everything that goes under switch/Barnyard-NX/. Release files win over game files at the same path.
async function packageEntries() {
	const release = await fetchRelease();
	if ( mode() !== 'full' ) return release;
	const taken = new Set( release.map( e => e.rel.toLowerCase() ) );
	const data = game.files.map( e => ( { rel: 'Data/' + e.rel, file: e.file } ) ).filter( e => !taken.has( e.rel.toLowerCase() ) );
	return release.concat( data );
}

function progress( done, total, text ) {
	$( 'progress' ).hidden = false;
	$( 'barFill' ).style.width = ( total ? Math.min( 100, done / total * 100 ) : 0 ).toFixed( 1 ) + '%';
	$( 'progressText' ).textContent = text;
}

async function run( fn ) {
	$( 'zipBtn' ).disabled = $( 'sdBtn' ).disabled = true;
	$( 'done' ).hidden = true;
	try { await fn(); }
	catch ( e ) { if ( e.name !== 'AbortError' ) showDone( 'err', esc( e.message || e ) ); }
	updateUI();
}

function showDone( kind, html ) { $( 'done' ).hidden = false; $( 'done' ).innerHTML = msg( kind, html ); }

async function buildZip() {
	progress( 0, 1, 'Downloading Barnyard-NX…' );
	const entries = await packageEntries();
	const total = entries.reduce( ( n, e ) => n + e.file.size, 0 );
	const zip = new ZipBuilder();
	let done = 0;
	for ( const e of entries ) {
		const crc = await crc32Blob( e.file, n => { done += n; progress( done, total, `Preparing ${fmtSize( done )} of ${fmtSize( total )}…` ); } );
		zip.add( ROOT + e.rel, e.file, crc );
	}
	const blob = zip.finish();
	const a = document.createElement( 'a' );
	a.href = URL.createObjectURL( blob );
	a.download = `Barnyard-NX-${manifest.version}${mode() === 'full' ? '' : '-update'}.zip`;
	document.body.appendChild( a );
	a.click();
	a.remove();
	progress( 1, 1, 'Done.' );
	showDone( 'ok', `<strong>${esc( a.download )}</strong> (${fmtSize( blob.size )}) is being saved. Extract it to the root of your SD card and replace existing files when asked. Your saves are kept.` );
}

async function subDir( dir, path ) {
	for ( const part of path ) dir = await dir.getDirectoryHandle( part, { create: true } );
	return dir;
}

async function writeSD() {
	let dir = await window.showDirectoryPicker( { id: 'bnx-sd', mode: 'readwrite' } );
	// Accept the SD root, its switch folder or the Barnyard-NX folder itself.
	if ( dir.name.toLowerCase() === 'switch' ) dir = await subDir( dir, [ 'Barnyard-NX' ] );
	else if ( dir.name.toLowerCase() !== 'barnyard-nx' ) dir = await subDir( dir, [ 'switch', 'Barnyard-NX' ] );

	progress( 0, 1, 'Downloading Barnyard-NX…' );
	const entries = await packageEntries();
	const total = entries.reduce( ( n, e ) => n + e.file.size, 0 );
	let done = 0, skipped = 0;
	for ( const e of entries ) {
		const parts = e.rel.split( '/' );
		const name = parts.pop();
		const target = await subDir( dir, parts );
		if ( !e.release ) {
			// Game files already on the card with the same size are kept, so updates only write what changed.
			try {
				const old = await ( await target.getFileHandle( name ) ).getFile();
				if ( old.size === e.file.size ) { done += e.file.size; skipped++; continue; }
			} catch ( _ ) { /* not there yet */ }
		}
		const w = await ( await target.getFileHandle( name, { create: true } ) ).createWritable();
		await w.write( e.file );
		await w.close();
		done += e.file.size;
		progress( done, total, `Writing ${fmtSize( done )} of ${fmtSize( total )}… (${e.rel})` );
	}
	progress( 1, 1, 'Done.' );
	showDone( 'ok', `Barnyard-NX ${esc( manifest.version )} is on the card${skipped ? ` (${skipped} game files were already there)` : ''}. Eject the SD card safely before removing it.` );
}

init();
