// dumpstack: print the exception and call stack from a 32-bit minidump, with symbols.
// usage: dumpstack <dump.dmp> <symbol path>
#include <windows.h>
#include <dbghelp.h>
#include <stdio.h>
#include <vector>
#pragma comment(lib, "dbghelp.lib")

struct Range { ULONG64 start; ULONG64 size; const BYTE *data; };
static std::vector<Range> g_ranges;
static const BYTE *g_base;

static BOOL CALLBACK ReadMem(HANDLE, DWORD64 addr, PVOID buf, DWORD size, LPDWORD read)
{
	for (const Range &r : g_ranges)
		if (addr >= r.start && addr + size <= r.start + r.size) {
			memcpy(buf, r.data + (addr - r.start), size);
			*read = size;
			return TRUE;
		}
	*read = 0;
	return FALSE;
}

static void PrintAddr(HANDLE proc, DWORD64 addr)
{
	char buf[sizeof(SYMBOL_INFO) + 512] = {};
	SYMBOL_INFO *sym = (SYMBOL_INFO *)buf;
	sym->SizeOfStruct = sizeof(SYMBOL_INFO);
	sym->MaxNameLen = 511;
	DWORD64 disp = 0;
	IMAGEHLP_MODULE64 mod = { sizeof(mod) };
	const char *modName = SymGetModuleInfo64(proc, addr, &mod) ? mod.ModuleName : "?";
	if (SymFromAddr(proc, addr, &disp, sym)) {
		IMAGEHLP_LINE64 line = { sizeof(line) };
		DWORD ld = 0;
		if (SymGetLineFromAddr64(proc, addr, &ld, &line))
			printf("  %08llX %s!%s+0x%llX  (%s:%lu)\n", addr, modName, sym->Name, disp, line.FileName, line.LineNumber);
		else
			printf("  %08llX %s!%s+0x%llX\n", addr, modName, sym->Name, disp);
	} else {
		printf("  %08llX %s+0x%llX\n", addr, modName, addr - mod.BaseOfImage);
	}
}

int main(int argc, char **argv)
{
	if (argc < 3) { printf("usage: dumpstack <dump> <sympath>\n"); return 1; }
	HANDLE f = CreateFileA(argv[1], GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, 0, nullptr);
	if (f == INVALID_HANDLE_VALUE) { printf("cannot open dump\n"); return 1; }
	HANDLE m = CreateFileMappingA(f, nullptr, PAGE_READONLY, 0, 0, nullptr);
	g_base = (const BYTE *)MapViewOfFile(m, FILE_MAP_READ, 0, 0, 0);
	if (!g_base) { printf("cannot map dump\n"); return 1; }

	PMINIDUMP_DIRECTORY dir; PVOID stream; ULONG size;
	if (MiniDumpReadDumpStream((PVOID)g_base, Memory64ListStream, &dir, &stream, &size)) {
		MINIDUMP_MEMORY64_LIST *list = (MINIDUMP_MEMORY64_LIST *)stream;
		ULONG64 rva = list->BaseRva;
		for (ULONG64 i = 0; i < list->NumberOfMemoryRanges; i++) {
			g_ranges.push_back({ list->MemoryRanges[i].StartOfMemoryRange, list->MemoryRanges[i].DataSize, g_base + rva });
			rva += list->MemoryRanges[i].DataSize;
		}
	}
	if (MiniDumpReadDumpStream((PVOID)g_base, MemoryListStream, &dir, &stream, &size)) {
		MINIDUMP_MEMORY_LIST *list = (MINIDUMP_MEMORY_LIST *)stream;
		for (ULONG i = 0; i < list->NumberOfMemoryRanges; i++)
			g_ranges.push_back({ list->MemoryRanges[i].StartOfMemoryRange, list->MemoryRanges[i].Memory.DataSize, g_base + list->MemoryRanges[i].Memory.Rva });
	}

	HANDLE proc = (HANDLE)0x1234;
	SymSetOptions(SYMOPT_LOAD_LINES | SYMOPT_UNDNAME | SYMOPT_DEFERRED_LOADS);
	SymInitialize(proc, argv[2], FALSE);
	if (MiniDumpReadDumpStream((PVOID)g_base, ModuleListStream, &dir, &stream, &size)) {
		MINIDUMP_MODULE_LIST *mods = (MINIDUMP_MODULE_LIST *)stream;
		for (ULONG i = 0; i < mods->NumberOfModules; i++) {
			MINIDUMP_MODULE &mm = mods->Modules[i];
			MINIDUMP_STRING *name = (MINIDUMP_STRING *)(g_base + mm.ModuleNameRva);
			char path[MAX_PATH]; WideCharToMultiByte(CP_ACP, 0, name->Buffer, name->Length / 2, path, MAX_PATH, nullptr, nullptr);
			path[min((int)(name->Length / 2), MAX_PATH - 1)] = 0;
			SymLoadModuleEx(proc, nullptr, path, nullptr, mm.BaseOfImage, mm.SizeOfImage, nullptr, 0);
		}
	}

	if (!MiniDumpReadDumpStream((PVOID)g_base, ExceptionStream, &dir, &stream, &size)) { printf("no exception stream\n"); return 1; }
	MINIDUMP_EXCEPTION_STREAM *ex = (MINIDUMP_EXCEPTION_STREAM *)stream;
	printf("exception %08X at %08llX, thread %u\n", ex->ExceptionRecord.ExceptionCode, ex->ExceptionRecord.ExceptionAddress, ex->ThreadId);
	if (ex->ExceptionRecord.NumberParameters >= 2)
		printf("  access %s %08llX\n", ex->ExceptionRecord.ExceptionInformation[0] ? "write" : "read", ex->ExceptionRecord.ExceptionInformation[1]);
	CONTEXT ctx = {};
	memcpy(&ctx, g_base + ex->ThreadContext.Rva, min((ULONG)sizeof(ctx), ex->ThreadContext.DataSize));
	printf("eax=%08X ebx=%08X ecx=%08X edx=%08X esi=%08X edi=%08X ebp=%08X esp=%08X\n", ctx.Eax, ctx.Ebx, ctx.Ecx, ctx.Edx, ctx.Esi, ctx.Edi, ctx.Ebp, ctx.Esp);

	STACKFRAME64 frame = {};
	frame.AddrPC.Offset = ctx.Eip; frame.AddrPC.Mode = AddrModeFlat;
	frame.AddrFrame.Offset = ctx.Ebp; frame.AddrFrame.Mode = AddrModeFlat;
	frame.AddrStack.Offset = ctx.Esp; frame.AddrStack.Mode = AddrModeFlat;
	printf("stack:\n");
	for (int i = 0; i < 40; i++) {
		if (!StackWalk64(IMAGE_FILE_MACHINE_I386, proc, (HANDLE)1, &frame, &ctx, ReadMem, SymFunctionTableAccess64, SymGetModuleBase64, nullptr))
			break;
		if (frame.AddrPC.Offset == 0) break;
		PrintAddr(proc, frame.AddrPC.Offset);
	}
	return 0;
}
