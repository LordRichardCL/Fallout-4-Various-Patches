#!/usr/bin/env bash
# Cross-build FusionToolsConsolePatch.dll from Linux with clang-cl + lld-link, without the
# Windows SDK or the MSVC CRT. On Windows, use CMakeLists.txt with MSVC instead.
set -euo pipefail
here="$(cd "$(dirname "$0")" && pwd)"
out="${1:-$here/build}"
mkdir -p "$out"
cc="$(command -v clang-cl || echo /usr/lib/llvm-18/bin/clang-cl)"

# Import libraries generated from tiny .def files.
printf 'LIBRARY kernel32.dll\nEXPORTS\n%s\n' GetModuleHandleW GetModuleFileNameW VirtualAlloc VirtualProtect \
	FlushInstructionCache GetCurrentProcess CreateFileW WriteFile FlushFileBuffers \
	AcquireSRWLockExclusive ReleaseSRWLockExclusive AcquireSRWLockShared ReleaseSRWLockShared > "$out/kernel32.def"
printf 'LIBRARY shell32.dll\nEXPORTS\nSHGetFolderPathW\n' > "$out/shell32.def"
printf 'LIBRARY ntdll.dll\nEXPORTS\n__C_specific_handler\n' > "$out/ntdll.def"
for l in kernel32 shell32 ntdll; do llvm-dlltool -m i386:x86-64 -d "$out/$l.def" -l "$out/$l.lib"; done

flags=(--target=x86_64-pc-windows-msvc /c /O2 /GS- /Gs1000000 /EHs-c- /GR- /std:c++20 /W4 -fms-compatibility /Zl)
"$cc" "${flags[@]}" "$here/src/FusionToolsConsolePatch.cpp" /Fo"$out/patch.obj"
"$cc" "${flags[@]}" "$here/tools/nocrt.cpp" /Fo"$out/nocrt.obj"

lld-link /dll /nodefaultlib /entry:FTCP_DllMain /machine:x64 /subsystem:windows \
	/out:"$out/FusionToolsConsolePatch.dll" "$out/patch.obj" "$out/nocrt.obj" \
	"$out/kernel32.lib" "$out/shell32.lib" "$out/ntdll.lib"
echo "built $out/FusionToolsConsolePatch.dll"
