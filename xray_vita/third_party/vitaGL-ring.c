
// Takes the place of vitaGL's own function at the end of gxm_utils.c (build.sh). There one ring of 2 MB held the constants of all draws and began
// again when it was full, whether or not the GPU had drawn with the old ones. At night, with 16 soldiers and their lamps near, three frames have
// 1.9 MB; beyond that surfaces flash in wrong colours, drawn with another draw's constants. Now the ring is twice as large, and a frame's part is
// used again only when the GPU says that the frame's last scene is done (scene_end's notification). Constants may serve all scenes of a frame.
uint8_t *vgl_reserve_data_pool(uint32_t size);
void *vglReserveUniformCircularPoolBuffer(uint32_t size) {
	static struct {
		uint32_t end, scene;
	} under_way[16]; // frames that the GPU may still read, the oldest first
	static uint32_t count, frame, head, tail; // positions go on past the ring's end: modulo its size
	if (frame != vgl_framecount) {
		frame = vgl_framecount;
		if (count == 16) { // never so many: only then are two taken for one
			count--;
		}
		under_way[count].end = head;
		under_way[count++].scene = query_fence.value;
	}
	uint32_t at = head;
	if (at % UNIFORM_CIRCULAR_POOL_SIZE + size > UNIFORM_CIRCULAR_POOL_SIZE) {
		at += UNIFORM_CIRCULAR_POOL_SIZE - at % UNIFORM_CIRCULAR_POOL_SIZE;
	}
	for (int tries = 0; at + size - tail > UNIFORM_CIRCULAR_POOL_SIZE; tries++) {
		uint32_t done = 0;
		while (done < count && (int32_t)(*query_fence.address - under_way[done].scene) >= 0) {
			tail = under_way[done++].end;
		}
		count -= done;
		for (uint32_t i = 0; done && i < count; i++) {
			under_way[i] = under_way[i + done];
		}
		if (!done) {
			if (!count || tries > 1000) { // this frame alone fills it
				return vgl_reserve_data_pool(size);
			}
			sceKernelDelayThread(100);
		}
	}
	head = at + size;
	return unif_pool + at % UNIFORM_CIRCULAR_POOL_SIZE;
}
