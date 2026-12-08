// FILE: AccessSpeech.cpp /////////////////////////////////////////////////////////////////////////
// Screen reader output for the accessibility mod. See AccessSpeech.h.
///////////////////////////////////////////////////////////////////////////////////////////////////

#include "PreRTS.h"	// This must go first in EVERY cpp file in the GameEngine

#include "GameClient/AccessSpeech.h"

#include <windows.h>
#include <sapi.h>
#include <stdarg.h>
#include <stdio.h>

#pragma comment( lib, "sapi.lib" )
#pragma comment( lib, "ole32.lib" )

namespace
{
	CRITICAL_SECTION g_lock;
	HANDLE g_wake = nullptr;
	HANDLE g_thread = nullptr;
	std::wstring g_pending;
	bool g_pendingInterrupt = false;
	bool g_pendingSilence = false;
	FILE *g_log = nullptr;
	std::wstring g_exeDir;

	std::wstring exeDir()
	{
		wchar_t path[ MAX_PATH ] = { 0 };
		GetModuleFileNameW( nullptr, path, MAX_PATH );
		std::wstring dir( path );
		size_t slash = dir.find_last_of( L"\\/" );
		return slash == std::wstring::npos ? std::wstring() : dir.substr( 0, slash + 1 );
	}

	std::string toUtf8( const std::wstring &text )
	{
		if( text.empty() )
			return std::string();
		int n = WideCharToMultiByte( CP_UTF8, 0, text.c_str(), (int)text.size(), nullptr, 0, nullptr, nullptr );
		std::string out( n, '\0' );
		WideCharToMultiByte( CP_UTF8, 0, text.c_str(), (int)text.size(), &out[ 0 ], n, nullptr, nullptr );
		return out;
	}

	void openLog()
	{
		if( g_log )
			return;
		std::wstring path = g_exeDir + L"ZHAccess.log";
		g_log = _wfopen( path.c_str(), L"w" );
		if( !g_log )
		{
			wchar_t temp[ MAX_PATH ] = { 0 };
			GetTempPathW( MAX_PATH, temp );
			path = std::wstring( temp ) + L"ZHAccess.log";
			g_log = _wfopen( path.c_str(), L"w" );
		}
	}

	void writeLog( const std::string &line )
	{
		if( !g_log )
			return;
		SYSTEMTIME t;
		GetLocalTime( &t );
		fprintf( g_log, "%02d:%02d:%02d.%03d %s\n", t.wHour, t.wMinute, t.wSecond, t.wMilliseconds, line.c_str() );
		fflush( g_log );
	}

	typedef unsigned long ( __stdcall *NvdaSpeakFn )( const wchar_t * );
	typedef unsigned long ( __stdcall *NvdaVoidFn )();

	DWORD WINAPI speechWorker( void * )
	{
		CoInitializeEx( nullptr, COINIT_MULTITHREADED );

		HMODULE nvda = LoadLibraryW( ( g_exeDir + L"nvdaControllerClient.dll" ).c_str() );
		NvdaSpeakFn nvdaSpeak = nvda ? (NvdaSpeakFn)GetProcAddress( nvda, "nvdaController_speakText" ) : nullptr;
		NvdaVoidFn nvdaCancel = nvda ? (NvdaVoidFn)GetProcAddress( nvda, "nvdaController_cancelSpeech" ) : nullptr;
		NvdaVoidFn nvdaRunning = nvda ? (NvdaVoidFn)GetProcAddress( nvda, "nvdaController_testIfRunning" ) : nullptr;

		ISpVoice *voice = nullptr;
		CoCreateInstance( CLSID_SpVoice, nullptr, CLSCTX_ALL, IID_ISpVoice, (void **)&voice );

		EnterCriticalSection( &g_lock );
		writeLog( nvdaSpeak ? "NVDA client loaded" : "NVDA client not found, using the Windows voice" );
		LeaveCriticalSection( &g_lock );

		for( ;; )
		{
			WaitForSingleObject( g_wake, INFINITE );

			std::wstring text;
			bool interrupt, silence;
			EnterCriticalSection( &g_lock );
			text.swap( g_pending );
			interrupt = g_pendingInterrupt;
			silence = g_pendingSilence;
			g_pendingInterrupt = false;
			g_pendingSilence = false;
			LeaveCriticalSection( &g_lock );

			bool nvdaUp = nvdaSpeak && ( !nvdaRunning || nvdaRunning() == 0 );

			if( silence || ( interrupt && !text.empty() ) )
			{
				if( nvdaUp && nvdaCancel )
					nvdaCancel();
				else if( voice )
					voice->Speak( L"", SPF_ASYNC | SPF_PURGEBEFORESPEAK, nullptr );
			}

			if( text.empty() )
				continue;

			if( nvdaUp && nvdaSpeak( text.c_str() ) == 0 )
				continue;

			if( voice )
				voice->Speak( text.c_str(), SPF_ASYNC | SPF_IS_NOT_XML | ( interrupt ? SPF_PURGEBEFORESPEAK : 0 ), nullptr );
		}
	}

	void ensureStarted()
	{
		static bool started = false;
		if( started )
			return;
		started = true;
		InitializeCriticalSection( &g_lock );
		g_exeDir = exeDir();
		openLog();
		writeLog( "ZH Access started" );
		g_wake = CreateEventW( nullptr, FALSE, FALSE, nullptr );
		g_thread = CreateThread( nullptr, 0, speechWorker, nullptr, 0, nullptr );
	}

	void queue( const std::wstring &text, bool interrupt )
	{
		ensureStarted();
		if( text.empty() )
			return;
		EnterCriticalSection( &g_lock );
		writeLog( std::string( interrupt ? "SPEAK! " : "SPEAK+ " ) + toUtf8( text ) );
		if( interrupt || g_pending.empty() )
		{
			g_pending = text;
			g_pendingInterrupt = g_pendingInterrupt || interrupt;
		}
		else
		{
			g_pending += L" ";
			g_pending += text;
		}
		LeaveCriticalSection( &g_lock );
		SetEvent( g_wake );
	}
}

void AccessSpeech::speak( const std::wstring &text, bool interrupt )
{
	queue( text, interrupt );
}

void AccessSpeech::speakQueued( const std::wstring &text )
{
	queue( text, false );
}

void AccessSpeech::silence()
{
	ensureStarted();
	EnterCriticalSection( &g_lock );
	g_pending.clear();
	g_pendingSilence = true;
	LeaveCriticalSection( &g_lock );
	SetEvent( g_wake );
}

void AccessSpeech::log( const char *format, ... )
{
	ensureStarted();
	char buffer[ 2048 ];
	va_list args;
	va_start( args, format );
	vsnprintf( buffer, sizeof( buffer ), format, args );
	va_end( args );
	buffer[ sizeof( buffer ) - 1 ] = 0;
	EnterCriticalSection( &g_lock );
	writeLog( buffer );
	LeaveCriticalSection( &g_lock );
}

void AccessSpeech::log( const std::wstring &text )
{
	ensureStarted();
	EnterCriticalSection( &g_lock );
	writeLog( toUtf8( text ) );
	LeaveCriticalSection( &g_lock );
}
