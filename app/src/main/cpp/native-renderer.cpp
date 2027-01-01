#include "native-renderer.h"
#include "engine/math/math3d.h"
#include "engine/scene/camera.h"

#include <jni.h>
#include <atomic>
#include <cstddef>
#include <vector>

namespace {

// GPU handles
GLuint gProgram = 0;
GLuint gVao = 0;
GLuint gVbo = 0;
GLint  gMvpLocation = -1;

GLint  gViewportWidth = 0;
GLint  gViewportHeight = 0;

GLsizei gTotalVertexCount = 0;

hc::Camera gCamera;

// Thread-safe touch input accumulation.
// Touch events come from the UI thread; consumed on the GL thread.
std::atomic<float> gPendingYawDelta{0.0f};
std::atomic<float> gPendingPitchDelta{0.0f};
std::atomic<float> gPendingZoomDelta{0.0f};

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

// Adds two triangles (a,b,c) and (a,c,d). Counter-clockwise when viewed
// from the side the face normal points toward.
void addQuad(std::vector<GLfloat>& data,
             const hc::Vec3& a, const hc::Vec3& b,
             const hc::Vec3& c, const hc::Vec3& d,
             const hc::Vec3& color) {
    pushVertex(data, a, color);
    pushVertex(data, b, color);
    pushVertex(data, c, color);
    pushVertex(data, a, color);
    pushVertex(data, c, color);
    pushVertex(data, d, color);
}

// Adds a full box: 6 faces, 12 triangles.
void addBox(std::vector<GLfloat>& data,
            const hc::Vec3& center, const hc::Vec3& size,
            const hc::Vec3& color) {
    float hx = size.x * 0.5f;
    float hy = size.y * 0.5f;
    float hz = size.z * 0.5f;
    float cx = center.x, cy = center.y, cz = center.z;

    // +Y (top)
    addQuad(data,
        hc::Vec3(cx - hx, cy + hy, cz + hz),
        hc::Vec3(cx + hx, cy + hy, cz + hz),
        hc::Vec3(cx + hx, cy + hy, cz - hz),
        hc::Vec3(cx - hx, cy + hy, cz - hz), color);

    // -Y (bottom)
    addQuad(data,
        hc::Vec3(cx - hx, cy - hy, cz - hz),
        hc::Vec3(cx + hx, cy - hy, cz - hz),
        hc::Vec3(cx + hx, cy - hy, cz + hz),
        hc::Vec3(cx - hx, cy - hy, cz + hz), color);

    // +Z (front)
    addQuad(data,
        hc::Vec3(cx - hx, cy - hy, cz + hz),
        hc::Vec3(cx + hx, cy - hy, cz + hz),
        hc::Vec3(cx + hx, cy + hy, cz + hz),
        hc::Vec3(cx - hx, cy + hy, cz + hz), color);

    // -Z (back)
    addQuad(data,
        hc::Vec3(cx + hx, cy - hy, cz - hz),
        hc::Vec3(cx - hx, cy - hy, cz - hz),
        hc::Vec3(cx - hx, cy + hy, cz - hz),
        hc::Vec3(cx + hx, cy + hy, cz - hz), color);

    // +X (right)
    addQuad(data,
        hc::Vec3(cx + hx, cy - hy, cz + hz),
        hc::Vec3(cx + hx, cy - hy, cz - hz),
        hc::Vec3(cx + hx, cy + hy, cz - hz),
        hc::Vec3(cx + hx, cy + hy, cz + hz), color);

    // -X (left)
    addQuad(data,
        hc::Vec3(cx - hx, cy - hy, cz - hz),
        hc::Vec3(cx - hx, cy - hy, cz + hz),
        hc::Vec3(cx - hx, cy + hy, cz + hz),
        hc::Vec3(cx - hx, cy + hy, cz - hz), color);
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

    std::vector<GLfloat> vertices;

    // --- Ground plane ---
    addQuad(vertices,
        hc::Vec3(-60.0f, 0.0f,  60.0f),
        hc::Vec3( 60.0f, 0.0f,  60.0f),
        hc::Vec3( 60.0f, 0.0f, -60.0f),
        hc::Vec3(-60.0f, 0.0f, -60.0f),
        hc::Vec3(0.20f, 0.42f, 0.18f));

    // --- Road ---
    addQuad(vertices,
        hc::Vec3(-2.5f, 0.01f,  60.0f),
        hc::Vec3( 2.5f, 0.01f,  60.0f),
        hc::Vec3( 2.5f, 0.01f, -60.0f),
        hc::Vec3(-2.5f, 0.01f, -60.0f),
        hc::Vec3(0.15f, 0.15f, 0.18f));

    // --- Road center dashes ---
    for (int z = -56; z <= 56; z += 8) {
        float z0 = static_cast<float>(z);
        float z1 = z0 + 3.0f;
        addQuad(vertices,
            hc::Vec3(-0.15f, 0.02f, z1),
            hc::Vec3( 0.15f, 0.02f, z1),
            hc::Vec3( 0.15f, 0.02f, z0),
            hc::Vec3(-0.15f, 0.02f, z0),
            hc::Vec3(0.95f, 0.95f, 0.95f));
    }

    // --- Buildings, left side (X ≈ -9) ---
    addBox(vertices, hc::Vec3(-9.0f, 4.0f,  20.0f), hc::Vec3(6.0f,  8.0f, 4.0f),
           hc::Vec3(0.65f, 0.55f, 0.42f));
    addBox(vertices, hc::Vec3(-9.0f, 3.0f,  10.0f), hc::Vec3(5.0f,  6.0f, 4.0f),
           hc::Vec3(0.60f, 0.50f, 0.38f));
    addBox(vertices, hc::Vec3(-9.0f, 5.0f,  30.0f), hc::Vec3(6.0f, 10.0f, 4.0f),
           hc::Vec3(0.70f, 0.60f, 0.45f));
    addBox(vertices, hc::Vec3(-9.0f, 4.0f, -10.0f), hc::Vec3(5.0f,  8.0f, 4.0f),
           hc::Vec3(0.55f, 0.45f, 0.35f));
    addBox(vertices, hc::Vec3(-9.0f, 3.0f, -20.0f), hc::Vec3(6.0f,  6.0f, 4.0f),
           hc::Vec3(0.60f, 0.50f, 0.40f));

    // --- Buildings, right side (X ≈ +9) ---
    addBox(vertices, hc::Vec3( 9.0f, 3.5f,   5.0f), hc::Vec3(6.0f,  7.0f, 4.0f),
           hc::Vec3(0.70f, 0.55f, 0.42f));
    addBox(vertices, hc::Vec3( 9.0f, 5.0f,  15.0f), hc::Vec3(5.0f, 10.0f, 4.0f),
           hc::Vec3(0.60f, 0.50f, 0.38f));
    addBox(vertices, hc::Vec3( 9.0f, 4.0f,  25.0f), hc::Vec3(6.0f,  8.0f, 4.0f),
           hc::Vec3(0.65f, 0.55f, 0.45f));
    addBox(vertices, hc::Vec3( 9.0f, 4.5f, -15.0f), hc::Vec3(5.0f,  9.0f, 4.0f),
           hc::Vec3(0.55f, 0.45f, 0.35f));
    addBox(vertices, hc::Vec3( 9.0f, 3.0f, -25.0f), hc::Vec3(6.0f,  6.0f, 4.0f),
           hc::Vec3(0.60f, 0.50f, 0.40f));

    // --- Player character (electric blue block) ---
    addBox(vertices, hc::Vec3(0.0f, 0.5f, 0.0f), hc::Vec3(0.8f, 1.0f, 0.8f),
           hc::Vec3(0.06f, 0.45f, 1.0f));

    gTotalVertexCount = static_cast<GLsizei>(vertices.size() / 6);

    glGenVertexArrays(1, &gVao);
    glBindVertexArray(gVao);

    glGenBuffers(1, &gVbo);
    glBindBuffer(GL_ARRAY_BUFFER, gVbo);
    glBufferData(GL_ARRAY_BUFFER,
                 static_cast<GLsizeiptr>(vertices.size() * sizeof(GLfloat)),
                 vertices.data(),
                 GL_STATIC_DRAW);

    const GLsizei stride = static_cast<GLsizei>(6 * sizeof(GLfloat));

    glEnableVertexAttribArray(0);
    glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, stride, nullptr);

