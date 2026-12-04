// FusionToolsConsolePatch
// ------------------------
// A standalone F4SE plugin that fixes a crash in FusionTools.dll without modifying it on disk.
//
// The crash
//   Opening the console and clicking an NPC runs
//     DevToolsService::CaptureConsoleClick -> InspectReference -> BuildReferenceDetails
//   BuildReferenceDetails walks EVERY ActorValueInfo form in TESDataHandler and, for each one,
//   calls the clicked actor's ActorValueOwner::GetBaseActorValue / GetPermanentActorValue /
//   GetActorValue. Some actor values added by plugins (in the reported crash: "Rads",
//   0x390049CC, from Dummy_Plugin_03.esp) are not valid for that query on that actor, and the engine
//   dereferences a bad pointer:
//     Fallout4.exe+0E9248B (ID 401449) <- Fallout4.exe+0DF6E38 (ID 830312) <- FusionTools.dll+00C4FFB
//
// The fix
//   After all F4SE plugins are loaded, find FusionTools.dll in memory and locate the three virtual
//   calls in that loop by their exact byte pattern:
//       49 8B 07        mov  rax, [r15]        ; r15 = ActorValueOwner*
//       49 8B D6        mov  rdx, r14          ; r14 = ActorValueInfo*
//       49 8B CF        mov  rcx, r15
//       FF 50 xx        call [rax+xx]          ; xx = 0x18 base, 0x10 permanent, 0x08 current
//   and rewrite each one (same 12 bytes) as
//       49 8B CF        mov  rcx, r15
//       49 8B D6        mov  rdx, r14
//       E8 rel32        call <stub>            ; stub jumps to a guarded wrapper below
//       90              nop
//   The wrapper makes the same virtual call inside __try/__except. If the engine faults, the
//   wrapper returns 0, writes the actor value to the log, and never queries that actor value again.
//   The console keeps working and every other actor value is still shown.
//
//   If the byte patterns are not found exactly once each (for example, a different FusionTools
//   build), the plugin changes nothing and says so in its log.
//
// Log: Documents\My Games\Fallout4\F4SE\FusionToolsConsolePatch.log
//
// This file uses no Windows SDK or CRT headers, so it builds with MSVC or with clang-cl
// (see build_clang.sh).

using u8 = unsigned char;
using u16 = unsigned short;
using u32 = unsigned int;
using u64 = unsigned long long;
using uptr = unsigned long long;
using iptr = long long;

static_assert(sizeof(void*) == 8, "x64 only");

// ---------------------------------------------------------------------------------------------
// Minimal Win32 declarations
// ---------------------------------------------------------------------------------------------
extern "C" {
__declspec(dllimport) void* __stdcall GetModuleHandleW(const wchar_t* name);
__declspec(dllimport) u32 __stdcall GetModuleFileNameW(void* module, wchar_t* buffer, u32 size);
__declspec(dllimport) void* __stdcall VirtualAlloc(void* address, uptr size, u32 type, u32 protect);
__declspec(dllimport) int __stdcall VirtualProtect(void* address, uptr size, u32 protect, u32* oldProtect);
__declspec(dllimport) int __stdcall FlushInstructionCache(void* process, const void* address, uptr size);
__declspec(dllimport) void* __stdcall GetCurrentProcess();
__declspec(dllimport) void* __stdcall CreateFileW(const wchar_t* name, u32 access, u32 share, void* security,
                                                  u32 disposition, u32 flags, void* templateFile);
__declspec(dllimport) int __stdcall WriteFile(void* file, const void* buffer, u32 size, u32* written, void* overlapped);
__declspec(dllimport) int __stdcall FlushFileBuffers(void* file);
__declspec(dllimport) void __stdcall AcquireSRWLockExclusive(void** lock);
__declspec(dllimport) void __stdcall ReleaseSRWLockExclusive(void** lock);
__declspec(dllimport) void __stdcall AcquireSRWLockShared(void** lock);
__declspec(dllimport) void __stdcall ReleaseSRWLockShared(void** lock);
__declspec(dllimport) long __stdcall SHGetFolderPathW(void* hwnd, int csidl, void* token, u32 flags, wchar_t* path);
unsigned long __cdecl _exception_code(void);
}

