/*
 * RR3 debug: GL call trace.
 *
 * Normally every wrapper here just forwards to vitaGL. While a trace is
 * active (rr3_trace_frames > 0) the GL calls of the game are written in
 * log.txt, with the state that matters for 3D (depth, culling, matrices,
 * vertex formats and the first vertex of each draw).
 *
 * A trace starts:
 *  - automatically once, after the game has drawn >= 40 objects per frame
 *    for 300 frames in a row (that is: during a race);
 *  - when L + R + SELECT are held (without START) for about half a second.
 * Each trace covers 2 frames.
 *
 * Shader names / locations (glGetUniformLocation, glGetAttribLocation,
 * glBindAttribLocation) are logged always, up to 800 lines.
 */

#include <psp2/kernel/clib.h>
#include <string.h>
#include <stdint.h>
#include <vitaGL.h>

#include "utils/logger.h"

volatile int rr3_trace_frames = 0;
volatile int rr3_trace_request = 0;
static int names_logged = 0;
#define NAMES_MAX 800

#define TR (rr3_trace_frames > 0)
/* caller inside libRRZ (loaded at 0x98000000) */
#define CALLER ((uintptr_t)__builtin_return_address(0) - 0x98000000)

/* --- float formatting without relying on %f ------------------------------ */
static char fbuf[16][24];
static int fidx = 0;
static const char *ff(float v) {
    char *b = fbuf[fidx++ & 15];
    if (v != v) { strcpy(b, "nan"); return b; }
    int neg = v < 0; if (neg) v = -v;
    if (v > 1e9f) { sceClibSnprintf(b, 24, "%sbig", neg ? "-" : ""); return b; }
    unsigned int ip = (unsigned int)v;
    unsigned int fp = (unsigned int)((v - (float)ip) * 1000.0f + 0.5f);
    if (fp >= 1000) { ip++; fp -= 1000; }
    sceClibSnprintf(b, 24, "%s%u.%03u", neg ? "-" : "", ip, fp);
    return b;
}

/* --- tracked state ----------------------------------------------------- */
typedef struct {
    int enabled;
    GLint size;
    GLenum type;
    GLboolean norm;
    GLsizei stride;
    const void *ptr;
    GLuint vbo;
} attr_t;
static attr_t attrs[16];
static GLuint cur_array_buffer = 0, cur_element_buffer = 0, cur_program = 0;

/* --- program / names ----------------------------------------------------- */
void tr_glUseProgram(GLuint p) {
    cur_program = p;
    if (TR) l_info("[tr] UseProgram %u", p);
    glUseProgram(p);
}

GLint tr_glGetUniformLocation(GLuint p, const GLchar *name) {
    GLint r = glGetUniformLocation(p, name);
    if (TR || names_logged < NAMES_MAX) {
        names_logged++;
        l_info("[tr] GetUniformLocation(prog %u, %s) = %d", p, name, r);
    }
    return r;
}

GLint tr_glGetAttribLocation(GLuint p, const GLchar *name) {
    GLint r = glGetAttribLocation(p, name);
    if (TR || names_logged < NAMES_MAX) {
        names_logged++;
        l_info("[tr] GetAttribLocation(prog %u, %s) = %d", p, name, r);
    }
    return r;
}

void tr_glBindAttribLocation(GLuint p, GLuint idx, const GLchar *name) {
    if (TR || names_logged < NAMES_MAX) {
        names_logged++;
        l_info("[tr] BindAttribLocation(prog %u, %u, %s)", p, idx, name);
    }
    glBindAttribLocation(p, idx, name);
}

/* --- vertex input -------------------------------------------------------- */
void tr_glBindBuffer(GLenum t, GLuint b) {
    if (t == GL_ARRAY_BUFFER) cur_array_buffer = b;
    else if (t == GL_ELEMENT_ARRAY_BUFFER) cur_element_buffer = b;
    if (TR) l_info("[tr] BindBuffer 0x%x %u (from 0x%x)", t, b, CALLER);
    glBindBuffer(t, b);
}