    glEnableVertexAttribArray(1);
    glVertexAttribPointer(1, 3, GL_FLOAT, GL_FALSE, stride,
                          reinterpret_cast<const void*>(3 * sizeof(GLfloat)));

    glBindVertexArray(0);
    glBindBuffer(GL_ARRAY_BUFFER, 0);

    logGlError("buildRenderResources");
    return true;
}

}  // namespace

extern "C" {

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceCreated(
    JNIEnv* /*env*/, jobject /*thiz*/) {
    gProgram = 0;
    gVao = 0;
    gVbo = 0;
    gMvpLocation = -1;
    gTotalVertexCount = 0;

    // Sky
    glClearColor(0.42f, 0.62f, 0.85f, 1.0f);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);

    // Camera follows the player (target stays fixed for now; movement comes later)
    gCamera.setTarget(hc::Vec3(0.0f, 1.0f, 0.0f));

    if (buildRenderResources()) {
        const char* glVersion =
            reinterpret_cast<const char*>(glGetString(GL_VERSION));
        HC_LOGI("Village renderer initialised (GLES %s)",
                glVersion ? glVersion : "unknown");
    } else {
        HC_LOGE("Village renderer failed to initialise");
    }
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onSurfaceChanged(
    JNIEnv* /*env*/, jobject /*thiz*/,
    jint width, jint height) {
    if (width <= 0 || height <= 0) return;
    gViewportWidth = width;
    gViewportHeight = height;
    glViewport(0, 0, width, height);
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onDrawFrame(
    JNIEnv* /*env*/, jobject /*thiz*/) {
    // Consume any pending touch input (thread-safe).
    float yawDelta   = gPendingYawDelta.exchange(0.0f);
    float pitchDelta = gPendingPitchDelta.exchange(0.0f);
    float zoomDelta  = gPendingZoomDelta.exchange(0.0f);

    if (yawDelta != 0.0f || pitchDelta != 0.0f) {
        gCamera.rotate(yawDelta, pitchDelta);
    }
    if (zoomDelta != 0.0f) {
        gCamera.zoom(zoomDelta);
    }

    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT);

    if (gProgram == 0 || gVao == 0 || gTotalVertexCount == 0) {
        return;
    }

    float aspect = (gViewportHeight > 0)
        ? (static_cast<float>(gViewportWidth) / static_cast<float>(gViewportHeight))
        : (16.0f / 9.0f);

    hc::Mat4 proj  = gCamera.getProjectionMatrix(aspect);
    hc::Mat4 view  = gCamera.getViewMatrix();
    hc::Mat4 model = hc::identity();
    hc::Mat4 mvp   = hc::multiply(proj, hc::multiply(view, model));

    glUseProgram(gProgram);
    if (gMvpLocation >= 0) {
        glUniformMatrix4fv(gMvpLocation, 1, GL_FALSE, mvp.m);
    }

    glBindVertexArray(gVao);
    glDrawArrays(GL_TRIANGLES, 0, gTotalVertexCount);
    glBindVertexArray(0);
    glUseProgram(0);

    logGlError("onDrawFrame");
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onTouchRotate(
    JNIEnv* /*env*/, jobject /*thiz*/,
    jfloat deltaX, jfloat deltaY) {
    gPendingYawDelta.fetch_add(deltaX);
    gPendingPitchDelta.fetch_add(deltaY);
}

JNIEXPORT void JNICALL
Java_com_heartcity_unlimitedlife_NativeBridge_onTouchZoom(
    JNIEnv* /*env*/, jobject /*thiz*/,
    jfloat deltaZoom) {
    gPendingZoomDelta.fetch_add(deltaZoom);
}

}  // extern "C"
