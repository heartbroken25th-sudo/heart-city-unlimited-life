#include "native-renderer.h"
#include "engine/math/math3d.h"

#include <jni.h>
#include <cstddef>
#include <vector>

namespace {

// GPU handles (reset and rebuilt on every onSurfaceCreated).
GLuint gProgram = 0;
GLuint gVao = 0;
GLuint gVbo = 0;
GLint  gMvpLocation = -1;

GLint  gViewportWidth = 0;
GLint  gViewportHeight = 0;

GLsizei gGridVertexCount = 0;
GLsizei gPyramidVertexCount = 0;
GLsizei gTotalVertexCount = 0;

// Shaders: #version 300 es MUST start at byte 0.
const char* kVertexShaderSource =
    "#version 300 es\n"
    "layout(location = 0) in vec3 aPosition;\n"
    "layout(location = 1) in vec3 aColor;\n"
    "uniform mat4 uMVP;\n"
    "out vec3 vColor;\n"
    "void main() {\n"
    "    gl_Position = uMVP * vec4(aPosition, 1.0);\n"
    "    vColor = aColor;\n"
    "}\n";

const char* kFragmentShaderSource =
    "#version 300 es\n"
    "precision mediump float;\n"
    "in vec3 vColor;\n"
    "out vec4 fragColor;\n"
    "void main() {\n"
    "    fragColor = vec4(vColor, 1.0);\n"
    "}\n";

GLuint compileShader(GLenum type, const char* source) {
    GLuint shader = glCreateShader(type);
    if (shader == 0) {
        HC_LOGE("glCreateShader failed (type=%u)", static_cast<unsigned>(type));
        return 0;
    }

    glShaderSource(shader, 1, &source, nullptr);
    glCompileShader(shader);

    GLint compiled = GL_FALSE;
    glGetShaderiv(shader, GL_COMPILE_STATUS, &compiled);
    if (compiled != GL_TRUE) {
        GLint logLength = 0;
        glGetShaderiv(shader, GL_INFO_LOG_LENGTH, &logLength);
        if (logLength > 0) {
            GLchar* log = new GLchar[logLength];
            glGetShaderInfoLog(shader, logLength, nullptr, log);
            HC_LOGE("Shader compile failed (type=%u): %s",
                    static_cast<unsigned>(type), log);
            delete[] log;
        }
        glDeleteShader(shader);
        return 0;
    }
    return shader;
}

GLuint linkProgram(GLuint vertexShader, GLuint fragmentShader) {
    GLuint program = glCreateProgram();
    if (program == 0) {
        HC_LOGE("glCreateProgram failed");
        return 0;
    }
    glAttachShader(program, vertexShader);
    glAttachShader(program, fragmentShader);
    glLinkProgram(program);

    GLint linked = GL_FALSE;
    glGetProgramiv(program, GL_LINK_STATUS, &linked);
    if (linked != GL_TRUE) {
        GLint logLength = 0;
        glGetProgramiv(program, GL_INFO_LOG_LENGTH, &logLength);
        if (logLength > 0) {
            GLchar* log = new GLchar[logLength];
            glGetProgramInfoLog(program, logLength, nullptr, log);
            HC_LOGE("Program link failed: %s", log);
            delete[] log;
        }
        glDeleteProgram(program);
        return 0;
    }
    return program;
}

void logGlError(const char* where) {
    GLenum err = glGetError();
    if (err != GL_NO_ERROR) {
        HC_LOGE("GL error at %s: 0x%04x", where, static_cast<unsigned>(err));
    }
}

void pushVertex(std::vector<GLfloat>& data, const hc::Vec3& p, const hc::Vec3& c) {
    data.push_back(p.x);
    data.push_back(p.y);
    data.push_back(p.z);
    data.push_back(c.x);
    data.push_back(c.y);
    data.push_back(c.z);
}

void pushLine(std::vector<GLfloat>& data,
              const hc::Vec3& a, const hc::Vec3& b,
              const hc::Vec3& color) {
    pushVertex(data, a, color);
    pushVertex(data, b, color);
}

bool buildRenderResources() {
    GLuint vs = compileShader(GL_VERTEX_SHADER, kVertexShaderSource);
    if (vs == 0) return false;

    GLuint fs = compileShader(GL_FRAGMENT_SHADER, kFragmentShaderSource);
    if (fs == 0) {
        glDeleteShader(vs);
        return false;
    }

    GLuint program = linkProgram(vs, fs);
    glDeleteShader(vs);
    glDeleteShader(fs);
    if (program == 0) return false;

    gProgram = program;
    gMvpLocation = glGetUniformLocation(gProgram, "uMVP");
    if (gMvpLocation < 0) {
        HC_LOGE("Uniform 'uMVP' not found");
    }

    std::vector<GLfloat> vertices;

    // --- Ground grid at y = -1.0 ---
    const float y = -1.0f;
    const float extent = 5.0f;
    const hc::Vec3 gridColor(0.25f, 0.28f, 0.35f);
    const hc::Vec3 xAxisColor(0.80f, 0.20f, 0.20f);
    const hc::Vec3 zAxisColor(0.20f, 0.40f, 0.90f);

    for (int i = -5; i <= 5; ++i) {
        float f = static_cast<float>(i);
        // Line parallel to Z (varies in Z, fixed X)
        hc::Vec3 cZ = (i == 0) ? zAxisColor : gridColor;
        pushLine(vertices, hc::Vec3(f, y, -extent), hc::Vec3(f, y, extent), cZ);

        // Line parallel to X (varies in X, fixed Z)
        hc::Vec3 cX = (i == 0) ? xAxisColor : gridColor;
        pushLine(vertices, hc::Vec3(-extent, y, f), hc::Vec3(extent, y, f), cX);
    }

    gGridVertexCount = static_cast<GLsizei>(vertices.size() / 6);

    // --- 3D pyramid sitting on the grid ---
    hc::Vec3 apex(0.0f, 0.7f, 0.0f);
    hc::Vec3 b0(-0.8f, y, -0.8f);
    hc::Vec3 b1( 0.8f, y, -0.8f);
    hc::Vec3 b2( 0.8f, y,  0.8f);
    hc::Vec3 b3(-0.8f, y,  0.8f);

    hc::Vec3 blue(0.06f, 0.45f, 1.0f);
    hc::Vec3 cyan(0.15f, 0.65f, 1.0f);
    hc::Vec3 steel(0.35f, 0.50f, 0.75f);
    hc::Vec3 silver(0.55f, 0.65f, 0.80f);

    // Front (+Z)
    pushVertex(vertices, b3, blue);
    pushVertex(vertices, b2, blue);
    pushVertex(vertices, apex, blue);

    // Right (+X)
    pushVertex(vertices, b2, cyan);
    pushVertex(vertices, b1, cyan);
    pushVertex(vertices, apex, cyan);

    // Back (-Z)
    pushVertex(vertices, b1, steel);
    pushVertex(vertices, b0, steel);
    pushVertex(vertices, apex, steel);

    // Left (-X)
    pushVertex(vertices, b0, silver);
    pushVertex(vertices, b3, silver);
    pushVertex(vertices, apex, silver);

    gTotalVertexCount = static_cast<GLsizei>(vertices.size() / 6);
    gPyramidVertexCount = gTotalVertexCount - gGridVertexCount;

    glGenVertexArrays(1, &gVao);
    glBindVertexArray(gVao);

    glGenBuffers(1, &gVbo);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(vertices.size() * sizeof(GLfloat)),
                 vertices.data(),
                 GL_STATIC_DRAW);