namespace win {
constexpr u32 MEM_COMMIT = 0x1000;
constexpr u32 MEM_RESERVE = 0x2000;
constexpr u32 PAGE_EXECUTE_READWRITE = 0x40;
constexpr u32 PAGE_EXECUTE_READ = 0x20;
constexpr u32 GENERIC_WRITE = 0x40000000;
constexpr u32 FILE_SHARE_READ = 0x1;
constexpr u32 CREATE_ALWAYS = 2;
constexpr u32 FILE_ATTRIBUTE_NORMAL = 0x80;
constexpr int CSIDL_PERSONAL = 0x0005;
constexpr u32 EXCEPTION_ACCESS_VIOLATION = 0xC0000005;
constexpr int EXCEPTION_EXECUTE_HANDLER = 1;
constexpr int EXCEPTION_CONTINUE_SEARCH = 0;
inline bool IsValidHandle(void* h) { return h && reinterpret_cast<iptr>(h) != -1; }
}  // namespace win

// ---------------------------------------------------------------------------------------------
// Minimal F4SE plugin API (layout from f4se PluginAPI.h)
// ---------------------------------------------------------------------------------------------
namespace f4se {
using PluginHandle = u32;

struct PluginInfo {
	u32 infoVersion;
	const char* name;
	u32 version;
};

struct Interface {
	u32 f4seVersion;
	u32 runtimeVersion;
	u32 editorVersion;
	u32 isEditor;
	void* (*QueryInterface)(u32 id);
	PluginHandle (*GetPluginHandle)();
	u32 (*GetReleaseIndex)();
};

struct Message {
	const char* sender;
	u32 type;
	u32 dataLen;
	void* data;
};

using EventCallback = void (*)(Message*);

struct MessagingInterface {
	u32 interfaceVersion;
	bool (*RegisterListener)(PluginHandle listener, const char* sender, EventCallback handler);
	bool (*Dispatch)(PluginHandle sender, u32 messageType, void* data, u32 dataLen, const char* receiver);
	void* (*GetEventDispatcher)(u32 dispatcherId);
};

constexpr u32 kInterface_Messaging = 1;
constexpr u32 kMessage_PostLoad = 0;
constexpr u32 kMessage_PostPostLoad = 1;

// Read only by F4SE 0.7+ (Next-Gen); ignored by 0.6.x (1.10.163).
struct PluginVersionData {
	u32 dataVersion;
	u32 pluginVersion;
	char name[256];
	char author[256];
	u32 addressIndependence;
	u32 structureIndependence;
	u32 compatibleVersions[16];
	u32 seVersionRequired;
	u32 reservedNonBreaking;
	u32 reservedBreaking;
};
}  // namespace f4se

namespace {

constexpr u32 kPluginVersion = 1;
constexpr const char* kPluginName = "FusionToolsConsolePatch";

// ---------------------------------------------------------------------------------------------
// Tiny helpers (no CRT)
// ---------------------------------------------------------------------------------------------
void CopyBytes(void* dst, const void* src, uptr n) {
	auto* d = static_cast<volatile u8*>(dst);
	auto* s = static_cast<const u8*>(src);
	for (uptr i = 0; i < n; ++i) d[i] = s[i];
}

bool EqualBytes(const u8* a, const u8* b, uptr n) {
	for (uptr i = 0; i < n; ++i)
		if (a[i] != b[i]) return false;
	return true;
}

u32 WLen(const wchar_t* s) {
	u32 n = 0;
	while (s[n]) ++n;
	return n;
}

void WAppend(wchar_t* dst, u32 cap, const wchar_t* src) {
	u32 n = WLen(dst);
	for (u32 i = 0; src[i] && n + 1 < cap; ++i) dst[n++] = src[i];
	dst[n] = 0;
}

// Small line builder for the log.
struct Line {
	char buf[512];
	u32 len = 0;

