
// Added to the end of vitaGL's gxm.c by build.sh, for vitaGL-again.c: the part of scene_reset() for when nothing has to be reset.
GLboolean vgl_scene_goes_on(void) {
	if (in_use_framebuffer != active_write_fb || needs_scene_reset || dirty_framebuffer || dirty_query) {
		return GL_FALSE;
	}
	scene_not_flushed = GL_TRUE;
	return GL_TRUE;
}

// draw.c (changed by build.sh): the vertex buffer has more vertices than 16 bits can count, so index + base needs 32.
// vitaGL counts with 16 bits if the indices have 16, whatever the base is.
GLboolean vgl_wide_vertices = GL_FALSE;

// Counts the visible pixels of draws, as glBeginQuery does, but for many draws and without waiting. Four sets of 256 draws; a set
// may be used again when vgl_see_done() says so. build.sh makes vitaGL's buffer for 1024 counters.
static uint32_t see_sync[4];
void vgl_see_clear(GLuint set) {
	for (int core = 0; core < 4; core++) {
		sceClibMemset(&queries_buffer[core * MAX_QUERIES_NUM + set * 256], 0, 256 * sizeof(uint32_t));
	}
	see_sync[set] = 0xFFFFFFFF;
}
void vgl_see_begin(GLuint set, GLuint draw) {
	sceGxmSetFrontVisibilityTestOp(gxm_context, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
	sceGxmSetBackVisibilityTestOp(gxm_context, SCE_GXM_VISIBILITY_TEST_OP_INCREMENT);
	sceGxmSetFrontVisibilityTestIndex(gxm_context, set * 256 + draw);
	sceGxmSetBackVisibilityTestIndex(gxm_context, set * 256 + draw);
	sceGxmSetFrontVisibilityTestEnable(gxm_context, SCE_GXM_VISIBILITY_TEST_ENABLED);
	sceGxmSetBackVisibilityTestEnable(gxm_context, SCE_GXM_VISIBILITY_TEST_ENABLED);
}
void vgl_see_end(GLuint set) {
	sceGxmSetFrontVisibilityTestEnable(gxm_context, SCE_GXM_VISIBILITY_TEST_DISABLED);
	sceGxmSetBackVisibilityTestEnable(gxm_context, SCE_GXM_VISIBILITY_TEST_DISABLED);
	see_sync[set] = query_fence.value + 1; // scene_end() counts up
}
// For a draw that cannot be counted: it is taken for visible. Not while the GPU counts this one.
void vgl_see_visible(GLuint set, GLuint draw) {
	queries_buffer[set * 256 + draw] = 0xFFFF;
	see_sync[set] = query_fence.value + 1;
}
GLboolean vgl_see_done(GLuint set, GLuint draws, GLuint *pixels) {
	if (see_sync[set] > *query_fence.address) {
		return GL_FALSE;
	}
	static uint32_t counts[256];
	sceClibMemset(pixels, 0, draws * sizeof(uint32_t));
	for (int core = 0; core < 4; core++) {
		sceClibMemcpy(counts, &queries_buffer[core * MAX_QUERIES_NUM + set * 256], draws * sizeof(uint32_t));
		for (GLuint i = 0; i < draws; i++) {
			pixels[i] += counts[i];
		}
	}
	return GL_TRUE;
}

// For d3d9_gl.cpp: Direct3D lets two targets share one depth buffer, vitaGL gives each framebuffer its own. The heat haze is drawn
// into a target of its own, but walls drawn before it into the scene's target must hide it. vgl_lend_depth(to, from) makes `to`
// draw with the depth that `from` stored (vglSetFramebufferStoreLoadMode) until vgl_lend_depth(0, 0) gives `to` its own back,
// which must wait until the scene that used it has ended.
static framebuffer *depth_lent_to;
static SceGxmDepthStencilSurface depth_own;
static uint8_t depth_own_state;
void vgl_lend_depth(GLuint to, GLuint from) {
	framebuffer *t = (framebuffer *)to, *f = (framebuffer *)from;
	if (depth_lent_to) {
		depth_lent_to->depthbuffer = depth_own;
		depth_lent_to->depthbuffer_state = depth_own_state;
		if (depth_lent_to == active_write_fb || depth_lent_to == in_use_framebuffer) {
			dirty_framebuffer = GL_TRUE;
		}
		depth_lent_to = NULL;
	}
	if (!t || !f || t == f || !(f->depthbuffer_state & DEPTHBUFFER_READY) || t->width != f->width || t->height != f->height) {
		return;
	}
	depth_own = t->depthbuffer;
	depth_own_state = t->depthbuffer_state;
	t->depthbuffer = f->depthbuffer;
	vglDepthStencilSurfaceSetForceStoreLoadMode(&t->depthbuffer, GL_FALSE, GL_TRUE);
	t->depthbuffer_state = (f->depthbuffer_state & DEPTHBUFFER_WANTS_STENCIL) | DEPTHBUFFER_WANTS_LOAD | DEPTHBUFFER_READY;
	depth_lent_to = t;
	if (t == active_write_fb || t == in_use_framebuffer) {
		dirty_framebuffer = GL_TRUE;
	}
}

// Direct3D lets many targets share one depth surface that each clears before use (the game's 512 x 512 shadow targets share one).
// vitaGL gives each framebuffer a hidden depth and stencil buffer of its own, 1.25 MB at that size, and the GPU memory runs out.
// vgl_share_depth(to, from) makes `to` use the depth buffer of `from`, freeing its own: it returns 1 if they now share. Neither may
// store or load its depth, so the memory is only scratch space for scenes that run one after another. vgl_unshare_depth(to) lets
// `to` forget it without freeing it, and must come before anything that would free it: deleting `to` or attaching other depth.
int vgl_share_depth(GLuint to, GLuint from) {
	framebuffer *t = (framebuffer *)to, *f = (framebuffer *)from;
	if (!t || !f || t == f || t == depth_lent_to || f == depth_lent_to || !(f->depthbuffer_state & DEPTHBUFFER_READY)) {
		return 0;
	}
	if (t->width != f->width || t->height != f->height || VGL_FRAMEBUFFER_MSAA(t) != VGL_FRAMEBUFFER_MSAA(f)) {
		return 0;
	}
	if ((f->depthbuffer_state | t->depthbuffer_state) & (DEPTHBUFFER_WANTS_LOAD | DEPTHBUFFER_WANTS_STORE)) {
		return 0;
	}
	if ((t->depthbuffer_state & DEPTHBUFFER_WANTS_STENCIL) && !(f->depthbuffer_state & DEPTHBUFFER_WANTS_STENCIL)) {
		return 0;
	}
	if (t->depthbuffer_state & DEPTHBUFFER_READY) {
		mark_depth_stencil_as_dirty(&t->depthbuffer);  // freed once the GPU is done with it
	}
	t->depthbuffer = f->depthbuffer;
	t->depthbuffer_state = f->depthbuffer_state;
	if (t == active_write_fb || t == in_use_framebuffer) {
		dirty_framebuffer = GL_TRUE;
	}
	return 1;
}
void vgl_unshare_depth(GLuint to) {
	framebuffer *t = (framebuffer *)to;
	if (!t) {
		return;
	}
	t->depthbuffer_state &= ~DEPTHBUFFER_READY;
	if (t == active_write_fb || t == in_use_framebuffer) {
		dirty_framebuffer = GL_TRUE;
	}
}