void tr_glVertexAttribPointer(GLuint i, GLint size, GLenum type, GLboolean norm, GLsizei stride, const void *ptr) {
    if (i < 16) {
        attrs[i].size = size; attrs[i].type = type; attrs[i].norm = norm;
        attrs[i].stride = stride; attrs[i].ptr = ptr; attrs[i].vbo = cur_array_buffer;
    }
    if (TR) l_info("[tr] VertexAttribPointer %u size %d type 0x%x norm %d stride %d ptr %p vbo %u (from 0x%x)",
                   i, size, type, norm, stride, ptr, cur_array_buffer, CALLER);
    glVertexAttribPointer(i, size, type, norm, stride, ptr);
}

void tr_glEnableVertexAttribArray(GLuint i) {
    if (TR) l_info("[tr] EnableVertexAttribArray %u (from 0x%x)", i, CALLER);
    if (i < 16) attrs[i].enabled = 1;
    glEnableVertexAttribArray(i);
}

void tr_glDisableVertexAttribArray(GLuint i) {
    if (TR) l_info("[tr] DisableVertexAttribArray %u (from 0x%x)", i, CALLER);
    if (i < 16) attrs[i].enabled = 0;
    glDisableVertexAttribArray(i);
}

/* --- uniforms ------------------------------------------------------------ */
void tr_glUniformMatrix4fv(GLint loc, GLsizei count, GLboolean tr, const GLfloat *v) {
    if (TR && v)
        l_info("[tr] UniformMatrix4fv loc %d n %d tr %d [%s %s %s %s | %s %s %s %s | %s %s %s %s | %s %s %s %s]",
               loc, count, tr, ff(v[0]), ff(v[1]), ff(v[2]), ff(v[3]), ff(v[4]), ff(v[5]), ff(v[6]), ff(v[7]),
               ff(v[8]), ff(v[9]), ff(v[10]), ff(v[11]), ff(v[12]), ff(v[13]), ff(v[14]), ff(v[15]));
    glUniformMatrix4fv(loc, count, tr, v);
}
void tr_glUniform4fv(GLint loc, GLsizei n, const GLfloat *v) {
    if (TR && v) l_info("[tr] Uniform4fv loc %d n %d (%s %s %s %s)", loc, n, ff(v[0]), ff(v[1]), ff(v[2]), ff(v[3]));
    glUniform4fv(loc, n, v);
}
void tr_glUniform3fv(GLint loc, GLsizei n, const GLfloat *v) {
    if (TR && v) l_info("[tr] Uniform3fv loc %d n %d (%s %s %s)", loc, n, ff(v[0]), ff(v[1]), ff(v[2]));
    glUniform3fv(loc, n, v);
}
void tr_glUniform2fv(GLint loc, GLsizei n, const GLfloat *v) {
    if (TR && v) l_info("[tr] Uniform2fv loc %d n %d (%s %s)", loc, n, ff(v[0]), ff(v[1]));
    glUniform2fv(loc, n, v);
}
void tr_glUniform4f(GLint loc, GLfloat a, GLfloat b, GLfloat c, GLfloat d) {
    if (TR) l_info("[tr] Uniform4f loc %d (%s %s %s %s)", loc, ff(a), ff(b), ff(c), ff(d));
    glUniform4f(loc, a, b, c, d);
}
void tr_glUniform3f(GLint loc, GLfloat a, GLfloat b, GLfloat c) {
    if (TR) l_info("[tr] Uniform3f loc %d (%s %s %s)", loc, ff(a), ff(b), ff(c));
    glUniform3f(loc, a, b, c);
}
void tr_glUniform1f(GLint loc, GLfloat a) {
    if (TR) l_info("[tr] Uniform1f loc %d (%s)", loc, ff(a));
    glUniform1f(loc, a);
}
void tr_glUniform1i(GLint loc, GLint a) {
    if (TR) l_info("[tr] Uniform1i loc %d (%d)", loc, a);
    glUniform1i(loc, a);
}

