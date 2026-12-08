// FILE: MenuAccess.cpp ///////////////////////////////////////////////////////////////////////////
// Accessibility mod: speaks the menus and lets them be used from the keyboard. See MenuAccess.h.
//
// Each frame while a menu is up, the visible windows of the current screen are walked and turned
// into a flat list of items (buttons, check boxes, sliders, lists, drop-downs, edit boxes and plain
// text), sorted top to bottom, then left to right. A plain text that sits just left of or just
// above a control with no text of its own becomes that control's name. When the set of items
// changes and stays the same for a moment, the new screen is announced.
//
// Stored window pointers are only used after they are found again in a freshly built list, so a
// window the game destroyed is never touched.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/MenuAccess.h"
#include "GameClient/AccessSpeech.h"

#include "Common/AudioEventRTS.h"
#include "Common/GameAudio.h"
#include "Common/NameKeyGenerator.h"
#include "GameClient/Gadget.h"
#include "GameClient/GadgetCheckBox.h"
#include "GameClient/GadgetComboBox.h"
#include "GameClient/GadgetListBox.h"
#include "GameClient/GadgetPushButton.h"
#include "GameClient/GadgetRadioButton.h"
#include "GameClient/GadgetSlider.h"
#include "GameClient/GadgetStaticText.h"
#include "GameClient/GadgetTextEntry.h"
#include "GameClient/GameWindow.h"
#include "GameClient/GameWindowManager.h"
#include "GameClient/InGameUI.h"
#include "GameClient/KeyDefs.h"
#include "GameClient/Shell.h"
#include "GameClient/WindowLayout.h"

#include <algorithm>
#include <cctype>
#include <cstdlib>
#include <cwctype>
#include <string>
#include <vector>
#include <windows.h>

