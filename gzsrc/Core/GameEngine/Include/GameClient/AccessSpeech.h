// FILE: AccessSpeech.h ///////////////////////////////////////////////////////////////////////////
// Screen reader output for the accessibility mod.
// Speech goes to NVDA through nvdaControllerClient.dll next to the game exe, or to the Windows
// voice (SAPI) when NVDA isn't running. Calls return at once; a worker thread does the talking.
// Everything spoken is also written to ZHAccess.log next to the exe (or in %TEMP%).
///////////////////////////////////////////////////////////////////////////////////////////////////

#pragma once

#include <string>

namespace AccessSpeech
{
	/// Speak text. interrupt = stop what is being said first.
	void speak( const std::wstring &text, bool interrupt = true );
	/// Speak text after what is already queued, without interrupting it.
	void speakQueued( const std::wstring &text );
	/// Stop speech.
	void silence();
	/// Write a line to the log (UTF-8 for wide text).
	void log( const char *format, ... );
	void log( const std::wstring &text );
}