/* --- fixed state --------------------------------------------------------- */
void tr_glEnable(GLenum c) { if (TR) l_info("[tr] Enable 0x%x", c); glEnable(c); }
void tr_glDisable(GLenum c) { if (TR) l_info("[tr] Disable 0x%x", c); glDisable(c); }
void tr_glDepthFunc(GLenum f) { if (TR) l_info("[tr] DepthFunc 0x%x", f); glDepthFunc(f); }
void tr_glDepthMask(GLboolean m) { if (TR) l_info("[tr] DepthMask %d", m); glDepthMask(m); }
void tr_glDepthRangef(GLfloat n, GLfloat f) { if (TR) l_info("[tr] DepthRangef %s %s", ff(n), ff(f)); glDepthRangef(n, f); }
void tr_glCullFace(GLenum m) { if (TR) l_info("[tr] CullFace 0x%x", m); glCullFace(m); }
void tr_glFrontFace(GLenum m) { if (TR) l_info("[tr] FrontFace 0x%x", m); glFrontFace(m); }
void tr_glBlendFunc(GLenum s, GLenum d) { if (TR) l_info("[tr] BlendFunc 0x%x 0x%x", s, d); glBlendFunc(s, d); }
void tr_glColorMask(GLboolean r, GLboolean g, GLboolean b, GLboolean a) {
    if (TR) l_info("[tr] ColorMask %d %d %d %d", r, g, b, a);
    glColorMask(r, g, b, a);
}
void tr_glViewport(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (TR) l_info("[tr] Viewport %d %d %d %d", x, y, w, h);
    glViewport(x, y, w, h);
}
void tr_glScissor(GLint x, GLint y, GLsizei w, GLsizei h) {
    if (TR) l_info("[tr] Scissor %d %d %d %d", x, y, w, h);
    glScissor(x, y, w, h);
}
void tr_glClearColor(GLfloat r, GLfloat g, GLfloat b, GLfloat a) {
    if (TR) l_info("[tr] ClearColor %s %s %s %s", ff(r), ff(g), ff(b), ff(a));
    glClearColor(r, g, b, a);
}
void tr_glClearDepthf(GLfloat d) { if (TR) l_info("[tr] ClearDepthf %s", ff(d)); glClearDepthf(d); }
void tr_glBindTexture(GLenum t, GLuint id) { if (TR) l_info("[tr] BindTexture 0x%x %u", t, id); glBindTexture(t, id); }
void tr_glActiveTexture(GLenum t) { if (TR) l_info("[tr] ActiveTexture 0x%x", t); glActiveTexture(t); }

/* --- hooks used by the counted wrappers in dynlib.c ----------------------- */
void tr_log_clear(GLbitfield mask) {
    if (TR) l_info("[tr] Clear 0x%x", mask);
}

void tr_log_bindfb(GLenum t, GLuint fb) {
    if (TR) l_info("[tr] BindFramebuffer 0x%x 0x%x", t, fb);
}

static void dump_attribs(uint32_t first_vertex) {
    for (int i = 0; i < 16; i++) {
        attr_t *a = &attrs[i];
        if (!a->enabled) continue;
        if (!a->vbo && a->ptr && a->type == GL_FLOAT) {
            int st = a->stride ? a->stride : a->size * 4;
            const float *f = (const float *)((const uint8_t *)a->ptr + first_vertex * st);
            l_info("[tr]   attr %d: size %d float stride %d ptr %p v[%u] = (%s %s %s %s)", i, a->size, a->stride,
                   a->ptr, first_vertex, ff(f[0]), a->size > 1 ? ff(f[1]) : "-", a->size > 2 ? ff(f[2]) : "-",
                   a->size > 3 ? ff(f[3]) : "-");
        } else {
            l_info("[tr]   attr %d: size %d type 0x%x norm %d stride %d ptr %p vbo %u", i, a->size, a->type,
                   a->norm, a->stride, a->ptr, a->vbo);
        }
    }
}

