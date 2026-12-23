// Matching offscreen run of the app's sharp panel shader.
#include "bench.h"
#include "blit.h"
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES3/gl3.h>

static void attach(GLuint program, GLenum stage, const char *text) {
  GLuint shader = glCreateShader(stage);
  glShaderSource(shader, 1, &text, nullptr);
  glCompileShader(shader);
  GLint ok;
  glGetShaderiv(shader, GL_COMPILE_STATUS, &ok);
  REQUIRE(ok);
  glAttachShader(program, shader);
  glDeleteShader(shader);
}

int main() {
  EGLDisplay display = eglGetPlatformDisplay(EGL_PLATFORM_SURFACELESS_MESA,
                                             EGL_DEFAULT_DISPLAY, nullptr);
  REQUIRE(eglInitialize(display, nullptr, nullptr));
  EGLint attrs[] = {EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT, EGL_SURFACE_TYPE,
                    0, EGL_NONE};
  EGLConfig config;
  EGLint n;
  REQUIRE(eglChooseConfig(display, attrs, &config, 1, &n) && n);
  EGLint context_attrs[] = {EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE};
  EGLContext context =
      eglCreateContext(display, config, EGL_NO_CONTEXT, context_attrs);
  REQUIRE(context != EGL_NO_CONTEXT);
  REQUIRE(eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, context));
  printf("panel: %s\n", glGetString(GL_RENDERER));
  GLuint program = glCreateProgram();
  attach(program, GL_VERTEX_SHADER, blit::kVertex);
  attach(program, GL_FRAGMENT_SHADER, blit::kFragment);
  glLinkProgram(program);
  GLint ok;
  glGetProgramiv(program, GL_LINK_STATUS, &ok);
  REQUIRE(ok);
  glUseProgram(program);
  glDisable(GL_DITHER);
  glViewport(0, 0, 1024, 768);
  static uint32_t pixels[input + output];
  fill_input(pixels);
  GLuint tex[2], fbo[2], color[2];
  glGenTextures(2, tex);
  glGenFramebuffers(2, fbo);
  glGenRenderbuffers(2, color);
  for (int z = 0; z < 2; z++) {
    glBindTexture(GL_TEXTURE_2D, tex[z]);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 480, z ? 640 : 800, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, pixels + z * 800 * 480);
    glBindRenderbuffer(GL_RENDERBUFFER, color[z]);
    glRenderbufferStorage(GL_RENDERBUFFER, GL_RGBA8, 1024, 768);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[z]);
    glFramebufferRenderbuffer(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0,
                              GL_RENDERBUFFER, color[z]);
    REQUIRE(glCheckFramebufferStatus(GL_FRAMEBUFFER) ==
            GL_FRAMEBUFFER_COMPLETE);
  }
  double times[count];
  for (int i = -20; i < count; i++) {
    double start = now();
    for (int z = 0; z < 2; z++) {
      glBindFramebuffer(GL_FRAMEBUFFER, fbo[z]);
      glBindTexture(GL_TEXTURE_2D, tex[z]);
      glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
    }
    glFinish();
    if (i >= 0)
      times[i] = now() - start;
    REQUIRE(glGetError() == GL_NO_ERROR);
  }
  for (int z = 0; z < 2; z++) {
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[z]);
    glReadPixels(0, 0, 1024, 768, GL_RGBA, GL_UNSIGNED_BYTE,
                 pixels + input + z * 1024 * 768);
  }
  REQUIRE(glGetError() == GL_NO_ERROR);
  report(pixels, times);
  eglMakeCurrent(display, EGL_NO_SURFACE, EGL_NO_SURFACE, EGL_NO_CONTEXT);
  eglDestroyContext(display, context);
  eglTerminate(display);
}
