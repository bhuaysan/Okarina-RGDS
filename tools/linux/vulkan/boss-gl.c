#include "sequence.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl31.h>
static GLuint programs[MaxPrograms], batches[MaxPrograms],
    textures[MaxTextures];
static GLuint program(int id, int instanced) {
  GLuint p = glCreateProgram();
  for (int i = 0; i < 2; i++) {
    GLuint shader = glCreateShader(i ? GL_FRAGMENT_SHADER : GL_VERTEX_SHADER);
    const char *suffix = instanced ? (i ? "frag.inst.gl" : "vert.inst.gl")
                                   : (i ? "frag.gl" : "vert.gl");
    const char *s = source(id, suffix, NULL);
    glShaderSource(shader, 1, &s, NULL);
    free((void *)s);
    glCompileShader(shader);
    GLint ok;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
    if (!ok) {
      char msg[2048];
      glGetShaderInfoLog(shader, sizeof msg, NULL, msg);
      fprintf(stderr, "%s\n", msg);
      TEST(ok);
    }
    glAttachShader(p, shader);
    glDeleteShader(shader);
  }
  glLinkProgram(p);
  int ok;
  glGetProgramiv(p, GL_LINK_STATUS, &ok);
  TEST(ok);
  return p;
}
static void toggle(GLenum cap, int on) {
  if (on)
    glEnable(cap);
  else
    glDisable(cap);
}
int main(int argc, char **argv) {
  int instanced = argc == 3 && !strcmp(argv[2], "gl-inst");
  int sequence = (argc == 2 || instanced) && !strcmp(argv[1], "sequence");
  TEST(!instanced || sequence);
  const char *mode = instanced ? "gl-inst" : "gl";
  if (sequence)
    load_sequence();
  else
    load_scene(argc, argv);
  EGLDisplay display =
      eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
  TEST(eglInitialize(display, NULL, NULL));
  EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE,
                    0, EGL_NONE};
  EGLConfig config;
  EGLint n;
  TEST(eglChooseConfig(display, attrs, &config, 1, &n) && n);
  EGLint ca[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  EGLContext context = eglCreateContext(display, config, EGL_NO_CONTEXT, ca);
  TEST(context &&
       eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context));
  printf("GL %s\n", glGetString(GL_RENDERER));
  fflush(stdout);
  GLint limit;
  glGetIntegerv(GL_MAX_UNIFORM_BLOCK_SIZE, &limit);
  TEST(!instanced || limit >= Batch * Block);
  GLuint fbo, rb[2], buf;
  glGenFramebuffers(1, &fbo);
  glBindFramebuffer(GL_FRAMEBUFFER, fbo);
  glGenRenderbuffers(2, rb);
  for (int i = 0; i < 2; i++) {
    glBindRenderbuffer(GL_RENDERBUFFER, rb[i]);
    glRenderbufferStorage(GL_RENDERBUFFER, i ? GL_DEPTH24_STENCIL8 : GL_RGBA8,
                          Width, Height);
    glFramebufferRenderbuffer(
        GL_FRAMEBUFFER, i ? GL_DEPTH_STENCIL_ATTACHMENT : GL_COLOR_ATTACHMENT0,
        GL_RENDERBUFFER, rb[i]);
  }
  TEST(glCheckFramebufferStatus(GL_FRAMEBUFFER) == GL_FRAMEBUFFER_COMPLETE);
  GLuint vao;
  glGenVertexArrays(1, &vao);
  glBindVertexArray(vao);
  glGenBuffers(1, &buf);
  glBindBuffer(GL_ARRAY_BUFFER, buf);
  if (sequence)
    glBufferData(GL_ARRAY_BUFFER, seq.maximum + (instanced ? Batch * Block : 0),
                 NULL, GL_STREAM_DRAW);
  else
    glBufferData(GL_ARRAY_BUFFER, scene.bytes, data, GL_STATIC_DRAW);
  glBindBuffer(GL_ELEMENT_ARRAY_BUFFER, buf);
  glBindVertexBuffer(0, buf, 0, Stride);
  for (int i = 0; i < 8; i++) {
    glEnableVertexAttribArray(i);
    glVertexAttribFormat(i, 4, GL_FLOAT, GL_FALSE, i * 16);
    glVertexAttribBinding(i, 0);
  }
  glGenTextures(scene.textures, textures);
  for (int i = 0; i < scene.textures; i++) {
    Texture t = scene.t[i];
    glBindTexture(GL_TEXTURE_2D, textures[i]);
    glTexStorage2D(GL_TEXTURE_2D, t.hi + 1, GL_RGBA8, t.w, t.h);
    for (int j = 0; j <= t.hi; j++) {
      int w = t.w >> j, h = t.h >> j;
      glTexSubImage2D(GL_TEXTURE_2D, j, 0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE,
                      data + t.offset);
      t.offset += w * h * 4;
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, t.min);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, t.mag);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, t.s);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, t.t);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAX_LOD, t.hi);
  }
  for (int i = 0; i < scene.draws; i++) {
    int p = scene.d[i].state.program;
    if (!programs[p])
      programs[p] = program(p, 0);
    if (instanced && !batches[p])
      batches[p] = program(p, 1);
  }
  glDisable(GL_DITHER);
  glEnable(GL_DEPTH_TEST);
  glViewport(0, 0, Width, Height);
  TEST(!glGetError());
  double times[Samples];
  static uint32_t pixels[Width * Height];
  for (int k = sequence ? 0 : -Warm; k < (sequence ? seq.frames : Samples);
       k++) {
    if (sequence)
      next_frame(k);
    double upload = now();
    if (sequence)
      glBufferSubData(GL_ARRAY_BUFFER, 0, scene.bytes, data);
    double start = now();
    glDepthMask(GL_TRUE);
    glColorMask(1, 1, 1, 1);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);
    int last[3] = {-1, -1, -1};
    int calls = 0;
    GLuint bound = 0;
    for (int i = 0; i < scene.draws;) {
      int count = instanced ? instances(i, NULL) : 1;
      Draw *d = &scene.d[i];
      State s = d->state;
      GLuint current = count > 1 ? batches[s.program] : programs[s.program];
      if (bound != current) {
        glUseProgram(current);
        bound = current;
      }
      if (!i || memcmp(&s, &scene.d[i - 1].state, sizeof s)) {
        toggle(GL_CULL_FACE, s.cull);
        toggle(GL_BLEND, s.blend);
        glDepthFunc(s.depth);
        glDepthMask(s.write);
        glColorMask(s.mask & 1, s.mask & 2, s.mask & 4, s.mask & 8);
        glBlendFuncSeparate(s.sr, s.dr, s.sa, s.da);
        glBlendEquationSeparate(s.eq, s.ae);
      }
      for (int j = 0; j < 3; j++)
        if (d->tex[j] >= 0 && last[j] != d->tex[j]) {
          glActiveTexture(GL_TEXTURE0 + j);
          glBindTexture(GL_TEXTURE_2D, textures[d->tex[j]]);
          last[j] = d->tex[j];
        }
      glBindBufferRange(GL_UNIFORM_BUFFER, 3, buf, d->uniform,
                        count > 1 ? Batch * Block : Block);
      glBindVertexBuffer(0, buf, d->vertex, Stride);
      void *index = (void *)(intptr_t)d->index;
      if (count > 1)
        glDrawElementsInstanced(s.mode, d->count, GL_UNSIGNED_SHORT, index,
                                count);
      else
        glDrawElements(s.mode, d->count, GL_UNSIGNED_SHORT, index);
      i += count;
      calls++;
    }
    glFinish();
    if (sequence) {
      double end = now();
      printf("frame %s %d %d %.4f %.4f 0 0 0 0 0 0 0 %d\n", mode, scene.frame,
             scene.draws, end - start, start - upload, calls);
      if (seq.verify) {
        glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
        verify_frame(mode, pixels);
      }
    } else if (k >= 0)
      times[k] = now() - start;
    TEST(!glGetError());
  }
  if (!sequence) {
    glReadPixels(0, 0, Width, Height, GL_RGBA, GL_UNSIGNED_BYTE, pixels);
    TEST(!glGetError());
    result("gl", times, pixels);
  } else
    fclose(seq.file);
  free(data);
  eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroyContext(display, context);
  eglTerminate(display);
}