namespace
{

enum Kind { K_TEXT, K_BUTTON, K_CHECK, K_RADIO, K_SLIDER, K_LIST, K_COMBO, K_ENTRY, K_PROGRESS };

struct Item
{
	GameWindow *win;
	Kind kind;
	Int x, y, w, h;
	std::wstring label;	///< the item's own text, or the text that labels it
	Bool usedAsLabel;			///< plain text that names another item; skipped when moving
};

std::vector<Item> g_items;
GameWindow *g_current = nullptr;
std::wstring g_screenName;
std::vector<GameWindow *> g_signature;
UnsignedInt g_signatureTime = 0;
Bool g_settled = TRUE;
Bool g_wasActive = FALSE;
Int g_mouseX = -1, g_mouseY = -1;
std::vector<UnsignedByte> g_swallowUp;	///< keys whose press we used; their release is hidden too

const UnsignedInt SETTLE_MS = 250;

// ------------------------------------------------------------------------------------------------
// text helpers
// ------------------------------------------------------------------------------------------------

std::wstring widen( const char *s )
{
	std::wstring out;
	for( ; s && *s; ++s )
		out += (wchar_t)(unsigned char)*s;
	return out;
}

/// Plain words for speech: no '&' hotkey marks, no line breaks, single spaces.
std::wstring clean( const std::wstring &in )
{
	std::wstring out;
	for( size_t i = 0; i < in.size(); ++i )
	{
		wchar_t c = in[ i ];
		if( c == L'&' )
		{
			if( i + 1 < in.size() && in[ i + 1 ] == L'&' )
				++i;
			else
				continue;
		}
		if( c == L'\n' || c == L'\r' || c == L'\t' )
			c = L' ';
		if( c == L' ' && ( out.empty() || out.back() == L' ' ) )
			continue;
		out += c;
	}
	while( !out.empty() && out.back() == L' ' )
		out.pop_back();
	return out;
}

std::wstring clean( const UnicodeString &text )
{
	if( text.isEmpty() )
		return std::wstring();
	std::wstring out = clean( std::wstring( text.str() ) );
	// the game shows "MISSING: 'Label'" for text it has no translation for: nothing to read
	if( out.compare( 0, 8, L"MISSING:" ) == 0 )
		return std::wstring();
	return out;
}

/// "SkirmishGameOptionsMenu" -> "Skirmish Game Options Menu", "WOLWelcome" -> "WOL Welcome"
std::wstring splitWords( const std::string &s )
{
	std::wstring out;
	for( size_t i = 0; i < s.size(); ++i )
	{
		char c = s[ i ];
		if( c == '_' || c == '-' )
		{
			if( !out.empty() && out.back() != L' ' )
				out += L' ';
			continue;
		}
		if( i > 0 && !out.empty() && out.back() != L' ' )
		{
			char p = s[ i - 1 ];
			Bool upper = isupper( (unsigned char)c ) != 0;
			Bool digit = isdigit( (unsigned char)c ) != 0;
			Bool lowerToUpper = upper && ( islower( (unsigned char)p ) || isdigit( (unsigned char)p ) );
			Bool acronymEnd = upper && isupper( (unsigned char)p ) && i + 1 < s.size() && islower( (unsigned char)s[ i + 1 ] );
			Bool letterToDigit = digit && isalpha( (unsigned char)p );
			if( lowerToUpper || acronymEnd || letterToDigit )
				out += L' ';
		}
		out += (wchar_t)(unsigned char)c;
	}
	return out;
}

/// A readable name from a window's GUIEdit name, "MainMenu.wnd:ButtonSinglePlayer" -> "Single Player".
std::wstring nameFromWindow( GameWindow *win )
{
	AsciiString decorated = win->winGetInstanceData()->m_decoratedNameString;
	std::string name = decorated.isEmpty() ? std::string() : std::string( decorated.str() );
	size_t colon = name.find( ':' );
	if( colon != std::string::npos )
		name = name.substr( colon + 1 );
	static const char *const prefixes[] = { "StaticText", "TextEntry", "PushButton", "RadioButton", "CheckBox",
		"Checkbox", "ComboBox", "Combobox", "ListBox", "Listbox", "Button", "Check", "Combo", "Radio", "Slider",
		"Static", "Text", "Entry", "List", "Progress" };
	for( const char *prefix : prefixes )
	{
		size_t n = strlen( prefix );
		if( name.size() > n && name.compare( 0, n, prefix ) == 0 )
		{
			name = name.substr( n );
			break;
		}
	}
	return splitWords( name );
}

std::wstring lowerAscii( const AsciiString &s )
{
	std::wstring out = widen( s.isEmpty() ? "" : s.str() );
	for( wchar_t &c : out )
		c = towlower( c );
	return out;
}

std::wstring number( Int n )
{
	wchar_t buffer[ 16 ];
	swprintf( buffer, 16, L"%d", n );
	return buffer;
}

// ------------------------------------------------------------------------------------------------
// which screen is up
// ------------------------------------------------------------------------------------------------

Bool shellActive()
{
	return TheShell && TheShell->isShellActive();
}

GameWindow *visibleWindowNamed( const char *name )
{
	GameWindow *win = TheWindowManager->winGetWindowFromId( nullptr, TheNameKeyGenerator->nameToKey( name ) );
	if( win && !TheWindowManager->isHidden( win ) && !BitIsSet( win->winGetStatus(), WIN_STATUS_DESTROYED ) )
		return win;
	return nullptr;
}

GameWindow *quitMenuWindow()
{
	GameWindow *win = visibleWindowNamed( "QuitMenu.wnd:QuitMenuParent" );
	if( !win )
		win = visibleWindowNamed( "QuitNoSave.wnd:QuitMenuParent" );
	return win;
}

GameWindow *modalWindow()
{
	GameWindow *win = TheWindowManager->winGetModalWindow();
	if( win && !TheWindowManager->isHidden( win ) && !BitIsSet( win->winGetStatus(), WIN_STATUS_DESTROYED ) )
		return win;
	return nullptr;
}

Bool menuActive()
{
	if( !TheWindowManager || TheWindowManager->isDummy() )
		return FALSE;
	if( modalWindow() )
		return TRUE;
	if( shellActive() )
		return TRUE;
	if( TheInGameUI && TheInGameUI->isQuitMenuVisible() && quitMenuWindow() )
		return TRUE;
	return FALSE;
}

std::wstring layoutName( GameWindow *win )
{
	GameWindow *top = win;
	while( top->winGetParent() )
		top = top->winGetParent();
	std::string file;
	if( top->winGetLayout() )
		file = top->winGetLayout()->getFilename().str();
	if( file.empty() )
	{
		AsciiString decorated = win->winGetInstanceData()->m_decoratedNameString;
		file = decorated.isEmpty() ? "" : decorated.str();
		size_t colon = file.find( ':' );
		if( colon != std::string::npos )
			file = file.substr( 0, colon );
	}
	size_t slash = file.find_last_of( "/\\" );
	if( slash != std::string::npos )
		file = file.substr( slash + 1 );
	size_t dot = file.rfind( '.' );
	if( dot != std::string::npos )
		file = file.substr( 0, dot );
	return splitWords( file );
}

std::wstring screenName()
{
	if( GameWindow *modal = modalWindow() )
		return layoutName( modal );
	if( !shellActive() )
	{
		if( GameWindow *quit = quitMenuWindow() )
			return layoutName( quit );
		return std::wstring();
	}
	WindowLayout *top = TheShell->top();
	if( top && top->getFirstWindow() )
		return layoutName( top->getFirstWindow() );
	return std::wstring();
}

void collectRoots( std::vector<GameWindow *> &roots )
{
	if( GameWindow *modal = modalWindow() )
	{
		roots.push_back( modal );
		return;
	}
	if( !shellActive() )
	{
		if( GameWindow *quit = quitMenuWindow() )
			roots.push_back( quit );
		return;
	}
	for( GameWindow *win = TheWindowManager->winGetWindowList(); win; win = win->winGetNext() )
		if( !BitIsSet( win->winGetStatus(), WIN_STATUS_HIDDEN | WIN_STATUS_DESTROYED ) )
			roots.push_back( win );
}

// ------------------------------------------------------------------------------------------------
// building the item list
// ------------------------------------------------------------------------------------------------

void visit( GameWindow *win, std::vector<Item> &out )
{
	if( BitIsSet( win->winGetStatus(), WIN_STATUS_HIDDEN | WIN_STATUS_DESTROYED ) )
		return;

	UnsignedInt style = win->winGetStyle();
	Kind kind;
	if( BitIsSet( style, GWS_PUSH_BUTTON ) )					kind = K_BUTTON;
	else if( BitIsSet( style, GWS_CHECK_BOX ) )			kind = K_CHECK;
	else if( BitIsSet( style, GWS_RADIO_BUTTON ) )		kind = K_RADIO;
	else if( BitIsSet( style, GWS_ALL_SLIDER ) )			kind = K_SLIDER;
	else if( BitIsSet( style, GWS_SCROLL_LISTBOX ) )	kind = K_LIST;
	else if( BitIsSet( style, GWS_COMBO_BOX ) )			kind = K_COMBO;
	else if( BitIsSet( style, GWS_ENTRY_FIELD ) )		kind = K_ENTRY;
	else if( BitIsSet( style, GWS_STATIC_TEXT ) )		kind = K_TEXT;
	else if( BitIsSet( style, GWS_PROGRESS_BAR ) )		kind = K_PROGRESS;
	else
	{
		// a plain window or tab pane: look inside
		for( GameWindow *child = win->winGetChild(); child; child = child->winGetNext() )
			visit( child, out );
		return;
	}

	Item item;
	item.win = win;
	item.kind = kind;
	item.usedAsLabel = FALSE;
	win->winGetScreenPosition( &item.x, &item.y );
	win->winGetSize( &item.w, &item.h );

	switch( kind )
	{
		case K_TEXT:
			item.label = clean( GadgetStaticTextGetText( win ) );
			if( item.label.empty() )
				return;
			break;
		case K_BUTTON:
		case K_CHECK:
		case K_RADIO:
			item.label = clean( win->winGetText() );
			break;
		default:
			break;	// named later from a nearby text, or from the window name
	}
	out.push_back( item );
}

Bool overlapsVertically( const Item &a, const Item &b )
{
	return a.y < b.y + b.h && b.y < a.y + a.h;
}

/// Find a plain text that names a control: on the same line just to its left, else just above it.
void assignLabels( std::vector<Item> &items )
{
	for( Item &item : items )
	{
		if( item.kind == K_TEXT || !item.label.empty() )
			continue;

		Item *best = nullptr;
		Int bestGap = 0;
		for( Item &text : items )
		{
			if( text.kind != K_TEXT || text.usedAsLabel )
				continue;
			// same line, to the left
			if( overlapsVertically( text, item ) && text.x + text.w <= item.x + item.h )
			{
				Int gap = item.x - ( text.x + text.w );
				if( gap < 0 ) gap = 0;
				if( gap < item.w + item.h * 4 && ( !best || gap < bestGap ) )
				{
					best = &text;
					bestGap = gap;
				}
			}
		}
		if( !best )
		{
			for( Item &text : items )
			{
				if( text.kind != K_TEXT || text.usedAsLabel )
					continue;
				// just above, lined up with it
				Int gap = item.y - ( text.y + text.h );
				Bool lined = text.x < item.x + item.w && item.x < text.x + text.w;
				if( gap >= -2 && gap <= text.h * 2 && lined && ( !best || gap < bestGap ) )
				{
					best = &text;
					bestGap = gap;
				}
			}
		}
		if( best )
		{
			item.label = best->label;
			best->usedAsLabel = TRUE;
		}
		else
		{
			item.label = nameFromWindow( item.win );
		}
	}
}

/// Top to bottom; items on one line (overlapping vertically) left to right.
void sortReadingOrder( std::vector<Item> &items )
{
	std::stable_sort( items.begin(), items.end(), []( const Item &a, const Item &b ) { return a.y < b.y; } );
	size_t i = 0;
	while( i < items.size() )
	{
		size_t j = i + 1;
		Int lineMid = items[ i ].y + items[ i ].h / 2;
		while( j < items.size() )
		{
			const Item &next = items[ j ];
			Int tolerance = std::min( items[ i ].h, next.h ) / 2;
			Int nextMid = next.y + next.h / 2;
			if( abs( nextMid - lineMid ) > tolerance )
				break;
			++j;
		}
		std::stable_sort( items.begin() + i, items.begin() + j, []( const Item &a, const Item &b ) { return a.x < b.x; } );
		i = j;
	}
}

void rebuild()
{
	g_items.clear();
	std::vector<GameWindow *> roots;
	collectRoots( roots );
	for( GameWindow *root : roots )
		visit( root, g_items );
	sortReadingOrder( g_items );
	assignLabels( g_items );
	for( Item &item : g_items )
		if( item.label.empty() && item.kind == K_BUTTON )
		{
			item.label = clean( item.win->winGetInstanceData()->getTooltipText() );
			if( item.label.empty() )
				item.label = nameFromWindow( item.win );
		}
}

Int indexOf( GameWindow *win )
{
	if( !win )
		return -1;
	for( size_t i = 0; i < g_items.size(); ++i )
		if( g_items[ i ].win == win )
			return (Int)i;
	return -1;
}

Item *currentItem()
{
	Int i = indexOf( g_current );
	return i < 0 ? nullptr : &g_items[ i ];
}

Bool isControl( const Item &item )
{
	return item.kind != K_TEXT;
}

Bool isStop( const Item &item, Bool controlsOnly )
{
	if( item.kind == K_TEXT )
		return !controlsOnly && !item.usedAsLabel;
	return TRUE;
}

// ------------------------------------------------------------------------------------------------
// describing
// ------------------------------------------------------------------------------------------------

Bool enabled( GameWindow *win )
{
	return TheWindowManager->isEnabled( win );
}

Int listSelection( GameWindow *list )
{
	ListboxData *data = (ListboxData *)list->winGetUserData();
	if( !data || data->multiSelect )
		return -1;
	return data->selectPos;
}

std::wstring listRow( GameWindow *list, Int row )
{
	ListboxData *data = (ListboxData *)list->winGetUserData();
	if( !data || row < 0 || row >= GadgetListBoxGetNumEntries( list ) )
		return std::wstring();
	std::wstring out;
	for( Int column = 0; column < data->columns; ++column )
	{
		std::wstring cell = clean( GadgetListBoxGetText( list, row, column ) );
		if( cell.empty() )
			continue;
		if( !out.empty() )
			out += L", ";
		out += cell;
	}
	return out.empty() ? std::wstring( L"blank" ) : out;
}

std::wstring listPosition( GameWindow *list, Int row )
{
	return listRow( list, row ) + L", " + number( row + 1 ) + L" of " + number( GadgetListBoxGetNumEntries( list ) );
}

Int sliderPercent( GameWindow *slider )
{
	SliderData *data = (SliderData *)slider->winGetUserData();
	if( !data || data->maxVal == data->minVal )
		return 0;
	return ( data->position - data->minVal ) * 100 / ( data->maxVal - data->minVal );
}

std::wstring entryText( GameWindow *entry )
{
	EntryData *data = (EntryData *)entry->winGetUserData();
	std::wstring text = clean( GadgetTextEntryGetText( entry ) );
	if( data && data->secretText )
		return text.empty() ? L"blank" : L"password, " + number( (Int)text.size() ) + L" characters";
	return text.empty() ? L"blank" : text;
}

Bool selectedState( GameWindow *win )
{
	return BitIsSet( win->winGetInstanceData()->getState(), WIN_STATE_SELECTED );
}

/// What a control holds right now, without its name.
std::wstring valueOf( const Item &item )
{
	GameWindow *win = item.win;
	switch( item.kind )
	{
		case K_BUTTON:
			if( BitIsSet( win->winGetStatus(), WIN_STATUS_CHECK_LIKE ) )
				return selectedState( win ) ? L"on" : L"off";
			return std::wstring();
		case K_CHECK:
			return GadgetCheckBoxIsChecked( win ) ? L"checked" : L"not checked";
		case K_RADIO:
			return selectedState( win ) ? L"selected" : L"not selected";
		case K_SLIDER:
			return number( sliderPercent( win ) ) + L" percent";
		case K_LIST:
		{
			Int count = GadgetListBoxGetNumEntries( win );
			if( count == 0 )
				return L"empty";
			Int row = listSelection( win );
			if( row >= 0 && row < count )
				return listPosition( win, row );
			return number( count ) + ( count == 1 ? L" item" : L" items" ) + L", none selected";
		}
		case K_COMBO:
		{
			std::wstring text = clean( GadgetComboBoxGetText( win ) );
			return text.empty() ? L"blank" : text;
		}
		case K_ENTRY:
			return entryText( win );
		default:
			return std::wstring();
	}
}

std::wstring roleOf( const Item &item )
{
	switch( item.kind )
	{
		case K_BUTTON:
			return BitIsSet( item.win->winGetStatus(), WIN_STATUS_CHECK_LIKE ) ? L"toggle button" : L"button";
		case K_CHECK:			return L"check box";
		case K_RADIO:			return L"radio button";
		case K_SLIDER:		return L"slider";
		case K_LIST:			return L"list";
		case K_COMBO:			return L"drop-down";
		case K_ENTRY:			return L"edit";
		case K_PROGRESS:	return L"progress bar";
		default:					return std::wstring();
	}
}

std::wstring describe( const Item &item )
{
	std::wstring out = item.label;
	std::wstring role = roleOf( item );
	if( !role.empty() )
		out += ( out.empty() ? L"" : L", " ) + role;
	std::wstring value = valueOf( item );
	if( !value.empty() )
		out += L", " + value;
	if( isControl( item ) && !enabled( item.win ) )
		out += L", unavailable";
	std::wstring tip = clean( item.win->winGetInstanceData()->getTooltipText() );
	if( !tip.empty() && tip != item.label )
		out += L". " + tip;
	return out;
}

// ------------------------------------------------------------------------------------------------
// moving and acting
// ------------------------------------------------------------------------------------------------

void focus( const Item &item )
{
	g_current = item.win;
	if( isControl( item ) && enabled( item.win ) )
		TheWindowManager->winSetFocus( item.win );
}

void moveTo( Int index, const std::wstring &prefix = std::wstring() )
{
	if( index < 0 || index >= (Int)g_items.size() )
		return;
	focus( g_items[ index ] );
	AccessSpeech::speak( prefix + describe( g_items[ index ] ) );
}

void step( Int direction, Bool controlsOnly )
{
	Int count = (Int)g_items.size();
	if( count == 0 )
		return;	// loading or between screens: nothing to move to
	Int start = indexOf( g_current );
	if( start < 0 )
		start = direction > 0 ? -1 : count;
	for( Int i = start + direction; i >= 0 && i < count; i += direction )
		if( isStop( g_items[ i ], controlsOnly ) )
		{
			moveTo( i );
			return;
		}
	// wrap around
	for( Int i = direction > 0 ? 0 : count - 1; i >= 0 && i < count && i != start; i += direction )
		if( isStop( g_items[ i ], controlsOnly ) )
		{
			moveTo( i, direction > 0 ? L"Top. " : L"Bottom. " );
			return;
		}
}

void jump( Bool toEnd )
{
	Int count = (Int)g_items.size();
	if( toEnd )
	{
		for( Int i = count - 1; i >= 0; --i )
			if( isStop( g_items[ i ], FALSE ) ) { moveTo( i ); return; }
	}
	else
	{
		for( Int i = 0; i < count; ++i )
			if( isStop( g_items[ i ], FALSE ) ) { moveTo( i ); return; }
	}
}

void playClick()
{
	if( !TheAudio )
		return;
	AudioEventRTS click;
	click.setEventName( "GUIClick" );
	TheAudio->addAudioEvent( &click );
}

/// Move a list's selection; FALSE if it would leave the list.
Bool moveInList( Item &item, Int delta )
{
	GameWindow *list = item.win;
	ListboxData *data = (ListboxData *)list->winGetUserData();
	if( !data || data->multiSelect || !enabled( list ) )
		return FALSE;
	Int count = GadgetListBoxGetNumEntries( list );
	if( count <= 0 )
		return FALSE;
	Int row = listSelection( list );
	Int target;
	if( row < 0 || row >= count )
		target = delta > 0 ? 0 : count - 1;
	else
		target = row + delta;
	if( target < 0 || target >= count )
	{
		if( row < 0 || row >= count || abs( delta ) == 1 )
			return FALSE;
		target = target < 0 ? 0 : count - 1;
	}
	GadgetListBoxSetSelected( list, target );
	if( indexOf( list ) >= 0 )
		AccessSpeech::speak( listPosition( list, target ) );
	return TRUE;
}

void adjust( Item &item, Int direction )
{
	GameWindow *win = item.win;
	if( !enabled( win ) )
	{
		AccessSpeech::speak( L"unavailable" );
		return;
	}
	switch( item.kind )
	{
		case K_SLIDER:
		{
			SliderData *data = (SliderData *)win->winGetUserData();
			if( !data )
				return;
			Int range = data->maxVal - data->minVal;
			Int stepSize = range >= 20 ? range / 20 : 1;
			Int pos = data->position + direction * stepSize;
			if( pos < data->minVal ) pos = data->minVal;
			if( pos > data->maxVal ) pos = data->maxVal;
			GadgetSliderSetPosition( win, pos );
			TheWindowManager->winSendSystemMsg( win->winGetOwner(), GSM_SLIDER_TRACK, (WindowMsgData)win, pos );
			if( indexOf( win ) >= 0 )
				AccessSpeech::speak( number( sliderPercent( win ) ) + L" percent" );
			break;
		}
		case K_COMBO:
		{
			Int count = GadgetComboBoxGetLength( win );
			if( count <= 0 )
				return;
			Int pos = -1;
			GadgetComboBoxGetSelectedPos( win, &pos );
			Int target = pos < 0 ? ( direction > 0 ? 0 : count - 1 ) : pos + direction;
			if( target < 0 || target >= count )
			{
				AccessSpeech::speak( valueOf( item ) + ( target < 0 ? L", first" : L", last" ) );
				return;
			}
			GadgetComboBoxSetSelectedPos( win, target );
			if( indexOf( win ) >= 0 )
				AccessSpeech::speak( valueOf( item ) + L", " + number( target + 1 ) + L" of " + number( count ) );
			break;
		}
		case K_RADIO:
		{
			// the next radio button on the screen, selected at once
			Int i = indexOf( win );
			for( Int j = i + direction; j >= 0 && j < (Int)g_items.size(); j += direction )
			{
				if( g_items[ j ].kind != K_RADIO )
					continue;
				Item &next = g_items[ j ];
				focus( next );
				if( enabled( next.win ) && !selectedState( next.win ) )
				{
					playClick();
					TheWindowManager->winSendSystemMsg( next.win, GBM_SET_SELECTION, (WindowMsgData)TRUE, 0 );
				}
				if( indexOf( next.win ) >= 0 )
					AccessSpeech::speak( describe( next ) );
				return;
			}
			break;
		}
		default:
			break;
	}
}

void activate( Item &item )
{
	GameWindow *win = item.win;
	if( isControl( item ) && !enabled( win ) )
	{
		AccessSpeech::speak( L"unavailable" );
		return;
	}
	switch( item.kind )
	{
		case K_BUTTON:
		{
			playClick();
			Bool checkLike = BitIsSet( win->winGetStatus(), WIN_STATUS_CHECK_LIKE );
			if( checkLike )
			{
				WinInstanceData *data = win->winGetInstanceData();
				data->m_state ^= WIN_STATE_SELECTED;
				Bool on = BitIsSet( data->m_state, WIN_STATE_SELECTED );
				AccessSpeech::speak( on ? L"on" : L"off" );
			}
			AccessSpeech::log( "PRESS %s", win->winGetInstanceData()->m_decoratedNameString.str() );
			// the same message a mouse click sends; the window may be gone afterwards
			TheWindowManager->winSendSystemMsg( win->winGetOwner(), GBM_SELECTED, (WindowMsgData)win, 0 );
			break;
		}
		case K_CHECK:
		{
			playClick();
			Bool checked = !GadgetCheckBoxIsChecked( win );
			GadgetCheckBoxSetChecked( win, checked );
			AccessSpeech::speak( checked ? L"checked" : L"not checked" );
			break;
		}
		case K_RADIO:
		{
			if( !selectedState( win ) )
			{
				playClick();
				TheWindowManager->winSendSystemMsg( win, GBM_SET_SELECTION, (WindowMsgData)TRUE, 0 );
			}
			AccessSpeech::speak( L"selected" );
			break;
		}
		case K_LIST:
		{
			Int row = listSelection( win );
			if( row >= 0 )
			{
				playClick();
				AccessSpeech::log( "LIST CHOOSE %s row %d", win->winGetInstanceData()->m_decoratedNameString.str(), row );
				TheWindowManager->winSendSystemMsg( win->winGetOwner(), GLM_DOUBLE_CLICKED, (WindowMsgData)win, row );
			}
			else
			{
				AccessSpeech::speak( L"nothing selected" );
			}
			break;
		}
		case K_ENTRY:
			TheWindowManager->winSetFocus( win );
			AccessSpeech::speak( L"editing, " + entryText( win ) );
			break;
		default:
			AccessSpeech::speak( describe( item ) );
			break;
	}
}

void readAllText()
{
	std::wstring out;
	for( const Item &item : g_items )
		if( item.kind == K_TEXT )
		{
			if( !out.empty() )
				out += L". ";
			out += item.label;
		}
	AccessSpeech::speak( out.empty() ? std::wstring( L"No text" ) : out );
}

void whereAmI()
{
	std::wstring out = g_screenName.empty() ? screenName() : g_screenName;
	Item *item = currentItem();
	if( item )
	{
		Int position = 0, total = 0;
		for( const Item &other : g_items )
			if( isStop( other, FALSE ) )
			{
				++total;
				if( &other == item )
					position = total;
			}
		out += ( out.empty() ? L"" : L". " ) + describe( *item );
		if( position > 0 )
			out += L". " + number( position ) + L" of " + number( total );
	}
	AccessSpeech::speak( out );
}

/// Pick the item to start on for a new screen: the game's own keyboard focus, else the first control.
Int startIndex()
{
	Int i = indexOf( TheWindowManager->winGetFocus() );
	if( i >= 0 && isControl( g_items[ i ] ) )
		return i;
	for( size_t j = 0; j < g_items.size(); ++j )
		if( isControl( g_items[ j ] ) && enabled( g_items[ j ].win ) )
			return (Int)j;
	for( size_t j = 0; j < g_items.size(); ++j )
		if( isStop( g_items[ j ], FALSE ) )
			return (Int)j;
	return -1;
}

void announceScreen( Bool newScreen )
{
	std::wstring say;
	if( newScreen && !g_screenName.empty() )
		say = g_screenName + L". ";
	// a popup's message is short and is the point of it: read it first
	if( modalWindow() || quitMenuWindow() )
		for( const Item &item : g_items )
			if( item.kind == K_TEXT && !item.usedAsLabel )
				say += item.label + L". ";
	Int start = startIndex();
	if( start >= 0 )
	{
		focus( g_items[ start ] );
		say += describe( g_items[ start ] );
	}
	AccessSpeech::log( L"SCREEN " + g_screenName + L", " + number( (Int)g_items.size() ) + L" items" );
	for( const Item &item : g_items )
		AccessSpeech::log( L"  " + describe( item ) + ( item.usedAsLabel ? L"  (label)" : L"" ) );
	AccessSpeech::speak( say );
}

Bool takeSwallowedUp( UnsignedByte key )
{
	std::vector<UnsignedByte>::iterator it = std::find( g_swallowUp.begin(), g_swallowUp.end(), key );
	if( it == g_swallowUp.end() )
		return FALSE;
	g_swallowUp.erase( it );
	return TRUE;
}

Bool typingInEntry()
{
	GameWindow *focusWin = TheWindowManager->winGetFocus();
	return focusWin && BitIsSet( focusWin->winGetStyle(), GWS_ENTRY_FIELD ) && !TheWindowManager->isHidden( focusWin );
}

}	// namespace