    const GLsizei stride = static_cast<GLsizei>(6 * sizeof(GLfloat));

    // location 0: aPosition
    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);

    // location 1: aColor
    glEnableVertexAttribArray(1);
    glVertexAttribPointer(
        1, 3, GL_FLOAT, GL_FALSE, stride,
        reinterpret_cast<const void*>(3 * sizeof(GLfloat))
    );

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    logGlError("buildRenderResources");
    return true;
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceCreated(
    JNIEnv* /*env*/,
    jobject /*thiz*/
) {
    gProgram = 0;
    gVao = 0;
    gVbo = 0;
    gMvpLocation = -1;
    gGridVertexCount = 0;
    gPyramidVertexCount = 0;
    gTotalVertexCount = 0;

    glClearColor(0.05f, 0.05f, 0.10f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    if (buildRenderResources()) {
        const char* glVersion =
            reinterpret_cast<const char*>(glGetString(GL_VERSION));
        HC_LOGI("Native 3D renderer initialised (GLES %s)",
                glVersion ? glVersion : "unknown");
    } else {
        HC_LOGE("Native 3D renderer failed to initialise");
    }
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceChanged(
    JNIEnv* /*env*/,
    jobject /*thiz*/,
    jint width,
    jint height
) {
    if (width <= 0 || height <= 0) return;
    gViewportWidth = width;
    gViewportHeight = height;
    glViewport(0, 0, width, height);
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onDrawFrame(
    JNIEnv* /*env*/,
    jobject /*thiz*/
) {
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (gProgram == 0 || gVao == 0 || gTotalVertexCount == 0) {
        return;
    }

    float aspect = (gViewportHeight > 0)
        ? (static_cast<float>(gViewportWidth) / static_cast<float>(gViewportHeight))
        : (16.0f / 9.0f);

    const float fovRadians = 60.0f * 3.14159265f / 180.0f;
    hc::Mat4 proj = hc::perspective(fovRadians, aspect, 0.1f, 100.0f);
    hc::Mat4 view = hc::lookAt(
        hc::Vec3(0.0f, 2.2f, 5.5f),
        hc::Vec3(0.0f, -0.2f, 0.0f),
        hc::Vec3(0.0f, 1.0f, 0.0f)
    );
    hc::Mat4 model = hc::identity();
    hc::Mat4 mvp = hc::multiply(proj, hc::multiply(view, model));

    glUseProgram(gProgram);
    if (gMvpLocation >= 0) {
        glUniformMatrix4fv(gMvpLocation, 1, GL_FALSE, mvp.m);
    }

    glBindVertexArray(gVao);

    // Draw ground grid (lines)
    glDrawArrays(GL_LINES, 0, gGridVertexCount);

    // Draw pyramid (triangles)
    glDrawArrays(GL_TRIANGLES, gGridVertexCount, gPyramidVertexCount);

    glBindVertexArray(0);
    glUseProgram(0);

    logGlError("onDrawFrame");
}

}  // extern "C"