void tr_log_draw_elements(GLenum mode, GLsizei count, GLenum type, const void *ind, uintptr_t caller) {
    if (!TR) return;
    GLint vp[4] = {0}, df = 0, fb = 0;
    glGetIntegerv(GL_VIEWPORT, vp);
    glGetIntegerv(GL_DEPTH_FUNC, &df);
    glGetIntegerv(GL_FRAMEBUFFER_BINDING, &fb);
    uint32_t first = 0;
    if (!cur_element_buffer && ind)
        first = (type == GL_UNSIGNED_INT) ? ((const uint32_t *)ind)[0] : ((const uint16_t *)ind)[0];
    l_info("[tr] DrawElements from 0x%x", caller - 0x98000000);
    l_info("[tr] DrawElements mode %u count %d type 0x%x ind %p ebo %u prog %u | depth %d func 0x%x cull %d blend %d fb 0x%x vp %d %d %d %d",
           mode, count, type, ind, cur_element_buffer, cur_program, glIsEnabled(GL_DEPTH_TEST), df,
           glIsEnabled(GL_CULL_FACE), glIsEnabled(GL_BLEND), fb, vp[0], vp[1], vp[2], vp[3]);
    {
        unsigned m = 0;
        for (int i = 0; i < 16; i++) if (attrs[i].enabled) m |= 1u << i;
        l_info("[tr]   enabled attribs mask 0x%x", m);
    }
    dump_attribs(first);
}

void tr_log_draw_arrays(GLenum mode, GLint first, GLsizei count) {
    if (!TR) return;
    l_info("[tr] DrawArrays mode %u first %d count %d prog %u | depth %d cull %d blend %d",
           mode, first, count, cur_program, glIsEnabled(GL_DEPTH_TEST), glIsEnabled(GL_CULL_FACE),
           glIsEnabled(GL_BLEND));
    dump_attribs(first);
}

/* Called by rr3_swap() at the end of every frame. */
void tr_end_frame(unsigned int draws_this_frame) {
    static int busy_frames = 0, auto_done = 1; // automatic trace off (set to 0 to enable)
    if (rr3_trace_frames > 0) {
        rr3_trace_frames--;
        l_info("[tr] ===== end of traced frame (%u draws) =====", draws_this_frame);
    }
    busy_frames = (draws_this_frame >= 40) ? busy_frames + 1 : 0;
    if (!auto_done && busy_frames >= 300) {
        auto_done = 1;
        rr3_trace_request = 1;
        l_info("[tr] automatic trace (race detected)");
    }
    if (rr3_trace_request && rr3_trace_frames == 0) {
        rr3_trace_request = 0;
        rr3_trace_frames = 2;
        l_info("[tr] ===== TRACE START =====");
    }
}

/* --- GL1 client arrays (should not be used by a GLES2 game) -------------- */
void tr_glVertexPointer(GLint size, GLenum type, GLsizei stride, const void *p) {
    if (TR) l_info("[tr] GL1 VertexPointer %d 0x%x %d %p (from 0x%x)", size, type, stride, p, CALLER);
    glVertexPointer(size, type, stride, p);
}
void tr_glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void *p) {
    if (TR) l_info("[tr] GL1 TexCoordPointer %d 0x%x %d %p (from 0x%x)", size, type, stride, p, CALLER);
    glTexCoordPointer(size, type, stride, p);
}
void tr_glColorPointer(GLint size, GLenum type, GLsizei stride, const void *p) {
    if (TR) l_info("[tr] GL1 ColorPointer %d 0x%x %d %p (from 0x%x)", size, type, stride, p, CALLER);
    glColorPointer(size, type, stride, p);
}
void tr_glEnableClientState(GLenum a) {
    if (TR) l_info("[tr] GL1 EnableClientState 0x%x (from 0x%x)", a, CALLER);
    glEnableClientState(a);
}
void tr_glDisableClientState(GLenum a) {
    if (TR) l_info("[tr] GL1 DisableClientState 0x%x (from 0x%x)", a, CALLER);
    glDisableClientState(a);
}
void tr_glVertexAttrib4f(GLuint i, GLfloat a, GLfloat b, GLfloat c, GLfloat d) {
    if (TR) l_info("[tr] VertexAttrib4f %u (%s %s %s %s) (from 0x%x)", i, ff(a), ff(b), ff(c), ff(d), CALLER);
    glVertexAttrib4f(i, a, b, c, d);
}
void tr_glVertexAttrib4fv(GLuint i, const GLfloat *v) {
    if (TR && v) l_info("[tr] VertexAttrib4fv %u (%s %s %s %s) (from 0x%x)", i, ff(v[0]), ff(v[1]), ff(v[2]), ff(v[3]), CALLER);
    glVertexAttrib4fv(i, v);
}