	Line& Str(const char* s) {
		while (s && *s && len + 1 < sizeof(buf)) buf[len++] = *s++;
		return *this;
	}
	Line& Hex(u64 v, int minDigits = 1) {
		char tmp[16];
		int n = 0;
		do {
			tmp[n++] = "0123456789ABCDEF"[v & 0xF];
			v >>= 4;
		} while (v && n < 16);
		while (n < minDigits && n < 16) tmp[n++] = '0';
		Str("0x");
		while (n && len + 1 < sizeof(buf)) buf[len++] = tmp[--n];
		return *this;
	}
	Line& Dec(u64 v) {
		char tmp[20];
		int n = 0;
		do {
			tmp[n++] = static_cast<char>('0' + v % 10);
			v /= 10;
		} while (v);
		while (n && len + 1 < sizeof(buf)) buf[len++] = tmp[--n];
		return *this;
	}
};

// ---------------------------------------------------------------------------------------------
// Log
// ---------------------------------------------------------------------------------------------
void* g_log = nullptr;  // constant-initialized: there may be no CRT to run dynamic initializers
void* g_logLock = nullptr;

void OpenLog() {
	wchar_t path[600] = {};
	if (SHGetFolderPathW(nullptr, win::CSIDL_PERSONAL, nullptr, 0, path) == 0) {
		WAppend(path, 600, L"\\My Games\\Fallout4\\F4SE\\FusionToolsConsolePatch.log");
		g_log = CreateFileW(path, win::GENERIC_WRITE, win::FILE_SHARE_READ, nullptr, win::CREATE_ALWAYS,
		                    win::FILE_ATTRIBUTE_NORMAL, nullptr);
	}
}

void Log(Line& line) {
	if (!win::IsValidHandle(g_log)) return;
	line.Str("\r\n");
	AcquireSRWLockExclusive(&g_logLock);
	u32 written = 0;
	WriteFile(g_log, line.buf, line.len, &written, nullptr);
	FlushFileBuffers(g_log);
	ReleaseSRWLockExclusive(&g_logLock);
}

void Log(const char* text) {
	Line l;
	l.Str(text);
	Log(l);
}

// ---------------------------------------------------------------------------------------------
// Actor values that faulted once are never queried again (for any actor).
// ---------------------------------------------------------------------------------------------
constexpr u32 kMaxBlocked = 512;
const void* g_blocked[kMaxBlocked] = {};
u32 g_blockedCount = 0;
void* g_blockedLock = nullptr;
u64 g_faultCount = 0;

bool IsBlocked(const void* av) {
	AcquireSRWLockShared(&g_blockedLock);
	bool found = false;
	for (u32 i = 0; i < g_blockedCount; ++i) {
		if (g_blocked[i] == av) {
			found = true;
			break;
		}
	}
	ReleaseSRWLockShared(&g_blockedLock);
	return found;
}

void Block(const void* av) {
	AcquireSRWLockExclusive(&g_blockedLock);
	bool found = false;
	for (u32 i = 0; i < g_blockedCount; ++i)
		if (g_blocked[i] == av) found = true;
	if (!found && g_blockedCount < kMaxBlocked) g_blocked[g_blockedCount++] = av;
	++g_faultCount;
	ReleaseSRWLockExclusive(&g_blockedLock);
}

// TESForm layout (Fallout 4): formID at +0x14, formType at +0x1A. Read inside SEH in case the
// form itself is the bad pointer. The loads sit in a non-inlined function because clang-cl (without
// /EHa) only guards calls inside __try, not plain loads; MSVC guards both.
__declspec(noinline) void LoadFormInfo(const void* form, u32* formID, u8* formType) {
	*formID = *reinterpret_cast<const volatile u32*>(static_cast<const u8*>(form) + 0x14);
	*formType = *reinterpret_cast<const volatile u8*>(static_cast<const u8*>(form) + 0x1A);
}

bool ReadFormInfo(const void* form, u32* formID, u8* formType) {
	__try {
		LoadFormInfo(form, formID, formType);
		return true;
	} __except (win::EXCEPTION_EXECUTE_HANDLER) {
		return false;
	}
}

// ---------------------------------------------------------------------------------------------
// Guarded ActorValueOwner calls
// ---------------------------------------------------------------------------------------------
using AVGetter = float (*)(void* owner, const void* av);

int FaultFilter(unsigned long code) {
	return code == win::EXCEPTION_ACCESS_VIOLATION ? win::EXCEPTION_EXECUTE_HANDLER : win::EXCEPTION_CONTINUE_SEARCH;
}

// Kept free of C++ objects with destructors so __try is allowed.
float CallGuarded(void* owner, const void* av, u32 slot, bool* faulted) {
	__try {
		auto vtable = *reinterpret_cast<AVGetter**>(owner);
		return vtable[slot](owner, av);
	} __except (FaultFilter(_exception_code())) {
		*faulted = true;
		return 0.0f;
	}
}

const char* SlotName(u32 slot) {
	switch (slot) {
	case 1: return "GetActorValue";
	case 2: return "GetPermanentActorValue";
	case 3: return "GetBaseActorValue";
	default: return "?";
	}
}

float Guarded(void* owner, const void* av, u32 slot) {
	if (!owner || !av || IsBlocked(av)) return 0.0f;

	bool faulted = false;
	const float value = CallGuarded(owner, av, slot, &faulted);
	if (!faulted) return value;

	Block(av);
	u32 formID = 0;
	u8 formType = 0;
	Line l;
	l.Str("Caught access violation in ActorValueOwner::").Str(SlotName(slot)).Str(" for ActorValueInfo ");
	if (ReadFormInfo(av, &formID, &formType))
		l.Hex(formID, 8).Str(" (form type ").Dec(formType).Str(")");
	else
		l.Hex(reinterpret_cast<uptr>(av)).Str(" (unreadable)");
	l.Str("; reported as 0 and skipped from now on.");
	Log(l);
	return 0.0f;
}

extern "C" float FTCP_GetActorValue(void* owner, const void* av) { return Guarded(owner, av, 1); }
extern "C" float FTCP_GetPermanentActorValue(void* owner, const void* av) { return Guarded(owner, av, 2); }
extern "C" float FTCP_GetBaseActorValue(void* owner, const void* av) { return Guarded(owner, av, 3); }

// ---------------------------------------------------------------------------------------------
// Patching
// ---------------------------------------------------------------------------------------------
struct Site {
	u8 vtableOffset;  // byte in "call [rax+xx]"
	void* target;     // guarded replacement
	const char* name;
	u8* address = nullptr;
	u32 matches = 0;
};

constexpr u8 kPattern[] = {
	0x49, 0x8B, 0x07,  // mov rax, [r15]
	0x49, 0x8B, 0xD6,  // mov rdx, r14
	0x49, 0x8B, 0xCF,  // mov rcx, r15
	0xFF, 0x50,        // call [rax+xx]   (xx follows)
};
constexpr u32 kSiteSize = sizeof(kPattern) + 1;  // 12
static_assert(kSiteSize == 12);

bool g_applied = false;

bool FindTextSection(u8* base, u8** text, u32* textSize) {
	if (base[0] != 'M' || base[1] != 'Z') return false;
	const u32 peOffset = *reinterpret_cast<u32*>(base + 0x3C);
	u8* nt = base + peOffset;
	if (nt[0] != 'P' || nt[1] != 'E' || nt[2] != 0 || nt[3] != 0) return false;
	const u16 sectionCount = *reinterpret_cast<u16*>(nt + 4 + 2);
	const u16 optionalSize = *reinterpret_cast<u16*>(nt + 4 + 16);
	u8* section = nt + 4 + 20 + optionalSize;
	for (u16 i = 0; i < sectionCount; ++i, section += 40) {
		if (EqualBytes(section, reinterpret_cast<const u8*>(".text\0\0\0"), 8)) {
			*textSize = *reinterpret_cast<u32*>(section + 8);  // VirtualSize
			*text = base + *reinterpret_cast<u32*>(section + 12);
			return true;
		}
	}
	return false;
}

// Executable page within +-2 GB of 'near' so a rel32 call can reach it.
u8* AllocateNear(u8* near) {
	constexpr uptr kGranularity = 0x10000;
	constexpr uptr kRange = 0x70000000;  // stay well inside rel32
	const uptr origin = reinterpret_cast<uptr>(near) & ~(kGranularity - 1);
	for (uptr delta = kGranularity; delta < kRange; delta += kGranularity) {
		if (origin > delta) {
			if (void* p = VirtualAlloc(reinterpret_cast<void*>(origin - delta), 0x1000, win::MEM_COMMIT | win::MEM_RESERVE,
			                           win::PAGE_EXECUTE_READWRITE))
				return static_cast<u8*>(p);
		}
		if (void* p = VirtualAlloc(reinterpret_cast<void*>(origin + delta), 0x1000, win::MEM_COMMIT | win::MEM_RESERVE,
		                           win::PAGE_EXECUTE_READWRITE))
			return static_cast<u8*>(p);
	}
	return nullptr;
}

bool InRel32(const u8* from, const u8* to) {
	const iptr d = reinterpret_cast<iptr>(to) - reinterpret_cast<iptr>(from);
	return d >= -0x7FFFFFFFLL && d <= 0x7FFFFFFFLL;
}

void TryApply(const char* when) {
	if (g_applied) return;

	u8* base = static_cast<u8*>(GetModuleHandleW(L"FusionTools.dll"));
	if (!base) {
		Line l;
		l.Str("[").Str(when).Str("] FusionTools.dll is not loaded; nothing to patch yet.");
		Log(l);
		return;
	}
	g_applied = true;  // one attempt once the module is present

	u8* text = nullptr;
	u32 textSize = 0;
	if (!FindTextSection(base, &text, &textSize)) {
		Log("FusionTools.dll: could not read its .text section; NOT patched.");
		return;
	}

	Site sites[] = {
		{0x18, reinterpret_cast<void*>(&FTCP_GetBaseActorValue), "GetBaseActorValue"},
		{0x10, reinterpret_cast<void*>(&FTCP_GetPermanentActorValue), "GetPermanentActorValue"},
		{0x08, reinterpret_cast<void*>(&FTCP_GetActorValue), "GetActorValue"},
	};

	for (u32 i = 0; i + kSiteSize <= textSize; ++i) {
		u8* p = text + i;
		if (p[0] != kPattern[0] || !EqualBytes(p, kPattern, sizeof(kPattern))) continue;
		for (auto& s : sites) {
			if (p[sizeof(kPattern)] == s.vtableOffset) {
				s.address = p;
				++s.matches;
			}
		}
	}

	{
		Line l;
		l.Str("FusionTools.dll at ").Hex(reinterpret_cast<uptr>(base)).Str(":");
		for (auto& s : sites) {
			l.Str(" ").Str(s.name).Str("=");
			if (s.matches == 1)
				l.Str("+").Hex(static_cast<uptr>(s.address - base));
			else
				l.Dec(s.matches).Str(" matches");
		}
		Log(l);
	}

	for (auto& s : sites) {
		if (s.matches != 1) {
			Log("Byte patterns did not match this FusionTools build exactly once each; NOT patched. "
			    "Nothing was changed.");
			return;
		}
	}

	u8* stubs = AllocateNear(base);
	if (!stubs) {
		Log("Could not allocate a code page near FusionTools.dll; NOT patched.");
		return;
	}
	for (auto& s : sites) {
		if (!InRel32(s.address + kSiteSize, stubs + 0x100)) {
			Log("Code page is out of rel32 range; NOT patched.");
			return;
		}
	}

	// Stubs: mov rax, imm64 ; jmp rax   (16 bytes apart)
	for (u32 i = 0; i < 3; ++i) {
		u8* stub = stubs + i * 16;
		const uptr target = reinterpret_cast<uptr>(sites[i].target);
		stub[0] = 0x48;
		stub[1] = 0xB8;
		CopyBytes(stub + 2, &target, 8);
		stub[10] = 0xFF;
		stub[11] = 0xE0;
		stub[12] = 0xCC;
		stub[13] = 0xCC;
		stub[14] = 0xCC;
		stub[15] = 0xCC;
	}
	u32 oldProtect = 0;
	VirtualProtect(stubs, 0x1000, win::PAGE_EXECUTE_READ, &oldProtect);
	FlushInstructionCache(GetCurrentProcess(), stubs, 0x1000);

	// Call sites.
	for (u32 i = 0; i < 3; ++i) {
		u8* site = sites[i].address;
		u8* stub = stubs + i * 16;
		const int rel = static_cast<int>(reinterpret_cast<iptr>(stub) - reinterpret_cast<iptr>(site + 11));
		u8 code[kSiteSize] = {
			0x49, 0x8B, 0xCF,  // mov rcx, r15
			0x49, 0x8B, 0xD6,  // mov rdx, r14
			0xE8, 0, 0, 0, 0,  // call stub
			0x90,              // nop
		};
		CopyBytes(code + 7, &rel, 4);

		if (!VirtualProtect(site, kSiteSize, win::PAGE_EXECUTE_READWRITE, &oldProtect)) {
			Log("VirtualProtect failed on a call site; patch is incomplete.");
			return;
		}
		CopyBytes(site, code, kSiteSize);
		u32 ignored = 0;
		VirtualProtect(site, kSiteSize, oldProtect, &ignored);
		FlushInstructionCache(GetCurrentProcess(), site, kSiteSize);
	}

	Log("Patched: console reference inspection now guards ActorValueOwner calls.");
}

f4se::PluginHandle g_handle = 0;

void OnF4SEMessage(f4se::Message* msg) {
	if (!msg) return;
	if (msg->type == f4se::kMessage_PostLoad)
		TryApply("PostLoad");
	else if (msg->type == f4se::kMessage_PostPostLoad)
		TryApply("PostPostLoad");
}

}  // namespace

