// Every large allocation goes through here, so that the prototype can never grow past
// what the console has. Blocks come straight from the system, not from the C heap.
#pragma once
#include "engine.h"

namespace mem {

enum Pool { Main, Video, PoolCount };

// Limits, in bytes. The app asks for extended memory in param.sfo (ATTRIBUTE2=12):
// 365 MiB of main memory instead of 256. Of the 128 MiB of video memory an app can use
// 112. The console confirms both: see what it reports as free in the log.
const u32 MiB = 1024 * 1024;
const u32 kLimit[PoolCount] = {365 * MiB, 112 * MiB};

// What this prototype may use. The rest of main memory is for the game itself:
// scripts, AI, sounds, characters.
const u32 kBudget[PoolCount] = {152 * MiB, 80 * MiB};

// C heap: engine objects, level structures, temporary file buffers.
const u32 kHeapSize = 48 * MiB;
// The GPU's parameter buffer: in video memory, as measured on the console.
const u32 kParameterBuffer = 16 * MiB;
// What vitaGL, the GPU driver and the shader compiler take outside vitaGL's pools. 6 MB
// as measured.
const u32 kDriverReserve = 8 * MiB;
// Code, static data and stacks. 10 MB as measured.
const u32 kProgramReserve = 12 * MiB;

// vitaGL gets exactly the rest of the budget as its pools. They cannot grow, so neither
// can the renderer: everything the GPU reads lives in them.
const u32 kPool[PoolCount] = {kBudget[Main] - kHeapSize - kProgramReserve - kDriverReserve, kBudget[Video] - kParameterBuffer};

void init();           // charges the fixed costs above
void pools_created();  // charges what vitaGL took for itself when it started

// Zero-filled block from vitaGL's pools, readable by the GPU and not cached by the CPU.
// Stops the app with a message if the budget would be exceeded.
void* alloc(Pool pool, LPCSTR name, u32 size);

u32 used(Pool pool);
u32 heap_used();
void report();  // to the log: each block, then totals against budget and limit

}