// ------------------------------------------------------------------------------------------------
// public
// ------------------------------------------------------------------------------------------------

void MenuAccess::update()
{
	// a status line every 5 seconds, to see from the log what the mod thinks is on screen
	static UnsignedInt lastStatus = 0;
	UnsignedInt statusNow = GetTickCount();
	if( statusNow - lastStatus > 5000 )
	{
		lastStatus = statusNow;
		Bool dummy = !TheWindowManager || TheWindowManager->isDummy();
		AccessSpeech::log( "STATUS shell=%d modal=%d quit=%d active=%d items=%d settled=%d",
			(int)shellActive(), (int)( !dummy && modalWindow() != nullptr ),
			(int)( TheInGameUI && TheInGameUI->isQuitMenuVisible() ), (int)( !dummy && menuActive() ),
			(int)g_items.size(), (int)g_settled );
	}

	if( !menuActive() )
	{
		if( g_wasActive )
		{
			g_wasActive = FALSE;
			g_items.clear();
			g_signature.clear();
			g_current = nullptr;
			g_screenName.clear();
			g_settled = TRUE;
		}
		return;
	}
	g_wasActive = TRUE;

	rebuild();

	std::vector<GameWindow *> signature;
	for( const Item &item : g_items )
		if( isControl( item ) || !item.usedAsLabel )
			signature.push_back( item.win );
	// windows sliding around reorder the list; only which windows are there matters
	std::sort( signature.begin(), signature.end() );

	UnsignedInt now = GetTickCount();
	if( signature != g_signature )
	{
		static Int changes = 0;
		if( ++changes % 50 == 1 )
			AccessSpeech::log( "item set changed (%d times so far), %d items", changes, (int)signature.size() );
		g_signature.swap( signature );
		g_signatureTime = now;
		g_settled = FALSE;
		return;
	}
	if( g_settled || now - g_signatureTime < SETTLE_MS )
		return;
	g_settled = TRUE;

	if( g_items.empty() )
		return;

	std::wstring name = screenName();
	Bool newScreen = name != g_screenName;
	if( !newScreen && currentItem() )
		return;	// same screen and the item we are on is still there
	g_screenName = name;
	announceScreen( newScreen );
}