// ---------------------------------------------------------------------------------------------
// F4SE exports
// ---------------------------------------------------------------------------------------------
extern "C" {

__declspec(dllexport) f4se::PluginVersionData F4SEPlugin_Version = {
	1,                // dataVersion
	kPluginVersion,   // pluginVersion
	"FusionToolsConsolePatch",
	"",
	1,                // addressIndependence: signatures (byte scan of FusionTools.dll)
	1,                // structureIndependence: no game structures
	{0},              // compatibleVersions: unused with the flags above
	0,
	0,
	0,
};

__declspec(dllexport) bool F4SEPlugin_Query(const f4se::Interface* f4se, f4se::PluginInfo* info) {
	info->infoVersion = 1;
	info->name = kPluginName;
	info->version = kPluginVersion;
	return f4se && !f4se->isEditor;
}

__declspec(dllexport) bool F4SEPlugin_Load(const f4se::Interface* f4se) {
	OpenLog();
	{
		Line l;
		l.Str(kPluginName).Str(" v").Dec(kPluginVersion).Str(" loaded; runtime ").Hex(f4se->runtimeVersion, 8);
		Log(l);
	}

	g_handle = f4se->GetPluginHandle();
	auto* messaging = static_cast<f4se::MessagingInterface*>(f4se->QueryInterface(f4se::kInterface_Messaging));
	if (!messaging || !messaging->RegisterListener(g_handle, "F4SE", &OnF4SEMessage)) {
		Log("Messaging interface unavailable; patching now.");
		TryApply("Load");
	}
	return true;
}

}  // extern "C"

// No CRT: a trivial entry point.
extern "C" int __stdcall FTCP_DllMain(void*, u32, void*) { return 1; }
