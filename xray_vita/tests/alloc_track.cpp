// Remembers who allocated every live block, for the PC test. tools/who_holds.py reads the result.
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include <sys/mman.h>

extern void (*xr_alloc_hook)(void*, void*, size_t);

namespace {
const uint32_t DEPTH = 24, STACKS = 1 << 18, BLOCKS = 1 << 23;  // both powers of two
struct stack { uint64_t hash; uint32_t frame[DEPTH], bytes, count, new_bytes, new_count; };
struct block { uint32_t address, size, stack; };  // address 1: removed
stack* stacks;
block* blocks;
uint32_t epoch, lost;
pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;

uint32_t place(uint32_t address) { return (address >> 3) * 2654435761u & (BLOCKS - 1); }

void remove(uint32_t address) {
    for (uint32_t i = place(address);; i = (i + 1) & (BLOCKS - 1)) {
        block& b = blocks[i];
        if (!b.address) return;
        if (b.address != address) continue;
        stack& s = stacks[b.stack & (STACKS - 1)];
        s.bytes -= b.size; --s.count;
        if (b.stack >> 31 && epoch) { s.new_bytes -= b.size; --s.new_count; }
        b.address = 1;
        return;
    }
}

__attribute__((noinline)) void hook(void* old_block, void* new_block, size_t size) {
    uint32_t frame[DEPTH] = {};
    if (new_block) {
        uintptr_t* fp = (uintptr_t*)__builtin_frame_address(0);
        for (uint32_t n = 0; n < DEPTH; ++n) {
            if (!fp || fp[1] < 0x400000 || fp[1] > 0x10000000) break;
            frame[n] = (uint32_t)fp[1];
            uintptr_t* next = (uintptr_t*)fp[0];
            if (next <= fp || (char*)next > (char*)fp + (1 << 20)) break;
            fp = next;
        }
    }
    pthread_mutex_lock(&lock);
    if (old_block) remove((uint32_t)(uintptr_t)old_block);
    if (new_block) {
        uint64_t hash = 14695981039346656037ull;
        for (uint32_t f : frame) hash = (hash ^ f) * 1099511628211ull;
        uint32_t s = (hash >> 20) & (STACKS - 1), tries = 0;
        while (stacks[s].hash && stacks[s].hash != hash && ++tries < 4096) s = (s + 1) & (STACKS - 1);
        if (tries == 4096) ++lost;
        else {
            if (!stacks[s].hash) { stacks[s].hash = hash; memcpy(stacks[s].frame, frame, sizeof frame); }
            uint32_t i = place((uint32_t)(uintptr_t)new_block);
            while (blocks[i].address > 1) i = (i + 1) & (BLOCKS - 1);
            blocks[i] = {(uint32_t)(uintptr_t)new_block, (uint32_t)size, s | epoch << 31};
            stacks[s].bytes += size; ++stacks[s].count;
            if (epoch) { stacks[s].new_bytes += size; ++stacks[s].new_count; }
        }
    }
    pthread_mutex_unlock(&lock);
}

void* pages(size_t size) { return mmap(nullptr, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); }
}

void alloc_track_start() {
    stacks = (stack*)pages(sizeof(stack) * STACKS);
    blocks = (block*)pages(sizeof(block) * BLOCKS);
    xr_alloc_hook = hook;
}
void alloc_track_mark() { pthread_mutex_lock(&lock); epoch = 1; pthread_mutex_unlock(&lock); }
void alloc_track_write(const char* path) {
    if (!stacks) return;
    FILE* f = fopen(path, "w");
    if (!f) { perror(path); return; }
    pthread_mutex_lock(&lock);
    fprintf(f, "lost %u\n", lost);
    for (uint32_t i = 0; i < STACKS; ++i) {
        const stack& s = stacks[i];
        if (!s.count) continue;
        fprintf(f, "%u %u %u %u", s.bytes, s.count, s.new_bytes, s.new_count);
        for (uint32_t a : s.frame) if (a) fprintf(f, " %x", a);
        fputc('\n', f);
    }
    pthread_mutex_unlock(&lock);
    fclose(f);
    printf("memory holders written to %s\n", path);
}