Bool MenuAccess::preKey( UnsignedByte key, Int state )
{
	if( BitIsSet( state, KEY_STATE_UP ) )
		return takeSwallowedUp( key );
	if( !BitIsSet( state, KEY_STATE_DOWN ) || !menuActive() )
		return FALSE;
	if( BitIsSet( state, KEY_STATE_CONTROL | KEY_STATE_ALT ) )
		return FALSE;

	Bool shift = BitIsSet( state, KEY_STATE_SHIFT );
	Bool typing = typingInEntry();

	rebuild();
	Item *item = currentItem();

	Bool used = TRUE;
	switch( key )
	{
		case KEY_UP:
		case KEY_DOWN:
		{
			Int direction = key == KEY_DOWN ? 1 : -1;
			if( item && item->kind == K_LIST && moveInList( *item, direction ) )
				break;
			step( direction, FALSE );
			break;
		}
		case KEY_PGUP:
		case KEY_PGDN:
			if( item && item->kind == K_LIST && moveInList( *item, key == KEY_PGDN ? 10 : -10 ) )
				break;
			used = FALSE;
			break;
		case KEY_TAB:
			step( shift ? -1 : 1, TRUE );
			break;
		case KEY_HOME:
		case KEY_END:
			if( typing )
				used = FALSE;
			else
				jump( key == KEY_END );
			break;
		case KEY_LEFT:
		case KEY_RIGHT:
			if( typing )
				used = FALSE;
			else if( item && ( item->kind == K_SLIDER || item->kind == K_COMBO || item->kind == K_RADIO ) )
				adjust( *item, key == KEY_RIGHT ? 1 : -1 );
			else
				used = FALSE;
			break;
		case KEY_ENTER:
		case KEY_KPENTER:
		case KEY_SPACE:
			if( typing )
				used = FALSE;
			else if( item )
				activate( *item );
			else
				step( 1, TRUE );
			break;
		case KEY_F1:
			whereAmI();
			break;
		case KEY_F2:
			readAllText();
			break;
		default:
			used = FALSE;
			break;
	}

	if( used && std::find( g_swallowUp.begin(), g_swallowUp.end(), key ) == g_swallowUp.end() )
		g_swallowUp.push_back( key );
	return used;
}

