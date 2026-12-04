# FusionToolsConsolePatch

An F4SE plugin that stops **FusionTools** from crashing the game when you open the console and click an NPC.
FusionTools.dll is not modified on disk; this plugin patches it in memory when the game starts.

## Install

1. Copy `dist/FusionToolsConsolePatch.dll` (or a DLL from a CI run) to `Data\F4SE\Plugins\`, next to `FusionTools.dll`.
2. Start the game and check `Documents\My Games\Fallout4\F4SE\FusionToolsConsolePatch.log`. A working install logs:

   ```
   FusionTools.dll at 0x...: GetBaseActorValue=+0xC4F40 GetPermanentActorValue=+0xC4FEF GetActorValue=+0xC50A1
   Patched: console reference inspection now guards ActorValueOwner calls.
   ```

When the patch catches a fault, it adds a line naming the actor value, for example:

```
Caught access violation in ActorValueOwner::GetPermanentActorValue for ActorValueInfo 0x390049CC (form type 98); reported as 0 and skipped from now on.
```

## The crash

From the Buffout 4 log (Fallout 4 1.10.163):

```
EXCEPTION_ACCESS_VIOLATION at Fallout4.exe+0E9248B
[0] Fallout4.exe+0E9248B   (ID 401449)
[1] Fallout4.exe+0DF6E38   (ID 830312)
[2] FusionTools.dll+00C4FFB  DevToolsService::BuildReferenceDetails
[3] FusionTools.dll+00D842A  DevToolsService::InspectReference
[4] FusionTools.dll+00C7FAB  DevToolsService::CaptureConsoleClick
RBX/R14: ActorValueInfo "Rads" 0x390049CC (Dummy_Plugin_03.esp)
```

When you click a reference, `BuildReferenceDetails` loops over **every** `ActorValueInfo` form in the load order.
For each one it calls the actor's `GetBaseActorValue`, `GetPermanentActorValue` and `GetActorValue`.
One actor value added by a plugin (a second "Rads" record in `Dummy_Plugin_03.esp`) makes the engine read a bad pointer inside `GetPermanentActorValue`.

## The fix

The plugin finds the three virtual calls in that loop by their exact bytes. There is exactly one match each in this FusionTools build:

```
49 8B 07   mov rax,[r15]      ; ActorValueOwner*
49 8B D6   mov rdx,r14        ; ActorValueInfo*
49 8B CF   mov rcx,r15
FF 50 xx   call [rax+xx]      ; 18 base / 10 permanent / 08 current
```

It rewrites each call, in the same 12 bytes, to call a wrapper. The wrapper makes the same engine call inside `__try/__except`. If the engine faults, the wrapper returns 0 for that actor value and skips that actor value from then on. All other actor values still show normally.

If a future FusionTools build no longer matches the patterns, the plugin changes nothing and says so in its log.

## Limits

- Recovering from a fault inside engine code is a last resort. If the engine was holding a lock when it faulted, the game could hang instead of crashing. Skipping the actor value after its first fault keeps this to at most one occurrence per session.
- It treats the symptom in FusionTools. The underlying cause is the extra "Rads" actor value (0x390049CC) in `Dummy_Plugin_03.esp`. Check that record in xEdit; it is probably a copy of the vanilla Rads AVIF (0x000002E1) that came from a merge.

## Build

- **Windows (MSVC):** `cmake -S . -B build -A x64` then `cmake --build build --config Release`
- **Linux (clang-cl cross-build, no Windows SDK needed):** `./build_clang.sh [outdir]`

The source uses no Windows SDK or CRT headers, and the plugin has no dependencies beyond F4SE.

## Nexus description

Ready to paste into a Nexus Mods page (BBCode):

```
[size=4][b]FusionTools Console Click Crash Fix[/b][/size]

If your game crashes to desktop when you open the console and click on an NPC while FusionTools is installed, this fixes it.

[b]What's going on[/b]
When you click someone in the console, FusionTools reads every actor value in your load order on that NPC, including the ones mods add. If a mod adds a broken actor value, the game crashes trying to read it. In my case it was a duplicate "Rads" record left over from a plugin merge, but any bad actor value can cause it.

[b]What this does[/b]
It's a small F4SE plugin. When FusionTools reads an actor value that would crash the game, the plugin catches the crash and shows that value as 0. It then skips that value for the rest of the session. Everything else in the console works as normal.

It doesn't change any FusionTools files. The fix is applied in memory when the game loads, so you can remove it any time.

[b]Requirements[/b]
- F4SE
- FusionTools

[b]Installation[/b]
Install with your mod manager, or put FusionToolsConsolePatch.dll in Data\F4SE\Plugins\ next to FusionTools.dll.

To check it's working, open Documents\My Games\Fallout4\F4SE\FusionToolsConsolePatch.log. You should see "Patched". If it ever catches a bad actor value, the log names it, so you can find which mod it came from.

[b]Notes[/b]
- Made for the current FusionTools build. If a FusionTools update changes the affected code, this patch does nothing and says so in its log. It won't break anything.
- This works around the problem rather than fixing the bad record itself. If the log names an actor value, check it in xEdit.
- It should be safe to remove mid-playthrough because it doesn't touch your save.

Source code: https://github.com/LordRichardCL/Fallout-4-Various-Patches
```
