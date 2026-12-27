
// Added to the end of vitaGL's custom_shaders.c by build.sh.
// vglDrawElementsAgain draws like the last glDrawElementsBaseVertex(GL_TRIANGLES, ..., GL_UNSIGNED_SHORT, ...) did. Since then
// nothing may have been set but constants, the index buffer and, if "textures" says so, textures and their settings. The GPU's
// context still has the rest. Returns GL_FALSE and draws nothing if a new scene has to begin.
// The vertices begin "shift" bytes into their buffer; "moved" says that this differs from the last draw. So 16 bits can count
// them in a large buffer, which the GPU does faster than with 32. vglDrawElementsShifted is the same for a draw in full.
GLboolean vgl_scene_goes_on(void);  // vitaGL-scene.c
GLboolean vglDrawElementsAgain(GLsizei count, const GLvoid *indices, GLint base_vertex, GLboolean textures, GLuint shift, GLboolean moved) {
	if (!cur_program || !cur_vao->index_array_unit || !vgl_scene_goes_on()) {
		return GL_FALSE;
	}
	program *p = &progs[cur_program - 1];
	if (textures) {
		for (int i = 0; i < p->max_frag_texunit_idx; i++) {
			if (p->frag_texunits[i]) {
				int unit = (int)p->frag_texunits[i]->sampler_index;
				texture *tex = &texture_slots[texture_units[unit].tex_id[p->frag_texunits[i]->type == UNIFORM_CUBE_SAMPLER ? 2 : tex2d_override]];
				if (samplers[unit] || tex->overridden) {
					return GL_FALSE;
				}
				tex->last_frame = vgl_framecount;
				sceGxmSetFragmentTexture(gxm_context, i, &tex->gxm_tex);
			}
		}
	}
	if (moved) {
		// As _glDrawElements_CustomShadersIMPL decides it: "packed" has the attributes' offsets in the vertex program
		uint8_t first = p->attr_map[0];
		GLboolean is_packed = p->attr_num > 1;
		for (int i = 0; i < p->attr_num; i++) {
			if (!(cur_vao->vertex_attrib_state & (1 << p->attr_map[i])) || !cur_vao->vertex_attrib_vbo[p->attr_map[i]]) {
				return GL_FALSE;
			}
			if (cur_vao->vertex_attrib_vbo[p->attr_map[i]] != cur_vao->vertex_attrib_vbo[first]) {
				is_packed = GL_FALSE;
			}
		}
		if (is_packed) {
			uint32_t a = cur_vao->vertex_attrib_offsets[first], b = cur_vao->vertex_attrib_offsets[p->attr_map[1]];
			uint32_t stride = p->has_unaligned_attrs ? cur_vao->vertex_stream_config[first].stride : cur_vao->vertex_stream_config[0].stride;
			is_packed = a + stride > b && b > a;
		}
		for (int i = 0; i < p->attr_num; i++) {
			uint8_t attr_idx = p->attr_map[i];
			uint8_t *start = (uint8_t *)((vbo *)cur_vao->vertex_attrib_vbo[attr_idx])->ptr + shift;
			sceGxmSetVertexStream(gxm_context, i, is_packed ? start : start + cur_vao->vertex_attrib_offsets[attr_idx]);
		}
	}
	upload_uniforms();
	vbo *gpu_buf = (vbo *)cur_vao->index_array_unit;
	gpu_buf->last_frame = vgl_framecount;
	sceGxmDraw(gxm_context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16 + base_vertex, (uint8_t *)gpu_buf->ptr + (uint32_t)indices, count);
	return GL_TRUE;
}
void vglDrawElementsShifted(GLsizei count, const GLvoid *indices, GLint base_vertex, GLuint shift) {
	vbo *buffer = (vbo *)cur_vao->vertex_attrib_vbo[progs[cur_program - 1].attr_map[0]];
	buffer->ptr = (uint8_t *)buffer->ptr + shift;
	glDrawElementsBaseVertex(GL_TRIANGLES, count, GL_UNSIGNED_SHORT, indices, base_vertex);
	buffer->ptr = (uint8_t *)buffer->ptr - shift;
}

// Counts the visible pixels of the last draw's triangles as if they had no holes, by drawing them once more without colour or depth.
// The GPU must not count a draw whose pixel program discards (punch-through): three times one of its cores stopped within such a
// draw and the system ended the game ("render gpu crash", scripts/gpucrash.py). So the program is changed too, not only switched off:
// it brings its pass type along. Takes what the last draw took; GL_FALSE and nothing drawn if a new scene has to begin.
void vgl_see_begin(GLuint set, GLuint draw);
void vgl_see_end(GLuint set);
GLboolean vglDrawElementsSeen(GLuint set, GLuint draw, GLsizei count, const GLvoid *indices, GLint base_vertex) {
	if (!cur_program || !cur_vao->index_array_unit || !vgl_scene_goes_on()) {
		return GL_FALSE;
	}
	program *p = &progs[cur_program - 1];
	vbo *gpu_buf = (vbo *)cur_vao->index_array_unit;
	sceGxmSetFragmentProgram(gxm_context, is_fbo_float ? clear_fragment_program_float_patched : clear_fragment_program_patched);
	sceGxmSetFrontFragmentProgramEnable(gxm_context, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
	sceGxmSetBackFragmentProgramEnable(gxm_context, SCE_GXM_FRAGMENT_PROGRAM_DISABLED);
	change_depth_write(SCE_GXM_DEPTH_WRITE_DISABLED);
	vgl_see_begin(set, draw);
	sceGxmDraw(gxm_context, SCE_GXM_PRIMITIVE_TRIANGLES, SCE_GXM_INDEX_FORMAT_U16 + base_vertex, (uint8_t *)gpu_buf->ptr + (uint32_t)indices, count);
	vgl_see_end(set);
	change_depth_write((depth_mask_state && depth_test_state) ? SCE_GXM_DEPTH_WRITE_ENABLED : SCE_GXM_DEPTH_WRITE_DISABLED);
	sceGxmSetFrontFragmentProgramEnable(gxm_context, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
	sceGxmSetBackFragmentProgramEnable(gxm_context, SCE_GXM_FRAGMENT_PROGRAM_ENABLED);
	sceGxmSetFragmentProgram(gxm_context, p->fprog);
	return GL_TRUE;
}

// Texture streaming (platform/src/xr_stream.cpp): lets a compressed texture use other levels, laid out in memory as vitaGL would have done, or
// with data 0 its own again. Filters and the like stay. Between two frames only; the memory belongs to the caller. Returns how many levels
// it had, 0 if the texture is not one for this.
int vglTextureLevels(GLuint name, const void *data, GLsizei w, GLsizei h, GLsizei levels) {
	texture *tex = &texture_slots[name];
	uint32_t *words = (uint32_t *)&tex->gxm_tex;
	if (tex->status != TEX_VALID || tex->palette_data || (words[1] >> 29) != 5) {
		return 0;
	}
	int before = tex->mip_count;
	words[1] = (words[1] & 0xFF000000) | ((uint32_t)(w - 1) << 12) | (uint32_t)(h - 1);
	words[2] = (words[2] & 3) | ((uint32_t)(data ? data : tex->data) & 0xFFFFFFFC);
	tex->mip_count = levels;
	vglSetTexMipmapCount(&tex->gxm_tex, tex->use_mips ? levels : 0);
	return before;
}
// For tests: the memory of the texture's own levels, whatever vglTextureLevels gave it.
const void *vglTextureOwn(GLuint name) {
	return texture_slots[name].status == TEX_VALID ? texture_slots[name].data : 0;
}