Bool MenuAccess::postKey( UnsignedByte key, Int state )
{
	if( key != KEY_ESC || !BitIsSet( state, KEY_STATE_UP ) || !menuActive() )
		return FALSE;

	// the screen has no Escape of its own: press its Back or Cancel button
	rebuild();
	static const wchar_t *const words[] = { L"back", L"cancel", L"close", L"return" };
	for( const wchar_t *word : words )
		for( Item &item : g_items )
		{
			if( item.kind != K_BUTTON || !enabled( item.win ) )
				continue;
			std::wstring name = lowerAscii( item.win->winGetInstanceData()->m_decoratedNameString );
			size_t colon = name.find( L':' );
			if( colon != std::wstring::npos )
				name = name.substr( colon + 1 );
			if( name.find( word ) != std::wstring::npos )
			{
				AccessSpeech::speak( item.label );
				activate( item );
				return TRUE;
			}
		}
	return FALSE;
}

void MenuAccess::mouseEntered( GameWindow *window, Int mouseX, Int mouseY )
{
	if( !window || !menuActive() )
		return;
	// windows sliding under a still mouse are not the user pointing at them
	if( mouseX == g_mouseX && mouseY == g_mouseY )
		return;
	g_mouseX = mouseX;
	g_mouseY = mouseY;

	rebuild();
	for( GameWindow *win = window; win; win = win->winGetParent() )
	{
		Int i = indexOf( win );
		if( i < 0 )
			continue;
		if( win != g_current )
		{
			g_current = win;
			AccessSpeech::speak( describe( g_items[ i ] ) );
		}
		return;
	}
}
